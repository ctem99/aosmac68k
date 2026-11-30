/* cdtest: cd.device check (cd32/cdd.c) on the disc in the first CD-ROM drive. Prints to the
 * cartridge's serial console (RTGINFO[8] puts_, RTGINFO[9] hex, cart/vecs.c): CD_INFO status, the
 * TOC (CD_TOCLSN), CD_READ of the primary volume descriptor (sector 16, "CD001") and of 100 bytes at an
 * odd offset against it, CD_READXL over three nodes with an IntCode counter, and CD_PLAYTRACK of
 * track 2 (track 1 on a one-track disc) with CD_QCODELSN after 2 s, CD_PAUSE on and off, AbortIO. Commands and
 * structures: devices/cd.h. Built by "make cd32" (bench/), position independent, one hunk. */
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;

#define RTGINFO ((volatile u32 *)0x00F7F100)
static void say(const char *s) { if (RTGINFO[8]) ((void (*)(const char *))RTGINFO[8])(s); }
static void hx(u32 v, int n) { if (RTGINFO[9]) ((void (*)(u32, int))RTGINFO[9])(v, n); }

static u32 ex(int lvo, u32 d0, u32 d1, u32 a0, u32 a1)
{
	register u32 r0 __asm__("d0") = d0;
	register u32 r1 __asm__("d1") = d1;
	register u32 ra0 __asm__("a0") = a0;
	register u32 ra1 __asm__("a1") = a1;
	register u32 a6 __asm__("a6") = *(u32 *)4;
	register int off __asm__("d2") = lvo;
	__asm__ volatile("jsr 0(%%a6,%%d2.l)" : "+d"(r0), "+d"(r1), "+a"(ra0), "+a"(ra1) : "a"(a6), "d"(off) : "memory", "cc");
	return r0;
}
#define L(p, o) (*(volatile u32 *)((u32)(p) + (o)))
#define W(p, o) (*(volatile u16 *)((u32)(p) + (o)))
#define B(p, o) (*(volatile u8 *)((u32)(p) + (o)))

static volatile u32 xl_calls;
static void xl_int(void) { xl_calls++; }

static int run(u32 io, int cmd, u32 data, u32 len, u32 off)
{
	W(io, 28) = (u16)cmd; L(io, 40) = data; L(io, 36) = len; L(io, 44) = off;
	ex(-456, 0, 0, 0, io);                       /* DoIO */
	return (signed char)B(io, 31);
}
static void delay_ticks(u32 dos, u32 t)
{
	register u32 d1 __asm__("d1") = t;
	register u32 a6 __asm__("a6") = dos;
	__asm__ volatile("jsr -198(%%a6)" : "+d"(d1) : "a"(a6) : "d0", "a0", "a1", "memory", "cc");
}

