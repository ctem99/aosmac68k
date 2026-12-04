/* HFS back end of the filesystem handler, on libhfs of hfsutils 3.2.6 (Robert Leslie; libhfs/). Objects
 * are addressed by parent directory ID and Mac name: libhfs's working directory is set to the parent
 * (hfs_setcwd) and the name is a relative path. libhfs's medium functions (os.h) are the ones below, on the
 * handler's block device. One hfsfile per open file serves every handle and both forks, because each
 * hfsfile keeps its own copy of the catalog record. */
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "libhfs.h"
#include "volume.h"
#include "btree.h"
#include "record.h"
#include "data.h"
#include "block.h"
#include "file.h"
#include "os.h"
#include "macfs.h"

#define EPOCH_1978 252460800L        /* seconds from 1970-01-01 to 1978-01-01 */

struct hfile { struct hfile *next; u32 id; int refs; hfsfile *f; };
struct hdata { struct vol *v; u32 pos; hfsvol *vol; struct hfile *files; };

/* ---- libhfs medium functions (libhfs/os.h): offsets and lengths in 512-byte blocks ---- */

int os_open(void **priv, const char *path, int mode)
{
	(void)mode;
	*priv = (void *)path;
	return 0;
}

int os_close(void **priv) { (void)priv; return 0; }
int os_same(void **priv, const char *path) { return *priv == (void *)path; }

unsigned long os_seek(void **priv, unsigned long offset)
{
	struct hdata *h = *priv;
	if (offset == (unsigned long)-1) offset = h->v->pcount;
	h->pos = (u32)offset;
	return offset;
}

static unsigned long os_rw(struct hdata *h, int write, void *buf, unsigned long len)
{
	struct bdev *d = h->v->dev;
	if (h->pos > h->v->pcount || len > h->v->pcount - h->pos || d->rw(d, write, h->v->pstart + h->pos, (u32)len, buf)) {
		hfs_error = write ? "error writing to medium" : "error reading from medium";
		errno = EIO;
		return (unsigned long)-1;
	}
	h->pos += (u32)len;
	return len;
}

unsigned long os_read(void **priv, void *buf, unsigned long len) { return os_rw(*priv, 0, buf, len); }
unsigned long os_write(void **priv, const void *buf, unsigned long len) { return os_rw(*priv, 1, (void *)buf, len); }

/* ---- */

static int err_map(void)
{
	switch (errno) {
	case ENOENT: return E_NOTFOUND;
	case EEXIST: return E_EXISTS;
	case ENOSPC: return E_FULL;
	case EROFS: return E_WRPROT;
	case ENOTEMPTY: return E_NOTEMPTY;
	case EISDIR: case ENOTDIR: return E_WRONGTYPE;
	case ENAMETOOLONG: case EINVAL: return E_BADNAME;
	case ENOMEM: return E_NOMEM;
	default:
		sys_log(hfs_error ? hfs_error : "hfs: error without text");
		return E_IO;
	}
}

static u32 four(const char *s)
{
	return ((u32)(u8)s[0] << 24) | ((u32)(u8)s[1] << 16) | ((u32)(u8)s[2] << 8) | (u8)s[3];
}

static u32 amiga_time(time_t t) { return t > EPOCH_1978 ? (u32)(t - EPOCH_1978) : 0; }

static void to_ent(const hfsdirent *d, struct ent *e)
{
	char back[HFS_MAX_FLEN + 1];
	memset(e, 0, sizeof *e);
	e->id = (u32)d->cnid;
	e->isdir = (d->flags & HFS_ISDIR) ? 1 : 0;
	mac_name_to_latin((const u8 *)d->name, (int)strlen(d->name), e->name, sizeof e->name);
	strcpy(e->key, d->name);
	e->pad = (u8)(latin_to_mac(e->name, back, HFS_MAX_FLEN) || strcmp(back, d->name));
	e->mtime = amiga_time(d->mddate);
	if (!e->isdir) {
		e->size = (u32)d->u.file.dsize; e->rsize = (u32)d->u.file.rsize;
		e->ftype = four(d->u.file.type); e->fcreator = four(d->u.file.creator);
		if (d->flags & HFS_ISLOCKED) e->prot = P_WRITE | P_DELETE;
	}
}

