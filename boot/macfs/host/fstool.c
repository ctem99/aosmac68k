/* fstool: the filesystem handler's volume layer and back ends on a disk image of the host, for tests.
 *   fstool <image> [-o <options>] tree [<path>]          every object below <path>: type, CRC-32, size,
 *                                                         protection bits, date, path, comment
 *   fstool <image> [-o <options>] cat <path>             a file's content on stdout
 *   fstool <image> -o WRITE stress <dir> <seed> <ops> [<bytes>]   random operations in the new directory
 *                                                         <dir> (stress.h); exit 1 on a mismatch
 *   fstool <image> [-o <options>] check <dir>            the objects of <dir> against its file "manifest"
 *   fstool <image> -o WRITE script                       operations from stdin, one per line: mkdir, put
 *                                                         <path> <host file>, rename, delete, protect <path>
 *                                                         <hex>, comment <path> <text>, date <path> <secs>
 * <options>: the handler's mount options (macfs.h O_). Results are AmigaDOS error codes. */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>
#include "macfs.h"

static int fd, trace;
#define TR(...) do { if (trace) fprintf(stderr, __VA_ARGS__); } while (0)

static int host_rw(struct bdev *d, int write, u32 blk, u32 n, void *buf)
{
	ssize_t r = write ? pwrite(fd, buf, (size_t)n << 9, (off_t)blk << 9) : pread(fd, buf, (size_t)n << 9, (off_t)blk << 9);
	(void)d;
	return r != (ssize_t)((size_t)n << 9);
}

u32 sys_time(void) { return (u32)(time(0) - 252460800); }
void sys_log(const char *s) { fprintf(stderr, "[fs] %s\n", s); }
void sys_lognum(const char *s, u32 v) { fprintf(stderr, "[fs] %s %u\n", s, v); }

static struct vol V;
static struct bdev B;
static char base[256];

static const char *full(const char *rel)
{
	static char p[4][600];
	static int k;
	char *b = p[k++ & 3];
	snprintf(b, 600, "%s%s%s", base, *base && *rel ? "/" : "", rel);
	return b;
}

/* ---- stress.h on the volume layer ---- */
#define NH 16
static struct ofile *hnd[NH];
struct xstat;
#include "stress.h"

static int newh(struct ofile *f) { int i; for (i = 0; i < NH; i++) if (!hnd[i]) { hnd[i] = f; return i; } vfs_close(f); return -E_NOMEM; }

static int x_create(const char *path)
{
	struct node *dir, *n;
	struct ofile *f;
	char leaf[108];
	int err;
	TR("create %s\n", path);
	if ((err = vfs_parent(&V, 0, full(path), &dir, leaf))) return -err;
	err = vfs_create(dir, leaf, &n);
	node_put(dir);
	if (err) return -err;
	err = vfs_open(n, 1, &f);
	node_put(n);
	return err ? -err : newh(f);
}

static int x_open(const char *path, int rw)
{
	struct node *n;
	struct ofile *f;
	int err;
	TR("open %s %d\n", path, rw);
	if ((err = vfs_lookup(&V, 0, full(path), &n))) return -err;
	err = vfs_open(n, rw, &f);
	node_put(n);
	return err ? -err : newh(f);
}

static s32 x_read(int h, void *buf, s32 n) { int err; return vfs_read(hnd[h], buf, (u32)n, &err); }
static s32 x_write(int h, const void *buf, s32 n) { int err; s32 r = vfs_write(hnd[h], buf, (u32)n, &err); TR("  write %d at %u: %d (error %d)\n", n, hnd[h]->pos - (r > 0 ? r : 0), r, err); return r; }

static int x_seek(int h, s32 pos)
{
	u32 size;
	int err;
	if ((err = vfs_size(hnd[h], &size))) return err;
	if (pos < 0) pos = (s32)size;
	if ((u32)pos > size) return E_SEEK;
	hnd[h]->pos = (u32)pos;
	return 0;
}

static int x_setsize(int h, u32 size) { int err = vfs_setsize(hnd[h], size); TR("  setsize %u: %d\n", size, err); return err; }
static void x_close(int h) { vfs_close(hnd[h]); hnd[h] = 0; }

static int x_mkdir(const char *path)
{
	struct node *dir, *n;
	char leaf[108];
	int err;
	if ((err = vfs_parent(&V, 0, full(path), &dir, leaf))) return err;
	if (!(err = vfs_mkdir(dir, leaf, &n))) node_put(n);
	TR("mkdir %s: %d\n", path, err);
	node_put(dir);
	return err;
}

