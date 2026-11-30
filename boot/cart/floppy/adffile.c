/* Files on the boot partitions before DOS runs (cart/floppy/fd.h), through macscsi.device without a
 * filesystem: found for the Early Startup Control's file picker (cart/bootmenu/: ADF files for the
 * floppy drives), loaded into a drive's image, written back in place.
 *  - AmigaDOS (OFS or FFS, 512-byte blocks): the first macscsi.device partition on expansion's
 *    eb_MountList (the boot partition, DH0:), its root block at (blocks + 1) / 2 (Reserved 2); the
 *    block layout as in the ROM filesystem: hash table longs 6-77, name at +432, hash chain +496,
 *    parent +500, secondary type +508 (2 drawer, -3 file), file size +324, data block table longs
 *    6-77 from the end, high_seq +8, extension block +504; OFS data blocks carry a 24-byte header.
 *  - HFS: the first Apple_HFS partition of the Mac's boot disk (HWINFO[16], else SCSI ID 0), its
 *    master directory block at +2 and the catalog B*-tree's leaf nodes (Inside Macintosh: Files,
 *    "Data Organization on Volumes": MDB drAlBlkSiz +20, drAlBlSt +28, drCTExtRec +150; node
 *    descriptor ndFLink +0, ndType +8, ndNRecs +10; catalog key length, parent ID, name; directory
 *    record dirDirID +6; file record filLgLen +26, filExtRec +74); data forks in up to 3 extents.
 * Search (fdf_search): the whole partitions, or a drawer (a path from the root, "/" between names)
 * with or without its subdrawers; it ends early at the caller's list size, after about 10 s (frames_c,
 * 50 Hz) or FDF_READS block reads. AmigaDOS drawers are walked from the root block down; the HFS
 * catalog is read once, its directory records give the drawers. A loaded file's place is kept with
 * the drive (FFS: header block; HFS: extents), so a modified disk goes back into the same blocks
 * (fdf_writeback): on AmigaDOS only FFS files (OFS data blocks carry headers and sums) and only
 * while DOS does not run (C:Floppy writes through DOS later, the disk's name is its DOS path), on
 * HFS whenever the disk leaves the drive. fdf_blocks() gives a file's blocks for block I/O in place. */
#include "fd.h"

#define L32(a) (*(volatile u32 *)(a))
#define B8(a)  (*(volatile u8 *)(a))
#define SYSBASE_ (*(u32 *)4)
#define WK_DIRS 1024

extern volatile u32 frames_c;
static struct fdfile *lst;                                    /* the search: the caller's list */
static int nff, maxn, stop_;
static u32 reads, t0;
static void (*prog)(int found);
static int (*ftest)(const char *name, int n, unsigned int size);
static struct work { u32 stack[WK_DIRS]; struct { u32 id, par; char name[24]; } hd[WK_DIRS]; } *wk;
static int nhd;
static u8 blkbuf[512];

static int limit(void)                                        /* 1 = the search ends */
{
	if (!stop_ && reads >= FDF_READS) stop_ = FDF_STOP_READS;
	if (!stop_ && lst && frames_c - t0 >= FDF_SECS * 50) stop_ = FDF_STOP_TIME;
	return stop_ != 0;
}
static void cpyb(void *d, const void *s, u32 n)
{
	u8 *dd = d;
	const u8 *ss = s;
	while (n--) { u8 c = *ss++; __asm__ volatile("" ::: "memory"); *dd++ = c; }   /* no memcpy call */
}
static void cpyn(char *d, const u8 *s, int n, int max)      /* n bytes, cut to max - 1, NUL */
{
	int i;
	if (n > max - 1) n = max - 1;
	for (i = 0; i < n; i++) { char c = (char)s[i]; __asm__ volatile("" ::: "memory"); d[i] = c; }   /* no memcpy call */
	d[n] = 0;
}