static struct hfile *open_file(struct hdata *h, u32 id)
{
	struct hfile *hf;
	for (hf = h->files; hf; hf = hf->next) if (hf->id == id) return hf;
	return 0;
}

static int h_lookup(struct vol *v, struct node *dir, const char *name, struct ent *e)
{
	struct hdata *h = v->fsdata;
	char m[HFS_MAX_FLEN + 1];
	hfsdirent d;
	if (latin_to_mac(name, m, HFS_MAX_FLEN)) return E_NOTFOUND;
	if (hfs_setcwd(h->vol, dir->id) == -1 || hfs_stat(h->vol, m, &d) == -1) return err_map();
	to_ent(&d, e);
	return 0;
}

static int h_list(struct vol *v, struct node *dir, int (*add)(void *ctx, const struct ent *e), void *ctx)
{
	struct hdata *h = v->fsdata;
	hfsdir *hd;
	hfsdirent d;
	struct ent e;
	if (hfs_setcwd(h->vol, dir->id) == -1 || !(hd = hfs_opendir(h->vol, ":"))) return err_map();
	while (hfs_readdir(hd, &d) == 0) {
		to_ent(&d, &e);
		if (add(ctx, &e)) break;
	}
	hfs_closedir(hd);
	return 0;
}

static int h_stat(struct vol *v, struct node *n, struct ent *e)
{
	struct hdata *h = v->fsdata;
	struct hfile *hf;
	hfsdirent d;
	if (!n->parent) {
		hfsvolent ve;
		if (hfs_vstat(h->vol, &ve) == -1) return err_map();
		e->id = HFS_CNID_ROOTDIR; e->isdir = 1; e->mtime = amiga_time(ve.mddate);
		return 0;
	}
	if ((hf = open_file(h, n->id))) { if (hfs_fstat(hf->f, &d) == -1) return err_map(); }
	else if (hfs_setcwd(h->vol, n->parent->id) == -1 || hfs_stat(h->vol, n->key, &d) == -1) return err_map();
	to_ent(&d, e);
	return 0;
}

static int h_open(struct vol *v, struct node *n, void **fh)
{
	struct hdata *h = v->fsdata;
	struct hfile *hf = open_file(h, n->id);
	if (!hf) {
		if (!(hf = calloc(1, sizeof *hf))) return E_NOMEM;
		if (hfs_setcwd(h->vol, n->parent->id) == -1 || !(hf->f = hfs_open(h->vol, n->key))) { free(hf); return err_map(); }
		hf->id = n->id;
		hf->next = h->files; h->files = hf;
	}
	hf->refs++;
	*fh = hf;
	return 0;
}

static void h_close(struct vol *v, struct node *n, void *fh)
{
	struct hdata *h = v->fsdata;
	struct hfile *hf = fh, **pp;
	(void)n;
	if (--hf->refs) return;
	for (pp = &h->files; *pp; pp = &(*pp)->next) if (*pp == hf) { *pp = hf->next; break; }
	if (hfs_close(hf->f) == -1) { sys_log("hfs: file not closed"); sys_log(n->name); sys_log(hfs_error ? hfs_error : "?"); sys_lognum("errno", (u32)errno); }
	free(hf);
}

/* Fork and position of the shared hfsfile for one transfer; 0 = pos is beyond the end of the fork */
static int position(struct hfile *hf, struct node *n, u32 pos)
{
	if (hfs_getfork(hf->f) != n->fork && hfs_setfork(hf->f, n->fork) == -1) return 0;
	return hfs_seek(hf->f, (long)pos, HFS_SEEK_SET) == pos;
}

