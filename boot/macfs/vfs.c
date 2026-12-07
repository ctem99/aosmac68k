/* Volume layer of the filesystem handler: finds the volume on the medium (Apple partition map, HFS, HFS+,
 * ISO 9660), keeps the known objects, resolves AmigaDOS paths, and keeps the AmigaDOS attributes a Mac or CD
 * volume has no place for in UAE metadata files.
 *
 * Metadata: one file "_UAEFSDB.___" per directory, as WinUAE writes it on a volume without file streams
 * (WinUAE fsdb.cpp, "The on-disk format"): 600-byte records of valid (1 byte), protection bits (4 bytes,
 * big-endian), AmigaDOS name (257), name in the directory (257) and comment (81). A record exists only for
 * an object whose protection bits are not 0, whose comment is not empty or whose two names differ. The file
 * is not listed. Dates are the volume's own modification dates, as WinUAE takes them from the host.
 *
 * Mac attributes: the resource fork of a file "name" is the file "name.rsrc" (not listed; found when no
 * object of that name exists). Type and creator are the comment "TTTT/CCCC" of a file without a comment of
 * its own, and a comment of that form set on a file sets them. */
#include <stdlib.h>
#include <string.h>
#include "macfs.h"

#define RSRC ".rsrc"

/* ---- device and read cache ---- */

static int dev_rw(struct vol *v, int write, u32 blk, u32 n, void *buf)
{
	struct bdev *d = v->dev;
	if (blk > d->nblk || n > d->nblk - blk) return E_IO;
	return d->rw(d, write, blk, n, buf) ? E_IO : 0;
}

static u8 *chunk_get(struct vol *v, u32 chunk)
{
	u32 i, slot = 0, blk = chunk << (CH_SHIFT - 9), n = CH_SIZE >> 9;
	for (i = 0; i < NCHUNK; i++) if (v->ch[i].buf && v->ch[i].chunk == chunk) { v->ch[i].age = ++v->ch_age; return v->ch[i].buf; }
	for (i = 0; i < NCHUNK; i++) {
		if (!v->ch[i].buf) { slot = i; break; }
		if (v->ch[i].age < v->ch[slot].age) slot = i;
	}
	if (!v->ch[slot].buf && !(v->ch[slot].buf = malloc(CH_SIZE))) return 0;
	v->ch[slot].chunk = 0xFFFFFFFF;
	v->ch[slot].age = 0;
	if (blk >= v->dev->nblk) return 0;
	if (n > v->dev->nblk - blk) {                      /* the last chunk of the medium: the rest reads as zeros */
		n = v->dev->nblk - blk;
		memset(v->ch[slot].buf + (n << 9), 0, CH_SIZE - (n << 9));
	}
	if (dev_rw(v, 0, blk, n, v->ch[slot].buf)) return 0;
	v->ch[slot].chunk = chunk;
	v->ch[slot].age = ++v->ch_age;
	return v->ch[slot].buf;
}

/* len bytes at byte offset off of the medium, through the read cache; whole chunks go straight into the
 * caller's buffer, at most 128 KB per device request */
int vol_read(struct vol *v, u64 off, u32 len, void *buf)
{
	u8 *out = buf;
	while (len) {
		u32 chunk = (u32)(off >> CH_SHIFT), o = (u32)off & (CH_SIZE - 1), n = CH_SIZE - o;
		if (o == 0 && len >= CH_SIZE && ((chunk + 1) << (CH_SHIFT - 9)) <= v->dev->nblk) {
			u32 k = len >> CH_SHIFT, max = (v->dev->nblk >> (CH_SHIFT - 9)) - chunk;
			if (k > 4) k = 4;
			if (k > max) k = max;
			if (dev_rw(v, 0, chunk << (CH_SHIFT - 9), k << (CH_SHIFT - 9), out)) return E_IO;
			n = k << CH_SHIFT;
		} else {
			u8 *c = chunk_get(v, chunk);
			if (!c) return E_IO;
			if (n > len) n = len;
			memcpy(out, c + o, n);
		}
		out += n; off += n; len -= n;
	}
	return 0;
}

/* ---- options ---- */

u32 parse_opts(const char *s, int *part)
{
	static const struct { const char *w; u32 f; } words[] = {
		{ "WRITE", O_WRITE }, { "HFSFIRST", O_HFSFIRST }, { "LOWER", O_LOWER }, { "NORR", O_NORR }, { "NOJOLIET", O_NOJOLIET } };
	u32 o = 0, i;
	*part = 1;
	while (s && *s) {
		char w[16];
		int n = 0;
		while (*s == ' ' || *s == ',' || *s == '"') s++;
		while (*s && *s != ' ' && *s != ',' && *s != '"') { if (n < 15) w[n++] = (char)ci_upper(*s); s++; }
		w[n] = 0;
		for (i = 0; i < sizeof words / sizeof words[0]; i++) if (!strcmp(w, words[i].w)) o |= words[i].f;
		if (!strncmp(w, "PART=", 5) && w[5] >= '1' && w[5] <= '9') *part = atoi(w + 5);
	}
	return o;
}

/* ---- nodes ---- */