static int ieq(const char *a, const u8 *b, int n)             /* a (C string) = b (n bytes), ASCII case-insensitive */
{
	int i;
	for (i = 0; i < n; i++) {
		u8 x = (u8)a[i], y = b[i];
		if (!x) return 0;
		if (x >= 'a' && x <= 'z') x -= 32;
		if (y >= 'a' && y <= 'z') y -= 32;
		if (x != y) return 0;
	}
	return !a[n];
}

static int ieq_n(const char *a, const char *b, int n)       /* n bytes of a = the C string b, ASCII case-insensitive */
{
	int i;
	for (i = 0; i < n; i++) if (!b[i] || ((u8)a[i] | 0x20) != ((u8)b[i] | 0x20)) return 0;
	return !b[n];
}

/* ---------------- macscsi.device blocks ---------------- */
static struct scsireq sr;
static int sr_id = -1;
static int rd(int id, u32 blk, u8 *buf, u32 n)               /* n blocks; 0 = read */
{
	if (sr_id != id) {
		if (sr_id >= 0) scsi_close(&sr);
		sr_id = -1;
		if (scsi_open(&sr, id)) return -1;
		sr_id = id;
	}
	reads++;
	if (prog && !(reads & 31)) prog(nff);
	return scsi_doio(&sr, 2, (u32)buf, n * 512, blk * 512);
}
static int wr(int id, u32 blk, const u8 *buf, u32 n)
{
	if (rd(id, 0, blkbuf, 1)) return -1;                     /* opens the unit */
	return scsi_doio(&sr, 3, (u32)buf, n * 512, blk * 512);
}
static void done_io(void) { if (sr_id >= 0) scsi_close(&sr); sr_id = -1; }
static u32 be(const u8 *p, int i) { return ((u32)p[4 * i] << 24) | ((u32)p[4 * i + 1] << 16) | ((u32)p[4 * i + 2] << 8) | p[4 * i + 3]; }
static u32 bw(const u8 *p) { return ((u32)p[0] << 8) | p[1]; }
static u32 bl(const u8 *p) { return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3]; }

/* ---------------- AmigaDOS ---------------- */
static int ffs_id, ffs_intl;
static u32 ffs_start, ffs_root, ffs_dostype;
static char ffs_dev[8];                                       /* "DH0:" */

/* the boot partition: the first eb_MountList node of macscsi.device (expansionbase.h: MountList +74;
 * BootNode bn_DeviceNode +16; DeviceNode dn_Startup +28, dn_Name +40; FileSysStartupMsg fssm_Unit
 * +0, fssm_Device +4, fssm_Environ +8; DosEnvec de_SizeBlock +4, de_Surfaces +12, de_BlocksPerTrack
 * +20, de_LowCyl +36, de_HighCyl +40); 1 = an AmigaDOS volume with a root block */
