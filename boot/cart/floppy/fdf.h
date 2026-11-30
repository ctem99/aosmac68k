/* Files on the boot partitions before DOS runs (adffile.c), for the cartridge and the Early Startup
 * Control's file picker (cart/bootmenu/bootmenu.c): AmigaDOS (OFS or FFS) on the boot partition,
 * HFS on the Mac's boot partition. Plain C types: both sides include it. The list memory is the
 * caller's. */
#ifndef FDF_H
#define FDF_H
struct fdfile {
	char name[32];                 /* the file's name (at most 31 characters: longer names are left out) */
	char dir[24];                  /* the drawer it is in ("" = the root), cut to 23 characters */
	unsigned char  kind, pad;      /* 3 AmigaDOS (FD_SRC_FFS), 4 HFS (FD_SRC_HFS) */
	unsigned short pad2;
	unsigned int   key, size;      /* AmigaDOS: file header block; HFS: parent directory ID; size in bytes */
	unsigned short ext[6];         /* HFS: the data fork's extents (start, count in allocation blocks) */
};
enum { FDF_DONE, FDF_STOP_TIME, FDF_STOP_READS, FDF_STOP_FULL };
#define FDF_READS 50000            /* block reads of one search */
#define FDF_SECS  10               /* seconds of one search */
/* the files that pass test: on the whole partitions (path 0) or in the drawer path (names with "/"
 * between, from the root; "" = the root; sub: with its subdrawers); at most max in list, FDF_SECS
 * and FDF_READS; progress(found) every 32 block reads; number found */
int  fdf_search(const char *path, int sub, int (*test)(const char *name, int n, unsigned int size),
                struct fdfile *list, int max, void (*progress)(int found));
int  fdf_stopped(void);                                  /* why the last search ended: FDF_* */
const char *fdf_volume(const struct fdfile *f);          /* "DH0:" (the boot partition's name) or "Mac:" */
/* the blocks of file f in file order (partition-relative 512-byte blocks) to fn(index, block), with
 * the partition's macscsi.device unit and first block, for block I/O on the file in place; AmigaDOS
 * FFS and HFS files (OFS data blocks carry headers); 0 = done */
int  fdf_blocks(const struct fdfile *f, int (*fn)(unsigned int i, unsigned int blk, void *arg), void *arg,
                int *unit, unsigned int *start);
int  fdf_load(int u, const struct fdfile *f, int wp);   /* an ADF file (901120 bytes) into drive u; 0 = done */
int  fdf_writeback(int u);                               /* drive u's modified disk back into its file */
#endif