struct node *node_ref(struct node *n) { n->refs++; return n; }

struct node *node_get(struct vol *v, struct node *parent, const struct ent *e)
{
	struct node *n;
	for (n = v->nodes; n; n = n->next) if (n->id == e->id && n->fork == e->fork && !n->gone) break;
	if (!n) {
		if (!(n = calloc(1, sizeof *n))) return 0;
		n->vol = v; n->id = e->id; n->fork = e->fork; n->isdir = e->isdir;
		n->parent = parent;
		if (parent) parent->refs++;
		n->next = v->nodes; v->nodes = n;
	}
	n->p1 = e->p1; n->p2 = e->p2;
	strcpy(n->name, e->name);
	memcpy(n->key, e->key, sizeof n->key);
	n->refs++;
	return n;
}

void node_put(struct node *n)
{
	while (n && --n->refs == 0) {
		struct node **pp, *parent = n->parent;
		for (pp = &n->vol->nodes; *pp; pp = &(*pp)->next) if (*pp == n) { *pp = n->next; break; }
		free(n);
		n = parent;
	}
}

static struct node *node_find(struct vol *v, u32 id, int fork)
{
	struct node *n;
	for (n = v->nodes; n; n = n->next) if (n->id == id && n->fork == fork && !n->gone) return n;
	return 0;
}

#define LIVE(v) ((v)->ops != 0)

/* ---- metadata file ---- */

static void fsdb_drop(struct fsdb *db)
{
	struct fsrec *r, *nx;
	for (r = db->recs; r; r = nx) { nx = r->next; free(r); }
	db->recs = 0; db->loaded = 0;
}

static void fsdb_forget(struct vol *v, u32 dirid)
{
	int i;
	for (i = 0; i < NFSDB; i++) if (v->fsdb[i].loaded && v->fsdb[i].dirid == dirid) fsdb_drop(&v->fsdb[i]);
}

/* The records of a directory, from the cache or from its metadata file; 0 = the file exists and was not
 * read (nothing is then written over it) */
static struct fsdb *fsdb_get(struct vol *v, struct node *dir)
{
	struct fsdb *db;
	struct ent e;
	int i;
	for (i = 0; i < NFSDB; i++) if (v->fsdb[i].loaded && v->fsdb[i].dirid == dir->id) return &v->fsdb[i];
	db = &v->fsdb[v->fsdb_next++ % NFSDB];
	fsdb_drop(db);
	if (v->ops->lookup(v, dir, FSDB_NAME, &e) == 0 && !e.isdir && e.size >= FSDB_REC) {
		struct node *n = node_get(v, dir, &e);
		struct fsrec **tail = &db->recs;
		void *fh = 0;
		u8 *buf = malloc(FSDB_REC);
		u32 pos;
		int err = 0, opened = n && buf && v->ops->open(v, n, &fh) == 0, ok = opened;
		for (pos = 0; ok && pos + FSDB_REC <= e.size; pos += FSDB_REC) {
			struct fsrec *r;
			if (v->ops->read(v, n, fh, pos, buf, FSDB_REC, &err) != FSDB_REC) { ok = 0; break; }
			if (!buf[0]) continue;
			if (!(r = calloc(1, sizeof *r))) { ok = 0; break; }
			r->mode = ((u32)buf[1] << 24) | ((u32)buf[2] << 16) | ((u32)buf[3] << 8) | buf[4];
			strncpy(r->aname, (char *)buf + 5, 107);
			strncpy(r->nname, (char *)buf + 5 + 257, 107);
			strncpy(r->comment, (char *)buf + 5 + 2 * 257, 79);
			*tail = r; tail = &r->next;
		}
		if (opened) v->ops->close(v, n, fh);
		if (n) node_put(n);
		free(buf);
		if (!ok) { sys_lognum("metadata file not read, directory", dir->id); fsdb_drop(db); return 0; }
	}
	db->dirid = dir->id;
	db->loaded = 1;
	return db;
}

static struct fsrec *fsdb_by_aname(struct fsdb *db, const char *name)
{
	struct fsrec *r;
	for (r = db ? db->recs : 0; r; r = r->next) if (ci_eq(r->aname, name)) return r;
	return 0;
}

static struct fsrec *fsdb_by_nname(struct fsdb *db, const char *name)
{
	struct fsrec *r;
	for (r = db ? db->recs : 0; r; r = r->next) if (ci_eq(r->nname, name)) return r;
	return 0;
}

static int fsrec_needed(const struct fsrec *r)
{
	return r->mode || r->comment[0] || strcmp(r->aname, r->nname);
}

