/* Hardware probe: library calls, report output, number formatting, timing, diagnostic table. */
#include "hwp.h"
#include <stdarg.h>

u32 SysBase, DOSBase, GfxBase, IntBase, TimerBase;
struct opt O;
int quiet;
const char *rep_path;

/* exec.library (AmigaOS 3.1 autodocs; LVOs from exec_lib.fd) */
u32 AllocMem(u32 size, u32 flags) { return EXEC(-198, [RD0] = size, [RD1] = flags); }
void FreeMem(u32 p, u32 size) { if (p) EXEC(-210, [RA1] = p, [RD0] = size); }
void Forbid(void) { EXEC(-132); }
void Permit(void) { EXEC(-138); }
void Disable(void) { EXEC(-120); }
void Enable(void) { EXEC(-126); }
u32 FindTask(u32 name) { return EXEC(-294, [RA1] = name); }
u32 OpenLibrary(const char *name, u32 ver) { return EXEC(-552, [RA1] = (u32)name, [RD0] = ver); }
void CloseLibrary(u32 lib) { if (lib) EXEC(-414, [RA1] = lib); }
u32 OpenDevice(const char *name, u32 unit, u32 io, u32 flags) { return EXEC(-444, [RA0] = (u32)name, [RD0] = unit, [RA1] = io, [RD1] = flags); }
void CloseDevice(u32 io) { EXEC(-450, [RA1] = io); }
s32 DoIO(u32 io) { return (s32)(s8)EXEC(-456, [RA1] = io); }
void SendIO(u32 io) { EXEC(-462, [RA1] = io); }
u32 CheckIO(u32 io) { return EXEC(-468, [RA1] = io); }
s32 WaitIO(u32 io) { return (s32)(s8)EXEC(-474, [RA1] = io); }
void AbortIO(u32 io) { EXEC(-480, [RA1] = io); }
u32 CreateMsgPort(void) { return EXEC(-666); }
void DeleteMsgPort(u32 p) { if (p) EXEC(-672, [RA0] = p); }
u32 AvailMem(u32 flags) { return EXEC(-216, [RD1] = flags); }
u32 CacheControl(u32 bits, u32 mask) { return EXEC(-648, [RD0] = bits, [RD1] = mask); }
void CacheClearU(void) { EXEC(-636); }
u32 SetSignal(u32 n, u32 m) { return EXEC(-306, [RD0] = n, [RD1] = m); }
/* dos.library (dos_lib.fd) */
void Delay(u32 ticks) { DOS(-198, [RD1] = ticks); }
u32 dos_open(const char *name, u32 mode) { return DOS(-30, [RD1] = (u32)name, [RD2] = mode); }
void dos_close(u32 fh) { if (fh) DOS(-36, [RD1] = fh); }
s32 dos_read(u32 fh, void *buf, u32 n) { return (s32)DOS(-42, [RD1] = fh, [RD2] = (u32)buf, [RD3] = n); }
s32 dos_write(u32 fh, const void *buf, u32 n) { return (s32)DOS(-48, [RD1] = fh, [RD2] = (u32)buf, [RD3] = n); }
u32 IoErr(void) { return DOS(-132); }
const char *dos_reason(u32 code)       /* Fault(): the system's text for a DOS error code */
{
	static char b[84];
	u32 n = DOS(-468, [RD1] = code, [RD2] = 0, [RD3] = (u32)b, [RD4] = sizeof b);
	if (!n || !b[0]) sfmt(b, sizeof b, S_DOSERR, code);
	return b;
}
const char *ioerr_text(s32 e)          /* exec/errors.h, devices/scsidisk.h HFERR_* */
{
	static char b[24];
	switch (e) {
	case -1: return T(S_IOE_OPENFAIL);
	case -2: return T(S_IOE_ABORTED);
	case -3: return T(S_IOE_NOCMD);
	case -4: return T(S_IOE_BADLENGTH);
	case -5: return T(S_IOE_BADADDR);
	case -6: return T(S_IOE_UNITBUSY);
	case -7: return T(S_IOE_SELFTEST);
	case 42: return T(S_IOE_PHASE);
	case 44: return T(S_IOE_SELTIMEOUT);
	case 45: return T(S_IOE_BADSTATUS);
	}
	sfmt(b, sizeof b, S_IOE_OTHER, e);
	return b;
}

