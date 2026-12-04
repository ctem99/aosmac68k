/* Filesystem handler for Mac and CD volumes: declarations shared by the volume layer (vfs.c), the
 * filesystem back ends (be_hfs.c on libhfs, be_hfsp.c on the NetBSD HFS+ code, be_iso.c), the AmigaDOS
 * packet side (handler.c) and the host test tool (host/fstool.c). */
#ifndef MACFS_H
#define MACFS_H

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef int s32;
typedef unsigned long long u64;

/* Results of the volume layer: 0 or an AmigaDOS error code (dos/dos.h) */
#define E_NOMEM      103   /* ERROR_NO_FREE_STORE */
#define E_INUSE      202   /* ERROR_OBJECT_IN_USE */
#define E_EXISTS     203   /* ERROR_OBJECT_EXISTS */
#define E_NODIR      204   /* ERROR_DIR_NOT_FOUND */
#define E_NOTFOUND   205   /* ERROR_OBJECT_NOT_FOUND */
#define E_TOOLARGE   207   /* ERROR_OBJECT_TOO_LARGE */
#define E_UNKNOWN    209   /* ERROR_ACTION_NOT_KNOWN */
#define E_BADNAME    210   /* ERROR_INVALID_COMPONENT_NAME */
#define E_BADLOCK    211   /* ERROR_INVALID_LOCK */
#define E_WRONGTYPE  212   /* ERROR_OBJECT_WRONG_TYPE */
#define E_WRPROT     214   /* ERROR_DISK_WRITE_PROTECTED */
#define E_NOTEMPTY   216   /* ERROR_DIRECTORY_NOT_EMPTY */
#define E_NOTMOUNTED 218   /* ERROR_DEVICE_NOT_MOUNTED */
#define E_SEEK       219   /* ERROR_SEEK_ERROR; also a block of the medium not read or written */
#define E_COMMENT    220   /* ERROR_COMMENT_TOO_BIG */
#define E_FULL       221   /* ERROR_DISK_FULL */
#define E_DELPROT    222   /* ERROR_DELETE_PROTECTED */
#define E_WRITEPROT  223   /* ERROR_WRITE_PROTECTED */
#define E_READPROT   224   /* ERROR_READ_PROTECTED */
#define E_NOTDOS     225   /* ERROR_NOT_A_DOS_DISK */
#define E_NODISK     226   /* ERROR_NO_DISK */
#define E_NOMORE     232   /* ERROR_NO_MORE_ENTRIES */
#define E_IO         E_SEEK

/* Protection bits (dos/dos.h FIBF_): set = denied for the low four */
#define P_DELETE 1
#define P_EXEC   2
#define P_WRITE  4
#define P_READ   8
#define P_ARCHIVE 16
#define P_PURE   32
#define P_SCRIPT 64

/* Mount options (the Control string of the mount entry, parse_opts) */
#define O_WRITE     0x01   /* WRITE: HFS volumes take writes (off by default) */
#define O_HFSFIRST  0x02   /* HFSFIRST: HFS and HFS+ are looked for before ISO 9660 (hybrid discs) */
#define O_LOWER     0x04   /* LOWER: plain ISO 9660 names in lower case */
#define O_NORR      0x08   /* NORR: Rock Ridge names not used */
#define O_NOJOLIET  0x10   /* NOJOLIET: Joliet names not used */

/* Block device: 512-byte blocks whatever the medium's own block size is */
struct bdev {
	u32 nblk;                       /* blocks on the medium */
	int writable;                   /* the device takes writes */
	void *priv;
	int (*rw)(struct bdev *d, int write, u32 blk, u32 n, void *buf);   /* 0 = done */
};

/* One object of a volume as a back end reports it */
struct ent {
	struct ent *next;               /* directory snapshots (vfs_list) */
	u32 id;                         /* unique in the volume: HFS and HFS+ catalog node ID, ISO 9660 record place */
	u32 size, rsize;                /* data fork and resource fork, bytes */
	u32 mtime;                      /* seconds since 1978-01-01, local time */
	u32 prot;                       /* P_ bits */
	u32 ftype, fcreator;            /* Mac file type and creator, 0 = none */
	u32 p1, p2;                     /* back end's own (ISO 9660: extent and its length) */
	u8 isdir, fork, hasmeta, pad;   /* fork: 1 = the entry is a resource fork; hasmeta: prot and comment come from the metadata file */
	char name[108];                 /* AmigaDOS name, ISO Latin-1 */
	char key[32];                   /* the name as the back end keeps it (HFS: Mac Roman) */
	char comment[80];
};

struct vol;

/* A known object: one per object and fork while a lock, an open file or a child refers to it */
struct node {
	struct node *next;
	struct node *parent;            /* 0 = the root directory; counted in the parent's refs */
	struct vol *vol;
	u32 id, p1, p2;
	s32 refs;
	s32 shared, excl;               /* locks and open files of the packet side */
	u8 isdir, fork, gone, pad;      /* gone: the object was deleted or its volume left the drive */
	char name[108];
	char key[32];
};