/* Writes a directory's records back: the file is made, rewritten or, without a record left, deleted */
static int fsdb_put(struct vol *v, struct node *dir, struct fsdb *db)
{
	struct fsrec *r, **pp;
	struct ent e;
	struct node *n;
	void *fh = 0;
	u8 *buf;
	u32 pos = 0;
	int err, have;
	for (pp = &db->recs; (r = *pp); ) {
		if (fsrec_needed(r)) pp = &r->next;
		else { *pp = r->next; free(r); }
	}
	err = v->ops->lookup(v, dir, FSDB_NAME, &e);
	if (err && err != E_NOTFOUND) return err;
	have = !err;
	if (!db->recs) return have ? v->ops->remove(v, dir, &e) : 0;
	if (!have && (err = v->ops->create(v, dir, FSDB_NAME, 0, &e))) return err;
	if (!(n = node_get(v, dir, &e))) return E_NOMEM;
	if (!(buf = malloc(FSDB_REC))) { node_put(n); return E_NOMEM; }
	if ((err = v->ops->open(v, n, &fh))) { node_put(n); free(buf); return err; }
	for (r = db->recs; !err && r; r = r->next, pos += FSDB_REC) {
		memset(buf, 0, FSDB_REC);
		buf[0] = 1;
		buf[1] = (u8)(r->mode >> 24); buf[2] = (u8)(r->mode >> 16); buf[3] = (u8)(r->mode >> 8); buf[4] = (u8)r->mode;
		strcpy((char *)buf + 5, r->aname);
		strcpy((char *)buf + 5 + 257, r->nname);
		strcpy((char *)buf + 5 + 2 * 257, r->comment);
		if (v->ops->write(v, n, fh, pos, buf, FSDB_REC, &err) != FSDB_REC && !err) err = E_FULL;
	}
	if (!err && e.size > pos) err = v->ops->setsize(v, n, fh, pos);
	v->ops->close(v, n, fh);
	node_put(n);
	free(buf);
	return err;
}

/* The records as changed in memory go to the file; when that fails the cached records are dropped, so
 * the next reader sees what the file holds */
static int fsdb_write(struct vol *v, struct node *dir, struct fsdb *db)
{
	int err = fsdb_put(v, dir, db);
	if (err) { sys_lognum("metadata file not written, directory", dir->id); fsdb_drop(db); }
	return err;
}

static struct fsrec *fsdb_add(struct fsdb *db, const char *aname, const char *nname)
{
	struct fsrec *r = calloc(1, sizeof *r), **pp;
	if (!r) return 0;
	strcpy(r->aname, aname);
	strcpy(r->nname, nname);
	for (pp = &db->recs; *pp; pp = &(*pp)->next) ;
	*pp = r;
	return r;
}

static void fsdb_remove(struct fsdb *db, struct fsrec *r)
{
	struct fsrec **pp;
	for (pp = &db->recs; *pp; pp = &(*pp)->next) if (*pp == r) { *pp = r->next; free(r); return; }
}

/* A record left for a name that no object has (its file was written before a change failed) is removed
 * before an object of that name is made, so the new object does not take over its attributes */
static void fsdb_stale(struct vol *v, struct node *dir, const char *name)
{
	struct fsdb *db = fsdb_get(v, dir);
	struct fsrec *r = fsdb_by_aname(db, name);
	if (r) { fsdb_remove(db, r); fsdb_write(v, dir, db); }
}

/* ---- lookup ---- */

struct scan { const char *name; struct ent *e; int found, lossy; };

static int scan_add(void *ctx, const struct ent *e)
{
	struct scan *s = ctx;
	if (e->pad) s->lossy = 1;
	if (!s->found && ci_eq(e->name, s->name)) { *s->e = *e; s->found = 1; }
	return 0;
}

/* Directories known to hold no name that lost characters in the conversion: a name not found by the
 * back end's own lookup is then not there */
#define NEXACT 16
static struct { struct vol *v; u32 dirid; } exact_dirs[NEXACT];
static int exact_next;

static int back_lookup(struct vol *v, struct node *dir, const char *name, struct ent *e)
{
	struct scan s;
	int err = v->ops->lookup(v, dir, name, e), i;
	if (err != E_NOTFOUND || !v->ops->lossy) return err;
	for (i = 0; i < NEXACT; i++) if (exact_dirs[i].v == v && exact_dirs[i].dirid == dir->id) return err;
	s.name = name; s.e = e; s.found = 0; s.lossy = 0;
	if ((err = v->ops->list(v, dir, scan_add, &s))) return err;
	if (s.found) return 0;
	if (!s.lossy) { exact_dirs[exact_next].v = v; exact_dirs[exact_next].dirid = dir->id; exact_next = (exact_next + 1) % NEXACT; }
	return E_NOTFOUND;
}

static void apply_meta(struct vol *v, struct ent *e, struct fsrec *r)
{
	if (r) {
		e->prot = r->mode;
		strcpy(e->comment, r->comment);
		strcpy(e->name, r->aname);
		e->hasmeta = 1;
	}
	if (!e->comment[0] && !e->isdir && (e->ftype || e->fcreator) && !(e->ftype == 0x3F3F3F3F && e->fcreator == 0x3F3F3F3F)) {
		int i;
		for (i = 0; i < 4; i++) {
			u8 a = (u8)(e->ftype >> (24 - 8 * i)), b = (u8)(e->fcreator >> (24 - 8 * i));
			a = a >= 0x80 ? mac_to_latin[a - 0x80] : a; b = b >= 0x80 ? mac_to_latin[b - 0x80] : b;
			e->comment[i] = (char)(a < 32 ? '?' : a); e->comment[5 + i] = (char)(b < 32 ? '?' : b);
		}
		e->comment[4] = '/'; e->comment[9] = 0;
	}
}