static int ffs_part(void)
{
	static const char lib[] = "expansion.library", dev[] = "macscsi.device";
	u32 eb = ex(-552, 0, 0, 0, (u32)lib), n, count = 0;     /* OpenLibrary */
	int ok = 0;
	if (!eb) return 0;
	for (n = L32(eb + 74); n && L32(n) && !ok; n = L32(n)) {
		u32 dn = L32(n + 16), fssm, env, d, i, nm, len;
		if (!dn || L32(dn + 28) < 0x40) continue;
		fssm = L32(dn + 28) << 2; d = L32(fssm + 4) << 2; env = L32(fssm + 8) << 2;
		if (!d || !env || (B8(d) != 14 && !(B8(d) == 15 && !B8(d + 15)))) continue;   /* MakeDosNode counts the NUL */
		for (i = 0; i < 14 && B8(d + 1 + i) == (u8)dev[i]; i++) ;
		if (i < 14 || L32(env + 4) != 128) continue;
		ffs_id = (int)L32(fssm);
		ffs_start = L32(env + 36) * L32(env + 12) * L32(env + 20);
		count = (L32(env + 40) - L32(env + 36) + 1) * L32(env + 12) * L32(env + 20);
		nm = L32(dn + 40) << 2; len = B8(nm) < 6 ? B8(nm) : 6;
		for (i = 0; i < len && B8(nm + 1 + i); i++) ffs_dev[i] = (char)B8(nm + 1 + i);
		ffs_dev[i] = ':'; ffs_dev[i + 1] = 0;
		ok = 1;
	}
	ex(-414, 0, 0, 0, eb);                                    /* CloseLibrary */
	if (!ok || rd(ffs_id, ffs_start, blkbuf, 1)) return 0;
	ffs_dostype = be(blkbuf, 0);
	if ((ffs_dostype >> 8) != 0x444F53) return 0;            /* 'DOS' */
	ffs_intl = (ffs_dostype & 0xFF) >= 2;
	ffs_root = (count + 1) / 2;
	return !rd(ffs_id, ffs_start + ffs_root, blkbuf, 1) && be(blkbuf, 0) == 2 && be(blkbuf, 127) == 1;
}
static u32 hash(const char *s, int n)
{
	u32 h = (u32)n;
	int i;
	for (i = 0; i < n; i++) {
		u32 c = (u8)s[i];
		if (c >= 'a' && c <= 'z') c -= 32;
		else if (ffs_intl && c >= 0xE0 && c <= 0xFE && c != 0xF7) c -= 32;
		h = (h * 13 + c) & 0x7FF;
	}
	return h % 72;
}
/* the drawer at path (names with "/" between) from the root; 0 = none */
static u32 ffs_lookup(const char *path)
{
	u32 dir = ffs_root;
	while (*path) {
		int n = 0;
		u32 b;
		while (path[n] && path[n] != '/') n++;
		if (rd(ffs_id, ffs_start + dir, blkbuf, 1)) return 0;
		for (b = be(blkbuf, 6 + hash(path, n)); b; b = be(blkbuf, 124)) {
			int k;
			if (rd(ffs_id, ffs_start + b, blkbuf, 1)) return 0;
			if (blkbuf[432] != n || be(blkbuf, 127) != 2) continue;
			for (k = 0; k < n && (blkbuf[433 + k] | 0x20) == ((u8)path[k] | 0x20); k++) ;
			if (k == n) break;
		}
		if (!b) return 0;
		dir = b;
		path += n;
		if (*path == '/') path++;
	}
	return dir;
}
static int add(const char *name, int n, const char *dir, int kind, u32 key, u32 size, const u8 *ext)
{
	struct fdfile *e;
	int k;
	if (nff >= maxn) { stop_ = FDF_STOP_FULL; return 0; }
	e = &lst[nff];
	cpyn(e->name, (const u8 *)name, n, sizeof e->name);
	for (k = 0; dir[k] && k < (int)sizeof e->dir - 1; k++) e->dir[k] = dir[k];
	e->dir[k] = 0;
	e->kind = (u8)kind; e->key = key; e->size = size;
	for (k = 0; k < 6; k++) e->ext[k] = ext ? (u16)bw(ext + 2 * k) : 0;
	nff++;
	return 1;
}
/* the drawer top and (sub) the drawers below it, depth first */
static void ffs_walk(u32 top, int sub)
{
	static u8 dbuf[512];
	int sp = 0;
	wk->stack[sp++] = top;
	while (sp && !limit()) {
		u32 d = wk->stack[--sp], i, b;
		char dn[24];
		if (rd(ffs_id, ffs_start + d, dbuf, 1)) return;
		if (d == ffs_root) dn[0] = 0;
		else cpyn(dn, dbuf + 433, dbuf[432], sizeof dn);
		for (i = 0; i < 72 && !stop_; i++)
			for (b = be(dbuf, 6 + i); b && !limit(); b = be(blkbuf, 124)) {
				u32 st;
				if (rd(ffs_id, ffs_start + b, blkbuf, 1)) break;
				st = be(blkbuf, 127);
				if (st == 2 && sub && sp < WK_DIRS) wk->stack[sp++] = b;
				if (st == 0xFFFFFFFD && blkbuf[432] <= 30 && ftest((const char *)blkbuf + 433, blkbuf[432], be(blkbuf, 81)))
					add((const char *)blkbuf + 433, blkbuf[432], dn, FD_SRC_FFS, b, be(blkbuf, 81), 0);
			}
	}
}
/* the data blocks of file header key in order, to f(i, partition block) */
static int ffs_blocks(u32 key, int (*f)(u32 i, u32 blk, void *arg), void *arg)
{
	static u8 hb[512];
	u32 b = key, i = 0;
	while (b) {
		u32 n, k;
		if (rd(ffs_id, ffs_start + b, hb, 1)) return -1;
		n = be(hb, 2);
		if (n > 72) return -1;
		for (k = 0; k < n; k++) if (f(i++, be(hb, 77 - k), arg)) return -1;
		b = be(hb, 126);
	}
	return 0;
}
struct ffsio { u8 *img; u32 pos; int write; };
static int ffs_data(u32 i, u32 blk, void *arg)
{
	struct ffsio *x = arg;
	(void)i;
	if ((ffs_dostype & 1) == 0) {                             /* OFS: 488 data bytes behind a header */
		u32 n, k;
		if (x->write || rd(ffs_id, ffs_start + blk, blkbuf, 1)) return -1;
		n = be(blkbuf, 3);
		if (n > 488 || x->pos + n > FD_ADF_SIZE) return -1;
		for (k = 0; k < n; k++) x->img[x->pos + k] = blkbuf[24 + k];
		x->pos += n;
		return 0;
	}
	if (x->pos + 512 > FD_ADF_SIZE) return -1;
	if (x->write ? wr(ffs_id, ffs_start + blk, x->img + x->pos, 1) : rd(ffs_id, ffs_start + blk, x->img + x->pos, 1)) return -1;
	x->pos += 512;
	return 0;
}
/* "DH0:drawer/.../name" of file header key, from the parent links */
static void ffs_path(u32 key, char *out, int len)
{
	static char tmp[FD_NAME_LEN];
	int t = len - 1, i = 0, k;
	u32 b = key;
	tmp[t] = 0;
	while (b && b != ffs_root && t > 0) {
		int n;
		if (rd(ffs_id, ffs_start + b, blkbuf, 1)) break;
		n = blkbuf[432];
		if (b != key && t > 0) tmp[--t] = '/';
		for (k = n - 1; k >= 0 && t > 0; k--) tmp[--t] = (char)blkbuf[433 + k];
		b = be(blkbuf, 125);                                    /* parent */
	}
	for (k = 0; ffs_dev[k] && i < len - 2; k++) out[i++] = ffs_dev[k];
	while (tmp[t] && i < len - 1) out[i++] = tmp[t++];
	out[i] = 0;
}

