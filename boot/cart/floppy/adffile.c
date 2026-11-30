/* ADF files for the floppy drives before DOS runs (cart/floppy/fd.h): the drawer "Floppies" at the
 * root of the boot partition, read through macscsi.device without a filesystem:
 *  - AmigaDOS (OFS or FFS, 512-byte blocks): the first macscsi.device partition on expansion's
 *    eb_MountList (the boot partition, DH0:), its root block at (blocks + 1) / 2 (Reserved 2), the
 *    drawer and its files through the hash tables (dos/filehandler.h DosEnvec; the AmigaDOS block
 *    layout as in the ROM filesystem: hash table longs 6-77, name at +432, hash chain at +496,
 *    secondary type at +508, file size at +324, data block table longs 6-77 from the end, extension
 *    block at +504; OFS data blocks carry a 24-byte header);
 *  - HFS: the first Apple_HFS partition of the Mac's boot disk (HWINFO[16], else SCSI ID 0), its
 *    master directory block at +2 and the catalog B*-tree's leaf nodes (Inside Macintosh: Files,
 *    "Data Organization on Volumes": MDB drAlBlkSiz +20, drAlBlSt +28, drCTExtRec +150; node
 *    descriptor ndFLink +0, ndType +8, ndNRecs +10; catalog key length, parent ID, name; directory
 *    record dirDirID +6; file record filLgLen +26, filExtRec +74); data forks in up to 3 extents.
 * A file is listed when it is 901120 bytes long. Loading copies it into the drive's image (as
 * C:Floppy does); the disk's name is the file's path. A modified disk goes back into its file in
 * place (fdf_writeback): the same blocks, so nothing of the filesystem changes; on AmigaDOS only
 * FFS files (OFS data blocks carry headers and sums) and only while DOS does not run (C:Floppy writes
 * through DOS later), on HFS whenever the disk leaves the drive. */
#include "fd.h"

#define L32(a) (*(volatile u32 *)(a))
#define W16(a) (*(volatile u16 *)(a))
#define B8(a)  (*(volatile u8 *)(a))
#define SYSBASE_ (*(u32 *)4)

struct fdfile { char name[32]; u8 kind; u8 pad; u16 id; u32 key, size; u32 ext[6]; };   /* FFS: key = header block */
static struct fdfile ff[FDF_MAX];
static int nff;
static u8 blkbuf[512];

static int ieq(const char *a, const u8 *b, int n)            /* a (C string) = b (n bytes), ASCII case-insensitive */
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
	return scsi_doio(&sr, 2, (u32)buf, n * 512, blk * 512);
}
static int wr(int id, u32 blk, const u8 *buf, u32 n)
{
	if (rd(id, 0, blkbuf, 1)) return -1;                     /* opens the unit */
	return scsi_doio(&sr, 3, (u32)buf, n * 512, blk * 512);
}
static void done_io(void) { if (sr_id >= 0) scsi_close(&sr); sr_id = -1; }

/* ---------------- AmigaDOS ---------------- */
static int ffs_id;
static u32 ffs_start, ffs_dostype;
static char ffs_dev[8];

/* the boot partition: the first eb_MountList node of macscsi.device (expansionbase.h: MountList +74;
 * BootNode bn_DeviceNode +16; DeviceNode dn_Startup +28, dn_Name +40; FileSysStartupMsg fssm_Unit
 * +0, fssm_Device +4, fssm_Environ +8) */
