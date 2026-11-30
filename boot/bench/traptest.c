/* traptest: one instruction that traps twice in the cartridge's write trap (cart/chip.c trace_one).
 * With VBR 0 (as WHDLoad's installed program with NoVBRMove) the VIA1 tick makes the custom page
 * invalid, so a read of it traps (custom_rmode); "move.w $DFF006,$3FC.w" then traps a second time for
 * its write into page 0. The instruction runs traced at IPL 7, and the trace gives the program back
 * the IPL it had before the first trap: 0 here. Taken from the frame of the second trap (IPL 7
 * already), it is 7, and the program runs on with no interrupt (Zool 2 waits in its main loop).
 * Then, still on VBR 0, BPLCON0 with LACE (bit 2): VPOSR LOF (bit 15) alternates from frame to
 * frame (HRM "Interlaced mode"; vecs.c lof), so both values are read within 200000 reads (Alien
 * Breed Tower Assault waits for a short frame). BPLCON0's cell gets its value back.
 * Steps, in supervisor mode through exec Supervisor() (LVO -30): VBR 0, IPL 0, wait until the VIA1
 * tick has moved VHPOSR (the tick sets the read trap), the instruction, the IPL read, the LOF reads,
 * VBR and SR back; vector 255 ($3FC, not used) keeps its value. The Amiga vector table stays page 0 afterwards
 * (vecs.c vecs_service1 at VBR 0). Result on the debug console (RTGINFO[8]). Built by "make
 * traptest", position independent, one hunk. */
typedef unsigned int u32;
#define RTGINFO ((volatile u32 *)0x00F7F100)
static void say(const char *s) { if (RTGINFO[8]) ((void (*)(const char *))RTGINFO[8])(s); }

u32 twotrap(void);                      /* IPL after the instruction | LOF values seen << 16 (1: set, 2: clear) */
__asm__(
"	.globl	twotrap\n"
"twotrap:\n"
"	movem.l	%d2-%d7/%a5-%a6, -(%sp)\n"
"	move.l	4.w, %a6\n"
"	lea	1f(%pc), %a5\n"
"	jsr	-30(%a6)\n"
"	movem.l	(%sp)+, %d2-%d7/%a5-%a6\n"
"	rts\n"
"1:	move.w	%sr, %d3\n"
"	ori.w	#0x0700, %sr\n"
"	movec	%vbr, %d2\n"
"	move.l	0x3FC.w, %d4\n"
"	moveq	#0, %d0\n"
"	movec	%d0, %vbr\n"
"	move.w	0xDFF006, %d1\n"
"	move.w	#0x2000, %sr\n"
"2:	cmp.w	0xDFF006, %d1\n"
"	beq.s	2b\n"
"	move.w	0xDFF006, 0x3FC.w\n"
"	move.w	%sr, %d0\n"
"	move.w	0xDFF100, %d5\n"
"	move.w	#0x0204, 0xDFF100\n"
"	moveq	#0, %d6\n"
"	move.l	#200000, %d7\n"
"3:	moveq	#1, %d1\n"
"	tst.w	0xDFF004\n"
"	bmi.s	4f\n"
"	moveq	#2, %d1\n"
"4:	or.l	%d1, %d6\n"
"	cmp.l	#3, %d6\n"
"	beq.s	5f\n"
"	subq.l	#1, %d7\n"
"	bne.s	3b\n"
"5:	move.w	%d5, 0xDFF100\n"
"	ori.w	#0x0700, %sr\n"
"	move.l	%d4, 0x3FC.w\n"
"	movec	%d2, %vbr\n"
"	move.w	%d3, %sr\n"
"	lsr.w	#8, %d0\n"
"	and.l	#7, %d0\n"
"	swap	%d6\n"
"	or.l	%d6, %d0\n"
"	rte\n");

int _start(void) __attribute__((section(".text.entry")));    /* offset 0: the load file's entry (mkhunk.py) */
int _start(void)
{
	static char msg[] = "[traptest] IPL after the instruction: ?\n";
	static char lof[] = "[traptest] LOF values with LACE: ?\n";
	u32 r;
	say("[traptest] start\n");
	r = twotrap();
	msg[38] = (char)('0' + (r & 7));
	say(msg);
	lof[33] = (char)('0' + ((r >> 16) == 3 ? 2 : (r >> 16) ? 1 : 0));
	say(lof);
	return 0;
}
