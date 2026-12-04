/* Random operation test of a writable volume, shared by the AmigaOS test program (bench/fstest.c, through
 * dos.library) and the host test tool (host/fstool.c, through the volume layer). The includer provides the
 * x_ functions (paths relative to the test directory, results 0 or an AmigaDOS error code) and x_log.
 *
 * A model of the test directory is kept in memory: every object with its name, content, protection bits,
 * comment and, once set, date. Each operation's result is compared with the model's prediction; files are
 * read back and compared. At the end every object is verified and the file "manifest" is written: one line
 * per object, "F|D crc32 size protection date path TAB comment". */
struct xstat { int isdir; u32 size, prot, mtime; char comment[80]; char name[108]; };

static int  x_create(const char *path);                   /* new file: handle >= 0, or -(error code) */
static int  x_open(const char *path, int rw);             /* existing file */
static s32  x_read(int h, void *buf, s32 n);
static s32  x_write(int h, const void *buf, s32 n);
static int  x_seek(int h, s32 pos);                       /* from the start; -1 = to the end */
static int  x_setsize(int h, u32 size);
static void x_close(int h);
static int  x_mkdir(const char *path);
static int  x_delete(const char *path);
static int  x_rename(const char *from, const char *to);
static int  x_protect(const char *path, u32 bits);
static int  x_comment(const char *path, const char *text);
static int  x_setdate(const char *path, u32 secs);
static int  x_stat(const char *path, struct xstat *st);
static int  x_list(const char *path, int (*each)(void *ctx, const struct xstat *st), void *ctx);
static void x_log(const char *text, const char *path, s32 a, s32 b);
static void *x_alloc(u32 n);
static void x_free(void *p);

#define ST_MAXOBJ 300
#define ST_MAXDIR 30
#define ST_MAXBYTES (st_budget)
struct st_obj { u8 used, isdir; short parent; char name[32]; u32 size; u8 *data; u32 prot; char comment[80]; u32 mtime; };
static struct st_obj st_o[ST_MAXOBJ];
static u32 st_rng, st_errors, st_ops, st_bytes, st_budget = 6000000, st_full;

static u32 st_rnd(void) { st_rng ^= st_rng << 13; st_rng ^= st_rng >> 17; st_rng ^= st_rng << 5; return st_rng; }
static u32 st_n(u32 n) { return n ? (st_rnd() >> 4) % n : 0; }

static u32 st_crc(u32 crc, const u8 *p, u32 n)
{
	int k;
	crc = ~crc;
	while (n--) { crc ^= *p++; for (k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320 & (0 - (crc & 1))); }
	return ~crc;
}

static int st_up(int c)
{
	c &= 0xFF;
	if ((c >= 'a' && c <= 'z') || (c >= 0xE0 && c <= 0xFE && c != 0xF7)) return c - 32;
	return c;
}

static int st_same(const char *a, const char *b)
{
	for (;; a++, b++) { if (st_up(*a) != st_up(*b)) return 0; if (!*a) return 1; }
}

static int st_len(const char *s) { int n = 0; while (s[n]) n++; return n; }
static void st_cpy(char *d, const char *s) { while ((*d++ = *s++)) ; }

static void st_path(int i, char *buf)
{
	char tmp[256];
	int pos = 255, l;
	tmp[pos] = 0;
	for (; i > 0; i = st_o[i].parent) {
		l = st_len(st_o[i].name);
		pos -= l;
		{ int k; for (k = 0; k < l; k++) tmp[pos + k] = st_o[i].name[k]; }
		if (st_o[i].parent > 0) tmp[--pos] = '/';
	}
	st_cpy(buf, tmp + pos);
}

static void st_join(int dir, const char *name, char *buf)
{
	st_path(dir, buf);
	if (*buf) { int l = st_len(buf); buf[l] = '/'; st_cpy(buf + l + 1, name); }
	else st_cpy(buf, name);
}

static void st_fail(const char *what, const char *path, s32 got, s32 want)
{
	st_errors++;
	x_log(what, path, got, want);
}

static int st_find(int dir, const char *name)
{
	int i;
	for (i = 1; i < ST_MAXOBJ; i++) if (st_o[i].used && st_o[i].parent == dir && st_same(st_o[i].name, name)) return i;
	return 0;
}

static int st_free_slot(void)
{
	int i;
	for (i = 1; i < ST_MAXOBJ; i++) if (!st_o[i].used) return i;
	return 0;
}

static int st_count(int dirs)
{
	int i, n = 0;
	for (i = 1; i < ST_MAXOBJ; i++) if (st_o[i].used && st_o[i].isdir == dirs) n++;
	return n;
}