/* ---------------- HFS ---------------- */
static int hfs_id;
static u32 hfs_start, hfs_ab, hfs_abst, hfs_cat[6];
static int hfs_part(void)
{
	volatile u32 *hw = (volatile u32 *)0x00F7F000;
	u32 k, nmap = 1;
	hfs_id = hw[0] == 0x414F5348 ? (int)hw[16] : 0;
	hfs_start = 0xFFFFFFFF;
	for (k = 1; k <= nmap && k < 64; k++) {                   /* Apple partition map: "Apple_HFS" */
		if (rd(hfs_id, k, blkbuf, 1) || blkbuf[0] != 'P' || blkbuf[1] != 'M') return 0;
		nmap = bl(blkbuf + 4);
		if (ieq("Apple_HFS", blkbuf + 48, 9) && !blkbuf[57]) { hfs_start = bl(blkbuf + 8); break; }
	}
	if (hfs_start == 0xFFFFFFFF || rd(hfs_id, hfs_start + 2, blkbuf, 1) || blkbuf[0] != 'B' || blkbuf[1] != 'D') return 0;
	hfs_ab = bl(blkbuf + 20); hfs_abst = bw(blkbuf + 28);
	if (!hfs_ab || hfs_ab % 512) return 0;
	for (k = 0; k < 3; k++) { hfs_cat[2 * k] = bw(blkbuf + 150 + 4 * k); hfs_cat[2 * k + 1] = bw(blkbuf + 152 + 4 * k); }
	return 1;
}
static u32 hfs_sector(const u32 *ext, u32 off, u32 *left)    /* sector of byte off of a fork, sectors left in its extent */
{
	u32 k, a = off / hfs_ab;
	for (k = 0; k < 3; k++) {
		if (a < ext[2 * k + 1]) {
			if (left) *left = (ext[2 * k + 1] - a) * (hfs_ab / 512) - (off % hfs_ab) / 512;
			return hfs_start + hfs_abst + (ext[2 * k] + a) * (hfs_ab / 512) + (off % hfs_ab) / 512;
		}
		a -= ext[2 * k + 1];
	}
	return 0;
}
/* every catalog leaf record to f(key, data) until f returns 1 or the search ends */
static void hfs_leaves(int (*f)(const u8 *key, const u8 *data))
{
	static u8 lb[512];
	u32 node, guard = 0;
	if (rd(hfs_id, hfs_sector(hfs_cat, 0, 0), lb, 1)) return;
	for (node = bl(lb + 24); node && guard++ < 65536 && !limit(); ) {   /* header node bthFNode, then ndFLink */
		u32 r, nrec;
		if (rd(hfs_id, hfs_sector(hfs_cat, node * 512, 0), lb, 1) || (s8)lb[8] != -1) return;
		nrec = bw(lb + 10);
		for (r = 0; r < nrec; r++) {
			u32 o = bw(lb + 510 - 2 * r), d = o + 1 + lb[o];
			if (d & 1) d++;
			if (o > 500 || d + 90 > 512) continue;
			if (f(lb + o, lb + d)) return;
		}
		node = bl(lb);
	}
}
/* directory records into wk->hd, files that pass ftest into the list (key: parent directory ID) */
static int hfs_rec(const u8 *k, const u8 *d)
{
	if (d[0] == 1) {
		if (nhd < WK_DIRS) { wk->hd[nhd].id = bl(d + 6); wk->hd[nhd].par = bl(k + 2); cpyn(wk->hd[nhd].name, k + 7, k[6], 24); nhd++; }
	} else if (d[0] == 2 && k[6] <= 31 && ftest((const char *)k + 7, k[6], bl(d + 26))) {
		u32 e[6], j, size = bl(d + 26);
		for (j = 0; j < 6; j++) e[j] = bw(d + 74 + 2 * j);
		if (size && hfs_sector(e, size - 1, 0))                /* the data fork in 3 extents */
			add((const char *)k + 7, k[6], "", FD_SRC_HFS, bl(k + 2), size, d + 74);
	}
	return stop_ != 0;
}
static int hd_find(u32 id)
{
	int i;
	for (i = 0; i < nhd; i++) if (wk->hd[i].id == id) return i;
	return -1;
}
static int hfs_inside(u32 par, u32 want, int sub)            /* par is want or (sub) below it */
{
	int depth, i;
	for (depth = 0; depth < 64; depth++) {
		if (par == want) return 1;
		if (!sub || par <= 2 || (i = hd_find(par)) < 0) return 0;
		par = wk->hd[i].par;
	}
	return 0;
}
static void hfs_walk(const char *path, int sub)
{
	int first = nff, i, j;
	u32 want = 0;
	nhd = 0;
	hfs_leaves(hfs_rec);
	if (path) {                                               /* the drawer: from the root (ID 2) down */
		want = 2;
		while (*path) {
			int n = 0;
			while (path[n] && path[n] != '/') n++;
			for (i = 0; i < nhd; i++)
				if (wk->hd[i].par == want && n < 24 && ieq_n(path, wk->hd[i].name, n)) break;
			if (i == nhd) { nff = first; return; }               /* no such drawer */
			want = wk->hd[i].id;
			path += n;
			if (*path == '/') path++;
		}
	}
	for (i = j = first; i < nff; i++) {
		int h;
		if (want && !hfs_inside(lst[i].key, want, sub)) continue;
		if (j != i) cpyb(&lst[j], &lst[i], sizeof lst[i]);
		h = lst[j].key == 2 ? -1 : hd_find(lst[j].key);
		if (h >= 0) { int k; for (k = 0; k < 23 && wk->hd[h].name[k]; k++) lst[j].dir[k] = wk->hd[h].name[k]; lst[j].dir[k] = 0; }
		j++;
	}
	nff = j;
}