/* One name in a directory: the metadata file's name mapping, the back end, then the resource fork name.
 * meta: LK_META = with the AmigaDOS attributes; LK_NEWFORK = "name.rsrc" also names a resource fork that is
 * still empty (a file made new, or deleted) */
#define LK_META    1
#define LK_NEWFORK 2
static int lookup_ent(struct vol *v, struct node *dir, const char *name, struct ent *e, int meta)
{
	struct fsdb *db;
	struct fsrec *r;
	int err, len;
	if (!dir->isdir) return E_WRONGTYPE;
	if (ci_eq(name, FSDB_NAME)) return E_NOTFOUND;
	db = fsdb_get(v, dir);
	r = fsdb_by_aname(db, name);
	memset(e, 0, sizeof *e);
	err = back_lookup(v, dir, r ? r->nname : name, e);
	if (err == E_NOTFOUND && (len = (int)strlen(name)) > 5 && ci_eq(name + len - 5, RSRC)) {
		char base[108];
		memcpy(base, name, (u32)len - 5); base[len - 5] = 0;
		r = fsdb_by_aname(db, base);
		memset(e, 0, sizeof *e);
		err = back_lookup(v, dir, r ? r->nname : base, e);
		if (!err && (e->isdir || (!e->rsize && !(meta & LK_NEWFORK)))) err = E_NOTFOUND;
		if (!err) {
			if (r) strcpy(e->name, r->aname);
			if (strlen(e->name) > 102) return E_NOTFOUND;
			strcat(e->name, RSRC);
			e->fork = 1; e->size = e->rsize;
			e->prot = r ? r->mode : e->prot;
			return 0;
		}
	}
	if (!err && (meta & LK_META)) apply_meta(v, e, r ? r : fsdb_by_nname(db, e->name));
	else if (!err && r) strcpy(e->name, r->aname);
	return err;
}

/* Path of AmigaDOS: text up to a ":" names the volume, "/" between names, an empty name is the parent.
 * parent != 0: stops at the directory of the last name and returns that name in leaf. */
static int walk(struct vol *v, struct node *from, const char *path, struct node **out, char *leaf)
{
	const char *p = strchr(path, ':');
	struct node *cur, *nx;
	struct ent e;
	int err;
	if (!LIVE(v)) return E_NOTMOUNTED;
	if (p) { path = p + 1; cur = v->root; } else cur = from ? from : v->root;
	if (cur->gone || cur->vol != v) return E_NOTMOUNTED;
	node_ref(cur);
	while (*path) {
		char comp[108];
		int n = 0;
		if (*path == '/') {
			if (!cur->parent) { node_put(cur); return E_NOTFOUND; }
			nx = node_ref(cur->parent); node_put(cur); cur = nx;
			path++;
			continue;
		}
		while (*path && *path != '/') { if (n >= 107) { node_put(cur); return E_BADNAME; } comp[n++] = *path++; }
		comp[n] = 0;
		if (*path == '/') path++;
		if (leaf && !*path) { strcpy(leaf, comp); *out = cur; return 0; }
		if ((err = lookup_ent(v, cur, comp, &e, 0))) {
			node_put(cur);
			return (err == E_NOTFOUND && *path) ? E_NODIR : err;
		}
		nx = node_get(v, cur, &e);
		node_put(cur);
		if (!(cur = nx)) return E_NOMEM;
	}
	if (leaf) {                                        /* the path names the object itself: its own directory and name */
		if (!cur->parent) { node_put(cur); return E_INUSE; }
		strcpy(leaf, cur->name);
		nx = node_ref(cur->parent); node_put(cur); cur = nx;
	}
	*out = cur;
	return 0;
}

int vfs_lookup(struct vol *v, struct node *from, const char *path, struct node **out)
{
	return walk(v, from, path, out, 0);
}

int vfs_parent(struct vol *v, struct node *from, const char *path, struct node **dir, char *leaf)
{
	return walk(v, from, path, dir, leaf);
}

/* "volume:dir/.../name" of node n (never 0: a directory vfs_parent found or a node's parent) into buf */
int vfs_path(struct node *n, char *buf, int len)
{
	char tmp[256];
	int pos = sizeof tmp - 1, l;
	tmp[pos] = 0;
	for (; n->parent; n = n->parent) {
		l = (int)strlen(n->name);
		if (pos - l - 1 < 0) return E_TOOLARGE;
		pos -= l; memcpy(tmp + pos, n->name, (u32)l);
		if (n->parent->parent) tmp[--pos] = '/';
	}
	l = (int)strlen(n->vol->name);
	if (l + 1 + (int)(sizeof tmp - pos) > len) return E_TOOLARGE;
	memcpy(buf, n->vol->name, (u32)l); buf[l] = ':';
	strcpy(buf + l + 1, tmp + pos);
	return 0;
}

/* ---- examine ---- */

