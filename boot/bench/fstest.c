/* fstest: filesystem test through dos.library, for the handler of Mac and CD volumes (macfs/) and for
 * comparison with other filesystems. Run from S:User-Startup; reports on the cartridge's console.
 *   fstest STRESS <dir> <seed> <ops> [<bytes>]   random operations in the new directory <dir> (macfs/stress.h),
 *                                                then the volume is inhibited (flushed and closed)
 *   fstest TREE <path> <file>                    every object below <path> into <file>, one line each:
 *                                                type (D, F, R = resource fork), CRC-32, size, protection
 *                                                bits, date in seconds, path, TAB, comment; and the time taken
 *   fstest READ <file>                           reads <file> in 64 KB pieces and reports bytes and time
 *   fstest WAIT <path> <seconds>                 waits until <path> can be locked (a volume after a disc change)
 *   fstest NOTIFY <dir>                          StartNotify with a signal on a file of <dir> (written, then
 *                                                seen) and on <dir> itself (the file deleted, then seen)
 * No requester is shown for a volume that is not there (pr_WindowPtr -1).
 * One hunk with RELOC32 (bench/hwprobe/hwprobe.ld, p96/elf2hunk.py). Structure offsets: dos/dos.h
 * (FileInfoBlock, DateStamp). */
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef int s32;

__asm__("\t.section .text.entry,\"ax\"\n"
	"\t.globl\t_start\n"
	"_start:\tmovem.l\t%d2-%d7/%a2-%a6, -(%sp)\n"
	"\tmove.l\t%d0, -(%sp)\n"
	"\tmove.l\t%a0, -(%sp)\n"
	"\tjsr\tmain_c\n"
	"\taddq.l\t#8, %sp\n"
	"\tmovem.l\t(%sp)+, %d2-%d7/%a2-%a6\n"
	"\trts\n"
	"\t.text\n"
	"\t.globl\tlvocall\n"
	"lvocall:\tmovem.l\t%d2-%d7/%a2-%a6, -(%sp)\n"
	"\tmove.l\t48(%sp), %a6\n"
	"\tmove.l\t52(%sp), %d4\n"
	"\tmove.l\t56(%sp), %a5\n"
	"\tmovem.l\t(%a5), %d0-%d3/%a0-%a3\n"
	"\tjsr\t0(%a6, %d4.l)\n"
	"\tmovem.l\t(%sp)+, %d2-%d7/%a2-%a6\n"
	"\trts\n");
u32 lvocall(void *base, s32 off, u32 *r);

#define RTGINFO ((volatile u32 *)0x00F7F100)
static void say(const char *s) { if (RTGINFO[8]) ((void (*)(const char *))RTGINFO[8])(s); }
static void num(u32 v)
{
	char t[12];
	int n = 11;
	t[n] = 0;
	do t[--n] = (char)('0' + v % 10); while (v /= 10);
	say(t + n);
}

static void *sys, *dos;
static u32 lvo(void *base, int off, u32 d0, u32 d1, u32 d2, u32 d3, u32 a0, u32 a1)
{
	u32 r[8] = { d0, d1, d2, d3, a0, a1, 0, 0 };
	return lvocall(base, off, r);
}
#define AllocVec(n)        ((void *)lvo(sys, -684, (n), 1, 0, 0, 0, 0))
#define FreeVec(p)         lvo(sys, -690, 0, 0, 0, 0, 0, (u32)(p))
#define OpenLibrary(n, v)  ((void *)lvo(sys, -552, (v), 0, 0, 0, 0, (u32)(n)))
#define D(off, d1, d2, d3) lvo(dos, off, 0, (u32)(d1), (u32)(d2), (u32)(d3), 0, 0)
#define Open(n, m)         D(-30, n, m, 0)
#define Close(f)           D(-36, f, 0, 0)
#define Read(f, b, n)      ((s32)D(-42, f, b, n))
#define Write(f, b, n)     ((s32)D(-48, f, b, n))
#define Seek(f, p, m)      ((s32)D(-66, f, p, m))
#define DeleteFile(n)      D(-72, n, 0, 0)
#define Rename(a, b)       D(-78, a, b, 0)
#define Lock(n, m)         D(-84, n, m, 0)
#define UnLock(l)          D(-90, l, 0, 0)
#define Examine(l, f)      D(-102, l, f, 0)
#define ExNext(l, f)       D(-108, l, f, 0)
#define CreateDir(n)       D(-120, n, 0, 0)
#define IoErr()            ((s32)D(-132, 0, 0, 0))
#define SetComment(n, c)   D(-180, n, c, 0)
#define SetProtection(n, m) D(-186, n, m, 0)
#define DateStamp(d)       D(-192, d, 0, 0)
#define SetFileDate(n, d)  D(-396, n, d, 0)
#define SetFileSize(f, p, m) ((s32)D(-456, f, p, m))
#define Inhibit(n, on)     D(-726, n, on, 0)
#define Delay(t)           D(-198, t, 0, 0)