/* ---------------- search, load, write back ---------------- */
int fdf_search(const char *path, int sub, int (*test)(const char *name, int n, unsigned int size),
               struct fdfile *list, int max, void (*progress)(int found))
{
	int whole = !path;
	lst = list; maxn = max; nff = 0; stop_ = FDF_DONE; reads = 0; t0 = frames_c; prog = progress; ftest = test;
	wk = (struct work *)ex(-198, sizeof *wk, 1, 0, 0);             /* AllocMem, MEMF_PUBLIC */
	if (wk) {
		if (ffs_part()) {
			u32 top = whole || !*path ? ffs_root : ffs_lookup(path);
			if (top) ffs_walk(top, whole || sub);
		}
		if (!stop_ && hfs_part()) hfs_walk(path, whole || sub);
		done_io();
		ex(-210, sizeof *wk, 0, 0, (u32)wk);                   /* FreeMem */
		wk = 0;
	}
	puts_("[fd] search "); puts_(whole ? "(whole disk)" : *path ? path : "(root)"); puts_(!whole && sub ? " with subdrawers: " : ": ");
	dec_((u32)nff); puts_(nff == 1 ? " file" : " files");
	puts_(stop_ == FDF_STOP_TIME ? ", stopped after 10 s\n" : stop_ == FDF_STOP_READS ? ", stopped at the block limit\n" :
	      stop_ == FDF_STOP_FULL ? ", stopped: the list is full\n" : "\n");
	lst = 0; prog = 0;
	return nff;
}
int fdf_stopped(void) { return stop_; }
const char *fdf_volume(const struct fdfile *f) { return f->kind == FD_SRC_HFS ? "Mac:" : ffs_dev; }