static int st_pick(int dirs, int root_too)
{
	int i, n = st_count(dirs) + (root_too ? 1 : 0), k;
	if (!n) return -1;
	k = (int)st_n((u32)n);
	if (root_too && k == 0) return 0;
	if (root_too) k--;
	for (i = 1; i < ST_MAXOBJ; i++) if (st_o[i].used && st_o[i].isdir == dirs && k-- == 0) return i;
	return -1;
}

static int st_depth(int i) { int d = 0; for (; i > 0; i = st_o[i].parent) d++; return d; }
static int st_inside(int i, int dir) { for (; i > 0; i = st_o[i].parent) if (i == dir) return 1; return i == dir; }
static int st_has_children(int dir) { int i; for (i = 1; i < ST_MAXOBJ; i++) if (st_o[i].used && st_o[i].parent == dir) return 1; return 0; }
static void st_touch(int dir) { if (dir > 0) st_o[dir].mtime = 0; }

static void st_name(char *name)
{
	static const char pool[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 ._-+!$&=@^{}\xE9\xC9\xE4\xC4\xDF\xF1\xD1\xE7\xE5\xFC\xDC";
	int len = 1 + (int)(st_n(5) == 0 ? st_n(31) : st_n(12)), i;
	for (i = 0; i < len; i++) name[i] = pool[st_n(sizeof pool - 1)];
	if (name[0] == ' ') name[0] = 'x';
	if (name[len - 1] == ' ' || name[len - 1] == '.') name[len - 1] = 'y';
	name[len] = 0;
	if (st_same(name, "manifest")) name[0] = 'n';
}

static void st_fill(u8 *p, u32 n)
{
	u32 i, w = 0;
	for (i = 0; i < n; i++) { if (!(i & 3)) w = st_rnd(); p[i] = (u8)(w >> (8 * (i & 3))); }
}

/* New content. The directory's date is unknown from here on as well: the change can make or remove the
 * directory's metadata file, and the volume dates the directory then. */
static void st_setdata(int i, u8 *data, u32 size)
{
	st_touch(st_o[i].parent);
	st_bytes -= st_o[i].size;
	if (st_o[i].data) x_free(st_o[i].data);
	st_o[i].data = data; st_o[i].size = size;
	st_bytes += size;
	st_o[i].mtime = 0;
}

/* The file's real size after a write that ended early: accepted when the volume is full, and the model
 * follows it */
static u32 st_resync(int i, const char *path, u32 oldsize, u32 want)
{
	struct xstat st;
	st_full++;
	st_o[i].mtime = 0;
	st_touch(st_o[i].parent);
	if (x_stat(path, &st)) { st_fail("not examined after a short write", path, 0, 0); return oldsize; }
	if (st.size > want) { st_fail("larger than written", path, (s32)st.size, (s32)want); return want; }
	(void)i;
	return st.size;
}

static void st_verify(int i)
{
	char path[256];
	struct xstat st;
	int err, h;
	st_path(i, path);
	if ((err = x_stat(path, &st))) { st_fail("not examined", path, err, 0); return; }
	if (st.isdir != st_o[i].isdir) st_fail("wrong type", path, st.isdir, st_o[i].isdir);
	if (!st_o[i].isdir && st.size != st_o[i].size) st_fail("wrong size", path, (s32)st.size, (s32)st_o[i].size);
	if (st.prot != st_o[i].prot) st_fail("wrong protection bits", path, (s32)st.prot, (s32)st_o[i].prot);
	if (!st_same(st.comment, st_o[i].comment) || st_len(st.comment) != st_len(st_o[i].comment)) st_fail("wrong comment", path, 0, 0);
	if (st_o[i].mtime && st.mtime != st_o[i].mtime) st_fail("wrong date", path, (s32)st.mtime, (s32)st_o[i].mtime);
	{ const char *a = st.name, *b = st_o[i].name; while (*a && *a == *b) a++, b++; if (*a || *b) st_fail("wrong name", path, 0, 0); }
	if (st_o[i].isdir) return;
	h = x_open(path, 0);
	if (st_o[i].prot & 8) { if (h >= 0) { st_fail("opened though read-protected", path, 0, 0); x_close(h); } return; }
	if (h < 0) { st_fail("not opened", path, -h, 0); return; }
	{
		u32 size = st_o[i].size, pos = 0;
		u8 *buf = x_alloc(size + 16);
		if (buf) {
			while (pos < size + 16) {
				u32 k = st_n(3) ? size + 16 - pos : 1 + st_n(5000);
				s32 r;
				if (k > size + 16 - pos) k = size + 16 - pos;
				r = x_read(h, buf + pos, (s32)k);
				if (r <= 0) break;
				pos += (u32)r;
			}
			if (pos != size) st_fail("wrong length read", path, (s32)pos, (s32)size);
			else { u32 k; for (k = 0; k < size; k++) if (buf[k] != st_o[i].data[k]) { st_fail("wrong content at", path, (s32)k, (s32)size); break; } }
			x_free(buf);
		}
	}
	x_close(h);
}

struct st_lc { int dir, n; };
static int st_list_each(void *ctx, const struct xstat *st)
{
	struct st_lc *c = ctx;
	char path[256];
	int i = st_find(c->dir, st->name);
	if (st_same(st->name, "manifest") && c->dir == 0) return 0;
	c->n++;
	if (!i) { st_join(c->dir, st->name, path); st_fail("listed but not in the model", path, 0, 0); return 0; }
	if (st->isdir != st_o[i].isdir) { st_path(i, path); st_fail("listed with the wrong type", path, 0, 0); }
	if (!st->isdir && st->size != st_o[i].size) { st_path(i, path); st_fail("listed with the wrong size", path, (s32)st->size, (s32)st_o[i].size); }
	if (st->prot != st_o[i].prot) { st_path(i, path); st_fail("listed with the wrong protection bits", path, (s32)st->prot, (s32)st_o[i].prot); }
	return 0;
}

static void st_check_dir(int dir)
{
	struct st_lc c;
	char path[256];
	int i, n = 0, err;
	c.dir = dir; c.n = 0;
	st_path(dir, path);
	if ((err = x_list(path, st_list_each, &c))) { st_fail("not listed", path, err, 0); return; }
	for (i = 1; i < ST_MAXOBJ; i++) if (st_o[i].used && st_o[i].parent == dir) n++;
	if (n != c.n) st_fail("wrong number of entries", path, c.n, n);
}

/* Writes n bytes at the handle's position in pieces of random size; returns the bytes written */
static u32 st_put(int h, const u8 *p, u32 n)
{
	u32 done = 0;
	while (done < n) {
		u32 k = st_n(4) ? n - done : 1 + st_n(40000);
		s32 r;
		if (k > n - done) k = n - done;
		r = x_write(h, p + done, (s32)k);
		if (r <= 0) break;
		done += (u32)r;
		if ((u32)r < k) break;
	}
	return done;
}

static void st_op_create(void)
{
	char name[32], path[256];
	int dir = st_pick(1, 1), i, h, isnew;
	u32 size = st_n(20) == 0 ? 0 : st_n(8) == 0 ? st_n(300000) : st_n(20000), done;
	u8 *data;
	st_name(name);
	if (st_n(8) == 0 && (i = st_pick(0, 0)) > 0) { dir = st_o[i].parent; st_cpy(name, st_o[i].name); }
	i = st_find(dir, name);
	st_join(dir, name, path);
	isnew = !i;
	if (!i && !(i = st_free_slot())) return;
	if (!(data = x_alloc(size + 1))) return;
	st_fill(data, size);
	h = x_create(path);
	if (!isnew && (st_o[i].isdir || (st_o[i].prot & 5))) {
		if (h >= 0) { st_fail("made over a directory or a protected file", path, 0, 0); x_close(h); }
		x_free(data);
		return;
	}
	if (h < 0) {
		if (-h != 221 && -h != 103) st_fail("not made", path, -h, 0); else st_full++;
		st_touch(dir);
		x_free(data);
		return;
	}
	done = st_put(h, data, size);
	x_close(h);
	if (isnew) { st_o[i].used = 1; st_o[i].isdir = 0; st_o[i].parent = (short)dir; st_cpy(st_o[i].name, name); st_o[i].size = 0; st_o[i].data = 0; st_touch(dir); }
	st_o[i].prot = 0; st_o[i].comment[0] = 0;
	if (done != size) done = st_resync(i, path, 0, done);
	st_setdata(i, data, done);
}

static void st_op_modify(void)
{
	char path[256];
	int i = st_pick(0, 0), h, kind = (int)st_n(3);
	u32 old, pos, n, done, nsize;
	u8 *data;
	if (i < 0) return;
	st_path(i, path);
	old = st_o[i].size;
	h = x_open(path, 1);
	if (st_o[i].prot & 12) { if (h >= 0) { st_fail("opened for writing though protected", path, 0, 0); x_close(h); } return; }
	if (h < 0) { st_fail("not opened for writing", path, -h, 0); return; }
	if (kind == 2) {                                   /* new size */
		int err;
		nsize = st_n(2) ? st_n(old + 1) : old + st_n(50000);
		err = x_setsize(h, nsize);
		x_close(h);
		if (err) {
			if (err != 221) st_fail("size not set", path, err, (s32)nsize);
			nsize = st_resync(i, path, old, nsize > old ? nsize : old);
			if (nsize != old) st_fail("size changed by a failed change", path, (s32)nsize, (s32)old);
			return;
		}
		if (!(data = x_alloc(nsize + 1))) return;
		for (n = 0; n < nsize; n++) data[n] = n < old ? st_o[i].data[n] : 0;
		st_setdata(i, data, nsize);
		st_o[i].prot &= ~16u;                              /* a changed file loses its archive bit */
		return;
	}
	pos = kind == 0 ? old : st_n(old + 1);             /* append, or write inside */
	n = st_n(6) == 0 ? st_n(200000) : st_n(8000);
	nsize = pos + n > old ? pos + n : old;
	if (!(data = x_alloc(nsize + 1))) { x_close(h); return; }
	for (done = 0; done < old; done++) data[done] = st_o[i].data[done];
	st_fill(data + pos, n);
	if (x_seek(h, kind == 0 ? -1 : (s32)pos)) st_fail("not positioned", path, (s32)pos, 0);
	done = st_put(h, data + pos, n);
	x_close(h);
	if (done != n) {
		u32 real = st_resync(i, path, old, nsize);
		if (real < old || real < pos + done) st_fail("shorter than written", path, (s32)real, (s32)(pos + done));
		nsize = real;
	}
	st_setdata(i, data, nsize);
	if (done) st_o[i].prot &= ~16u;
}

static void st_op_rename(void)
{
	char from[256], to[256], name[32];
	int i = st_pick((int)(st_n(4) == 0), 0), dir, t, err, bad = 0;
	if (i < 0) return;
	dir = st_n(3) == 0 ? st_pick(1, 1) : st_o[i].parent;
	st_name(name);
	if (st_n(6) == 0) { int k; st_cpy(name, st_o[i].name); for (k = 0; name[k]; k++) if (st_n(2)) name[k] = (char)(st_up(name[k]) == (u8)name[k] ? name[k] : st_up(name[k])); }
	t = st_find(dir, name);
	if (t && t != i) bad = 1;
	if (st_o[i].isdir && st_inside(dir, i)) bad = 1;
	if (st_o[i].isdir && dir != st_o[i].parent && st_depth(dir) > 5) return;
	st_path(i, from);
	st_join(dir, name, to);
	err = x_rename(from, to);
	if (bad) { if (!err) st_fail("renamed onto an object or into itself", from, 0, 0); return; }
	if (err) { if (err != 221) st_fail("not renamed", from, err, 0); else st_full++; st_touch(st_o[i].parent); st_touch(dir); return; }
	st_touch(st_o[i].parent); st_touch(dir);
	st_o[i].parent = (short)dir;
	st_cpy(st_o[i].name, name);
}

static void st_op_delete(void)
{
	char path[256];
	int i = st_pick((int)(st_n(5) == 0), 0), err, bad;
	if (i < 0) return;
	st_path(i, path);
	bad = (st_o[i].prot & 1) || (st_o[i].isdir && st_has_children(i));
	err = x_delete(path);
	if (bad) { if (!err) st_fail("deleted though protected or not empty", path, 0, 0); return; }
	if (err) { st_fail("not deleted", path, err, 0); return; }
	st_touch(st_o[i].parent);
	st_setdata(i, 0, 0);
	st_o[i].used = 0;
}

static void st_op_mkdir(void)
{
	char name[32], path[256];
	int dir = st_pick(1, 1), i, err;
	if (st_count(1) >= ST_MAXDIR || st_depth(dir) > 4) return;
	st_name(name);
	st_join(dir, name, path);
	i = st_find(dir, name);
	err = x_mkdir(path);
	if (i) { if (!err) st_fail("directory made over an object", path, 0, 0); return; }
	if (err) { if (err != 221) st_fail("directory not made", path, err, 0); else st_full++; st_touch(dir); return; }
	if (!(i = st_free_slot())) { x_delete(path); return; }
	st_o[i].used = 1; st_o[i].isdir = 1; st_o[i].parent = (short)dir; st_cpy(st_o[i].name, name);
	st_o[i].size = 0; st_o[i].data = 0; st_o[i].prot = 0; st_o[i].comment[0] = 0; st_o[i].mtime = 0;
	st_touch(dir);
}

static void st_op_attr(void)
{
	char path[256];
	int i = st_pick((int)(st_n(5) == 0), 0), kind = (int)st_n(3), err;
	if (i < 0) return;
	st_path(i, path);
	if (kind == 0) {
		u32 bits = st_o[i].prot & 13 ? 0 : st_n(4) == 0 ? st_n(256) : st_n(16) << 4;
		if ((err = x_protect(path, bits))) { if (err != 221) st_fail("protection bits not set", path, err, 0); else st_full++; st_touch(st_o[i].parent); return; }
		st_o[i].prot = bits;
		st_touch(st_o[i].parent);
	} else if (kind == 1) {
		char c[80];
		int len = st_n(4) == 0 ? 0 : (int)st_n(80), k;
		for (k = 0; k < len; k++) c[k] = (char)(st_n(10) == 0 ? 0xE0 + st_n(16) : 32 + st_n(95));
		c[len] = 0;
		if (len == 9 && c[4] == '/') c[4] = '-';
		if ((err = x_comment(path, c))) { if (err != 221) st_fail("comment not set", path, err, 0); else st_full++; st_touch(st_o[i].parent); return; }
		st_cpy(st_o[i].comment, c);
		st_touch(st_o[i].parent);
	} else {
		u32 t = 100000000 + st_n(1300000000);
		if ((err = x_setdate(path, t))) { st_fail("date not set", path, err, 0); return; }
		st_o[i].mtime = t;
	}
}

static void st_hex(char **p, u32 v, int digits) { while (digits--) *(*p)++ = "0123456789abcdef"[(v >> (4 * digits)) & 15]; }
static void st_dec(char **p, u32 v) { char t[12]; int n = 0; do t[n++] = (char)('0' + v % 10); while (v /= 10); while (n) *(*p)++ = t[--n]; }

static int st_manifest(void)
{
	char line[512], *p;
	int i, h = x_create("manifest"), ok = 1;
	if (h < 0) return 0;
	for (i = 1; i < ST_MAXOBJ; i++) if (st_o[i].used) {
		p = line;
		*p++ = st_o[i].isdir ? 'D' : 'F'; *p++ = ' ';
		st_hex(&p, st_o[i].isdir ? 0 : st_crc(0, st_o[i].data, st_o[i].size), 8); *p++ = ' ';
		st_dec(&p, st_o[i].size); *p++ = ' ';
		st_hex(&p, st_o[i].prot, 2); *p++ = ' ';
		st_dec(&p, st_o[i].mtime); *p++ = ' ';
		st_path(i, p); p += st_len(p);
		*p++ = '\t';
		st_cpy(p, st_o[i].comment); p += st_len(p);
		*p++ = '\n';
		if (x_write(h, line, (s32)(p - line)) != (s32)(p - line)) { ok = 0; break; }
	}
	x_close(h);
	return ok;
}

/* ops random operations from seed in the (empty) test directory; returns the number of mismatches */
static u32 st_run(u32 seed, u32 ops)
{
	u32 k;
	int i;
	st_rng = seed ? seed : 1;
	st_o[0].used = 1; st_o[0].isdir = 1;
	for (k = 0; k < ops; k++) {
		u32 r = st_n(100);
		st_ops = k;
		if (st_bytes > ST_MAXBYTES || st_count(0) > ST_MAXOBJ - ST_MAXDIR - 20) r = 60 + st_n(12);
		if (r < 28) st_op_create();
		else if (r < 50) st_op_modify();
		else if (r < 60) st_op_rename();
		else if (r < 72) st_op_delete();
		else if (r < 77) st_op_mkdir();
		else if (r < 88) st_op_attr();
		else if (r < 97) { if ((i = st_pick((int)(st_n(6) == 0), 0)) > 0) st_verify(i); }
		else st_check_dir(st_pick(1, 1));
		if (st_errors > 20) break;
	}
	for (i = 1; i < ST_MAXOBJ; i++) if (st_o[i].used) st_verify(i);
	for (i = 0; i < ST_MAXOBJ; i++) if (st_o[i].used && st_o[i].isdir) st_check_dir(i);
	/* On a full volume the manifest takes the place of the largest files */
	for (k = 0; !st_manifest(); k++) {
		char path[256];
		int big = 0;
		x_delete("manifest");
		for (i = 1; i < ST_MAXOBJ; i++) if (st_o[i].used && !st_o[i].isdir && !(st_o[i].prot & 1) && (!big || st_o[i].size > st_o[big].size)) big = i;
		if (!big || k > 30) { st_fail("manifest not written", "manifest", 0, 0); break; }
		st_path(big, path);
		if (x_delete(path)) { st_fail("not deleted", path, 0, 0); break; }
		st_touch(st_o[big].parent);
		st_setdata(big, 0, 0);
		st_o[big].used = 0;
	}
	return st_errors;
}
