/* ISO 9660 back end of the filesystem handler, read only: ISO 9660 with the Rock Ridge and Joliet
 * extensions. The System Use walk (SP, CE, ST, ER, NM) follows FreeBSD stand/libsa/cd9660.c
 * (susp_lookup_record, rrip_check, rrip_lookup_name; Wolfgang Solfrank, TooLs GmbH, John Baldwin), extended
 * by continued names, TF, PX, CL, RE and SL (IEEE P1282 Rock Ridge Interchange Protocol 1.12) and the Amiga
 * entry "AS" (protection bits and comment, as CDVDFS 1.10 rock.c Get_RR_File_Comment reads it). Joliet:
 * a supplementary volume descriptor with the escape sequence %/@, %/C or %/E and UCS-2 names (Microsoft
 * "Joliet Specification"). Field offsets: ECMA-119, 8.4 (volume descriptor) and 9.1 (directory record).
 *
 * Object IDs: a directory is its extent (block << 6 | 63); a file is the place of its directory record
 * (block << 6 | offset / 32: records are at least 34 bytes long, so no two share a slot, and slot 63 does
 * not occur). */
#include <stdlib.h>
#include <string.h>
#include "macfs.h"

#define SEC 2048

struct idata {
	u32 root_lba, root_len;
	int joliet, rr, skip;           /* skip: bytes before the System Use entries (SP len_skp) */
	int nm, as;                     /* a record with a Rock Ridge name, with an Amiga AS entry was seen */
	u8 sec[SEC], ce[SEC];
};

static u32 le32(const u8 *p) { return p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24); }

/* Days from 1978-01-01 to y-m-d (proleptic Gregorian) */
static s32 days1978(int y, int m, int d)
{
	static const u16 cum[12] = { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334 };
	s32 n;
	if (m < 1 || m > 12) m = 1;
	n = (y - 1978) * 365 + (y - 1977) / 4 - (y - 1901) / 100 + (y - 1601) / 400 + cum[m - 1] + d - 1;
	if (m > 2 && (y % 4 == 0 && (y % 100 != 0 || y % 400 == 0))) n++;
	return n;
}

static u32 stamp(int y, int mo, int d, int h, int mi, int s)
{
	s32 n = days1978(y, mo, d);
	return n < 0 ? 0 : (u32)n * 86400 + (u32)h * 3600 + (u32)mi * 60 + (u32)s;
}

/* Recording date of a directory record (ECMA-119 9.1.5): years since 1900, month, day, hour, minute,
 * second, offset from GMT; taken as the local time it states */
static u32 rec_date(const u8 *p) { return stamp(1900 + p[0], p[1], p[2], p[3], p[4], p[5]); }

static int digits(const u8 *p, int n) { int v = 0; while (n--) v = v * 10 + (*p >= '0' && *p <= '9' ? *p - '0' : 0), p++; return v; }
static u32 long_date(const u8 *p) { return stamp(digits(p, 4), digits(p + 4, 2), digits(p + 6, 2), digits(p + 8, 2), digits(p + 10, 2), digits(p + 12, 2)); }

/* ---- System Use entries of a directory record ---- */

struct susp { struct vol *v; const u8 *p, *end; int hops; };

static void susp_start(struct susp *s, struct vol *v, const u8 *rec, int skip)
{
	int nl = rec[32];
	s->v = v; s->hops = 0;
	s->p = rec + 33 + nl + ((nl & 1) ? 0 : 1) + skip;
	s->end = rec + rec[0];
}

/* The next entry (signature, length, version, data); 0 at the end. A CE entry continues the walk in the
 * continuation area it names, read into the back end's second buffer. */
static const u8 *susp_next(struct susp *s)
{
	struct idata *d = s->v->fsdata;
	for (;;) {
		const u8 *e = s->p;
		if (e + 4 > s->end || e[2] < 4 || e + e[2] > s->end) return 0;
		if (e[0] == 'S' && e[1] == 'T') return 0;
		if (e[0] == 'C' && e[1] == 'E' && e[2] >= 28) {
			u32 blk = le32(e + 4), off = le32(e + 12), len = le32(e + 20);
			if (++s->hops > 8 || off >= SEC || len > SEC - off || vol_read(s->v, (u64)blk * SEC, SEC, d->ce)) return 0;
			s->p = d->ce + off; s->end = s->p + len;
			continue;
		}
		s->p = e + e[2];
		return e;
	}
}