__attribute__((section(".text.entry"))) int _start(void)
{
	static u8 buf[4096], odd[100], info[34], toc[6 * 101], q[12];
	static u32 nodes[3][7], list[3], tags[4];
	u32 port = ex(-666, 0, 0, 0, 0), io = port ? ex(-654, 48, 0, port, 0) : 0;
	u32 io2 = port ? ex(-654, 48, 0, port, 0) : 0, dos = ex(-552, 36, 0, 0, (u32)"dos.library"), i;
	int e, ntr;
	say("[cdtest] start\n");
	if (!io || !io2 || ex(-444, 0, 0, (u32)"cd.device", io)) { say("[cdtest] Not opened: cd.device\n"); return 20; }
	for (i = 20; i < 48; i++) B(io2, i) = B(io, i);
	e = run(io, 32, (u32)info, 34, 0);
	say("[cdtest] CD_INFO err "); hx(e, 2); say(" status "); hx(W(info, 24), 4); say(" xlspeed "); hx(W(info, 4), 4); say("\n");
	e = run(io, 35, (u32)toc, 101, 0);
	ntr = toc[1];
	say("[cdtest] CD_TOCLSN err "); hx(e, 2); say(" entries "); hx(L(io, 32), 2); say(" first "); hx(toc[0], 2);
	say(" last "); hx(toc[1], 2); say(" leadout "); hx(L(toc, 2), 8); say("\n");
	for (i = 1; i <= (u32)ntr && i < 100; i++) {
		say("[cdtest]   track "); hx(toc[6 * i + 1], 2); say(" ctladr "); hx(toc[6 * i], 2);
		say(" lsn "); hx(L(toc, 6 * i + 2), 8); say("\n");
	}
	e = run(io, 2, (u32)buf, 2048, 16 * 2048);
	say("[cdtest] CD_READ pvd err "); hx(e, 2); say(" id ");
	say(buf[1] == 'C' && buf[2] == 'D' && buf[3] == '0' && buf[4] == '0' && buf[5] == '1' ? "CD001" : "wrong");
	buf[72] = 0; say(" volume "); say((char *)buf + 40); say("\n");
	e = run(io, 2, (u32)odd, 100, 16 * 2048 + 1);
	for (i = 0; i < 100 && odd[i] == buf[i + 1]; i++) ;
	say("[cdtest] CD_READ odd offset err "); hx(e, 2); say(i == 100 ? " same\n" : " differs\n");
	tags[0] = 3; tags[1] = 150; tags[2] = 0; tags[3] = 0;              /* TAGCD_READXLSPEED 150 */
	e = run(io, 33, (u32)tags, 0, 0);
	say("[cdtest] CD_CONFIG err "); hx(e, 2); say("\n");
	/* list: lh_Head, lh_Tail (0), lh_TailPred; nodes: succ, pred, Buffer, Length, Actual, IntData, IntCode */
	for (i = 0; i < 3; i++) {
		nodes[i][0] = i < 2 ? (u32)nodes[i + 1] : (u32)&list[1];
		nodes[i][2] = (u32)buf + 1000 * i; nodes[i][3] = 1000; nodes[i][4] = 0; nodes[i][5] = 0; nodes[i][6] = (u32)xl_int;
	}
	list[0] = (u32)nodes[0]; list[1] = 0; list[2] = (u32)nodes[2];
	e = run(io, 36, (u32)list, 0, 16 * 2048);
	say("[cdtest] CD_READXL err "); hx(e, 2); say(" actual "); hx(L(io, 32), 8); say(" intcode calls "); hx(xl_calls, 2);
	say(buf[1] == 'C' && buf[5] == '1' ? " data ok\n" : " data wrong\n");
	if (ntr >= 1) {                              /* track 2, or the data track 1: a timed play */
		W(io2, 28) = 37; L(io2, 44) = ntr >= 2 ? 2 : 1; L(io2, 36) = 1;
		ex(-462, 0, 0, 0, io2);                  /* SendIO CD_PLAYTRACK */
		say("[cdtest] CD_PLAYTRACK sent\n");
		delay_ticks(dos, 100);
		e = run(io, 43, (u32)q, 12, 0);
		say("[cdtest] CD_QCODELSN err "); hx(e, 2); say(" track "); hx(q[1], 2); say(" rel "); hx(L(q, 4), 8); say(" abs "); hx(L(q, 8), 8); say("\n");
		e = run(io, 40, 0, 1, 0);
		say("[cdtest] CD_PAUSE on err "); hx(e, 2); say("\n");
		delay_ticks(dos, 50);
		e = run(io, 40, 0, 0, 0);
		say("[cdtest] CD_PAUSE off err "); hx(e, 2); say(" was "); hx(L(io, 32), 2); say("\n");
		e = run(io, 32, (u32)info, 34, 0);
		say("[cdtest] CD_INFO status "); hx(W(info, 24), 4); say("\n");
		say("[cdtest] CheckIO "); hx(ex(-468, 0, 0, 0, io2), 8); say("\n");
		ex(-480, 0, 0, 0, io2);                  /* AbortIO */
		ex(-474, 0, 0, 0, io2);                  /* WaitIO */
		say("[cdtest] CD_PLAYTRACK after AbortIO err "); hx(B(io2, 31), 2); say("\n");
	}
	ex(-450, 0, 0, 0, io);                       /* CloseDevice */
	say("[cdtest] end\n");
	return 0;
}