/* The extent that holds block num (512 bytes) of the selected fork: its block on the volume and the blocks
 * that follow it in the same extent. The extent walk of libhfs/file.c f_doblock(), which hands out one
 * block at a time. */
static int fork_run(hfsfile *file, unsigned long num, unsigned long *lblock, unsigned long *count)
{
	hfsvol *vol = file->vol;
	unsigned int abnum = num / vol->lpa, blnum = num % vol->lpa, fabn = file->fabn;
	int i;
	if (abnum < fabn) {
		ExtDataRec *extrec;
		f_getptrs(file, &extrec, 0, 0);
		fabn = file->fabn = 0;
		memcpy(&file->ext, extrec, sizeof(ExtDataRec));
	} else abnum -= fabn;
	for (;;) {
		for (i = 0; i < 3; i++) {
			unsigned int k = file->ext[i].xdrNumABlks;
			if (abnum < k) {
				*lblock = vol->vstart + vol->mdb.drAlBlSt + (unsigned long)(file->ext[i].xdrStABN + abnum) * vol->lpa + blnum;
				*count = (unsigned long)(k - abnum) * vol->lpa - blnum;
				return 0;
			}
			fabn += k; abnum -= k;
		}
		if (v_extsearch(file, fabn, &file->ext, 0) <= 0) return -1;
		file->fabn = fabn;
	}
}

/* Whole blocks of a long read go from the medium straight into the caller's buffer, an extent at a time
 * (libhfs reads through its cache in runs of 16 blocks and copies each block twice); what the cache holds
 * unwritten is written first. The rest goes through hfs_read(). */
#define DIRECT_MIN 16                /* blocks */
#define DIRECT_MAX 256
static s32 h_read(struct vol *v, struct node *n, void *fh, u32 pos, void *buf, u32 len, int *err)
{
	struct hdata *h = v->fsdata;
	struct hfile *hf = fh;
	u8 *out = buf;
	u32 done = 0, size;
	unsigned long r;
	if (!position(hf, n, pos)) return 0;
	size = (u32)(hfs_getfork(hf->f) ? hf->f->cat.u.fil.filRLgLen : hf->f->cat.u.fil.filLgLen);
	if (len > size - pos) len = size - pos;
	while (done < len) {
		u32 p = pos + done, left = len - done;
		if (!(p & 511) && left >= DIRECT_MIN * 512) {
			unsigned long lb, cnt;
			if (fork_run(hf->f, p >> 9, &lb, &cnt) == -1) { *err = err_map(); return done ? (s32)done : -1; }
			if (cnt > left >> 9) cnt = left >> 9;
			if (cnt > DIRECT_MAX) cnt = DIRECT_MAX;
			if (v->rw && b_flush(h->vol) == -1) { *err = err_map(); return done ? (s32)done : -1; }
			if (v->dev->rw(v->dev, 0, v->pstart + (u32)lb, (u32)cnt, out + done)) { *err = E_IO; return done ? (s32)done : -1; }
			done += (u32)cnt << 9;
			continue;
		}
		/* through libhfs: up to the next block boundary when whole blocks can follow, else all that is left */
		if ((p & 511) && left >= 512 - (p & 511) + DIRECT_MIN * 512) left = 512 - (p & 511);
		if (hfs_seek(hf->f, (long)p, HFS_SEEK_SET) != p) break;
		r = hfs_read(hf->f, out + done, left);
		if (r == (unsigned long)-1) { *err = err_map(); return done ? (s32)done : -1; }
		if (!r) break;
		done += (u32)r;
	}
	return (s32)done;
}

