/* HFS+ back end of the filesystem handler, read only, on the NetBSD HFS+ library (sys/fs/hfs/libhfs.c by
 * Yevgeny Binder and Dieter Baron, in the form hfsfuse carries it; hfsplus/). The library reads through
 * the callbacks below; objects are addressed by catalog node ID. Names are stored as decomposed UTF-16
 * (Apple TN1150, "HFS Plus Names") and shown in ISO Latin-1. Dates are GMT on the volume (TN1150, "HFS Plus
 * Dates"; the creation date of the volume is local time) and shown with the system's offset from GMT.
 * A hard link shows the file it leads to (TN1150, "Hard Links"). Files compressed by the Mac file system
 * (decmpfs) show an empty data fork. */
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include "hfsplus/libhfs.h"
#include "macfs.h"

#define MAC_TO_AMIGA 2335305600u     /* seconds from 1904-01-01 to 1978-01-01 */

struct pfile { struct pfile *next; hfs_extent_descriptor_t *ext; uint16_t n; u32 size; };
struct pdata { hfs_volume vol; hfs_callback_args cb; struct pfile *files; };

static void cb_error(const char *fmt, const char *file, int line, va_list ap) { (void)file; (void)line; (void)ap; sys_log(fmt); }
static void *cb_alloc(size_t n, hfs_callback_args *a) { (void)a; return malloc(n); }
/* a request for 0 bytes gets a block: the library takes a null result as an error and frees the old block */
static void *cb_realloc(void *p, size_t n, hfs_callback_args *a) { (void)a; return realloc(p, n ? n : 1); }
static void cb_free(void *p, hfs_callback_args *a) { (void)a; free(p); }
static int cb_open(hfs_volume *vol, const char *dev, hfs_callback_args *a) { (void)a; vol->cbdata = (void *)dev; return 0; }
static void cb_close(hfs_volume *vol, hfs_callback_args *a) { (void)vol; (void)a; }

/* length bytes at offset of the volume; an HFS+ volume inside an HFS wrapper lies vol->offset bytes into it */
static int cb_read(hfs_volume *vol, void *buf, uint64_t length, uint64_t offset, hfs_callback_args *a)
{
	struct vol *v = vol->cbdata;
	(void)a;
	if (length > 0x7FFFFFFF) return -1;
	return vol_read(v, ((u64)v->pstart << 9) + vol->offset + offset, (u32)length, buf) ? -1 : 0;
}

static u32 amiga_time(struct vol *v, u32 mac, int gmt)
{
	s32 off = gmt ? v->gmtoff : 0;
	if (mac < MAC_TO_AMIGA + 86400) return 0;
	return mac - MAC_TO_AMIGA + (u32)off;
}

static u32 clamp(uint64_t n) { return n > 0x7FFFFFFF ? 0x7FFFFFFF : (u32)n; }

static void to_ent(struct vol *v, hfs_catalog_keyed_record_t *r, const hfs_unistr255_t *name, struct ent *e)
{
	struct pdata *p = v->fsdata;
	u16 back[256];
	int n;
	memset(e, 0, sizeof *e);
	n = uni_name_to_latin(name->unicode, name->length, e->name, sizeof e->name);
	e->pad = (u8)(latin_to_uni_decomposed(e->name, back, 255) != name->length || memcmp(back, name->unicode, 2u * name->length) || n == 0);
	if (!n) strcpy(e->name, "_");
	if (r->type == HFS_REC_FLDR) {
		e->isdir = 1;
		e->id = r->folder.cnid;
		e->mtime = amiga_time(v, r->folder.date_content_mod, 1);
		return;
	}
	if (r->file.user_info.file_creator == HFS_HFSPLUS_CREATOR && r->file.user_info.file_type == HFS_HARD_LINK_FILE_TYPE) {
		hfs_catalog_keyed_record_t inode;
		if (!hfslib_get_hardlink(&p->vol, r->file.bsd.special.inode_num, &inode, &p->cb) && inode.type == HFS_REC_FILE) *r = inode;
	}
	e->id = r->file.cnid;
	e->size = clamp(r->file.data_fork.logical_size);
	e->rsize = clamp(r->file.rsrc_fork.logical_size);
	e->mtime = amiga_time(v, r->file.date_content_mod, 1);
	e->ftype = r->file.user_info.file_type;
	e->fcreator = r->file.user_info.file_creator;
}

static int p_lookup(struct vol *v, struct node *dir, const char *name, struct ent *e)
{
	struct pdata *p = v->fsdata;
	hfs_catalog_key_t key, real;
	hfs_catalog_keyed_record_t rec, same;
	u16 uname[255];
	int n = latin_to_uni_decomposed(name, uname, 255);
	hfs_cnid_t cnid;
	if (n <= 0 || !hfslib_make_catalog_key(dir->id, (uint16_t)n, uname, &key)) return E_NOTFOUND;
	if (hfslib_find_catalog_record_with_key(&p->vol, &key, &rec, &p->cb)) return E_NOTFOUND;
	if (rec.type != HFS_REC_FLDR && rec.type != HFS_REC_FILE) return E_NOTFOUND;
	if (hfslib_is_private_file(&key)) return E_NOTFOUND;
	/* the name as the catalog spells it, through the object's thread record */
	cnid = rec.type == HFS_REC_FLDR ? rec.folder.cnid : rec.file.cnid;
	if (!hfslib_find_catalog_record_with_cnid(&p->vol, cnid, &same, &real, &p->cb)) to_ent(v, &rec, &real.name, e);
	else to_ent(v, &rec, &key.name, e);
	return 0;
}