/* ---- directory records ---- */

/* One directory record as an entry; 0 = not shown ("." and "..", associated files, relocated directories) */
static int to_ent(struct vol *v, const u8 *rec, u32 sector, u32 off, struct ent *e)
{
	struct idata *d = v->fsdata;
	int nl = rec[32], nmlen = 0, havenm = 0, i, link = 0;
	u32 cl = 0;
	memset(e, 0, sizeof *e);
	if (nl == 1 && rec[33] <= 1) return 0;
	if (rec[25] & 4) return 0;
	e->isdir = (rec[25] & 2) ? 1 : 0;
	e->p1 = le32(rec + 2) + rec[1];
	e->p2 = e->size = le32(rec + 10);
	e->mtime = rec_date(rec + 18);
	{
		/* The System Use area is walked on every disc: Amiga mastering programs write AS entries on
		 * discs without the Rock Ridge SP and ER entries. The Rock Ridge entries count on a Rock Ridge
		 * disc only. */
		struct susp s;
		const u8 *f;
		int clen = 0;
		susp_start(&s, v, rec, d->skip);
		while ((f = susp_next(&s))) {
			int len = f[2];
			if (f[0] == 'A' && f[1] == 'S' && len >= 5 && f[3] == 1) {
				const u8 *t = f + 5;
				d->as = 1;
				if ((f[4] & 1) && t + 4 <= f + len) { e->prot = (((u32)t[2] << 8) | t[3]) & ~(u32)(P_WRITE | P_DELETE); e->hasmeta = 1; t += 4; }
				if ((f[4] & 2) && t < f + len) {
					int n = *t++ - 1;
					for (i = 0; i < n && t + i < f + len && clen < 79; i++) e->comment[clen++] = (char)t[i];
				}
				continue;
			}
			if (!d->rr) continue;
			if (f[0] == 'N' && f[1] == 'M' && len >= 5 && !(f[4] & 6)) {
				for (i = 5; i < len && nmlen < 107; i++) e->name[nmlen++] = (char)f[i];
				havenm = 1; d->nm = 1;
			} else if (f[0] == 'R' && f[1] == 'E') return 0;
			else if (f[0] == 'C' && f[1] == 'L' && len >= 12) cl = le32(f + 4);
			else if (f[0] == 'P' && f[1] == 'X' && len >= 12) {
				u32 mode = le32(f + 4) & 0170000;
				if (mode == 0040000) e->isdir = 1;
				if (mode == 0120000) link = 1;
			} else if (f[0] == 'T' && f[1] == 'F' && len >= 5 && (f[4] & 2)) {
				const u8 *t = f + 5;
				int lng = f[4] & 0x80;
				if (f[4] & 1) t += lng ? 17 : 7;
				if (t + (lng ? 17 : 7) <= f + len) e->mtime = lng ? long_date(t) : rec_date(t);
			} else if (f[0] == 'S' && f[1] == 'L' && len >= 5 && link) {
				/* symbolic link: its target in the comment, components joined by "/" */
				const u8 *c = f + 5;
				if (!clen) { e->comment[0] = '-'; e->comment[1] = '>'; e->comment[2] = ' '; clen = 3; }
				while (c + 2 <= f + len && c + 2 + c[1] <= f + len) {
					const char *w = (c[0] & 2) ? "." : (c[0] & 4) ? ".." : (c[0] & 8) ? "" : 0;
					if (clen > 3 && clen < 79 && e->comment[clen - 1] != '/') e->comment[clen++] = '/';
					if (w) while (*w && clen < 79) e->comment[clen++] = *w++;
					else for (i = 0; i < c[1] && clen < 79; i++) e->comment[clen++] = (char)c[2 + i];
					c += 2 + c[1];
				}
			}
		}
		e->comment[clen] = 0;
	}
	if (havenm) {
		/* Rock Ridge names are bytes in the character set of the system that made the disc: a name that
		 * is well-formed UTF-8 with a multi-byte character is taken as UTF-8, any other as ISO Latin-1 */
		u16 w[108];
		int n = 0, multi = 0, ok = 1;
		e->name[nmlen] = 0;
		for (i = 0; i < nmlen && ok; ) {
			u32 c = (u8)e->name[i++];
			int more = c < 0x80 ? 0 : (c & 0xE0) == 0xC0 ? 1 : (c & 0xF0) == 0xE0 ? 2 : (c & 0xF8) == 0xF0 ? 3 : -1;
			if (more < 0 || i + more > nmlen) { ok = 0; break; }
			if (more) { multi = 1; c &= 0x3F >> more; }
			while (more--) { if (((u8)e->name[i] & 0xC0) != 0x80) { ok = 0; break; } c = (c << 6) | ((u8)e->name[i++] & 0x3F); }
			w[n++] = (u16)(c > 0xFFFF ? 0xFFFD : c);
		}
		if (ok && multi) uni_name_to_latin(w, n, e->name, sizeof e->name);
		else for (i = 0; i < nmlen; i++) if ((u8)e->name[i] < 32 || e->name[i] == '/' || e->name[i] == ':' || ((u8)e->name[i] >= 0x7F && (u8)e->name[i] < 0xA0)) e->name[i] = '_';
	} else if (d->joliet) {
		u16 w[128];
		int n = nl / 2;
		if (n > 128) n = 128;
		for (i = 0; i < n; i++) w[i] = (u16)((rec[33 + 2 * i] << 8) | rec[34 + 2 * i]);
		for (i = n; i > 0 && w[i - 1] >= '0' && w[i - 1] <= '9'; i--) ;
		if (i > 1 && i < n && w[i - 1] == ';') n = i - 1;      /* without the version (";1") */
		uni_name_to_latin(w, n, e->name, sizeof e->name);
	} else {
		/* ISO 9660 name: without the version (";1") and without a dot that ends it; LOWER changes a name
		 * only when it has no lower-case letter (Amiga discs keep mixed-case names in this field) */
		int n = nl, lower = (v->opts & O_LOWER) != 0;
		for (i = 0; i < n; i++) if (rec[33 + i] == ';') { n = i; break; }
		for (i = 0; i < n; i++) if (rec[33 + i] >= 'a' && rec[33 + i] <= 'z') lower = 0;
		if (n > 0 && rec[33 + n - 1] == '.') n--;
		if (n > 107) n = 107;
		for (i = 0; i < n; i++) {
			u8 c = rec[33 + i];
			if (lower && c >= 'A' && c <= 'Z') c += 32;
			if (c < 32 || c == '/' || c == ':' || (c >= 0x7F && c < 0xA0)) c = '_';
			e->name[i] = (char)c;
		}
		e->name[n] = 0;
	}
	if (!e->name[0]) return 0;
	if (cl) {                                          /* relocated directory: its extent from the CL entry, its length from its own "." record */
		u8 dot[34];
		if (vol_read(v, (u64)cl * SEC, sizeof dot, dot)) return 0;
		e->isdir = 1; e->p1 = cl + dot[1]; e->p2 = le32(dot + 10);
	}
	if (link) { e->size = 0; e->p2 = 0; }
	if (e->isdir) { e->id = (e->p1 << 6) | 63; e->size = 0; }
	else e->id = (sector << 6) | (off >> 5);
	return 1;
}