static s32 h_write(struct vol *v, struct node *n, void *fh, u32 pos, const void *buf, u32 len, int *err)
{
	struct hfile *hf = fh;
	unsigned long r;
	(void)v;
	if (!position(hf, n, pos)) { *err = E_SEEK; return -1; }
	r = hfs_write(hf->f, buf, len);
	if (r == (unsigned long)-1) {
		/* a write that ran out of room keeps the blocks written before it */
		u32 now;
		*err = err_map();
		now = (u32)hfs_seek(hf->f, 0, HFS_SEEK_CUR);
		if (now > pos) { *err = 0; return (s32)(now - pos); }
		return -1;
	}
	return (s32)r;
}

static int h_setsize(struct vol *v, struct node *n, void *fh, u32 size)
{
	struct hfile *hf = fh;
	u32 cur;
	(void)v;
	if (hfs_getfork(hf->f) != n->fork && hfs_setfork(hf->f, n->fork) == -1) return err_map();
	cur = (u32)hfs_seek(hf->f, 0, HFS_SEEK_END);
	if (size <= cur) return hfs_truncate(hf->f, size) == -1 ? err_map() : 0;
	{
		static const u8 zero[512];
		u32 left = size - cur;
		while (left) {
			u32 k = left > sizeof zero ? sizeof zero : left;
			if (hfs_write(hf->f, zero, k) != k) { int e = err_map(); hfs_truncate(hf->f, cur); return e; }
			left -= k;
		}
	}
	return 0;
}

static int h_create(struct vol *v, struct node *dir, const char *name, int isdir, struct ent *e)
{
	struct hdata *h = v->fsdata;
	char m[HFS_MAX_FLEN + 1];
	hfsdirent d;
	if (latin_to_mac(name, m, HFS_MAX_FLEN)) return E_BADNAME;
	if (hfs_setcwd(h->vol, dir->id) == -1) return err_map();
	if (isdir) { if (hfs_mkdir(h->vol, m) == -1) return err_map(); }
	else {
		hfsfile *f = hfs_create(h->vol, m, "????", "????");
		if (!f) return err_map();
		if (hfs_close(f) == -1) return err_map();
	}
	if (hfs_stat(h->vol, m, &d) == -1) return err_map();
	to_ent(&d, e);
	return 0;
}

static int h_remove(struct vol *v, struct node *dir, const struct ent *e)
{
	struct hdata *h = v->fsdata;
	if (hfs_setcwd(h->vol, dir->id) == -1) return err_map();
	if ((e->isdir ? hfs_rmdir(h->vol, e->key) : hfs_delete(h->vol, e->key)) == -1) return err_map();
	return 0;
}

/* hfs_rename() of libhfs/hfs.c with directory IDs in place of paths. Differences: catalog nodes for the
 * new record are reserved before the old record goes (bt_space), and the old record is put back when the
 * new one is not inserted, so a full catalog loses no object. */
