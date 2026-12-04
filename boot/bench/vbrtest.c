/* vbrtest: the virtual VBR 0 of WHDLoad (cart/vbr.c vbr_movec), run as C:WHDLoad on a test volume (the
 * cartridge reroutes MOVEC VBR only in a task of that name). In supervisor mode through exec
 * Supervisor() (LVO -30): a write into page 0 above the vectors ($800), as WHDLoad clears the program's
 * memory, makes the cartridge reroute this program's MOVEC to and from VBR; MOVEC D0,VBR with 0, then
 * MOVEC VBR,D1 reads 0 while the CPU stays on the cartridge's table; a TRAP #0 with its handler written
 * at $80 and the supervisor stack at $600, in page 0 (WHDLoad's Kickstart emulation keeps its stack at
 * $400: a frame stacked into a write-protected page 0 halts the CPU); MOVEC of the old value back.
 * Result on the debug console (RTGINFO[8]). Built by "make vbrtest", position independent, one hunk. */
typedef unsigned int u32;
#define RTGINFO ((volatile u32 *)0x00F7F100)
static void say(const char *s) { if (RTGINFO[8]) ((void (*)(const char *))RTGINFO[8])(s); }

u32 vtest(void);                        /* bit 0: VBR read 0 after MOVEC 0, bit 1: the trap taken, bit 2: the MOVEC rerouted */
__asm__(
"	.globl	vtest\n"
"vtest:\n"
"	movem.l	%d2-%d6/%a2-%a6, -(%sp)\n"
"	move.l	4.w, %a6\n"
"	lea	1f(%pc), %a5\n"
"	jsr	-30(%a6)\n"
"	movem.l	(%sp)+, %d2-%d6/%a2-%a6\n"
"	rts\n"
"1:	move.w	%sr, %d6\n"
"	ori.w	#0x0700, %sr\n"
"	clr.l	0x800.w\n"
"	movec	%vbr, %d2\n"
"	moveq	#0, %d0\n"
"4:	movec	%d0, %vbr\n"
"	moveq	#-1, %d1\n"
"	movec	%vbr, %d1\n"
"	moveq	#0, %d4\n"
"	tst.l	%d1\n"
"	bne.s	2f\n"
"	moveq	#1, %d4\n"
"2:	move.l	0x80.w, %d5\n"
"	lea	3f(%pc), %a0\n"
"	move.l	%a0, 0x80.w\n"
"	move.l	%sp, %a3\n"
"	lea	0x600.w, %sp\n"
"	moveq	#0, %d3\n"
"	trap	#0\n"
"	move.l	%a3, %sp\n"
"	move.l	%d5, 0x80.w\n"
"	movec	%d2, %vbr\n"
"	or.l	%d3, %d4\n"
"	move.w	4b+2(%pc), %d0\n"
"	and.w	#0x0FFF, %d0\n"
"	cmp.w	#0x0FFF, %d0\n"
"	bne.s	5f\n"
"	addq.l	#4, %d4\n"
"5:\n"
"	move.l	%d4, %d0\n"
"	move.w	%d6, %sr\n"
"	rte\n"
"3:	moveq	#2, %d3\n"
"	rte\n");

int _start(void) __attribute__((section(".text.entry")));    /* offset 0: the load file's entry (mkhunk.py) */
int _start(void)
{
	static char msg[] = "[vbrtest] VBR read 0: ?, trap on a page-0 stack: ?, MOVEC rerouted: ?\n";
	u32 r;
	say("[vbrtest] start\n");
	r = vtest();
	msg[22] = (r & 1) ? 'y' : 'n';
	msg[49] = (r & 2) ? 'y' : 'n';
	msg[68] = (r & 4) ? 'y' : 'n';
	say(msg);
	return 0;
}