static int x_delete(const char *path)
{
	struct node *dir;
	char leaf[108];
	int err;
	if ((err = vfs_parent(&V, 0, full(path), &dir, leaf))) return err;
	err = vfs_delete(dir, leaf);
	TR("delete %s: %d\n", path, err);
	node_put(dir);
	return err;
}

static int x_rename(const char *from, const char *to)
{
	struct node *d1, *d2;
	char l1[108], l2[108];
	int err;
	if ((err = vfs_parent(&V, 0, full(from), &d1, l1))) return err;
	if ((err = vfs_parent(&V, 0, full(to), &d2, l2))) { node_put(d1); return err; }
	err = vfs_rename(d1, l1, d2, l2);
	TR("rename %s -> %s: %d\n", from, to, err);
	node_put(d1); node_put(d2);
	return err;
}

static int x_attr(const char *path, int what, u32 v, const char *text)
{
	struct node *dir;
	char leaf[108];
	int err;
	if ((err = vfs_parent(&V, 0, full(path), &dir, leaf))) return err;
	err = what == 0 ? vfs_setprot(dir, leaf, v) : what == 1 ? vfs_setcomment(dir, leaf, text) : vfs_setdate(dir, leaf, v);
	TR("attr %d %s: %d\n", what, path, err);
	node_put(dir);
	return err;
}

static int x_protect(const char *path, u32 bits) { return x_attr(path, 0, bits, 0); }
static int x_comment(const char *path, const char *text) { return x_attr(path, 1, 0, text); }
static int x_setdate(const char *path, u32 secs) { return x_attr(path, 2, secs, 0); }

static void to_xstat(const struct ent *e, struct xstat *st)
{
	st->isdir = e->isdir; st->size = e->size; st->prot = e->prot; st->mtime = e->mtime;
	strcpy(st->comment, e->comment); strcpy(st->name, e->name);
}

static int x_stat(const char *path, struct xstat *st)
{
	struct node *n;
	struct ent e;
	int err;
	if ((err = vfs_lookup(&V, 0, full(path), &n))) return err;
	err = vfs_stat(n, &e);
	node_put(n);
	if (!err) to_xstat(&e, st);
	return err;
}

static int x_list(const char *path, int (*each)(void *ctx, const struct xstat *st), void *ctx)
{
	struct node *n;
	struct ent *list, *e;
	struct xstat st;
	int err;
	if ((err = vfs_lookup(&V, 0, full(path), &n))) return err;
	err = vfs_list(n, &list);
	node_put(n);
	if (err) return err;
	for (e = list; e; e = e->next) { to_xstat(e, &st); if (each(ctx, &st)) break; }
	vfs_freelist(list);
	return 0;
}

static void x_log(const char *text, const char *path, s32 a, s32 b) { printf("MISMATCH op %u: %s: %s (%d, %d)\n", st_ops, text, path, a, b); }
static void *x_alloc(u32 n) { return malloc(n); }
static void x_free(void *p) { free(p); }

/* ---- tree, cat, check ---- */

static u32 file_crc(struct node *n, u32 *len, FILE *out)
{
	struct ofile *f;
	static u8 buf[65536 + 3];
	u32 crc = 0, total = 0;
	s32 r;
	int err;
	if ((err = vfs_open(n, 0, &f))) { printf("Not opened: %s (error %d)\n", n->name, err); *len = 0xFFFFFFFF; return 0; }
	while ((r = vfs_read(f, buf, 1 + (total * 7 + 12345) % sizeof buf, &err)) > 0) {
		crc = st_crc(crc, buf, (u32)r); total += (u32)r;
		if (out) fwrite(buf, 1, (size_t)r, out);
	}
	if (r < 0) { printf("Not read: %s (error %d)\n", n->name, err); total = 0xFFFFFFFF; }
	vfs_close(f);
	*len = total;
	return crc;
}