struct fsops {
	const char *name;
	int  (*mount)(struct vol *v, struct ent *root);
	void (*unmount)(struct vol *v);
	int  (*lookup)(struct vol *v, struct node *dir, const char *name, struct ent *e);
	int  (*list)(struct vol *v, struct node *dir, int (*add)(void *ctx, const struct ent *e), void *ctx);
	int  (*stat)(struct vol *v, struct node *n, struct ent *e);
	int  (*open)(struct vol *v, struct node *n, void **fh);
	void (*close)(struct vol *v, struct node *n, void *fh);
	s32  (*read)(struct vol *v, struct node *n, void *fh, u32 pos, void *buf, u32 len, int *err);
	s32  (*write)(struct vol *v, struct node *n, void *fh, u32 pos, const void *buf, u32 len, int *err);
	int  (*setsize)(struct vol *v, struct node *n, void *fh, u32 size);
	int  (*create)(struct vol *v, struct node *dir, const char *name, int isdir, struct ent *e);
	int  (*remove)(struct vol *v, struct node *dir, const struct ent *e);
	int  (*rename)(struct vol *v, struct node *dir, const struct ent *e, struct node *ndir, const char *nname, struct ent *ne);
	int  (*setdate)(struct vol *v, struct node *dir, const struct ent *e, u32 mtime);
	int  (*settype)(struct vol *v, struct node *dir, const struct ent *e, u32 ftype, u32 fcreator);
	int  (*flush)(struct vol *v);
	int  (*info)(struct vol *v, u32 *total, u32 *used, u32 *bsize);
	int  (*relabel)(struct vol *v, const char *name);
	int lossy;                      /* names can lose characters on their way to ISO Latin-1: a name not found
	                                 * by lookup is searched for in the directory's list */
};

/* UAE metadata file of a directory (WinUAE fsdb.cpp): 600-byte records */
#define FSDB_NAME "_UAEFSDB.___"
#define FSDB_REC  600
struct fsrec {
	struct fsrec *next;
	u32 mode;
	char aname[108];                /* AmigaDOS name */
	char nname[108];                /* name in the directory */
	char comment[80];
};
struct fsdb {
	u32 dirid;
	u8 loaded, pad[3];
	struct fsrec *recs;
};
#define NFSDB 4

#define CH_SHIFT 15                 /* read cache of the read-only back ends: 32 KB chunks */
#define CH_SIZE  (1u << CH_SHIFT)
#define NCHUNK   8

struct vol {
	struct bdev *dev;
	const struct fsops *ops;
	void *fsdata;
	u32 opts;
	int part;                       /* PART=n: the n-th Apple_HFS partition of the map, 1 = first */
	u32 pstart, pcount;             /* the HFS or HFS+ volume found, 512-byte blocks */
	int rw;                         /* the mounted volume takes writes */
	int dirty;                      /* written since the last flush */
	s32 gmtoff;                     /* seconds to add to UTC for local time (HFS+ dates) */
	char name[32];                  /* volume name, ISO Latin-1 */
	u32 cdate;                      /* creation date, seconds since 1978-01-01 */
	struct node *nodes, *root;
	struct fsdb fsdb[NFSDB];
	int fsdb_next;
	struct { u32 chunk; u32 age; u8 *buf; } ch[NCHUNK];
	u32 ch_age;
};

struct ofile {
	struct node *n;
	void *fh;
	u32 pos;
	u8 write, changed, pad[2];
};

extern const struct fsops hfs_ops, hfsp_ops, iso_ops;

/* vfs.c */
int  vol_mount(struct vol *v);
void vol_unmount(struct vol *v);
int  vol_flush(struct vol *v);
int  vol_read(struct vol *v, u64 off, u32 len, void *buf);
struct node *node_get(struct vol *v, struct node *parent, const struct ent *e);
struct node *node_ref(struct node *n);
void node_put(struct node *n);
int  vfs_lookup(struct vol *v, struct node *from, const char *path, struct node **out);
int  vfs_parent(struct vol *v, struct node *from, const char *path, struct node **dir, char *leaf);
int  vfs_stat(struct node *n, struct ent *e);
int  vfs_list(struct node *dir, struct ent **list);
void vfs_freelist(struct ent *list);
int  vfs_open(struct node *n, int write, struct ofile **of);
int  vfs_create(struct node *dir, const char *leaf, struct node **out);
s32  vfs_read(struct ofile *f, void *buf, u32 len, int *err);
s32  vfs_write(struct ofile *f, const void *buf, u32 len, int *err);
int  vfs_size(struct ofile *f, u32 *size);
int  vfs_setsize(struct ofile *f, u32 size);
void vfs_close(struct ofile *f);
int  vfs_mkdir(struct node *dir, const char *leaf, struct node **out);
int  vfs_delete(struct node *dir, const char *leaf);
int  vfs_rename(struct node *dir, const char *leaf, struct node *ndir, const char *nleaf);
int  vfs_setprot(struct node *dir, const char *leaf, u32 prot);
int  vfs_setcomment(struct node *dir, const char *leaf, const char *comment);
int  vfs_setdate(struct node *dir, const char *leaf, u32 mtime);
int  vfs_info(struct vol *v, u32 *total, u32 *used, u32 *bsize);
int  vfs_relabel(struct vol *v, const char *name);
int  vfs_path(struct node *n, char *buf, int len);
u32  parse_opts(const char *s, int *part);

/* charset.c */
extern const u8 mac_to_latin[128];
int  latin_to_mac(const char *s, char *out, int max);      /* 0 = every character has a Mac Roman code */
void mac_name_to_latin(const u8 *s, int n, char *out, int max);
int  uni_to_latin(u32 c);                                  /* -1 = no ISO Latin-1 character */
int  uni_name_to_latin(const u16 *s, int n, char *out, int max);
int  latin_to_uni_decomposed(const char *s, u16 *out, int max);
int  ci_eq(const char *a, const char *b);
int  ci_upper(int c);

/* the host or AmigaOS side */
u32  sys_time(void);                                       /* seconds since 1978-01-01, local time */
void sys_log(const char *s);
void sys_lognum(const char *s, u32 v);
#endif