/* ---- memory and strings (memcpy/memset: struct copies emitted by the compiler) ---- */
void *memcpy(void *d, const void *s, unsigned long n);
void *memset(void *d, int c, unsigned long n);
void mset(void *d, int v, u32 n) { volatile u8 *p = d; while (n--) *p++ = (u8)v; }
void mcpy(void *d, const void *s, u32 n) { volatile u8 *p = d; const volatile u8 *q = s; while (n--) *p++ = *q++; }
void *memcpy(void *d, const void *s, unsigned long n) { mcpy(d, s, (u32)n); return d; }
void *memset(void *d, int c, unsigned long n) { mset(d, c, (u32)n); return d; }
int mcmp(const void *a, const void *b, u32 n) { const u8 *p = a, *q = b; u32 i; for (i = 0; i < n; i++) if (p[i] != q[i]) return p[i] - q[i]; return 0; }
u32 slen(const char *s) { u32 n = 0; while (s[n]) n++; return n; }
static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
int sieq(const char *a, const char *b) { while (*a && lower(*a) == lower(*b)) { a++; b++; } return !*a && !*b; }
int sipre(const char *s, const char *pre) { while (*pre && lower(*s) == lower(*pre)) { s++; pre++; } return !*pre; }
char *scpy(char *d, const char *s, u32 n) { u32 i = 0; if (!n) return d; while (s[i] && i + 1 < n) { d[i] = s[i]; i++; } d[i] = 0; return d; }
u32 be32(const u8 *p) { return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3]; }
u16 be16(const u8 *p) { return (u16)((p[0] << 8) | p[1]); }
int parse_num(const char *s, u32 *v)
{
	u32 r = 0, base = 10;
	int n = 0;
	if (*s == '$') { base = 16; s++; }
	else if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) { base = 16; s += 2; }
	for (; *s; s++, n++) {
		int c = lower(*s), d;
		if (c >= '0' && c <= '9') d = c - '0';
		else if (base == 16 && c >= 'a' && c <= 'f') d = c - 'a' + 10;
		else return 0;
		r = r * base + (u32)d;
	}
	*v = r;
	return n > 0;
}

/* ---- formatting: %s %c %d %u %x %X with '-', '0' and a width; %q = hundredths as n.nn ---- */
struct fb { char *b; u32 n, size; };
static void fput(struct fb *f, char c) { if (f->n + 1 < f->size) f->b[f->n++] = c; }
static void fnum(struct fb *f, u32 v, int base, int neg, int width, int zero, int left, int upper)
{
	char t[12];
	int i = 0, len;
	const char *dg = upper ? "0123456789ABCDEF" : "0123456789abcdef";
	do { t[i++] = dg[v % (u32)base]; v /= (u32)base; } while (v);
	len = i + neg;
	if (neg && zero) fput(f, '-');
	if (!left) while (width-- > len) fput(f, zero ? '0' : ' ');
	if (neg && !zero) fput(f, '-');
	while (i--) fput(f, t[i]);
	if (left) while (width-- > len) fput(f, ' ');
}
static void vfmt(struct fb *f, const char *s, va_list ap)
{
	for (; *s; s++) {
		int width = 0, zero = 0, left = 0;
		if (*s != '%') { fput(f, *s); continue; }
		s++;
		if (*s == '-') { left = 1; s++; }
		if (*s == '0') { zero = 1; s++; }
		while (*s >= '0' && *s <= '9') width = width * 10 + (*s++ - '0');
		switch (*s) {
		case 's': {
			const char *p = va_arg(ap, const char *);
			int len;
			if (!p) p = "";
			len = (int)slen(p);
			if (!left) while (width-- > len) fput(f, ' ');
			while (*p) fput(f, *p++);
			if (left) while (width-- > len) fput(f, ' ');
			break;
		}
		case 'c': fput(f, (char)va_arg(ap, int)); break;
		case 'd': { s32 v = va_arg(ap, s32); fnum(f, v < 0 ? (u32)-v : (u32)v, 10, v < 0, width, zero, left, 0); break; }
		case 'u': fnum(f, va_arg(ap, u32), 10, 0, width, zero, left, 0); break;
		case 'x': fnum(f, va_arg(ap, u32), 16, 0, width, zero, left, 0); break;
		case 'X': fnum(f, va_arg(ap, u32), 16, 0, width, zero, left, 1); break;
		case 'q': {
			u32 v = va_arg(ap, u32);
			fnum(f, v / 100, 10, 0, width > 3 ? width - 3 : 0, 0, 0, 0);
			fput(f, '.'); fnum(f, v % 100, 10, 0, 2, 1, 0, 0);
			break;
		}
		case '%': fput(f, '%'); break;
		default: fput(f, *s); break;
		}
	}
	f->b[f->n] = 0;
}
const char *T(int id) { return id >= 0 && id < S__COUNT ? str_tab[id] : ""; }
const char *plural(u32 n, int one, int many) { return T(n == 1 ? one : many); }
void sfmt(char *buf, u32 size, int id, ...)
{
	struct fb f = { buf, 0, size };
	va_list ap;
	va_start(ap, id); vfmt(&f, T(id), ap); va_end(ap);
}