static int ffs_find(u32 *count)
{
	static const char lib[] = "expansion.library", dev[] = "macscsi.device";
	u32 eb = ex(-552, 0, 0, 0, (u32)lib), n;                 /* OpenLibrary */
	int ok = 0;
	if (!eb) return 0;
	for (n = L32(eb + 74); n && L32(n) && !ok; n = L32(n)) {
		u32 dn = L32(n + 16), fssm, env, d, i;
		if (!dn || L32(dn + 28) < 0x40) continue;
		fssm = L32(dn + 28) << 2; d = L32(fssm + 4) << 2; env = L32(fssm + 8) << 2;
		if (!d || !env || (B8(d) != 14 && !(B8(d) == 15 && !B8(d + 15)))) continue;   /* MakeDosNode counts the NUL */
		for (i = 0; i < 14 && B8(d + 1 + i) == (u8)dev[i]; i++) ;
		if (i < 14 || L32(env + 4) != 128) continue;          /* de_SizeBlock: 512-byte blocks */
		ffs_id = (int)L32(fssm);
		ffs_start = L32(env + 36) * L32(env + 12) * L32(env + 20);   /* LowCyl x Surfaces x BlocksPerTrack */
		*count = (L32(env + 40) - L32(env + 36) + 1) * L32(env + 12) * L32(env + 20);
		{
			u32 nm = L32(dn + 40) << 2, k, len = B8(nm) < 6 ? B8(nm) : 6;
			for (k = 0; k < len; k++) ffs_dev[k] = (char)B8(nm + 1 + k);
			ffs_dev[k] = 0;
		}
		ok = 1;
	}
	ex(-414, 0, 0, 0, eb);                                    /* CloseLibrary */
	return ok;
}
static u32 be(const u8 *p, int i) { return ((u32)p[4 * i] << 24) | ((u32)p[4 * i + 1] << 16) | ((u32)p[4 * i + 2] << 8) | p[4 * i + 3]; }
static u32 hash(const u8 *s, int n, int intl)
{
	u32 h = (u32)n;
	int i;
	for (i = 0; i < n; i++) {
		u32 c = s[i];
		if (c >= 'a' && c <= 'z') c -= 32;
		else if (intl && c >= 0xE0 && c <= 0xFE && c != 0xF7) c -= 32;
		h = (h * 13 + c) & 0x7FF;
	}
	return h % 72;
}
static const char *want_dir;
static u32 want_size;
static void ffs_scan(void)
{
	const char *drawer = want_dir;
	u32 count, root, b, dir = 0, i, dl = 0;
	int intl;
	if (!ffs_find(&count) || rd(ffs_id, ffs_start, blkbuf, 1)) return;
	ffs_dostype = be(blkbuf, 0);
	if ((ffs_dostype >> 8) != 0x444F53) return;               /* 'DOS' */
	intl = (ffs_dostype & 0xFF) >= 2;
	root = ffs_start + (count + 1) / 2;
	if (rd(ffs_id, root, blkbuf, 1) || be(blkbuf, 0) != 2 || be(blkbuf, 127) != 1) return;
	while (drawer[dl]) dl++;
	for (b = be(blkbuf, 6 + hash((const u8 *)drawer, (int)dl, intl)); b && !dir; ) {
		if (rd(ffs_id, ffs_start + b, blkbuf, 1)) return;
		if (be(blkbuf, 127) == 2 && ieq(drawer, blkbuf + 433, blkbuf[432])) dir = b;
		else b = be(blkbuf, 124);
	}
	if (!dir) return;
	for (i = 0; i < 72 && nff < FDF_MAX; i++) {
		static u8 dbuf[512];
		if (rd(ffs_id, ffs_start + dir, dbuf, 1)) return;
		for (b = be(dbuf, 6 + i); b && nff < FDF_MAX; b = be(blkbuf, 124)) {
			int n;
			if (rd(ffs_id, ffs_start + b, blkbuf, 1)) return;
			n = blkbuf[432] < 31 ? blkbuf[432] : 31;
			if (be(blkbuf, 127) != 0xFFFFFFFD || (want_size && be(blkbuf, 81) != want_size)) continue;   /* ST_FILE, byte size */
			{
				int k;
				for (k = 0; k < n; k++) ff[nff].name[k] = (char)blkbuf[433 + k];
				ff[nff].name[n] = 0;
			}
			ff[nff].kind = FD_SRC_FFS; ff[nff].key = b; ff[nff].size = be(blkbuf, 81);
			nff++;
		}
	}
}