int fdf_blocks(const struct fdfile *f, int (*fn)(u32 i, u32 blk, void *arg), void *arg, int *unit, u32 *start)
{
	int e = -1;
	if (f->kind == FD_SRC_HFS) {
		u32 off, k, x[6];
		for (k = 0; k < 6; k++) x[k] = f->ext[k];
		if (hfs_part()) {
			*unit = hfs_id; *start = hfs_start;
			for (e = 0, k = 0, off = 0; off < f->size && !e; off += 512) e = fn(k++, hfs_sector(x, off, 0) - hfs_start, arg);
		}
	} else if (ffs_part() && (ffs_dostype & 1)) {
		*unit = ffs_id; *start = ffs_start;
		e = ffs_blocks(f->key, fn, arg);
	}
	done_io();
	return e;
}

static int hfs_io(const u32 *ext, u8 *img, int write)
{
	u32 off = 0, left, s;
	while (off < FD_ADF_SIZE) {
		u32 n;
		s = hfs_sector(ext, off, &left);
		if (!s || !left) return -1;
		n = left * 512 < FD_ADF_SIZE - off ? left : (FD_ADF_SIZE - off) / 512;
		if (n > 128) n = 128;
		if (write ? wr(hfs_id, s, img + off, n) : rd(hfs_id, s, img + off, n)) return -1;
		off += n * 512;
	}
	return 0;
}
static int ff_fill(u8 *b, void *arg)
{
	const struct fdfile *f = arg;
	int e = -1;
	if (f->size != FD_ADF_SIZE) return -1;
	if (f->kind == FD_SRC_HFS) {
		u32 x[6], k;
		for (k = 0; k < 6; k++) x[k] = f->ext[k];
		e = hfs_part() ? hfs_io(x, b, 0) : -1;
	} else if (ffs_part()) { struct ffsio x = { b, 0, 0 }; e = ffs_blocks(f->key, ffs_data, &x) || x.pos != FD_ADF_SIZE; }
	done_io();
	return e;
}
static void ff_name(const u8 *b, void *arg, char *out)         /* FFS: the DOS path (C:Floppy writes it back) */
{
	const struct fdfile *f = arg;
	static const char mac[] = "Mac:";
	int i = 0;
	const char *p;
	(void)b;
	if (f->kind == FD_SRC_FFS && ffs_part()) { ffs_path(f->key, out, FD_NAME_LEN); done_io(); return; }
	for (p = mac; *p; ) out[i++] = *p++;                      /* HFS: "Mac:" and the drawer it is in */
	for (p = f->dir; *p; ) out[i++] = *p++;
	if (f->dir[0]) out[i++] = '/';
	for (p = f->name; *p && i < FD_NAME_LEN - 1; ) out[i++] = *p++;
	out[i] = 0;
}
int fdf_load(int u, const struct fdfile *f, int wp)
{
	u32 loc[3];
	int e;
	if (f->kind == FD_SRC_HFS) { loc[0] = ((u32)f->ext[0] << 16) | f->ext[1]; loc[1] = ((u32)f->ext[2] << 16) | f->ext[3]; loc[2] = ((u32)f->ext[4] << 16) | f->ext[5]; }
	else { loc[0] = f->key; loc[1] = loc[2] = 0; }
	e = fd_insert_from(u, ff_fill, ff_name, (void *)f, wp, f->kind, 0);
	if (!e) fd_set_place(u, loc);
	return e;
}