static int tree(struct node *dir, const char *prefix)
{
	struct ent *list, *e;
	int err = vfs_list(dir, &list), bad = 0;
	if (err) { printf("Not listed: %s (error %d)\n", prefix, err); return 1; }
	for (e = list; e; e = e->next) {
		char path[1024];
		struct node *n;
		struct ent s;
		u32 crc = 0, len = 0;
		snprintf(path, sizeof path, "%s%s%s", prefix, *prefix ? "/" : "", e->name);
		if ((err = vfs_lookup(&V, dir, e->name, &n))) { printf("Not found: %s (error %d)\n", path, err); bad = 1; continue; }
		if ((err = vfs_stat(n, &s))) { printf("Not examined: %s (error %d)\n", path, err); bad = 1; }
		else if (s.size != e->size || s.isdir != e->isdir || s.prot != e->prot || strcmp(s.comment, e->comment) || s.mtime != e->mtime || strcmp(s.name, e->name)) {
			printf("Listed and examined differently: %s\n", path); bad = 1;
		}
		if (!e->isdir) { crc = file_crc(n, &len, 0); if (len != e->size) { printf("Wrong length read: %s (%u of %u)\n", path, len, e->size); bad = 1; } }
		printf("%c %08x %u %02x %u %s\t%s\n", e->isdir ? 'D' : 'F', crc, e->size, e->prot, e->mtime, path, e->comment);
		if (!e->isdir && e->rsize) {
			struct node *rn;
			char rname[120];
			snprintf(rname, sizeof rname, "%s.rsrc", e->name);
			if ((err = vfs_lookup(&V, dir, rname, &rn))) { printf("Not found: %s.rsrc (error %d)\n", path, err); bad = 1; }
			else { crc = file_crc(rn, &len, 0); printf("R %08x %u %02x %u %s.rsrc\t\n", crc, len, 0, e->mtime, path); if (len != e->rsize) bad = 1; node_put(rn); }
		}
		if (e->isdir) bad |= tree(n, path);
		node_put(n);
	}
	vfs_freelist(list);
	return bad;
}

static int check(const char *dirpath)
{
	char mpath[600], line[1024];
	struct node *n;
	struct ofile *f;
	char *text;
	u32 size, pos = 0, count = 0;
	int err, bad = 0;
	snprintf(mpath, sizeof mpath, "%s/manifest", dirpath);
	if ((err = vfs_lookup(&V, 0, mpath, &n)) || (err = vfs_open(n, 0, &f))) { printf("Not opened: %s (error %d)\n", mpath, err); return 1; }
	node_put(n);
	vfs_size(f, &size);
	text = malloc(size + 1);
	if (vfs_read(f, text, size, &err) != (s32)size) { printf("Not read: %s\n", mpath); return 1; }
	text[size] = 0;
	vfs_close(f);
	while (pos < size) {
		char type, path[600], *tab, *nl = strchr(text + pos, '\n');
		unsigned crc, len, prot, mtime;
		int used = 0;
		struct ent e;
		if (!nl) break;
		*nl = 0;
		strcpy(line, text + pos);
		pos = (u32)(nl - text) + 1;
		if (sscanf(line, "%c %x %u %x %u %n", &type, &crc, &len, &prot, &mtime, &used) < 5) { printf("Manifest line not understood: %s\n", line); bad = 1; continue; }
		tab = strchr(line + used, '\t');
		if (!tab) { bad = 1; continue; }
		*tab = 0;
		snprintf(path, sizeof path, "%s/%s", dirpath, line + used);
		count++;
		if ((err = vfs_lookup(&V, 0, path, &n))) { printf("Not found: %s (error %d)\n", path, err); bad = 1; continue; }
		vfs_stat(n, &e);
		if (e.isdir != (type == 'D')) { printf("Wrong type: %s\n", path); bad = 1; }
		if (e.prot != prot) { printf("Wrong protection bits: %s (%x, manifest %x)\n", path, e.prot, prot); bad = 1; }
		if (strcmp(e.comment, tab + 1)) { printf("Wrong comment: %s\n", path); bad = 1; }
		if (mtime && e.mtime != mtime) { printf("Wrong date: %s (%u, manifest %u)\n", path, e.mtime, mtime); bad = 1; }
		if (type == 'F') {
			u32 l, c;
			if (e.prot & P_READ) { struct node *d; char leaf[108]; vfs_parent(&V, 0, path, &d, leaf); /* read-protected: content not compared */ node_put(d); }
			else { c = file_crc(n, &l, 0); if (l != len || c != crc) { printf("Wrong content: %s (%u bytes crc %08x, manifest %u %08x)\n", path, l, c, len, crc); bad = 1; } }
		}
		node_put(n);
	}
	printf("%u manifest entries checked: %s\n", count, bad ? "MISMATCH" : "all equal");
	return bad;
}