static int p_list(struct vol *v, struct node *dir, int (*add)(void *ctx, const struct ent *e), void *ctx)
{
	struct pdata *p = v->fsdata;
	hfs_catalog_keyed_record_t *recs = 0;
	hfs_unistr255_t *names = 0;
	uint32_t count = 0, i;
	struct ent e;
	if (hfslib_get_directory_contents(&p->vol, dir->id, &recs, &names, &count, &p->cb)) return E_IO;
	for (i = 0; i < count; i++) {
		hfs_catalog_key_t key;
		if (recs[i].type != HFS_REC_FLDR && recs[i].type != HFS_REC_FILE) continue;
		key.parent_cnid = dir->id; key.name = names[i];
		if (hfslib_is_private_file(&key)) continue;
		to_ent(v, &recs[i], &names[i], &e);
		if (add(ctx, &e)) break;
	}
	if (recs) hfslib_free(recs, &p->cb);
	if (names) hfslib_free(names, &p->cb);
	return 0;
}

static int p_stat(struct vol *v, struct node *n, struct ent *e)
{
	struct pdata *p = v->fsdata;
	hfs_catalog_keyed_record_t rec;
	hfs_catalog_key_t key;
	if (hfslib_find_catalog_record_with_cnid(&p->vol, n->id, &rec, &key, &p->cb)) return E_NOTFOUND;
	to_ent(v, &rec, &key.name, e);
	return 0;
}

static int p_open(struct vol *v, struct node *n, void **fh)
{
	struct pdata *p = v->fsdata;
	struct pfile *f;
	struct ent e;
	int err;
	if ((err = p_stat(v, n, &e))) return err;
	if (!(f = calloc(1, sizeof *f))) return E_NOMEM;
	f->size = n->fork ? e.rsize : e.size;
	if (f->size) f->n = hfslib_get_file_extents(&p->vol, n->id, n->fork ? HFS_RSRCFORK : HFS_DATAFORK, &f->ext, &p->cb);
	f->next = p->files; p->files = f;
	*fh = f;
	return 0;
}

static void p_close(struct vol *v, struct node *n, void *fh)
{
	struct pdata *p = v->fsdata;
	struct pfile *f = fh, **pp;
	(void)n;
	for (pp = &p->files; *pp; pp = &(*pp)->next) if (*pp == f) { *pp = f->next; break; }
	if (f->ext) hfslib_free(f->ext, &p->cb);
	free(f);
}

static s32 p_read(struct vol *v, struct node *n, void *fh, u32 pos, void *buf, u32 len, int *err)
{
	struct pdata *p = v->fsdata;
	struct pfile *f = fh;
	uint64_t got = 0;
	(void)n;
	if (pos >= f->size) return 0;
	if (len > f->size - pos) len = f->size - pos;
	if (!len) return 0;
	if (hfslib_readd_with_extents(&p->vol, buf, &got, len, pos, f->ext, f->n, &p->cb)) { *err = E_IO; return -1; }
	return (s32)got;
}

static int p_info(struct vol *v, u32 *total, u32 *used, u32 *bsize)
{
	struct pdata *p = v->fsdata;
	*total = p->vol.vh.total_blocks;
	*used = *total - p->vol.vh.free_blocks;
	*bsize = p->vol.vh.block_size;
	return 0;
}

/* Volume header at byte 1024 of the volume: signature 'H+' or 'HX' (TN1150, "Volume Header"); an HFS
 * wrapper has 'BD' there and drEmbedSigWord 'H+' at offset $7C of its master directory block */
static int p_mount(struct vol *v, struct ent *root)
{
	static hfs_callbacks cbs = { cb_error, cb_alloc, cb_realloc, cb_free, cb_open, cb_close, cb_read };
	struct pdata *p;
	u8 b[512];
	if (v->pcount < 6 || v->dev->rw(v->dev, 0, v->pstart + 2, 1, b)) return E_NOTDOS;
	if (!((b[0] == 'H' && (b[1] == '+' || b[1] == 'X')) || (b[0] == 'B' && b[1] == 'D' && b[0x7C] == 'H' && b[0x7D] == '+'))) return E_NOTDOS;
	if (!(p = calloc(1, sizeof *p))) return E_NOMEM;
	hfslib_init(&cbs);
	hfslib_init_cbargs(&p->cb);
	v->fsdata = p;
	if (hfslib_open_volume((const char *)v, 1, &p->vol, &p->cb)) { free(p); v->fsdata = 0; return E_NOTDOS; }
	if (p->vol.journaled && !hfslib_is_journal_clean(&p->vol)) sys_log("hfs+: journal with pending changes, not replayed");
	uni_name_to_latin(p->vol.name.unicode, p->vol.name.length, v->name, 31);
	if (!v->name[0]) strcpy(v->name, "Untitled");
	v->cdate = amiga_time(v, p->vol.vh.date_created, 0);
	v->rw = 0;
	root->id = HFS_CNID_ROOT_FOLDER;
	return 0;
}

static void p_unmount(struct vol *v)
{
	struct pdata *p = v->fsdata;
	struct pfile *f, *nx;
	for (f = p->files; f; f = nx) { nx = f->next; if (f->ext) hfslib_free(f->ext, &p->cb); free(f); }
	hfslib_close_volume(&p->vol, &p->cb);
	free(p);
	v->fsdata = 0;
}

const struct fsops hfsp_ops = {
	"HFS+", p_mount, p_unmount, p_lookup, p_list, p_stat, p_open, p_close, p_read, 0, 0, 0, 0, 0, 0, 0, 0, p_info, 0, 1
};