int vfs_stat(struct node *n, struct ent *e)
{
	struct vol *v = n->vol;
	int err;
	if (!LIVE(v) || n->gone) return E_NOTMOUNTED;
	memset(e, 0, sizeof *e);
	if ((err = v->ops->stat(v, n, e))) return err;
	strcpy(e->name, n->name);
	e->fork = n->fork;
	if (n->fork) e->size = e->rsize;
	if (!n->parent) { strcpy(e->name, v->name); return 0; }
	if (n->parent) {
		struct fsdb *db = fsdb_get(v, n->parent);
		if (n->fork) {
			char base[108];
			struct fsrec *r;
			strcpy(base, n->name); base[strlen(base) - 5] = 0;
			if ((r = fsdb_by_aname(db, base))) e->prot = r->mode;
		} else apply_meta(v, e, fsdb_by_aname(db, n->name));
		strcpy(e->name, n->name);
	}
	return 0;
}

struct lst { struct ent *head, **tail; int err; };

static int list_add(void *ctx, const struct ent *e)
{
	struct lst *l = ctx;
	struct ent *c;
	if (ci_eq(e->name, FSDB_NAME)) return 0;
	if (!(c = malloc(sizeof *c))) { l->err = E_NOMEM; return 1; }
	*c = *e; c->next = 0;
	*l->tail = c; l->tail = &c->next;
	return 0;
}

/* Snapshot of a directory with the AmigaDOS attributes of every entry */
int vfs_list(struct node *dir, struct ent **list)
{
	struct vol *v = dir->vol;
	struct lst l;
	struct fsdb *db;
	struct ent *e;
	int err;
	*list = 0;
	if (!LIVE(v) || dir->gone) return E_NOTMOUNTED;
	if (!dir->isdir) return E_WRONGTYPE;
	l.head = 0; l.tail = &l.head; l.err = 0;
	err = v->ops->list(v, dir, list_add, &l);
	if (!err) err = l.err;
	if (err) { vfs_freelist(l.head); return err; }
	db = fsdb_get(v, dir);
	for (e = l.head; e; e = e->next) apply_meta(v, e, fsdb_by_nname(db, e->name));
	*list = l.head;
	return 0;
}

void vfs_freelist(struct ent *list)
{
	struct ent *nx;
	for (; list; list = nx) { nx = list->next; free(list); }
}

/* ---- files ---- */

int vfs_open(struct node *n, int write, struct ofile **of)
{
	struct vol *v = n->vol;
	struct ofile *f;
	struct ent e;
	int err;
	if (!LIVE(v) || n->gone) return E_NOTMOUNTED;
	if (n->isdir) return E_WRONGTYPE;
	if (write && !v->rw) return E_WRPROT;
	if ((err = vfs_stat(n, &e))) return err;
	if (e.prot & P_READ) return E_READPROT;
	if (write && (e.prot & P_WRITE)) return E_WRITEPROT;
	if (!(f = calloc(1, sizeof *f))) return E_NOMEM;
	if ((err = v->ops->open(v, n, &f->fh))) { free(f); return err; }
	f->n = node_ref(n);
	f->write = (u8)((e.prot & P_WRITE) ? 0 : 1);
	*of = f;
	return 0;
}

s32 vfs_read(struct ofile *f, void *buf, u32 len, int *err)
{
	struct vol *v = f->n->vol;
	s32 n;
	*err = 0;
	if (!LIVE(v) || f->n->gone) { *err = E_NOTMOUNTED; return -1; }
	n = v->ops->read(v, f->n, f->fh, f->pos, buf, len, err);
	if (n > 0) f->pos += (u32)n;
	return n;
}

s32 vfs_write(struct ofile *f, const void *buf, u32 len, int *err)
{
	struct vol *v = f->n->vol;
	s32 n;
	*err = 0;
	if (!LIVE(v) || f->n->gone) { *err = E_NOTMOUNTED; return -1; }
	if (!v->rw) { *err = E_WRPROT; return -1; }
	if (!f->write) { *err = E_WRITEPROT; return -1; }
	if (len > 0x7FFFFFFF - f->pos) { *err = E_TOOLARGE; return -1; }
	v->dirty = 1;
	n = v->ops->write(v, f->n, f->fh, f->pos, buf, len, err);
	if (n > 0) { f->pos += (u32)n; f->changed = 1; }
	return n;
}

int vfs_size(struct ofile *f, u32 *size)
{
	struct ent e;
	int err;
	if (!LIVE(f->n->vol) || f->n->gone) return E_NOTMOUNTED;
	memset(&e, 0, sizeof e);
	if ((err = f->n->vol->ops->stat(f->n->vol, f->n, &e))) return err;
	*size = f->n->fork ? e.rsize : e.size;
	return 0;
}

int vfs_setsize(struct ofile *f, u32 size)
{
	struct vol *v = f->n->vol;
	int err;
	if (!LIVE(v) || f->n->gone) return E_NOTMOUNTED;
	if (!v->rw) return E_WRPROT;
	if (!f->write) return E_WRITEPROT;
	if (size > 0x7FFFFFFF) return E_TOOLARGE;
	v->dirty = 1;
	if (!(err = v->ops->setsize(v, f->n, f->fh, size))) f->changed = 1;
	return err;
}