/* ---- output: report file (buffered) and console (Output()) ---- */
static u32 rep_fh, con_fh;
static char rbuf[2048], cbuf[512];
static u32 rn, cn;
static int in_head;
/* held report (rep_hold): the text of a set stays in memory while the set runs and goes to the report file and
 * the console at rep_release, so that no file or console write falls between the set's measurements */
#define HOLD_SIZE 32768u
static char *hold;
static u32 hold_n;
static const char *hold_set;
static void rflush(void) { if (rn && rep_fh) dos_write(rep_fh, rbuf, rn); rn = 0; }
static void cflush(void) { if (cn && con_fh) dos_write(con_fh, cbuf, cn); cn = 0; }
void out_flush(void) { rflush(); cflush(); }
static void emit(const char *s, u32 n)
{
	u32 i;
	if (hold) {
		for (i = 0; i < n && hold_n < HOLD_SIZE; i++) hold[hold_n++] = s[i];
		if (i == n) return;
		rep_release();                                /* buffer full: the text goes out from here on */
		s += i; n -= i;
	}
	if (!con_fh) con_fh = DOS(-60);
	for (i = 0; i < n; i++) {
		if (rep_fh) { rbuf[rn++] = s[i]; if (rn == sizeof rbuf) rflush(); }
		if (!rep_fh || !quiet || in_head) {
			cbuf[cn++] = s[i];
			if (cn == sizeof cbuf || s[i] == '\n') cflush();
		}
	}
}
static void vP(int id, va_list ap)
{
	char b[512];
	struct fb f = { b, 0, sizeof b };
	vfmt(&f, T(id), ap);
	emit(b, f.n);
}
void P(int id, ...) { va_list ap; va_start(ap, id); vP(id, ap); va_end(ap); }
void Pt(const char *s) { if (s) emit(s, slen(s)); }
void Ptn(const char *s, u32 n)
{
	u32 i;
	for (i = 0; i < n; i++) { char c = s[i]; if ((u8)c < 32 || (u8)c > 126) c = '.'; emit(&c, 1); }
}
void head(int id, ...)
{
	char b[160];
	struct fb f = { b, 0, sizeof b };
	va_list ap;
	va_start(ap, id); vfmt(&f, T(id), ap); va_end(ap);
	rflush();
	in_head = 1;
	P(S_HEAD, b);
	in_head = 0;
	cflush();
}
void notdone(int part, int obj, const char *reason, ...)
{
	char b[160];
	struct fb f = { b, 0, sizeof b };
	va_list ap;
	va_start(ap, reason); vfmt(&f, T(obj), ap); va_end(ap);
	in_head = 1;
	P(S_NOTFMT, T(part), b, reason);
	in_head = 0;
}
void ensure_dir(void)
{
	u32 l = DOS(-84, [RD1] = (u32)T(S_DEFDIR), [RD2] = (u32)-2);   /* Lock(SHARED_LOCK) */
	if (!l) l = DOS(-120, [RD1] = (u32)T(S_DEFDIR));               /* CreateDir */
	if (l) DOS(-90, [RD1] = l);                                     /* UnLock */
}
static void ensure_parent(const char *path)          /* TO=: the drawer the file goes into, created when absent (one level) */
{
	char d[128];
	int i, k = -1;
	for (i = 0; path[i] && i < (int)sizeof d - 1; i++) { d[i] = path[i]; if (path[i] == '/') k = i; }
	if (k <= 0) return;
	d[k] = 0;
	u32 l = DOS(-84, [RD1] = (u32)d, [RD2] = (u32)-2);       /* Lock(SHARED_LOCK) */
	if (!l) l = DOS(-120, [RD1] = (u32)d);                  /* CreateDir */
	if (l) DOS(-90, [RD1] = l);                             /* UnLock */
}
int rep_open(const char *set, const char *name)
{
	static char path[128];
	(void)name;
	if (rep_fh) return 0;
	if (O.to) { scpy(path, O.to, sizeof path); ensure_parent(path); }
	else { ensure_dir(); sfmt(path, sizeof path, S_DEFPATH, set); }
	rep_fh = dos_open(path, MODE_NEWFILE);
	if (!rep_fh) { u32 e = IoErr(); notdone(S_NOT_OPENED, S_FMT_S, dos_reason(e), path); return -1; }
	rep_path = path;
	return 0;
}
int rep_hold(const char *set)                        /* 1: the report text is held until rep_release */
{
	if (hold || rep_fh) return 0;
	hold = (char *)AllocMem(HOLD_SIZE, MEMF_PUBLIC);
	if (!hold) return 0;
	hold_n = 0; hold_set = set;
	return 1;
}
void rep_release(void)                               /* the held text into the set's report file, opened here, and to the console */
{
	char *h = hold;
	if (!h) return;
	hold = 0;
	rep_open(hold_set, 0);
	emit(h, hold_n);
	FreeMem((u32)h, HOLD_SIZE);
}
void rep_close(void)
{
	if (!rep_fh) return;
	rflush();
	dos_close(rep_fh); rep_fh = 0;
	cflush();
	in_head = 1; P(S_REP_WRITTEN, rep_path); in_head = 0;
	cflush();
}
u32 save_file(const char *path, const void *buf, u32 n)
{
	u32 fh = dos_open(path, MODE_NEWFILE), e = 0;
	if (!fh) return IoErr();
	if ((u32)dos_write(fh, buf, n) != n) e = IoErr();
	dos_close(fh);
	return e ? e : 0;
}
int brk(void) { return (SetSignal(0, 0x1000) & 0x1000) != 0; }   /* SIGBREAKF_CTRL_C, cleared */