/* Walks the records of a directory; each(ctx, entry) != 0 ends the walk */
static int walk_dir(struct vol *v, u32 lba, u32 len, int (*each)(void *ctx, const struct ent *e), void *ctx)
{
	struct idata *d = v->fsdata;
	struct ent e;
	u32 s, n = (len + SEC - 1) / SEC;
	for (s = 0; s < n; s++) {
		u32 off = 0;
		if (vol_read(v, (u64)(lba + s) * SEC, SEC, d->sec)) return E_IO;
		while (off + 34 <= SEC && d->sec[off]) {
			u8 rec[256];
			u32 rl = d->sec[off];
			if (off + rl > SEC || rl < 34 || 33u + d->sec[off + 32] > rl) break;
			memcpy(rec, d->sec + off, rl);             /* the System Use walk can read into the back end's buffers */
			if (to_ent(v, rec, lba + s, off, &e) && each(ctx, &e)) return 0;
			off += rl;
		}
	}
	return 0;
}

struct find { const char *name; struct ent *e; int found; };

static int find_each(void *ctx, const struct ent *e)
{
	struct find *f = ctx;
	if (!ci_eq(e->name, f->name)) return 0;
	*f->e = *e; f->found = 1;
	return 1;
}

static int i_lookup(struct vol *v, struct node *dir, const char *name, struct ent *e)
{
	struct find f;
	int err;
	f.name = name; f.e = e; f.found = 0;
	if ((err = walk_dir(v, dir->p1, dir->p2, find_each, &f))) return err;
	return f.found ? 0 : E_NOTFOUND;
}