/* the data blocks of FFS/OFS file header key in order, to f(i, block) */
static int ffs_blocks(u32 key, int (*f)(u32 i, u32 blk, void *arg), void *arg)
{
	static u8 hb[512];
	u32 b = key, i = 0;
	while (b) {
		u32 n, k;
		if (rd(ffs_id, ffs_start + b, hb, 1)) return -1;
		n = be(hb, 2);                                         /* high_seq: entries in this block */
		if (n > 72) return -1;
		for (k = 0; k < n; k++) if (f(i++, be(hb, 77 - k), arg)) return -1;
		b = be(hb, 126);                                       /* extension block */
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

/* ---------------- HFS ---------------- */
static int hfs_id;
static u32 hfs_start, hfs_ab, hfs_abst, hfs_cat[6];
static u32 hfs_sector(const u32 *ext, u32 off, u32 *left)  /* sector of byte off in a fork, sectors left in its extent */
{
	u32 k, a = off / hfs_ab;
	for (k = 0; k < 3; k++) {
		if (a < ext[2 * k + 1]) {
			u32 s = hfs_start + hfs_abst + (ext[2 * k] + a) * (hfs_ab / 512) + (off % hfs_ab) / 512;
			if (left) *left = (ext[2 * k + 1] - a) * (hfs_ab / 512) - (off % hfs_ab) / 512;
			return s;
		}
		a -= ext[2 * k + 1];
	}
	return 0;
}
static u32 bw(const u8 *p) { return ((u32)p[0] << 8) | p[1]; }
static u32 bl(const u8 *p) { return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3]; }
static void hfs_scan(void)
{
	const char *drawer = want_dir;
	static u8 nb[512];
	volatile u32 *hw = (volatile u32 *)0x00F7F000;
	u32 k, nmap = 1, node, dir = 0, pass;
	hfs_id = hw[0] == 0x414F5348 ? (int)hw[16] : 0;
	hfs_start = 0xFFFFFFFF;
	for (k = 1; k <= nmap && k < 64; k++) {                   /* Apple partition map: "Apple_HFS" */
		if (rd(hfs_id, k, blkbuf, 1) || blkbuf[0] != 'P' || blkbuf[1] != 'M') return;
		nmap = bl(blkbuf + 4);
		if (ieq("Apple_HFS", blkbuf + 48, 9) && !blkbuf[57]) { hfs_start = bl(blkbuf + 8); break; }
	}
	if (hfs_start == 0xFFFFFFFF || rd(hfs_id, hfs_start + 2, blkbuf, 1) || blkbuf[0] != 'B' || blkbuf[1] != 'D') return;
	hfs_ab = bl(blkbuf + 20); hfs_abst = bw(blkbuf + 28);
	if (!hfs_ab || hfs_ab % 512) return;
	for (k = 0; k < 3; k++) { hfs_cat[2 * k] = bw(blkbuf + 150 + 4 * k); hfs_cat[2 * k + 1] = bw(blkbuf + 152 + 4 * k); }
	if (rd(hfs_id, hfs_sector(hfs_cat, 0, 0), nb, 1)) return;     /* header node: bthFNode +24 */
	/* two passes over the leaf nodes: the drawer's directory ID, then its files */
	for (pass = 0; pass < 2; pass++) {
		u32 guard = 0;
		for (node = bl(nb + 24); node && guard++ < 4096; ) {
			static u8 lb[512];
			u32 r, nrec;
			if (rd(hfs_id, hfs_sector(hfs_cat, node * 512, 0), lb, 1) || (s8)lb[8] != -1) break;
			nrec = bw(lb + 10);
			for (r = 0; r < nrec && nff < FDF_MAX; r++) {
				u32 o = bw(lb + 510 - 2 * r), kl = lb[o], par = bl(lb + o + 2), nl = lb[o + 6], d = o + 1 + kl;
				if (d & 1) d++;
				if (o > 500 || d + 90 > 512) continue;
				if (pass == 0 && lb[d] == 1 && par == 2 && ieq(drawer, lb + o + 7, (int)nl)) dir = bl(lb + d + 6);
				if (pass == 1 && lb[d] == 2 && par == dir && (!want_size || bl(lb + d + 26) == want_size)) {
					u32 j, n = nl < 31 ? nl : 31;
					for (j = 0; j < n; j++) ff[nff].name[j] = (char)lb[o + 7 + j];
					ff[nff].name[n] = 0;
					for (j = 0; j < 3; j++) { ff[nff].ext[2 * j] = bw(lb + d + 74 + 4 * j); ff[nff].ext[2 * j + 1] = bw(lb + d + 76 + 4 * j); }
					ff[nff].kind = FD_SRC_HFS; ff[nff].size = bl(lb + d + 26);
					if (ff[nff].size && hfs_sector(ff[nff].ext, ff[nff].size - 1, 0)) nff++;   /* in 3 extents */
				}
			}
			node = bl(lb);                                      /* ndFLink */
		}
		if (!dir) break;
	}
}

/* ---------------- list, load, write back ---------------- */
/* the files of a drawer at the root of the boot partitions (size 0: any size) */
int fdf_scan_dir(const char *drawer, u32 size)
{
	want_dir = drawer; want_size = size;
	nff = 0;
	ffs_scan();
	hfs_scan();
	done_io();
	puts_("[fd] Floppies drawers: "); dec_((u32)nff); puts_(nff == 1 ? " image\n" : " images\n");
	return nff;
}
int fdf_scan(void) { return fdf_scan_dir("Floppies", FD_ADF_SIZE); }

/* the blocks of file i in file order (partition-relative 512-byte blocks), to f(index, block); with
 * the partition's macscsi.device unit and first block, for block I/O on the file in place. FFS and
 * HFS files (OFS data blocks hold headers: -1). 0 = done */
static int hfs_each(const u32 *ext, u32 size, int (*f)(u32 i, u32 blk, void *arg), void *arg)
{
	u32 off, k = 0;
	for (off = 0; off < size; off += 512) if (f(k++, hfs_sector(ext, off, 0) - hfs_start, arg)) return -1;
	return 0;
}
int fdf_blocks(int i, int (*f)(u32 i, u32 blk, void *arg), void *arg, int *unit, u32 *start)
{
	int e;
	if (i < 0 || i >= nff) return -1;
	if (ff[i].kind == FD_SRC_HFS) { *unit = hfs_id; *start = hfs_start; return hfs_each(ff[i].ext, ff[i].size, f, arg); }
	if (!(ffs_dostype & 1)) return -1;
	*unit = ffs_id; *start = ffs_start;
	e = ffs_blocks(ff[i].key, f, arg);
	done_io();
	return e;
}
const char *fdf_label(int i) { return i >= 0 && i < nff ? ff[i].name : ""; }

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
	struct fdfile *f = arg;
	int e;
	if (f->kind == FD_SRC_HFS) e = hfs_io(f->ext, b, 0);
	else { struct ffsio x = { b, 0, 0 }; e = ffs_blocks(f->key, ffs_data, &x) || x.pos != FD_ADF_SIZE; }
	done_io();
	return e;
}
static void ff_name(const u8 *b, void *arg, char *out)        /* FFS: a DOS path (C:Floppy writes it back) */
{
	struct fdfile *f = arg;
	static const char hfsdir[] = "Mac:Floppies/", dir[] = ":Floppies/";
	const char *p;
	int i = 0;
	(void)b;
	if (f->kind == FD_SRC_HFS) for (p = hfsdir; *p; ) out[i++] = *p++;
	else { for (p = ffs_dev; *p; ) out[i++] = *p++; for (p = dir; *p; ) out[i++] = *p++; }
	for (p = f->name; *p && i < FD_NAME_LEN - 1; ) out[i++] = *p++;
	out[i] = 0;
}
int fdf_load(int u, int i, int wp)
{
	if (i < 0 || i >= nff) return -1;
	return fd_insert_from(u, ff_fill, ff_name, &ff[i], wp, ff[i].kind, i);
}