static int rename_id(hfsvol *vol, unsigned long srcid, const char *srcname, unsigned long dstid, const char *dstname)
{
	CatDataRec src, dst;
	CatKeyRec key;
	char sname[HFS_MAX_FLEN + 1];
	byte record[HFS_MAX_CATRECLEN], old[HFS_MAX_CATRECLEN];
	unsigned int reclen, oldlen;
	int found, isdir, moving = srcid != dstid;
	node n;

	if (v_catsearch(vol, srcid, srcname, &src, sname, 0) <= 0) ERROR(ENOENT, 0);
	isdir = (src.cdrType == cdrDirRec);
	found = v_catsearch(vol, dstid, dstname, 0, 0, 0);
	if (found == -1) goto fail;
	if (found && (moving || d_relstring(sname, dstname))) ERROR(EEXIST, "can't use destination name");
	if (!moving && strcmp(sname, dstname) == 0) return 0;
	if (moving && isdir) {
		unsigned long id;
		for (id = dstid; id != HFS_CNID_ROOTDIR; id = dst.u.dthd.thdParID) {
			if (id == src.u.dir.dirDirID) ERROR(EINVAL, "can't move directory inside itself");
			if (v_getdthread(vol, id, &dst, 0) <= 0) goto fail;
		}
	}
	if (vol->flags & HFS_VOL_READONLY) ERROR(EROFS, 0);
	if (bt_space(&vol->cat, 1) == -1) goto fail;

	r_makecatkey(&key, srcid, sname);
	r_packcatrec(&key, &src, old, &oldlen);
	r_packcatkey(&key, record, 0);
	if (bt_delete(&vol->cat, record) == -1) goto fail;

	r_makecatkey(&key, dstid, dstname);
	r_packcatrec(&key, &src, record, &reclen);
	if (bt_insert(&vol->cat, record, reclen) == -1) {
		int e = errno;
		if (bt_insert(&vol->cat, old, oldlen) == -1) sys_log("hfs: catalog record not put back");
		errno = e;
		goto fail;
	}

	if (isdir) {
		if (v_getdthread(vol, src.u.dir.dirDirID, &dst, &n) <= 0) goto fail;
		dst.u.dthd.thdParID = dstid;
		strcpy(dst.u.dthd.thdCName, dstname);
		if (v_putcatrec(&dst, &n) == -1) goto fail;
	} else {
		found = v_getfthread(vol, src.u.fil.filFlNum, &dst, &n);
		if (found == -1) goto fail;
		if (found) {
			dst.u.fthd.fthdParID = dstid;
			strcpy(dst.u.fthd.fthdCName, dstname);
			if (v_putcatrec(&dst, &n) == -1) goto fail;
		}
	}
	if (moving && (v_adjvalence(vol, srcid, isdir, -1) == -1 || v_adjvalence(vol, dstid, isdir, 1) == -1)) goto fail;
	return 0;

fail:
	return -1;
}

static int h_rename(struct vol *v, struct node *dir, const struct ent *e, struct node *ndir, const char *nname, struct ent *ne)
{
	struct hdata *h = v->fsdata;
	struct hfile *hf;
	char m[HFS_MAX_FLEN + 1];
	hfsdirent d;
	if (latin_to_mac(nname, m, HFS_MAX_FLEN)) return E_BADNAME;
	if ((hf = open_file(h, e->id)) && hfs_flush(h->vol) == -1) return err_map();
	if (rename_id(h->vol, dir->id, e->key, ndir->id, m) == -1) return err_map();
	if (hf) { hf->f->parid = ndir->id; strcpy(hf->f->name, m); }
	if (hfs_setcwd(h->vol, ndir->id) == -1 || hfs_stat(h->vol, m, &d) == -1) return err_map();
	to_ent(&d, ne);
	return 0;
}

static int set_attr(struct vol *v, struct node *dir, const struct ent *e, int what, u32 a, u32 b)
{
	struct hdata *h = v->fsdata;
	struct hfile *hf = open_file(h, e->id);
	hfsdirent d;
	int i;
	if (hfs_setcwd(h->vol, dir->id) == -1) return err_map();
	if ((hf ? hfs_fstat(hf->f, &d) : hfs_stat(h->vol, e->key, &d)) == -1) return err_map();
	if (what == 0) d.mddate = (time_t)a + EPOCH_1978;
	else for (i = 0; i < 4; i++) { d.u.file.type[i] = (char)(a >> (24 - 8 * i)); d.u.file.creator[i] = (char)(b >> (24 - 8 * i)); }
	if ((hf ? hfs_fsetattr(hf->f, &d) : hfs_setattr(h->vol, e->key, &d)) == -1) return err_map();
	return 0;
}

static int h_setdate(struct vol *v, struct node *dir, const struct ent *e, u32 mtime) { return set_attr(v, dir, e, 0, mtime, 0); }
static int h_settype(struct vol *v, struct node *dir, const struct ent *e, u32 t, u32 c) { return set_attr(v, dir, e, 1, t, c); }

/* Flush: catalog records of the open files, B*-tree headers, volume bitmap and master directory block,
 * then the block cache. The volume is marked unmounted (drAtrb bit 8), so a medium taken away between two
 * writes is a clean volume; libhfs clears the mark at the next change (v_dirty). */