static char base[256];
static int slen(const char *s) { int n = 0; while (s[n]) n++; return n; }

static const char *full(const char *rel)
{
	static char p[4][600];
	static int k;
	char *b = p[k++ & 3];
	int n = slen(base), i;
	for (i = 0; i < n; i++) b[i] = base[i];
	if (n && *rel && b[n - 1] != ':') b[n++] = '/';
	for (i = 0; rel[i]; i++) b[n + i] = rel[i];
	b[n + i] = 0;
	return b;
}

static u32 now(void)
{
	u32 d[3];
	DateStamp(d);
	return d[0] * 86400 * 50 + d[1] * 60 * 50 + d[2];          /* ticks of 1/50 s */
}

/* ---- macfs/stress.h on dos.library ---- */
#define NH 16
static u32 hnd[NH];
#include "../macfs/stress.h"

static int newh(u32 fh) { int i; if (!fh) return -IoErr(); for (i = 0; i < NH; i++) if (!hnd[i]) { hnd[i] = fh; return i; } Close(fh); return -103; }
static int x_create(const char *path) { return newh(Open(full(path), 1006)); }
static int x_open(const char *path, int rw) { return newh(Open(full(path), rw ? 1004 : 1005)); }
static s32 x_read(int h, void *buf, s32 n) { return Read(hnd[h], buf, n); }
static s32 x_write(int h, const void *buf, s32 n) { return Write(hnd[h], buf, n); }
static int x_seek(int h, s32 pos) { return (pos < 0 ? Seek(hnd[h], 0, 1) : Seek(hnd[h], pos, -1)) == -1 ? IoErr() : 0; }
static int x_setsize(int h, u32 size) { return SetFileSize(hnd[h], size, -1) == -1 ? IoErr() : 0; }
static void x_close(int h) { Close(hnd[h]); hnd[h] = 0; }
static int x_mkdir(const char *path) { u32 l = CreateDir(full(path)); if (!l) return IoErr(); UnLock(l); return 0; }
static int x_delete(const char *path) { return DeleteFile(full(path)) ? 0 : IoErr(); }
static int x_rename(const char *from, const char *to) { return Rename(full(from), full(to)) ? 0 : IoErr(); }
static int x_protect(const char *path, u32 bits) { return SetProtection(full(path), bits) ? 0 : IoErr(); }
static int x_comment(const char *path, const char *text) { return SetComment(full(path), text) ? 0 : IoErr(); }

static int x_setdate(const char *path, u32 secs)
{
	u32 d[3];
	d[0] = secs / 86400; d[1] = secs % 86400 / 60; d[2] = secs % 60 * 50;
	return SetFileDate(full(path), d) ? 0 : IoErr();
}

/* FileInfoBlock: fib_DirEntryType +4, fib_FileName +8, fib_Protection +116, fib_Size +124, fib_Date +132,
 * fib_Comment +144 (dos.library turns the handler's BCPL strings into C strings) */