static int script(void)
{
	char line[2048], cmd[32], a[600], b[1200];
	int bad = 0;
	while (fgets(line, sizeof line, stdin)) {
		int err = 0, n;
		a[0] = b[0] = 0;
		line[strcspn(line, "\n")] = 0;
		n = sscanf(line, "%31s %599[^\t]\t%1199[^\n]", cmd, a, b);
		if (n < 2) continue;
		if (!strcmp(cmd, "mkdir")) err = x_mkdir(a);
		else if (!strcmp(cmd, "delete")) err = x_delete(a);
		else if (!strcmp(cmd, "rename")) err = x_rename(a, b);
		else if (!strcmp(cmd, "protect")) err = x_protect(a, (u32)strtoul(b, 0, 16));
		else if (!strcmp(cmd, "comment")) err = x_comment(a, b);
		else if (!strcmp(cmd, "date")) err = x_setdate(a, (u32)strtoul(b, 0, 10));
		else if (!strcmp(cmd, "put")) {
			FILE *in = fopen(b, "rb");
			int h;
			if (!in) { printf("Not opened: %s\n", b); bad = 1; continue; }
			h = x_create(a);
			if (h < 0) err = -h;
			else {
				static char buf[32768];
				size_t r;
				while ((r = fread(buf, 1, sizeof buf, in)) > 0) if (x_write(h, buf, (s32)r) != (s32)r) { err = E_FULL; break; }
				x_close(h);
			}
			fclose(in);
		} else { printf("Not understood: %s\n", line); bad = 1; continue; }
		printf("%s %s: %d\n", cmd, a, err);
	}
	return bad;
}

int main(int argc, char **argv)
{
	const char *opts = "";
	struct stat sb;
	int i = 2, err, rc = 0;
	if (argc < 3) { fprintf(stderr, "usage: fstool <image> [-o <options>] tree|cat|stress|check|script ...\n"); return 2; }
	if (!strcmp(argv[i], "-o") && i + 1 < argc) { opts = argv[i + 1]; i += 2; }
	V.opts = parse_opts(opts, &V.part);
	trace = getenv("FSTRACE") != 0;
	if (trace) setvbuf(stdout, 0, _IONBF, 0);
	fd = open(argv[1], (V.opts & O_WRITE) ? O_RDWR : O_RDONLY);
	if (fd < 0 || fstat(fd, &sb)) { fprintf(stderr, "Not opened: %s\n", argv[1]); return 2; }
	B.nblk = (u32)(sb.st_size >> 9); B.writable = (V.opts & O_WRITE) != 0; B.rw = host_rw;
	V.dev = &B;
	if ((err = vol_mount(&V))) { fprintf(stderr, "Not mounted: %s (error %d)\n", argv[1], err); return 2; }
	fprintf(stderr, "volume \"%s\" (%s%s)\n", V.name, V.ops->name, V.rw ? ", writable" : "");
	if (i >= argc) rc = 2;
	else if (!strcmp(argv[i], "tree")) {
		struct node *n;
		const char *p = i + 1 < argc ? argv[i + 1] : "";
		if ((err = vfs_lookup(&V, 0, p, &n))) { printf("Not found: %s (error %d)\n", p, err); rc = 1; }
		else { rc = tree(n, p); node_put(n); }
	} else if (!strcmp(argv[i], "cat") && i + 1 < argc) {
		struct node *n;
		u32 len;
		if ((err = vfs_lookup(&V, 0, argv[i + 1], &n))) { fprintf(stderr, "Not found: %s (error %d)\n", argv[i + 1], err); rc = 1; }
		else { file_crc(n, &len, stdout); node_put(n); }
	} else if (!strcmp(argv[i], "stress") && i + 3 < argc) {
		u32 errs;
		strcpy(base, "");
		if ((err = x_mkdir(argv[i + 1]))) { printf("Not made: %s (error %d)\n", argv[i + 1], err); rc = 1; }
		else {
			strcpy(base, argv[i + 1]);
			if (i + 4 < argc) st_budget = (u32)strtoul(argv[i + 4], 0, 10);
			errs = st_run((u32)strtoul(argv[i + 2], 0, 10), (u32)strtoul(argv[i + 3], 0, 10));
			printf("stress: %u operations, %u mismatches, %u files, %u directories, %u bytes, %u full\n", st_ops + 1, errs, st_count(0), st_count(1), st_bytes, st_full);
			rc = errs != 0;
		}
	} else if (!strcmp(argv[i], "check") && i + 1 < argc) rc = check(argv[i + 1]);
	else if (!strcmp(argv[i], "script")) rc = script();
	else rc = 2;
	vol_unmount(&V);
	if (V.nodes) { fprintf(stderr, "nodes left after the unmount\n"); rc = 1; }
	close(fd);
	return rc;
}