/* unit u's modified disk back into the blocks of its file: HFS always, FFS while DOS does not run
 * (exec LibList +378 has no dos.library), its file header checked first */
int fdf_writeback(int u)
{
	struct fdrive *f = &fd[u];
	int e = -1;
	if (!f->inserted || !f->modified || !f->adf || (f->src != FD_SRC_FFS && f->src != FD_SRC_HFS)) return 0;
	if (f->src == FD_SRC_FFS && ex(-276, 0, 0, SYSBASE_ + 378, (u32)"dos.library")) return 0;   /* FindName */
	if (f->src == FD_SRC_HFS) {
		u32 x[6] = { f->place[0] >> 16, f->place[0] & 0xFFFF, f->place[1] >> 16, f->place[1] & 0xFFFF, f->place[2] >> 16, f->place[2] & 0xFFFF };
		if (hfs_part()) e = hfs_io(x, f->adf, 1);
	} else if (ffs_part() && (ffs_dostype & 1) && !rd(ffs_id, ffs_start + f->place[0], blkbuf, 1) &&
	           be(blkbuf, 0) == 2 && be(blkbuf, 1) == f->place[0] && be(blkbuf, 127) == 0xFFFFFFFD && be(blkbuf, 81) == FD_ADF_SIZE) {
		struct ffsio x = { f->adf, 0, 1 };
		e = ffs_blocks(f->place[0], ffs_data, &x) || x.pos != FD_ADF_SIZE;
	}
	done_io();
	if (!e) { f->modified = 0; fd_handoff_write(u); }
	puts_("[fd] DF"); dec_((u32)u); puts_(e ? ": not written back to " : ": written back to "); puts_(f->name); puts_("\n");
	return e;
}
