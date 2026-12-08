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
 *  5. An A-line handler written at $28(VBR): an A-line word that is no Line-A site of the extension
 *     (cart/cart.S aline_hook, analysis/gap-plan.md G5a) reaches it, the frame's PC at the word; the
 *     slot of the private table keeps the cartridge's value.
 * "cputest INFO": one line instead, "[cputest] AttnFlags $xxxx CacheControl $xxxxxxxx" (exec
 * ExecBase +296; CacheControl(0, 0) gives the cache bits), for the CPU Options test; with REBOOT
 * also ColdReboot on the cartridge's second boot of the session (HWINFO[13] = 2), once the mouse button
 * is held (CIA-A PRA bit 6 low; at most 500 frames, about 10 s): the CPU Options test presses it when
 * the INFO line appears, and a press that came after the reboot had begun was seen by neither boot,
 * so the menu did not open (tests/run.py t_cpumenu; the faster the reboot, the more often).
 * Built by "make cputest" (bench/), position independent, one hunk, no relocations. */
typedef unsigned short u16;
typedef unsigned int u32;

#include "../cart/diag.h"
#define RTGINFO ((volatile u32 *)0x00F7F100)
static void say(const char *s) { if (RTGINFO[8]) ((void (*)(const char *))RTGINFO[8])(s); }
static void hx(u32 v, int n) { if (RTGINFO[9]) ((void (*)(u32, int))RTGINFO[9])(v, n); }

/* u32 super(fn): fn run by exec Supervisor() (LVO -30), d0 back */
static u32 super(void (*fn)(void))
{
	register u32 d0 __asm__("d0");
	register void (*a5)(void) __asm__("a5") = fn;
	register void *a6 __asm__("a6") = *(void **)4;
	__asm__ volatile("jsr -30(%%a6)" : "=d"(d0) : "a"(a5), "a"(a6) : "d1", "a0", "a1", "memory", "cc");
	return d0;
}
extern void sv_vbr(void), sv_rte(void), trap_h(void), l4_h(void), al_h(void);
extern volatile u32 trap_c, l4_c, l4_sr, al_c, al_pc;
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
	"al_h:	move.l	%a0, -(%sp)\n"                  /* A-line: count, the frame's PC, step over the word */
	"	lea	al_c(%pc), %a0\n"
	"	addq.l	#1, (%a0)\n"
	"	move.l	6(%sp), 4(%a0)\n"
	"	addq.l	#2, 6(%sp)\n"
	"	move.l	(%sp)+, %a0\n"
	"	rte\n"
	"	.data\n"
	"	.even\n"
	"al_c:	.long 0\n"
	"al_pc:	.long 0\n"
	"trap_c:	.long 0\n"
	"l4_c:	.long 0\n"
	"l4_sr:	.long 0\n"
	"	.text\n");

static int errors;
static void check(int ok, const char *what) { say(ok ? "[cputest] ok: " : "[cputest] FAIL: "); say(what); say("\n"); if (!ok) errors++; }

/* the entry: AmigaDOS passes the argument line in a0, its length in d0 */
__asm__(
	"	.section .text.entry, \"ax\"\n"
	"	.globl	_start\n"
	"_start:	move.l	%d0, -(%sp)\n"
	"	move.l	%a0, -(%sp)\n"
	"	bsr.l	cmain\n"
	"	addq.l	#8, %sp\n"
	"	rts\n"
	"	.text\n");

static int has(const char *a, u32 n, const char *w)
{
	u32 i, k;
	for (i = 0; i < n; i++) {
		for (k = 0; w[k] && i + k < n && (a[i + k] & 0xDF) == w[k]; k++) ;
		if (!w[k]) return 1;
	}
	return 0;
}

/* exec call with no arguments in a0/a1: a6 saved and loaded inside the asm (GCC may use it) */
static u32 exec2(int lvo, u32 d0v, u32 d1v)
{
	register u32 d0 __asm__("d0") = d0v;
	register u32 d1 __asm__("d1") = d1v;
	__asm__ volatile("move.l %%a6, -(%%sp)\n\tmove.l 4.w, %%a6\n\tjsr (%%a6, %2.l)\n\tmove.l (%%sp)+, %%a6"
	                 : "+d"(d0), "+d"(d1) : "d"(lvo) : "a0", "a1", "memory", "cc");
	return d0;
}

static volatile u32 *dx_cell(unsigned id)
{
	const struct dx_tab *t = (const struct dx_tab *)RTGINFO[DX_SLOT];
	u32 p, i;
	if (!t || t->magic != DX_MAGIC) return 0;
	for (p = 0; p < t->nparts && p < 8; p++)
		for (i = 0; i < t->part[p].n; i++)
			if (t->part[p].ent[i].id == id) return (volatile u32 *)t->part[p].ent[i].addr;
	return 0;
}

static int info(int reboot)
{
	u16 af = *(volatile u16 *)(*(volatile u32 *)4 + 296);
	u32 cc = exec2(-648, 0, 0);                         /* CacheControl(0, 0): the cache bits */
	say("[cputest] AttnFlags $"); hx(af, 4); say(" CacheControl $"); hx(cc, 8); say("\n");
	if (reboot && *(volatile u32 *)0x00F7F034 == 2) {   /* HWINFO[13]: the cartridge's boot count */
		volatile u32 *fr = dx_cell(D_FRAMES);
		u32 f0 = fr ? *fr : 0;
		while ((*(volatile unsigned char *)0x00BFE001 & 0x40) && fr && *fr - f0 < 500) ;
		say("[cputest] ColdReboot\n");
		exec2(-726, 0, 0);
	}
	return 0;
}

int cmain(const char *arg, u32 len)
{
	u16 v1 = 0, v2 = 0x5555, v3 = 0;
	u32 vbr, old, r;
	if (has(arg, len, "INFO")) return info(has(arg, len, "REBOOT"));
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

	old = *(volatile u32 *)(vbr + 0x28);
	*(volatile u32 *)(vbr + 0x28) = (u32)al_h;
	check(*(volatile u32 *)(vbr + 0x28) == old, "slot $28 of the CPU's table kept after a write");
	{
		u32 at;
		__asm__ volatile("lea 1f(%%pc), %0\n1:\t.short 0xA123" : "=a"(at) :: "memory");
		say("[cputest] A-line: "); hx(al_c, 4); say(" at "); hx(al_pc, 8); say(" word at "); hx(at, 8); say("\n");
		check(al_c == 1 && al_pc == at, "A-line word that is no Line-A site to the handler written at $28(VBR)");
	}
	*(volatile u32 *)(vbr + 0x28) = old;

	say("[cputest] done, errors "); hx((u32)errors, 4); say("\n");
	return 0;
}