static int h_flush(struct vol *v)
{
	struct hdata *h = v->fsdata;
	hfsfile *f;
	for (f = h->vol->files; f; f = f->next) if (f_flush(f) == -1) return err_map();
	if (!(h->vol->flags & HFS_VOL_READONLY) && !(h->vol->mdb.drAtrb & HFS_ATRB_UMOUNTED)) {
		h->vol->mdb.drAtrb |= HFS_ATRB_UMOUNTED;
		h->vol->flags |= HFS_VOL_UPDATE_MDB;
	}
	if (v_flush(h->vol) == -1) return err_map();
	return 0;
}

static int h_info(struct vol *v, u32 *total, u32 *used, u32 *bsize)
{
	struct hdata *h = v->fsdata;
	*total = h->vol->mdb.drNmAlBlks;
	*used = *total - h->vol->mdb.drFreeBks;
	*bsize = (u32)h->vol->mdb.drAlBlkSiz;
	return 0;
}

static int h_relabel(struct vol *v, const char *name)
{
	struct hdata *h = v->fsdata;
	char m[HFS_MAX_VLEN + 1];
	if (latin_to_mac(name, m, HFS_MAX_VLEN)) return E_BADNAME;
	if (rename_id(h->vol, HFS_CNID_ROOTPAR, h->vol->mdb.drVN, HFS_CNID_ROOTPAR, m) == -1) return err_map();
	strcpy(h->vol->mdb.drVN, m);
	h->vol->flags |= HFS_VOL_UPDATE_MDB;
	return 0;
}

/* Master directory block at block 2 of the volume (Inside Macintosh: Files, "Master Directory Blocks"):
 * drSigWord 'BD'; an HFS wrapper around an HFS+ volume has drEmbedSigWord 'H+' at offset $7C and is left to
 * the HFS+ back end. */
static int h_mount(struct vol *v, struct ent *root)
{
	struct hdata *h;
	u8 b[512];
	int rw = (v->opts & O_WRITE) && v->dev->writable;
	if (v->pcount < 6 || v->dev->rw(v->dev, 0, v->pstart + 2, 1, b)) return E_NOTDOS;
	if (b[0] != 'B' || b[1] != 'D' || (b[0x7C] == 'H' && b[0x7D] == '+')) return E_NOTDOS;
	if (!(h = calloc(1, sizeof *h))) return E_NOMEM;
	h->v = v;
	h->vol = hfs_mount((const char *)h, 0, rw ? HFS_MODE_RDWR : HFS_MODE_RDONLY);
	if (!h->vol && rw) { rw = 0; h->vol = hfs_mount((const char *)h, 0, HFS_MODE_RDONLY); }
	if (!h->vol) { free(h); return E_NOTDOS; }
	v->fsdata = h;
	v->rw = rw && !(h->vol->flags & HFS_VOL_READONLY);
	mac_name_to_latin((const u8 *)h->vol->mdb.drVN, (int)strlen(h->vol->mdb.drVN), v->name, sizeof v->name);
	v->cdate = amiga_time(d_ltime(h->vol->mdb.drCrDate));
	root->id = HFS_CNID_ROOTDIR;
	return 0;
}

static void h_unmount(struct vol *v)
{
	struct hdata *h = v->fsdata;
	struct hfile *hf, *nx;
	if (hfs_umount(h->vol) == -1) sys_log("hfs: volume not closed");
	for (hf = h->files; hf; hf = nx) { nx = hf->next; free(hf); }
	free(h);
	v->fsdata = 0;
}

const struct fsops hfs_ops = {
	"HFS", h_mount, h_unmount, h_lookup, h_list, h_stat, h_open, h_close, h_read, h_write, h_setsize, h_create,
	h_remove, h_rename, h_setdate, h_settype, h_flush, h_info, h_relabel, 1
};
