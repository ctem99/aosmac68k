/* aos31mac68k net tools: tiny runtime for AmigaOS commands built with m68k-elf-gcc -mpcrel
 * (one code hunk, no relocations: no initialised pointers in static data). */
typedef unsigned int u32;
typedef int s32;
typedef unsigned short u16;
typedef unsigned char u8;
struct regs { u32 d0, d1, d2, d3, d4, a0, a1, a2, a3; };
u32 lcall(void *base, s32 lvo, struct regs *r);
#define ENTRY __attribute__((section(".text.entry"), used))

static void *SysBase, *DOSBase, *SockBase;

static u32 X(void *b, s32 lvo, u32 d0, u32 d1, u32 d2, u32 d3, u32 d4, u32 a0, u32 a1, u32 a2, u32 a3)
{
	struct regs r;
	r.d0 = d0; r.d1 = d1; r.d2 = d2; r.d3 = d3; r.d4 = d4; r.a0 = a0; r.a1 = a1; r.a2 = a2; r.a3 = a3;
	return lcall(b, lvo, &r);
}
/* exec.library */
#define OpenLibrary(n, v)        X(SysBase, -552, (v), 0, 0, 0, 0, 0, (u32)(n), 0, 0)
#define CloseLibrary(l)          X(SysBase, -414, 0, 0, 0, 0, 0, 0, (u32)(l), 0, 0)
#define OpenDevice(n, u, io, f)  X(SysBase, -444, (u), (f), 0, 0, 0, (u32)(n), (u32)(io), 0, 0)
#define CloseDevice(io)          X(SysBase, -450, 0, 0, 0, 0, 0, 0, (u32)(io), 0, 0)
#define DoIO(io)                 X(SysBase, -456, 0, 0, 0, 0, 0, 0, (u32)(io), 0, 0)
#define CreateIORequest(p, s)    X(SysBase, -654, (s), 0, 0, 0, 0, (u32)(p), 0, 0, 0)
#define DeleteIORequest(io)      X(SysBase, -660, 0, 0, 0, 0, 0, (u32)(io), 0, 0, 0)
#define CreateMsgPort()          X(SysBase, -666, 0, 0, 0, 0, 0, 0, 0, 0, 0)
#define DeleteMsgPort(p)         X(SysBase, -672, 0, 0, 0, 0, 0, (u32)(p), 0, 0, 0)
/* dos.library */
#define Open(n, m)               X(DOSBase, -30, 0, (u32)(n), (m), 0, 0, 0, 0, 0, 0)
#define Close(f)                 X(DOSBase, -36, 0, (u32)(f), 0, 0, 0, 0, 0, 0, 0)
#define Write(f, b, n)           X(DOSBase, -48, 0, (u32)(f), (u32)(b), (n), 0, 0, 0, 0, 0)
#define Output()                 X(DOSBase, -60, 0, 0, 0, 0, 0, 0, 0, 0, 0)
#define DateStamp(d)             X(DOSBase, -192, 0, (u32)(d), 0, 0, 0, 0, 0, 0, 0)
#define Delay(t)                 X(DOSBase, -198, 0, (t), 0, 0, 0, 0, 0, 0, 0)
#define ReadArgs(t, a, r)        X(DOSBase, -798, 0, (u32)(t), (u32)(a), (u32)(r), 0, 0, 0, 0, 0)
#define FreeArgs(r)              X(DOSBase, -858, 0, (u32)(r), 0, 0, 0, 0, 0, 0, 0)
#define PutStr(s)                X(DOSBase, -948, 0, (u32)(s), 0, 0, 0, 0, 0, 0, 0)
#define VPrintf(f, a)            X(DOSBase, -954, 0, (u32)(f), (u32)(a), 0, 0, 0, 0, 0, 0)
#define MODE_OLDFILE 1005
#define MODE_NEWFILE 1006
/* bsdsocket.library (AmiTCP socket_lib.fd) */
#define socket(d, t, p)          (s32)X(SockBase, -30, (d), (t), (p), 0, 0, 0, 0, 0, 0)
#define bind(s, a, l)            (s32)X(SockBase, -36, (s), (l), 0, 0, 0, (u32)(a), 0, 0, 0)
#define connect(s, a, l)         (s32)X(SockBase, -54, (s), (l), 0, 0, 0, (u32)(a), 0, 0, 0)
#define sendto(s, m, l, f, t, tl) (s32)X(SockBase, -60, (s), (l), (f), (tl), 0, (u32)(m), (u32)(t), 0, 0)
#define send(s, m, l, f)         (s32)X(SockBase, -66, (s), (l), (f), 0, 0, (u32)(m), 0, 0, 0)
#define recvfrom(s, b, l, f, fr, fl) (s32)X(SockBase, -72, (s), (l), (f), 0, 0, (u32)(b), (u32)(fr), (u32)(fl), 0)
#define recv(s, b, l, f)         (s32)X(SockBase, -78, (s), (l), (f), 0, 0, (u32)(b), 0, 0, 0)
#define setsockopt(s, lv, o, v, l) (s32)X(SockBase, -90, (s), (lv), (o), (l), 0, (u32)(v), 0, 0, 0)
#define CloseSocket(s)           (s32)X(SockBase, -120, (s), 0, 0, 0, 0, 0, 0, 0, 0)
#define WaitSelect(n, r, w, e, t, m) (s32)X(SockBase, -126, (n), (u32)(m), 0, 0, 0, (u32)(r), (u32)(w), (u32)(e), (u32)(t))
#define Errno()                  (s32)X(SockBase, -162, 0, 0, 0, 0, 0, 0, 0, 0, 0)
#define inet_addr(c)             X(SockBase, -180, 0, 0, 0, 0, 0, (u32)(c), 0, 0, 0)
#define gethostbyname(n)         X(SockBase, -210, 0, 0, 0, 0, 0, (u32)(n), 0, 0, 0)