/* ---- timing ---- */
u16 via_t2(void)     /* VIA1 T2 (Synertek SY6522: T2C-L $1000, T2C-H $1200 on the Mac): high, low, high */
{
	u8 h1 = R8(VIA1 + 0x1200), l = R8(VIA1 + 0x1000), h2 = R8(VIA1 + 0x1200);
	if (h1 != h2) l = R8(VIA1 + 0x1000);
	return (u16)((h2 << 8) | l);
}
void clk_start(struct clk *c) { c->acc = 0; c->last = via_t2(); }
u32 clk_poll(struct clk *c) { u16 n = via_t2(); c->acc += (u16)(c->last - n); c->last = n; return c->acc; }
void spin_us(u32 us)
{
	struct clk c;
	u32 want = (u32)(((u64)us * VIA_HZ) / 1000000u);
	clk_start(&c);
	while (clk_poll(&c) < want) ;
}
u64 eclock(u32 *freq)       /* timer.device ReadEClock (LVO -60, a0 = struct EClockVal) */
{
	u32 ev[2] = { 0, 0 }, f = 0;
	if (TimerBase) f = lc(TimerBase, -60, (u32[9]){ [RA0] = (u32)ev });
	if (freq) *freq = f;
	return ((u64)ev[0] << 32) | ev[1];
}
u32 ms_since(u64 e0, u32 freq) { u64 e = eclock(0) - e0; return freq ? (u32)(e * 1000u / freq) : 0; }

/* ---- diagnostic table (cart/diag.h) ---- */
static const struct dx_tab *dtab(void)
{
	const struct dx_tab *t = (const struct dx_tab *)RTGINFO[DX_SLOT];
	if (!t || ((u32)t & 1) || t->magic != DX_MAGIC || t->version != DX_VERSION) return 0;
	return t;
}
int dx_ok(void) { return dtab() != 0; }
const struct dx_ent *dx_find(int id)
{
	const struct dx_tab *t = dtab();
	u32 p, i;
	if (!t) return 0;
	for (p = 0; p < t->nparts && p < 8; p++)
		for (i = 0; i < t->part[p].n; i++) if (t->part[p].ent[i].id == id) return &t->part[p].ent[i];
	return 0;
}
u32 dx_get(int id, int idx)
{
	const struct dx_ent *e = dx_find(id);
	u32 a;
	if (!e || idx >= e->count) return 0;
	a = e->addr + (u32)idx * e->stride;
	if (e->size == 1) return R8(a);
	if (e->size == 2) return R16(a);
	if (e->size == 4) return R32(a);
	return a;
}