static int i_list(struct vol *v, struct node *dir, int (*add)(void *ctx, const struct ent *e), void *ctx)
{
	return walk_dir(v, dir->p1, dir->p2, add, ctx);
}

static int i_stat(struct vol *v, struct node *n, struct ent *e)
{
	struct idata *d = v->fsdata;
	u8 rec[256];
	u32 off = 0, sector = n->id >> 6, slot = n->id & 63;
	if (n->isdir) {
		if (vol_read(v, (u64)n->p1 * SEC, 34, rec)) return E_IO;
		e->id = n->id; e->isdir = 1; e->p1 = n->p1; e->p2 = n->p2; e->mtime = rec_date(rec + 18);
		if (n->parent) {                               /* the Amiga attributes are in the parent's record of it */
			struct ent pe;
			if (!i_lookup(v, n->parent, n->name, &pe)) { e->prot = pe.prot; e->hasmeta = pe.hasmeta; e->mtime = pe.mtime; strcpy(e->comment, pe.comment); }
		}
		return 0;
	}
	if (vol_read(v, (u64)sector * SEC, SEC, d->sec)) return E_IO;
	while (off + 34 <= SEC && d->sec[off]) {
		u32 rl = d->sec[off];
		if (off + rl > SEC || rl < 34) break;
		if ((off >> 5) == slot) {
			memcpy(rec, d->sec + off, rl);
			return to_ent(v, rec, sector, off, e) ? 0 : E_NOTFOUND;
		}
		off += rl;
	}
	return E_NOTFOUND;
}

static int i_open(struct vol *v, struct node *n, void **fh) { (void)v; (void)n; *fh = 0; return 0; }
static void i_close(struct vol *v, struct node *n, void *fh) { (void)v; (void)n; (void)fh; }

static s32 i_read(struct vol *v, struct node *n, void *fh, u32 pos, void *buf, u32 len, int *err)
{
	(void)fh;
	if (pos >= n->p2) return 0;
	if (len > n->p2 - pos) len = n->p2 - pos;
	if (len > 0x7FFFFFFF) len = 0x7FFFFFFF;
	if ((*err = vol_read(v, (u64)n->p1 * SEC + pos, len, buf))) return -1;
	return (s32)len;
}

static int i_info(struct vol *v, u32 *total, u32 *used, u32 *bsize)
{
	*total = *used = v->dev->nblk / 4;
	*bsize = SEC;
	return 0;
}

/* Rock Ridge on this volume: the root directory's "." record starts its System Use area with an SP entry
 * (check bytes $BE $EF; its len_skp applies to every other record) and holds an ER entry; a disc without
 * SP is taken as Rock Ridge when one of the first records of the root directory holds PX, NM or RR. */
static void rr_check(struct vol *v)
{
	struct idata *d = v->fsdata;
	struct susp s;
	const u8 *f;
	u8 rec[256];
	int sp = 0, er = 0, px = 0;
	u8 sec[SEC];
	u32 off = 0;
	int k;
	if (vol_read(v, (u64)d->root_lba * SEC, SEC, sec)) return;
	for (k = 0; k < 8 && off + 34 <= SEC && sec[off] >= 34 && off + sec[off] <= SEC; k++, off += sec[off]) {
		memcpy(rec, sec + off, sec[off]);
		susp_start(&s, v, rec, 0);
		while ((f = susp_next(&s))) {
			if (!k && f[0] == 'S' && f[1] == 'P' && f[2] >= 7 && f[4] == 0xBE && f[5] == 0xEF) { sp = 1; d->skip = f[6]; }
			if (!k && f[0] == 'E' && f[1] == 'R') er = 1;
			if ((f[0] == 'P' && f[1] == 'X' && f[3] == 1) || (f[0] == 'N' && f[1] == 'M' && f[3] == 1) || (f[0] == 'R' && f[1] == 'R' && f[3] == 1)) px = 1;
		}
	}
	d->rr = (sp && er) || px;
	if (!d->rr) d->skip = 0;
}