/* unit u's disk back into its file: HFS always, FFS while DOS does not run (exec LibList +378 has no
 * dos.library); the file is found again by its name, its blocks are written in place */
int fdf_writeback(int u)
{
	struct fdrive *f = &fd[u];
	const char *nm;
	int i, e = -1;
	if (!f->inserted || !f->modified || !f->adf || (f->src != FD_SRC_FFS && f->src != FD_SRC_HFS)) return 0;
	if (f->src == FD_SRC_FFS && ex(-276, 0, 0, SYSBASE_ + 378, (u32)"dos.library")) return 0;   /* FindName */
	for (nm = f->name; *nm && *nm != '/'; nm++) ;
	if (*nm) nm++;
	if (!nff) fdf_scan();
	for (i = 0; i < nff; i++) {
		int k;
		for (k = 0; ff[i].name[k] && ff[i].name[k] == nm[k]; k++) ;
		if (ff[i].name[k] || nm[k] || ff[i].kind != f->src) continue;
		if (f->src == FD_SRC_HFS) e = hfs_io(ff[i].ext, f->adf, 1);
		else if (ffs_dostype & 1) { struct ffsio x = { f->adf, 0, 1 }; e = ffs_blocks(ff[i].key, ffs_data, &x) || x.pos != FD_ADF_SIZE; }
		break;
	}
	done_io();
	if (!e) { f->modified = 0; fd_handoff_write(u); }
	puts_("[fd] DF"); dec_((u32)u); puts_(e ? ": not written back to " : ": written back to "); puts_(f->name); puts_("\n");
	return e;
}