static u8 *fib;
static void from_fib(struct xstat *st)
{
	int i;
	st->isdir = *(s32 *)(fib + 4) > 0;
	st->size = *(u32 *)(fib + 124);
	st->prot = *(u32 *)(fib + 116);
	st->mtime = *(u32 *)(fib + 132) * 86400 + *(u32 *)(fib + 136) * 60 + *(u32 *)(fib + 140) / 50;
	for (i = 0; fib[8 + i] && i < 107; i++) st->name[i] = (char)fib[8 + i];
	st->name[i] = 0;
	for (i = 0; fib[144 + i] && i < 79; i++) st->comment[i] = (char)fib[144 + i];
	st->comment[i] = 0;
}

static int x_stat(const char *path, struct xstat *st)
{
	u32 l = Lock(full(path), -2);
	int err = 0;
	if (!l) return IoErr();
	if (!Examine(l, fib)) err = IoErr(); else from_fib(st);
	UnLock(l);
	return err;
}

static int x_list(const char *path, int (*each)(void *ctx, const struct xstat *st), void *ctx)
{
	struct xstat st;
	u32 l = Lock(full(path), -2);
	int err = 0;
	if (!l) return IoErr();
	if (!Examine(l, fib)) err = IoErr();
	else {
		while (ExNext(l, fib)) { from_fib(&st); if (each(ctx, &st)) break; }
		if (IoErr() != 232) err = IoErr();
	}
	UnLock(l);
	return err;
}

static void x_log(const char *text, const char *path, s32 a, s32 b)
{
	say("[fstest] MISMATCH op "); num(st_ops); say(": "); say(text); say(": "); say(path);
	say(" ("); num((u32)a); say(", "); num((u32)b); say(")\n");
}
static void *x_alloc(u32 n) { return AllocVec(n); }
static void x_free(void *p) { FreeVec(p); }

/* ---- TREE ---- */
static char *out;
static u32 outlen, outmax, objects, bytes, problems;
static u8 *rbuf;

static void put(const char *s) { while (*s && outlen + 1 < outmax) out[outlen++] = *s++; }
static void putnum(u32 v) { char t[12]; int n = 11; t[n] = 0; do t[--n] = (char)('0' + v % 10); while (v /= 10); put(t + n); }
static void puthex(u32 v, int digits) { char t[9]; int i; for (i = 0; i < digits; i++) t[i] = "0123456789abcdef"[(v >> (4 * (digits - 1 - i))) & 15]; t[digits] = 0; put(t); }

static int crc_of(const char *path, u32 *crc, u32 *len)
{
	u32 fh = Open(path, 1005);
	s32 r;
	*crc = 0; *len = 0;
	if (!fh) return IoErr();
	while ((r = Read(fh, rbuf, 65536)) > 0) { *crc = st_crc(*crc, rbuf, (u32)r); *len += (u32)r; }
	Close(fh);
	bytes += *len;
	return r < 0 ? IoErr() : 0;
}

struct tent { struct tent *next; struct xstat st; };

/* dir + "/" + name in a new block (the Shell's stack is 4 KB: no path buffers on it) */
static char *join(const char *dir, const char *name)
{
	int n = slen(dir), m = slen(name), i;
	char *p = AllocVec((u32)(n + m + 8));
	if (!p) return 0;
	for (i = 0; i < n; i++) p[i] = dir[i];
	if (n && p[n - 1] != ':') p[n++] = '/';
	for (i = 0; i <= m; i++) p[n + i] = name[i];
	return p;
}