static void vol_name(struct vol *v, const u8 *p, int n, int ucs2)
{
	char name[40];
	int i, len = 0;
	if (ucs2) {
		u16 w[16];
		for (i = 0; i < 16 && (p[2 * i] || p[2 * i + 1]); i++) w[i] = (u16)((p[2 * i] << 8) | p[2 * i + 1]);
		len = uni_name_to_latin(w, i, name, 32);
	} else {
		for (i = 0; i < n && i < 31 && p[i]; i++) name[len++] = (char)((p[i] < 32 || p[i] == ':' || p[i] == '/' || p[i] >= 0x7F) ? '_' : p[i]);
	}
	while (len && (name[len - 1] == ' ' || name[len - 1] == 0)) len--;
	name[len > 30 ? 30 : len] = 0;
	strcpy(v->name, len ? name : "CD-ROM");
}

/* Volume descriptors from sector 16 (ECMA-119 8): type at 0, "CD001" at 1; primary (1): logical block size
 * at 128, root directory record at 156, volume identifier at 40, creation date at 813; supplementary (2):
 * escape sequences at 88 */
static int i_mount(struct vol *v, struct ent *root)
{
	struct idata *d;
	u8 *b;
	u32 s, pvd = 0, svd = 0;
	if (!(d = calloc(1, sizeof *d))) return E_NOMEM;
	v->fsdata = d;
	b = d->sec;
	for (s = 16; s < 48; s++) {
		if (vol_read(v, (u64)s * SEC, SEC, b) || memcmp(b + 1, "CD001", 5) || b[0] == 255) break;
		if (b[0] == 1 && !pvd) pvd = s;
		if (b[0] == 2 && !svd && b[88] == '%' && b[89] == '/' && (b[90] == '@' || b[90] == 'C' || b[90] == 'E')) svd = s;
	}
	if (!pvd || vol_read(v, (u64)pvd * SEC, SEC, b) || (b[128] | (b[129] << 8)) != SEC) { free(d); v->fsdata = 0; return E_NOTDOS; }
	d->root_lba = le32(b + 156 + 2) + b[156 + 1];
	d->root_len = le32(b + 156 + 10);
	vol_name(v, b + 40, 32, 0);
	v->cdate = long_date(b + 813);
	if (!(v->opts & O_NORR)) rr_check(v);
	{
		/* Which names: the root directory is walked once. Rock Ridge names (NM entries) come first. A
		 * disc with Amiga AS entries keeps its ISO 9660 tree, whose names an Amiga mastering program
		 * wrote as they are and whose records carry the protection bits and comments. Any other disc
		 * with a Joliet tree shows that (hdiutil makehybrid writes PX and TF entries without names). */
		struct find f;
		struct ent e;
		f.name = ""; f.e = &e; f.found = 0;
		walk_dir(v, d->root_lba, d->root_len, find_each, &f);
	}
	if (!(d->rr && d->nm) && !d->as && svd && !(v->opts & O_NOJOLIET) && !vol_read(v, (u64)svd * SEC, SEC, b)) {
		d->rr = 0; d->skip = 0;
		d->joliet = 1;
		d->root_lba = le32(b + 156 + 2) + b[156 + 1];
		d->root_len = le32(b + 156 + 10);
		vol_name(v, b + 40, 32, 1);
	}
	root->id = (d->root_lba << 6) | 63;
	root->p1 = d->root_lba; root->p2 = d->root_len;
	v->rw = 0;
	return 0;
}

static void i_unmount(struct vol *v)
{
	free(v->fsdata);
	v->fsdata = 0;
}

const struct fsops iso_ops = {
	"ISO 9660", i_mount, i_unmount, i_lookup, i_list, i_stat, i_open, i_close, i_read, 0, 0, 0, 0, 0, 0, 0, 0, i_info, 0, 0
};