/* Closes a file; a written file loses its archive bit, as on the Amiga filesystems */
void vfs_close(struct ofile *f)
{
	struct node *n = f->n;
	struct vol *v = n->vol;
	if (LIVE(v) && !n->gone) {
		v->ops->close(v, n, f->fh);
		if (f->changed && n->parent && !n->parent->gone) {
			struct fsdb *db = fsdb_get(v, n->parent);
			char base[108];
			struct fsrec *r;
			strcpy(base, n->name);
			if (n->fork) base[strlen(base) - 5] = 0;
			if ((r = fsdb_by_aname(db, base)) && (r->mode & P_ARCHIVE)) { r->mode &= ~(u32)P_ARCHIVE; fsdb_write(v, n->parent, db); }
		}
	}
	node_put(n);
	free(f);
}

static int writable_dir(struct node *dir)
{
	struct vol *v = dir->vol;
	if (!LIVE(v) || dir->gone) return E_NOTMOUNTED;
	if (!dir->isdir) return E_WRONGTYPE;
	if (!v->rw) return E_WRPROT;
	return 0;
}

/* A file made new: an existing file is emptied and loses its protection bits and comment (the Amiga
 * filesystems replace it by a new file) */
int vfs_create(struct node *dir, const char *leaf, struct node **out)
{
	struct vol *v = dir->vol;
	struct ent e;
	struct node *n;
	int err;
	if ((err = writable_dir(dir))) return err;
	if (!*leaf || ci_eq(leaf, FSDB_NAME)) return E_BADNAME;
	err = lookup_ent(v, dir, leaf, &e, LK_META | (v->ops->settype ? LK_NEWFORK : 0));
	if (err && err != E_NOTFOUND) return err;
	if (!err) {
		void *fh = 0;
		if (e.isdir) return E_WRONGTYPE;
		if (e.prot & P_WRITE) return E_WRITEPROT;
		if (e.prot & P_DELETE) return E_DELPROT;
		if ((n = node_find(v, e.id, e.fork)) && (n->shared || n->excl)) return E_INUSE;
		if (!(n = node_get(v, dir, &e))) return E_NOMEM;
		v->dirty = 1;
		if (!(err = v->ops->open(v, n, &fh))) {
			err = v->ops->setsize(v, n, fh, 0);
			v->ops->close(v, n, fh);
		}
		if (!err && !e.fork && e.hasmeta) {
			struct fsdb *db = fsdb_get(v, dir);
			struct fsrec *r = fsdb_by_aname(db, e.name);
			if (r) { r->mode = 0; r->comment[0] = 0; err = fsdb_write(v, dir, db); }
		}
		if (err) { node_put(n); return err; }
		*out = n;
		return 0;
	}
	v->dirty = 1;
	fsdb_stale(v, dir, leaf);
	if ((err = v->ops->create(v, dir, leaf, 0, &e))) return err;
	if (!(*out = node_get(v, dir, &e))) return E_NOMEM;
	return 0;
}

int vfs_mkdir(struct node *dir, const char *leaf, struct node **out)
{
	struct vol *v = dir->vol;
	struct ent e;
	int err;
	if ((err = writable_dir(dir))) return err;
	if (!*leaf || ci_eq(leaf, FSDB_NAME)) return E_BADNAME;
	err = lookup_ent(v, dir, leaf, &e, 0);
	if (!err) return E_EXISTS;
	if (err != E_NOTFOUND) return err;
	v->dirty = 1;
	fsdb_stale(v, dir, leaf);
	if ((err = v->ops->create(v, dir, leaf, 1, &e))) return err;
	if (!(*out = node_get(v, dir, &e))) return E_NOMEM;
	return 0;
}

struct cnt { int n; struct ent meta; int havemeta; };

static int count_add(void *ctx, const struct ent *e)
{
	struct cnt *c = ctx;
	if (ci_eq(e->name, FSDB_NAME)) { c->meta = *e; c->havemeta = 1; }
	else c->n++;
	return 0;
}

int vfs_delete(struct node *dir, const char *leaf)
{
	struct vol *v = dir->vol;
	struct ent e;
	struct node *n;
	struct fsdb *db;
	struct fsrec *r;
	int err;
	if ((err = writable_dir(dir))) return err;
	if ((err = lookup_ent(v, dir, leaf, &e, LK_META))) return err;
	if (e.prot & P_DELETE) return E_DELPROT;
	if ((n = node_find(v, e.id, e.fork)) && (n->shared || n->excl || n->refs > 0)) return E_INUSE;
	if (!e.fork && (n = node_find(v, e.id, 1)) && n->refs > 0) return E_INUSE;
	v->dirty = 1;
	if (e.fork) {                                      /* a resource fork is deleted by emptying it */
		void *fh = 0;
		if (!(n = node_get(v, dir, &e))) return E_NOMEM;
		if (!(err = v->ops->open(v, n, &fh))) { err = v->ops->setsize(v, n, fh, 0); v->ops->close(v, n, fh); }
		node_put(n);
		return err;
	}
	if (e.isdir) {
		struct cnt c;
		c.n = 0; c.havemeta = 0;
		if (!(n = node_get(v, dir, &e))) return E_NOMEM;
		err = v->ops->list(v, n, count_add, &c);
		if (!err && c.n) err = E_NOTEMPTY;
		if (!err && c.havemeta) err = v->ops->remove(v, n, &c.meta);
		fsdb_forget(v, e.id);
		node_put(n);
		if (err) return err;
	}
	if ((err = v->ops->remove(v, dir, &e))) return err;
	db = fsdb_get(v, dir);
	if ((r = fsdb_by_aname(db, e.name))) { fsdb_remove(db, r); fsdb_write(v, dir, db); }
	return 0;
}