static void tree(const char *dir, const char *rel)
{
	struct tent *list = 0, **tail = &list, *e;
	u32 l = Lock(dir, -2);
	if (!l) { say("[fstest] not locked: "); say(dir); say("\n"); problems++; return; }
	if (Examine(l, fib)) while (ExNext(l, fib)) {
		if (!(e = AllocVec(sizeof *e))) break;
		from_fib(&e->st); e->next = 0;
		*tail = e; tail = &e->next;
	}
	if (IoErr() != 232) { say("[fstest] not listed: "); say(dir); say("\n"); problems++; }
	UnLock(l);
	while ((e = list)) {
		char *p = join(dir, e->st.name), *r = join(rel, e->st.name);
		u32 crc = 0, len = 0;
		if (!p || !r) { problems++; break; }
		objects++;
		if (!e->st.isdir && crc_of(p, &crc, &len)) { say("[fstest] not read: "); say(p); say("\n"); problems++; }
		if (!e->st.isdir && len != e->st.size) { say("[fstest] wrong length read: "); say(p); say("\n"); problems++; }
		put(e->st.isdir ? "D " : "F "); puthex(crc, 8); put(" "); putnum(e->st.size); put(" "); puthex(e->st.prot & 0xFF, 2); put(" ");
		putnum(e->st.mtime); put(" "); put(r); put("\t"); put(e->st.comment); put("\n");
		if (!e->st.isdir) {
			/* the resource fork of a Mac file, where the filesystem shows one */
			int k = slen(p);
			p[k] = '.'; p[k + 1] = 'r'; p[k + 2] = 's'; p[k + 3] = 'r'; p[k + 4] = 'c'; p[k + 5] = 0;
			if (!crc_of(p, &crc, &len) && len) { put("R "); puthex(crc, 8); put(" "); putnum(len); put(" 00 "); putnum(e->st.mtime); put(" "); put(r); put(".rsrc\t\n"); }
			p[k] = 0;
		} else tree(p, r);
		FreeVec(p); FreeVec(r);
		list = e->next;
		FreeVec(e);
	}
}

static const char *word(const char **s)
{
	static char w[8][256];
	static int k;
	char *b = w[k++ & 7];
	int n = 0, q;
	while (**s == ' ') (*s)++;
	q = **s == '"';
	if (q) (*s)++;
	while (**s && **s != '\n' && (q ? **s != '"' : **s != ' ') && n < 255) b[n++] = *(*s)++;
	if (q && **s == '"') (*s)++;
	b[n] = 0;
	return b;
}

static u32 number(const char *s) { u32 v = 0; while (*s >= '0' && *s <= '9') v = v * 10 + (u32)(*s++ - '0'); return v; }
static int same(const char *a, const char *b) { while (*a && st_up(*a) == st_up(*b)) a++, b++; return !*a && !*b; }

