/* cputest: the cartridge's private vector table and 68000 compatibility (cart/vbr.c, cart/m68k.c),
 * from an AmigaDOS program. Run it from S:User-Startup ("cputest"); it reports on the cartridge's
 * serial console (RTGINFO[8] puts_, RTGINFO[9] hex, cart/vecs.c):
 *  1. MOVE from SR in user mode to Dn, (An) and -(A7): goes on, the S bit clear.
 *  2. RTE of a 6-byte 68000 frame with an invalid format word behind it: the format error a 68040
 *     raises there (entered by hand through vector 14: qemu's RTE takes any format) is finished as
 *     a 68000 RTE, the word stays on the stack.
 *  3. A TRAP #15 handler written at $BC(VBR), VBR read with MOVEC: the trap reaches it, the slot
 *     of the private table keeps the cartridge's value; writing the value read back restores it.
 *  4. A level-4 handler written at $70(VBR): an AUD3 interrupt (INTREQ bit 10 set by the program,
 *     INTENA AUD3 on) reaches it as an autovector, at IPL 4.
 * Built by "make cputest" (bench/), position independent, one hunk, no relocations. */
typedef unsigned short u16;
typedef unsigned int u32;

#define RTGINFO ((volatile u32 *)0x00F7F100)
static void say(const char *s) { if (RTGINFO[8]) ((void (*)(const char *))RTGINFO[8])(s); }
static void hx(u32 v, int n) { if (RTGINFO[9]) ((void (*)(u32, int))RTGINFO[9])(v, n); }

/* u32 super(fn): fn run by exec Supervisor() (LVO -30), d0 back; an assembler function, so that
 * a5/a6 are never register variables of a C function (GCC may use a6 as its frame pointer) */
u32 super(void (*fn)(void));
__asm__("	.text\n"
	"	.globl	super\n"
	"super:	movem.l	%a5-%a6, -(%sp)\n"
	"	move.l	12(%sp), %a5\n"
	"	move.l	4.w, %a6\n"
	"	jsr	-30(%a6)\n"
	"	movem.l	(%sp)+, %a5-%a6\n"
	"	rts\n");
extern void sv_vbr(void), sv_rte(void), trap_h(void), l4_h(void);
extern volatile u32 trap_c, l4_c, l4_sr;
__asm__(
	"	.text\n"
	"sv_vbr:	movec	%vbr, %d0\n"
	"	rte\n"
	"sv_rte:	move.w	#0xF000, -(%sp)\n"           /* the word a 68040 reads as the format: invalid */
	"	pea	1f(%pc)\n"
	"	move.w	%sr, -(%sp)\n"
	/* the format error such an RTE raises on a 68040, entered by hand (qemu's 68040 RTE takes any
	 * format without the exception): format 0 frame, vector offset $38, PC at the RTE */
	"	move.w	#0x0038, -(%sp)\n"
	"	pea	2f(%pc)\n"
	"	move.w	%sr, -(%sp)\n"
	"	movec	%vbr, %a0\n"
	"	move.l	0x38(%a0), %a0\n"
	"	jmp	(%a0)\n"
	"2:	rte\n"
	"1:	moveq	#0, %d0\n"
	"	move.w	(%sp)+, %d0\n"
	"	rte\n"
	"trap_h:	move.l	%a0, -(%sp)\n"                  /* position independent: no absolute addresses */
	"	lea	trap_c(%pc), %a0\n"
	"	addq.l	#1, (%a0)\n"
	"	move.l	(%sp)+, %a0\n"
	"	rte\n"
	"l4_h:	move.l	%a0, -(%sp)\n"
	"	lea	l4_sr(%pc), %a0\n"
	"	move.w	4(%sp), (%a0)\n"                     /* the stacked SR */
	"	move.w	%sr, 2(%a0)\n"
	"	lea	l4_c(%pc), %a0\n"
	"	addq.l	#1, (%a0)\n"
	"	move.w	#0x0400, 0xDFF09C\n"                 /* INTREQ: AUD3 off */
	"	move.l	(%sp)+, %a0\n"
	"	rte\n"
	"	.data\n"
	"	.even\n"
	"trap_c:	.long 0\n"
	"l4_c:	.long 0\n"
	"l4_sr:	.long 0\n"
	"	.text\n");

static int errors;
static void check(int ok, const char *what) { say(ok ? "[cputest] ok: " : "[cputest] FAIL: "); say(what); say("\n"); if (!ok) errors++; }

__attribute__((section(".text.entry"))) int _start(void)
{
	u16 v1 = 0, v2 = 0x5555, v3 = 0;
	u32 vbr, old, r;
	say("[cputest] start\n");

	__asm__ volatile("move.w %%sr, %0" : "=d"(v1));
	__asm__ volatile("move.w %%sr, (%0)" :: "a"(&v2) : "memory");
	__asm__ volatile("move.w %%sr, -(%%sp)\n\tmove.w (%%sp)+, %0" : "=d"(v3));
	say("[cputest] MOVE from SR "); hx(v1, 4); say(" "); hx(v2, 4); say(" "); hx(v3, 4); say("\n");
	check(!(v1 & 0x2000) && !(v2 & 0x2000) && v2 != 0x5555 && !(v3 & 0x2000), "MOVE from SR in user mode");

	r = super(sv_rte);
	check(r == 0xF000, "68000 RTE after a format error");

	vbr = super(sv_vbr);
	say("[cputest] VBR $"); hx(vbr, 8); say("\n");
	old = *(volatile u32 *)(vbr + 0xBC);
	*(volatile u32 *)(vbr + 0xBC) = (u32)trap_h;
	check(*(volatile u32 *)(vbr + 0xBC) == old, "slot $BC of the CPU's table kept after a write");
	__asm__ volatile("trap #15" ::: "memory");
	check(trap_c == 1, "TRAP #15 to the handler written at $BC(VBR)");
	*(volatile u32 *)(vbr + 0xBC) = old;

	old = *(volatile u32 *)(vbr + 0x70);
	*(volatile u32 *)(vbr + 0x70) = (u32)l4_h;
	*(volatile u16 *)0xDFF09A = 0x8400;           /* INTENA: AUD3 on */
	*(volatile u16 *)0xDFF09C = 0x8400;           /* INTREQ: AUD3 */
	{
		volatile u32 n;
		for (n = 0; n < 2000000 && !l4_c; n++) ;
	}
	*(volatile u16 *)0xDFF09A = 0x0400;
	*(volatile u32 *)(vbr + 0x70) = old;
	say("[cputest] level 4: "); hx(l4_c, 4); say(" frame SR "); hx(l4_sr >> 16, 4); say(" handler SR "); hx(l4_sr & 0xFFFF, 4); say("\n");
	check(l4_c >= 1 && (l4_sr & 0x0700) == 0x0400 && !((l4_sr >> 16) & 0x2000), "level-4 handler written at $70(VBR) entered at IPL 4");

	say("[cputest] done, errors "); hx((u32)errors, 4); say("\n");
	return 0;
}