struct sockaddr_in { u8 len, family; u16 port; u32 addr; u8 zero[8]; };
#define AF_INET 2
#define SOCK_STREAM 1
#define SOCK_DGRAM 2
#define SOL_SOCKET 0xffff
#define SO_BROADCAST 0x20

__attribute__((unused)) static u32 slen(const char *s) { u32 n = 0; while (s[n]) n++; return n; }
static void mcpy(void *d, const void *s, u32 n) { u8 *a = d; const u8 *b = s; while (n--) *a++ = *b++; }
static void mset(void *d, int v, u32 n) { u8 *a = d; while (n--) *a++ = (u8)v; }
/* printf through VPrintf: up to 6 arguments, %s %ld %lu %lx (RawDoFmt) */
static void pf(const char *f, u32 a, u32 b, u32 c, u32 d, u32 e, u32 g)
{
	u32 v[6];
	v[0] = a; v[1] = b; v[2] = c; v[3] = d; v[4] = e; v[5] = g;
	VPrintf(f, v);
}
/* dotted quad of a network-order address into s (16 bytes) */
__attribute__((unused)) static char *ipstr(u32 a, char *s)
{
	char *p = s;
	int i;
	for (i = 24; i >= 0; i -= 8) {
		u32 v = (a >> i) & 255;
		if (v >= 100) *p++ = (char)('0' + v / 100);
		if (v >= 10) *p++ = (char)('0' + v / 10 % 10);
		*p++ = (char)('0' + v % 10);
		if (i) *p++ = '.';
	}
	*p = 0;
	return s;
}
__attribute__((unused)) static char *cat(char *d, const char *s) { while (*s) *d++ = *s++; *d = 0; return d; }
__attribute__((unused)) static char *catnum(char *d, u32 v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v); while (n) *d++ = t[--n]; *d = 0; return d; }