int main_c(const char *args, u32 len)
{
	const char *cmd, *a1, *a2, *a3, *a4;
	u32 t0, i;
	(void)len;
	sys = *(void **)4;
	dos = OpenLibrary("dos.library", 37);
	fib = AllocVec(260);
	rbuf = AllocVec(65536);
	if (!dos || !fib || !rbuf) return 20;
	*(s32 *)(lvo(sys, -294, 0, 0, 0, 0, 0, 0) + 184) = -1;      /* FindTask(0): pr_WindowPtr */
	cmd = word(&args); a1 = word(&args); a2 = word(&args); a3 = word(&args); a4 = word(&args);
	if (same(cmd, "STRESS")) {
		u32 errs, l;
		char dev[64];
		for (i = 0; a1[i]; i++) base[i] = a1[i];
		base[i] = 0;
		for (i = 0; a1[i] && a1[i] != ':' && i < 62; i++) dev[i] = a1[i];
		dev[i] = ':'; dev[i + 1] = 0;
		if (!(l = CreateDir(a1))) { say("[fstest] not made: "); say(a1); say(" (error "); num((u32)IoErr()); say(")\n[fstest] stress FAILED\n"); return 20; }
		UnLock(l);
		if (*a4) st_budget = number(a4);
		t0 = now();
		errs = st_run(number(a2), number(a3));
		say("[fstest] stress: "); num(st_ops + 1); say(" operations, "); num(errs); say(" mismatches, "); num((u32)st_count(0)); say(" files, ");
		num((u32)st_count(1)); say(" directories, "); num(st_bytes); say(" bytes, "); num(st_full); say(" full, "); num((now() - t0) / 50); say(" s\n");
		if (!Inhibit(dev, -1)) { say("[fstest] not inhibited: "); say(dev); say("\n"); errs++; }
		say(errs ? "[fstest] stress FAILED\n" : "[fstest] stress passed\n");
		return errs ? 20 : 0;
	}
	if (same(cmd, "TREE")) {
		u32 fh;
		outmax = 4 << 20;
		if (!(out = AllocVec(outmax))) return 20;
		t0 = now();
		tree(a1, "");
		t0 = now() - t0;
		fh = Open(a2, 1006);
		if (!fh || Write(fh, out, (s32)outlen) != (s32)outlen) { say("[fstest] not written: "); say(a2); say("\n"); problems++; }
		if (fh) Close(fh);
		say("[fstest] tree "); say(a1); say(": "); num(objects); say(" objects, "); num(bytes); say(" bytes, "); num(problems); say(" problems, ");
		num(t0 * 20); say(" ms\n");
		return problems ? 20 : 0;
	}
	if (same(cmd, "READ")) {
		u32 crc, n;
		int err;
		t0 = now();
		err = crc_of(a1, &crc, &n);
		t0 = now() - t0;
		say("[fstest] read "); say(a1); say(": "); num(n); say(" bytes, error "); num((u32)err); say(", "); num(t0 * 20); say(" ms\n");
		return err ? 20 : 0;
	}
	if (same(cmd, "WAIT")) {
		u32 l = 0;
		for (i = number(a2) * 2; i && !(l = Lock(a1, -2)); i--) Delay(25);
		if (l) UnLock(l);
		say(l ? "[fstest] found: " : "[fstest] not found: "); say(a1); say("\n");
		return l ? 0 : 20;
	}
	if (same(cmd, "NOTIFY")) {
		/* NotifyRequest (dos/notify.h): nr_Name +0, nr_Flags +12 (NRF_SEND_SIGNAL 2), nr_Task +16, nr_SignalNum +20 */
		u32 *nr = AllocVec(48), mask, fh, ok = 0, k, pass;
		s32 sig = (s32)lvo(sys, -330, (u32)-1, 0, 0, 0, 0, 0);          /* AllocSignal */
		const char *f;
		for (i = 0; a1[i]; i++) base[i] = a1[i];
		base[i] = 0;
		f = full("notify.tmp");
		if (!nr || sig < 0) return 20;
		mask = 1u << sig;
		for (pass = 0; pass < 2; pass++) {
			for (i = 0; i < 12; i++) nr[i] = 0;
			nr[0] = (u32)(pass ? a1 : f); nr[3] = 2; nr[4] = lvo(sys, -294, 0, 0, 0, 0, 0, 0); *(u8 *)(nr + 5) = (u8)sig;
			if (!D(-888, nr, 0, 0)) { say("[fstest] not started: notification\n"); break; }      /* StartNotify */
			lvo(sys, -306, 0, mask, 0, 0, 0, 0);                         /* SetSignal: cleared */
			if (!pass) { fh = Open(f, 1006); if (fh) { Write(fh, "x", 1); Close(fh); } }
			else DeleteFile(f);
			for (k = 0; k < 40 && !(lvo(sys, -306, 0, 0, 0, 0, 0, 0) & mask); k++) Delay(5);
			if (k < 40) ok++; else say(pass ? "[fstest] not notified: directory\n" : "[fstest] not notified: file\n");
			D(-894, nr, 0, 0);                                            /* EndNotify */
		}
		say(ok == 2 ? "[fstest] notify passed\n" : "[fstest] notify FAILED\n");
		return ok == 2 ? 0 : 20;
	}
	say("[fstest] usage: fstest STRESS <dir> <seed> <ops> [<bytes>] | TREE <path> <file> | READ <file> | WAIT <path> <seconds>\n");
	return 20;
}