int vfs_rename(struct node *dir, const char *leaf, struct node *ndir, const char *nleaf)
{
	struct vol *v = dir->vol;
	struct ent e, d, ne;
	struct node *n;
	struct fsdb *db;
	struct fsrec *r;
	u32 mode;
	char comment[80];
	int err, fork, cross;
	if ((err = writable_dir(dir)) || (err = writable_dir(ndir))) return err;
	if (ndir->vol != v) return 215;                    /* ERROR_RENAME_ACROSS_DEVICES */
	if (!*nleaf || ci_eq(nleaf, FSDB_NAME)) return E_BADNAME;
	if ((err = lookup_ent(v, dir, leaf, &e, LK_META))) return err;
	if (e.fork) return E_WRONGTYPE;
	err = lookup_ent(v, ndir, nleaf, &d, 0);
	if (err && err != E_NOTFOUND) return err;
	if (!err && (d.id != e.id || d.fork)) return E_EXISTS;
	if (e.isdir) for (n = ndir; n; n = n->parent) if (n->id == e.id) return E_INUSE;
	v->dirty = 1;
	/* The attributes move first: into the new directory's metadata file, which can need room, before the
	 * object moves; out of the old one, which only shrinks, after it. Within one directory the record is
	 * rewritten in place. */
	db = fsdb_get(v, dir);
	r = fsdb_by_aname(db, e.name);
	mode = r ? r->mode : 0;
	comment[0] = 0;
	if (r) strcpy(comment, r->comment);
	cross = ndir->id != dir->id;
	if (err == E_NOTFOUND) fsdb_stale(v, ndir, nleaf);
	if (r && cross) {
		struct fsdb *nd = fsdb_get(v, ndir);
		struct fsrec *nr;
		if (!nd) return E_IO;
		if (!(nr = fsdb_add(nd, nleaf, nleaf))) return E_NOMEM;
		nr->mode = mode; strcpy(nr->comment, comment);
		if ((err = fsdb_write(v, ndir, nd))) return err;
	}
	memset(&ne, 0, sizeof ne);
	if ((err = v->ops->rename(v, dir, &e, ndir, nleaf, &ne))) {
		if (r && cross) fsdb_stale(v, ndir, nleaf);
		return err;
	}
	for (fork = 0; fork < 2; fork++) if ((n = node_find(v, e.id, fork))) {
		strcpy(n->name, ne.name);
		if (fork) strcat(n->name, RSRC);
		memcpy(n->key, ne.key, sizeof n->key);
		n->p1 = ne.p1; n->p2 = ne.p2;
		if (n->parent != ndir) { struct node *old = n->parent; n->parent = node_ref(ndir); node_put(old); }
	}
	if (r) {
		db = fsdb_get(v, dir);
		if ((r = fsdb_by_aname(db, e.name))) {
			if (cross) fsdb_remove(db, r);
			else { strcpy(r->aname, ne.name); strcpy(r->nname, ne.name); }
			fsdb_write(v, dir, db);
		}
	}
	return 0;
}

static int meta_rec(struct node *dir, const char *leaf, struct ent *e, struct fsdb **dbp, struct fsrec **rp)
{
	struct vol *v = dir->vol;
	int err;
	if ((err = writable_dir(dir))) return err;
	if ((err = lookup_ent(v, dir, leaf, e, LK_META))) return err;
	if (e->fork) { *rp = 0; return 0; }
	if (!(*dbp = fsdb_get(v, dir))) return E_IO;
	if (!(*rp = fsdb_by_aname(*dbp, e->name)) && !(*rp = fsdb_add(*dbp, e->name, e->name))) return E_NOMEM;
	return 0;
}

int vfs_setprot(struct node *dir, const char *leaf, u32 prot)
{
	struct ent e;
	struct fsdb *db = 0;
	struct fsrec *r;
	int err;
	if ((err = meta_rec(dir, leaf, &e, &db, &r)) || !r) return err;
	r->mode = prot;
	dir->vol->dirty = 1;
	return fsdb_write(dir->vol, dir, db);
}

int vfs_setcomment(struct node *dir, const char *leaf, const char *comment)
{
	struct vol *v = dir->vol;
	struct ent e;
	struct fsdb *db = 0;
	struct fsrec *r;
	int err;
	if (strlen(comment) > 79) return E_COMMENT;
	if ((err = meta_rec(dir, leaf, &e, &db, &r)) || !r) return err;
	v->dirty = 1;
	if (!e.isdir && strlen(comment) == 9 && comment[4] == '/' && v->ops->settype) {
		char m[10];
		if (latin_to_mac(comment, m, 9)) return E_BADNAME;
		if ((err = v->ops->settype(v, dir, &e, ((u32)(u8)m[0] << 24) | ((u32)(u8)m[1] << 16) | ((u32)(u8)m[2] << 8) | (u8)m[3],
		                           ((u32)(u8)m[5] << 24) | ((u32)(u8)m[6] << 16) | ((u32)(u8)m[7] << 8) | (u8)m[8]))) return err;
		comment = "";
	}
	strcpy(r->comment, comment);
	return fsdb_write(v, dir, db);
}

