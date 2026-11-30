/* clocktest: system time against the host clock. Prints "[clk] <secs> <micros> <eclock low> <CIA-A TOD>" (hex)
 * from timer.device GetSysTime and ReadEClock every 2 s (dos Delay) for count lines; the host timestamps the lines on
 * the console and fits the drift (Amiga seconds per host second). Built by "make clocktest" (bench/),
 * position independent, one hunk; run it from S:User-Startup ("Run >NIL: clocktest"). */
typedef unsigned int u32;
#define RTGINFO ((volatile u32 *)0x00F7F100)
static void say(const char *s) { if (RTGINFO[8]) ((void (*)(const char *))RTGINFO[8])(s); }
static __attribute__((noinline)) u32 openlib(u32 eb, const char *name)
{
	register u32 a6 __asm__("a6") = eb;
	register const char *a1 __asm__("a1") = name;
	register u32 d0 __asm__("d0") = 0;
	__asm__ volatile("jsr -552(%%a6)" : "+d"(d0), "+a"(a1) : "a"(a6) : "d1", "a0", "memory", "cc");
	return d0;
}
static __attribute__((noinline)) u32 opendev(u32 eb, const char *name, u32 *io)
{
	register u32 a6 __asm__("a6") = eb;
	register const char *a0 __asm__("a0") = name;
	register u32 *a1 __asm__("a1") = io;
	register u32 d0 __asm__("d0") = 0;        /* UNIT_MICROHZ */
	register u32 d1 __asm__("d1") = 0;
	__asm__ volatile("jsr -444(%%a6)" : "+d"(d0), "+d"(d1), "+a"(a0), "+a"(a1) : "a"(a6) : "memory", "cc");
	return d0;
}
static __attribute__((noinline)) void getsystime(u32 tb, u32 *tv)
{
	register u32 a6 __asm__("a6") = tb;
	register u32 *a0 __asm__("a0") = tv;
	__asm__ volatile("jsr -66(%%a6)" : "+a"(a0) : "a"(a6) : "d0", "d1", "a1", "memory", "cc");
}
static __attribute__((noinline)) void readeclock(u32 tb, u32 *ev)
{
	register u32 a6 __asm__("a6") = tb;
	register u32 *a0 __asm__("a0") = ev;
	__asm__ volatile("jsr -60(%%a6)" : "+a"(a0) : "a"(a6) : "d0", "d1", "a1", "memory", "cc");
}
static __attribute__((noinline)) void delay(u32 dos, u32 ticks)
{
	register u32 a6 __asm__("a6") = dos;
	register u32 d1 __asm__("d1") = ticks;
	__asm__ volatile("jsr -198(%%a6)" : "+d"(d1) : "a"(a6) : "d0", "a0", "a1", "memory", "cc");
}
static void hex8(char *p, u32 v) { int i; for (i = 7; i >= 0; i--, v >>= 4) p[i] = "0123456789abcdef"[v & 15]; }
/* entry: a0 = argument line (AmigaDOS); "tod" first sets CIA-A TOD to $31FF00, 5 s before the count
 * where timer.device's Tics2Time (divu.w by 50) overflows when the TOD alarm never resets it */
__asm__(".section .text.entry\n\t.globl _start\n_start:\n\tmove.l %a0,-(%sp)\n\tbsr.w clk_main\n\taddq.l #4,%sp\n\trts\n\t.text");
int clk_main(const char *args)
{
	static const char dosname[] = "dos.library", tname[] = "timer.device";
	u32 io[10] = { 0 };                   /* struct timerequest (40 bytes) */
	u32 eb = *(volatile u32 *)4, dos, tb, tv[2], ev[2];
	char line[48] = "[clk] ........ ........ ........ ......\n";
	volatile unsigned char *ciaa = (volatile unsigned char *)0x00BFE001;
	char tod[8];
	int i, k;
	dos = openlib(eb, dosname);
	if (!dos || opendev(eb, tname, io)) { say("[clk] open failed\n"); return 0; }
	tb = io[5];                                               /* io_Device */
	if (args[0] == 't' && args[1] == 'o' && args[2] == 'd') {
		ciaa[0xA00] = 0x31; ciaa[0x900] = 0xFF; ciaa[0x800] = 0x00;     /* TODHI, TODMID, TODLO */
		say("[clk] TOD-A set to $31FF00\n");
	}
	for (i = 0; i < 400; i++) {
		getsystime(tb, tv);
		readeclock(tb, ev);
		hex8(line + 6, tv[0]); hex8(line + 15, tv[1]); hex8(line + 24, ev[1]);
		hex8(tod, (u32)ciaa[0xA00] << 16 | (u32)ciaa[0x900] << 8 | ciaa[0x800]);
		for (k = 0; k < 6; k++) line[33 + k] = tod[2 + k];
		say(line);
		delay(dos, 100);
	}
	return 0;
}