int vfs_setdate(struct node *dir, const char *leaf, u32 mtime)
{
	struct vol *v = dir->vol;
	struct ent e;
	int err;
	if ((err = writable_dir(dir))) return err;
	if ((err = lookup_ent(v, dir, leaf, &e, 0))) return err;
	v->dirty = 1;
	return v->ops->setdate(v, dir, &e, mtime);
}

int vfs_info(struct vol *v, u32 *total, u32 *used, u32 *bsize)
{
	if (!LIVE(v)) return E_NOTMOUNTED;
	return v->ops->info(v, total, used, bsize);
}

int vfs_relabel(struct vol *v, const char *name)
{
	int err;
	if (!LIVE(v)) return E_NOTMOUNTED;
	if (!v->rw || !v->ops->relabel) return E_WRPROT;
	v->dirty = 1;
	if ((err = v->ops->relabel(v, name))) return err;
	strncpy(v->name, name, sizeof v->name - 1);
	return 0;
}

int vol_flush(struct vol *v)
{
	int err = 0;
	if (LIVE(v) && v->rw && v->dirty) { err = v->ops->flush(v); if (!err) v->dirty = 0; }
	return err;
}

/* ---- mount ---- */

static u32 be32(const u8 *p) { return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3]; }

/* The HFS or HFS+ volume of the medium (Inside Macintosh: Devices, "Partition Map Entry"): the part-th
 * Apple_HFS or Apple_HFSX entry of the partition map, whose entries are 512 bytes apart or, on a CD-ROM mastered for
 * 2048-byte blocks, 2048 bytes apart; without a map the whole medium. */
static void find_part(struct vol *v)
{
	u8 b[512];
	u32 k, nmap = 1, mu = 1;
	int seen = 0;
	v->pstart = 0; v->pcount = v->dev->nblk;
	if (dev_rw(v, 0, 1, 1, b)) return;
	if (!(b[0] == 'P' && b[1] == 'M')) {
		if (dev_rw(v, 0, 4, 1, b) || !(b[0] == 'P' && b[1] == 'M')) return;
		mu = 4;
	}
	for (k = 1; k <= nmap && k < 64; k++) {
		if (dev_rw(v, 0, k * mu, 1, b) || b[0] != 'P' || b[1] != 'M') break;
		nmap = be32(b + 4);
		if (!strncmp((char *)b + 48, "Apple_HFS", 9) && (!b[57] || (b[57] == 'X' && !b[58])) && ++seen == v->part) {
			v->pstart = be32(b + 8) * mu; v->pcount = be32(b + 12) * mu;
			return;
		}
	}
	v->pcount = 0;                                     /* a map without that partition */
}

int vol_mount(struct vol *v)
{
	static const struct fsops *const iso_first[] = { &iso_ops, &hfs_ops, &hfsp_ops }, *const hfs_first[] = { &hfs_ops, &hfsp_ops, &iso_ops };
	const struct fsops *const *order = (v->opts & O_HFSFIRST) ? hfs_first : iso_first;
	struct ent root;
	struct node *n;
	int i, err = E_NOTDOS;
	v->ops = 0; v->root = 0; v->rw = 0; v->dirty = 0;
	find_part(v);
	for (i = 0; i < 3; i++) {
		memset(&root, 0, sizeof root);
		if ((order[i] == &iso_ops || v->pcount) && !(err = order[i]->mount(v, &root))) break;
		if (err != E_NOTDOS) return err;
	}
	if (i == 3) return E_NOTDOS;
	v->ops = order[i];
	/* nodes kept by locks since the volume left the drive name the same objects again (the packet side
	 * mounts into the old structure only when name and creation date are the same) */
	for (n = v->nodes; n; n = n->next) n->gone = 0;
	root.isdir = 1;
	if (!(v->root = node_get(v, 0, &root))) { vol_unmount(v); return E_NOMEM; }
	return 0;
}

/* Leaves the volume: written data flushed, the back end closed. Nodes still referred to stay, marked gone,
 * until their last reference goes. */
void vol_unmount(struct vol *v)
{
	struct node *n;
	int i;
	if (LIVE(v)) {
		vol_flush(v);
		v->ops->unmount(v);
	}
	v->ops = 0;
	for (n = v->nodes; n; n = n->next) n->gone = 1;
	for (i = 0; i < NFSDB; i++) fsdb_drop(&v->fsdb[i]);
	for (i = 0; i < NEXACT; i++) if (exact_dirs[i].v == v) exact_dirs[i].v = 0;
	for (i = 0; i < NCHUNK; i++) { free(v->ch[i].buf); v->ch[i].buf = 0; }
	if (v->root) { n = v->root; v->root = 0; node_put(n); }
}
