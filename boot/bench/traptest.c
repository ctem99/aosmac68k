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
 * VBR and SR back; vector 255 ($3FC, not used) keeps its value. Before VBR goes back: a trapped
 * custom-register write at IPL 7 with a pattern in the 128 bytes below sp; the bytes it wrote there
 * (the access fault frame, format 7, 60 bytes; cart.S ISTACKM keeps the handler's registers off that
 * stack). Then at IPL 5, CIA-B timer B one-shot with latch $40 (CIA-B's ICR mask has TB off): ICR
 * read until TB shows, then read once more: an 8520 clears ICR when it is read (chip.c, CIA pages on
 * VBR 0), so TB is gone. CRB gets its value back. Then a level 6 handler written at $78 on VBR 0
 * (vbr.c: the Amiga view of the guarded slot), CIA-B timer B one-shot with TB on in the ICR mask and
 * INTENA EXTER on, IPL 0 until the handler ran: it is entered as an autovector (vector offset $78)
 * at IPL 6, as on an Amiga (vecs.c disp_set: at 5 the VIA1 tick nests under it). Its ICR read and
 * INTREQ write trap at IPL 6. The VBR 0 view of $78 keeps the handler afterwards: a write of the
 * cartridge's value read from the cell changes nothing (vbr.c), and nothing runs on VBR 0 after
 * the test. ICR mask, CRB and INTENA get their values back. Then at IPL 6 (no VIA1 tick), CIA-B
 * timer B one-shot: ICR read until TB shows, then once more (gone); at IPL 7 with TB on in the
 * ICR mask: INTREQR read until EXTER shows (vecs.c cia_live: the CIA timers count on reads at IPL
 * 6-7). Then at IPL 7, CIA-B timer B one-shot from $6000, 52 ms without a CIA read (a loop timed
 * against TB first), then TBHI read until it is below $30: the counts of a gap reach the timers in
 * steps of at most CIA_STEP (vecs.c cia_count), so the poll finds the counter in its window, as
 * graphics.library's TOD test (Kickstart 40.063, $F8C4B8) finds TAHI below $80. Then p1a, the fault contract's
 * cases (cart/chip.c acc_fault_c; analysis/gap-plan.md P1a, [PIT] X1-X4), each checked by its bytes (qemu has no
 * write-back slots, MA or LK, so there they check the data; the real 68040's frames are the Quadra's, HWProbe
 * SPEED FORMS): at IPL 7, MOVE16 into the custom page (COLOR24-31, sprites 4-7) and TAS on its last cell, MOVE16
 * into page 0 (vectors 252-255) and TAS there, a long written at $DFEFFE (its first half in the cells' alias page,
 * the second in the custom page: on a 68040 an MA fault); on VBR 0 TAS on the custom page (invalid there, a locked
 * read), and at IPL 6 (no level 6 handler reads ICR) MOVEM.W from CIA-B ICR after a timer B one-shot: TB seen, gone
 * at the next read. Cells and vectors get their values back. Then the M bit in user mode (analysis/gap-plan.md G3a;
 * [PIT] M5, qemu issue 3486): a chip RAM page of its own; the extension's collector (cart/chip.c chip_mod_pages,
 * found in the diagnostic table, diag.h D_FN_MOD_PAGES, called in supervisor mode through Supervisor()) clears the
 * page's M and flushes it, then in user mode a read of the page (the ATC entry made by a read) and the collector again:
 * M must be clear; the same with a write of the value read right after the read: M must be set. 16 times each (an
 * interrupt that flushes the ATC between the read and the write would hide a wrong result once, not 16 times). With
 * it the result of the extension's own check at the start (diag.h D_MBIT_SELF). Then the Line-A sites (analysis/gap-plan.md
 * G5a; cart/cart.S aline_hook, cart/vbr.c aline_site): eight writes of this program made sites through the diagnostic
 * table (diag.h D_FN_ALINE, in supervisor mode), each run in user mode and checked by the cells it wrote: BLTAFWM by
 * "move.w d1,$44(a0)" (N and Z of the CCR after it as MOVE sets them), BLTCPT by a long, INTENA off by "move.w
 * #$4000,$9A(a0)" and on again by "move.w #$C000,$DFF09A" (INTENAR: custom_write ran), BLTBPT by "move.l
 * #imm,$4C(a0)", BLTALWM from an address register, BLTAFWM by "move.w 2(a1),$44(a0)" (a d16(As) source, G5b: N of the
 * CCR) and BLTBPT by "move.l -4(a1),$4C(a0)"; the first with a0 pointing into RAM (the plain write), and in
 * supervisor mode; the extension's count of Line-A writes (D_ALINE_N) grown by at least the nine of the first six
 * (Kickstart's own sites, G5b, may run in an interrupt meanwhile); on VBR 0 (the CPU's vector
 * table is page 0, its slot $28 guarded by the extension: cart/vbr.c vbr_guard_low) the first site again, and
 * another A-line word, which reaches the handler written at $28 (passed on); exec's handler goes back as the VBR 0
 * view of $28 (read from vbr_tab's page, cart/vecs.h VBR_EXEC); last the sites put back, their opcode words as
 * before. Last, at task level: SERPER written, then 50 frames counted on VHPOSR. The Amiga vector table stays page 0 afterwards
 * (vecs.c vecs_service1 at VBR 0). Result on the debug console (RTGINFO[8]). Built by "make
 * traptest", position independent, one hunk. */
typedef unsigned int u32;
#include "../cart/diag.h"
#define RTGINFO ((volatile u32 *)0x00F7F100)
static void say(const char *s) { if (RTGINFO[8]) ((void (*)(const char *))RTGINFO[8])(s); }

u32 twotrap(void);                      /* IPL after the instruction | bytes written below sp by a trapped
                                         * write << 8 | LOF values seen << 16 (1: set, 2: clear) | ICR << 24
                                         * (1: CIA-B TB seen, 2: still set at the next read) */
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
"	move.l	%sp, %a0\n"				/* 128 bytes below sp: a pattern */
"	moveq	#31, %d1\n"
"6:	move.l	#0x5AA55AA5, -(%a0)\n"
"	dbf	%d1, 6b\n"
"	move.w	%d5, 0xDFF100\n"			/* a trapped write at IPL 7 */
"	moveq	#32, %d1\n"
"7:	cmp.l	#0x5AA55AA5, (%a0)+\n"
"	bne.s	8f\n"
"	subq.l	#1, %d1\n"
"	bne.s	7b\n"
"8:	lsl.l	#2, %d1\n"				/* bytes written below sp */
"	move.l	%d1, %a1\n"
"	move.w	#0x2500, %sr\n"			/* ticks run; PORTS and EXTER wait */
"	move.b	0xBFDF00, %d1\n"
"	move.l	%d1, %a0\n"				/* CIA-B CRB */
"	move.b	#0x00, 0xBFDF00\n"
"	move.b	#0x40, 0xBFD600\n"			/* TB latch $0040 */
"	move.b	#0x00, 0xBFD700\n"
"	tst.b	0xBFDD00\n"
"	move.b	#0x19, 0xBFDF00\n"			/* one-shot, load, start */
"	move.l	#200000, %d7\n"
"9:	move.b	0xBFDD00, %d1\n"
"	btst	#1, %d1\n"
"	bne.s	10f\n"
"	subq.l	#1, %d7\n"
"	bne.s	9b\n"
"	moveq	#0, %d7\n"
"	bra.s	11f\n"
"10:	moveq	#1, %d7\n"				/* TB seen */
"	move.b	0xBFDD00, %d1\n"			/* read again: cleared by the first read */
"	btst	#1, %d1\n"
"	beq.s	11f\n"
"	moveq	#3, %d7\n"
"11:	move.l	%a0, %d1\n"
"	move.b	%d1, 0xBFDF00\n"
"	moveq	#0, %d5\n"
"	move.w	0xDFF01C, %d5\n"			/* INTENAR */
"	swap	%d5\n"
"	move.b	0xBFDF00, %d5\n"			/* CRB */
"	lea	l6_h(%pc), %a5\n"
"	move.l	%a5, 0x78.w\n"			/* level 6 handler at $78, VBR 0 */
"	move.b	#0x00, 0xBFDF00\n"
"	move.b	#0x40, 0xBFD600\n"			/* TB latch $0040 */
"	move.b	#0x00, 0xBFD700\n"
"	tst.b	0xBFDD00\n"
"	move.w	#0xA000, 0xDFF09A\n"			/* INTENA: EXTER on */
"	move.b	#0x82, 0xBFDD00\n"			/* ICR mask: TB on */
"	move.b	#0x19, 0xBFDF00\n"			/* one-shot, load, start */
"	lea	l6_c(%pc), %a5\n"
"	move.l	#200000, %d1\n"
"	move.w	#0x2000, %sr\n"
"12:	tst.l	(%a5)\n"
"	bne.s	13f\n"
"	subq.l	#1, %d1\n"
"	bne.s	12b\n"
"13:	ori.w	#0x0700, %sr\n"
"	move.b	#0x02, 0xBFDD00\n"			/* ICR mask: TB off */
"	move.b	%d5, 0xBFDF00\n"
"	swap	%d5\n"
"	btst	#13, %d5\n"
"	bne.s	14f\n"
"	move.w	#0x2000, 0xDFF09A\n"			/* INTENA: EXTER off, as found */
"14:	move.w	#0x2600, %sr\n"			/* IPL 6: no VIA1 tick */
"	moveq	#0, %d1\n"
"	move.b	0xBFDF00, %d1\n"
"	move.l	%d1, %a5\n"				/* CRB */
"	move.b	#0x00, 0xBFDF00\n"
"	move.b	#0x40, 0xBFD600\n"			/* TB latch $0040 */
"	move.b	#0x00, 0xBFD700\n"
"	tst.b	0xBFDD00\n"
"	move.b	#0x19, 0xBFDF00\n"			/* one-shot, load, start */
"	move.l	#200000, %d1\n"
"15:	move.b	0xBFDD00, %d5\n"
"	btst	#1, %d5\n"
"	bne.s	16f\n"
"	subq.l	#1, %d1\n"
"	bne.s	15b\n"
"	moveq	#0, %d5\n"
"	bra.s	17f\n"
"16:	moveq	#1, %d5\n"				/* TB seen */
"	move.b	0xBFDD00, %d1\n"
"	btst	#1, %d1\n"
"	beq.s	17f\n"
"	moveq	#3, %d5\n"				/* still set at the next read */
"17:	lea	cl_res(%pc), %a0\n"
"	move.b	%d5, (%a0)\n"
"	move.w	#0x2700, %sr\n"			/* IPL 7: INTREQR EXTER from CIA-B TB */
"	move.w	#0x2000, 0xDFF09C\n"
"	move.b	#0x82, 0xBFDD00\n"			/* ICR mask: TB on */
"	move.b	#0x19, 0xBFDF00\n"
"	moveq	#0, %d5\n"
"	move.l	#200000, %d1\n"
"18:	move.w	0xDFF01E, %d5\n"
"	btst	#13, %d5\n"
"	bne.s	19f\n"
"	subq.l	#1, %d1\n"
"	bne.s	18b\n"
"	moveq	#0, %d5\n"
"	bra.s	20f\n"
"19:	moveq	#1, %d5\n"
"20:	move.b	%d5, 1(%a0)\n"
"	tst.b	0xBFDD00\n"				/* TB cleared */
"	move.b	#0x02, 0xBFDD00\n"			/* ICR mask: TB off */
"	move.w	#0x2000, 0xDFF09C\n"			/* INTREQ: EXTER off */
"	movem.l	%d0/%d6-%d7/%a1, -(%sp)\n"
"	move.b	#0x00, 0xBFDF00\n"			/* IPL 7: CIA-B TB continuous from $FFFF */
"	move.b	#0xFF, 0xBFD600\n"
"	move.b	#0xFF, 0xBFD700\n"
"	move.b	#0x11, 0xBFDF00\n"
"	moveq	#7, %d1\n"
"21:	tst.b	0xBFD700\n"				/* reads that count what is owed from before */
"	dbf	%d1, 21b\n"
"	move.l	#1000, %d7\n"
"22:	bsr	rdtb\n"				/* loop of d7 passes timed in E-clock counts (d6) */
"	move.l	%d5, %d6\n"
"	move.l	%d7, %d1\n"
"23:	subq.l	#1, %d1\n"
"	bne.s	23b\n"
"	bsr	rdtb\n"
"	sub.w	%d5, %d6\n"
"	and.l	#0xFFFF, %d6\n"
"	cmp.l	#2000, %d6\n"			/* 2000 counts (2.8 ms): under CIA_STEP, so counted whole */
"	bcc.s	24f\n"
"	add.l	%d7, %d7\n"
"	cmp.l	#0x10000000, %d7\n"
"	bcs.s	22b\n"
"	moveq	#2, %d5\n"				/* the timer did not count: no result */
"	bra.s	28f\n"
"24:	mulu.l	#37000, %d1:%d7\n"			/* passes for 37000 counts (52 ms) */
"	divu.l	%d6, %d1:%d7\n"
"	move.b	#0x00, 0xBFDF00\n"			/* TB one-shot from $6000 */
"	move.b	#0x00, 0xBFD600\n"
"	move.b	#0x60, 0xBFD700\n"
"	tst.b	0xBFDD00\n"
"	move.b	#0x19, 0xBFDF00\n"
"	tst.b	0xBFD700\n"				/* counted up to the start of the gap */
"	move.l	%d7, %d1\n"
"25:	subq.l	#1, %d1\n"				/* 52 ms without a CIA read: the next read counts them */
"	bne.s	25b\n"
"	moveq	#0, %d5\n"
"	move.l	#20000, %d1\n"
"26:	cmp.b	#0x30, 0xBFD700\n"			/* TBHI below $30, as graphics.library's TAHI below $80 */
"	bcs.s	27f\n"
"	subq.l	#1, %d1\n"
"	bne.s	26b\n"
"	bra.s	28f\n"
"27:	moveq	#1, %d5\n"
"28:	move.b	%d5, 2(%a0)\n"
"	tst.b	0xBFDD00\n"				/* TB cleared */
"	movem.l	(%sp)+, %d0/%d6-%d7/%a1\n"
"	move.l	%a5, %d1\n"
"	move.b	%d1, 0xBFDF00\n"			/* CRB back */
"	ori.w	#0x0700, %sr\n"
"	move.l	%d4, 0x3FC.w\n"
"	movec	%d2, %vbr\n"
"	move.w	%d3, %sr\n"
"	lsr.w	#8, %d0\n"
"	and.l	#7, %d0\n"
"	swap	%d6\n"
"	or.l	%d6, %d0\n"
"	move.l	%a1, %d1\n"
"	lsl.l	#8, %d1\n"
"	or.l	%d1, %d0\n"
"	ror.l	#8, %d7\n"
"	or.l	%d7, %d0\n"
"	rte\n"
"rdtb:	move.b	0xBFD700, %d1\n"			/* d5: TB counter (high byte read twice) */
"	moveq	#0, %d5\n"
"	move.b	0xBFD600, %d5\n"
"	cmp.b	0xBFD700, %d1\n"
"	bne.s	rdtb\n"
"	lsl.w	#8, %d1\n"
"	or.w	%d1, %d5\n"
"	rts\n"
"l6_h:	move.l	%a0, -(%sp)\n"				/* position independent: no absolute addresses */
"	lea	l6_sr(%pc), %a0\n"
"	move.w	4(%sp), (%a0)\n"			/* the stacked SR */
"	move.w	%sr, 2(%a0)\n"
"	lea	l6_fv(%pc), %a0\n"
"	move.w	10(%sp), (%a0)\n"			/* format / vector offset */
"	tst.b	0xBFDD00\n"				/* ICR read: TB cleared */
"	move.w	#0x2000, 0xDFF09C\n"			/* INTREQ: EXTER off */
"	lea	l6_c(%pc), %a0\n"
"	addq.l	#1, (%a0)\n"
"	move.l	(%sp)+, %a0\n"
"	rte\n"
"	.data\n"
"	.even\n"
"l6_c:	.long 0\n"
"l6_sr:	.long 0\n"
"l6_fv:	.word 0\n"
"cl_res:	.long 0\n"
"	.text\n");
extern volatile u32 l6_c, l6_sr;
extern volatile unsigned short l6_fv;
extern volatile unsigned char cl_res[4];

u32 p1a(void);                          /* bit 0 MOVE16 into the custom page right, 1 TAS on it, 2 MOVE16 into page 0,
                                         * 3 TAS on it, 4 long across into the custom page, 5 TAS on the custom page on
                                         * VBR 0, 6 MOVEM.W of CIA-B ICR saw TB, 7 TB gone at the next read */
__asm__(
"	.globl	p1a\n"
"p1a:\n"
"	movem.l	%d2-%d7/%a2-%a6, -(%sp)\n"
"	move.l	4.w, %a6\n"
"	lea	1f(%pc), %a5\n"
"	jsr	-30(%a6)\n"
"	movem.l	(%sp)+, %d2-%d7/%a2-%a6\n"
"	rts\n"
"1:	move.w	%sr, %d3\n"
"	ori.w	#0x0700, %sr\n"
"	moveq	#0, %d7\n"
"	lea	p1_buf+15(%pc), %a0\n"
"	move.l	%a0, %d0\n"
"	and.b	#0xF0, %d0\n"
"	move.l	%d0, %a2\n"				/* 16-byte aligned: the line, the colour cells, page 0's */
"	lea	p1_pat(%pc), %a0\n"
"	move.l	(%a0)+, (%a2)\n"
"	move.l	(%a0)+, 4(%a2)\n"
"	move.l	(%a0)+, 8(%a2)\n"
"	move.l	(%a0), 12(%a2)\n"
"	lea	0xDFF1B0, %a3\n"			/* COLOR24-31: sprites 4-7, not the pointer's */
"	move.l	(%a3), 16(%a2)\n"
"	move.l	4(%a3), 20(%a2)\n"
"	move.l	8(%a3), 24(%a2)\n"
"	move.l	12(%a3), 28(%a2)\n"
"	move.l	%a2, %a0\n"
"	move.l	%a3, %a1\n"
"	move16	(%a0)+, (%a1)+\n"			/* MOVE16 into the custom page */
"	bsr	p1_cmp\n"
"	bne.s	2f\n"
"	bset	#0, %d7\n"
"2:	move.w	#0x0055, 14(%a3)\n"
"	tas	14(%a3)\n"				/* TAS on the custom page: Z (bit 7 was clear), the cell $8055 */
"	bne.s	3f\n"
"	cmp.w	#0x8055, 14(%a3)\n"
"	bne.s	3f\n"
"	bset	#1, %d7\n"
"3:	move.l	16(%a2), (%a3)\n"			/* the colours back */
"	move.l	20(%a2), 4(%a3)\n"
"	move.l	24(%a2), 8(%a3)\n"
"	move.l	28(%a2), 12(%a3)\n"
"	lea	0x3F0.w, %a3\n"			/* page 0: vectors 252-255 */
"	move.l	(%a3), 32(%a2)\n"
"	move.l	4(%a3), 36(%a2)\n"
"	move.l	8(%a3), 40(%a2)\n"
"	move.l	12(%a3), 44(%a2)\n"
"	move.l	%a2, %a0\n"
"	move.l	%a3, %a1\n"
"	move16	(%a0)+, (%a1)+\n"			/* MOVE16 into page 0 */
"	bsr	p1_cmp\n"
"	bne.s	4f\n"
"	bset	#2, %d7\n"
"4:	clr.b	(%a3)\n"
"	tas	(%a3)\n"				/* TAS on page 0 */
"	bne.s	5f\n"
"	cmp.b	#0x80, (%a3)\n"
"	bne.s	5f\n"
"	bset	#3, %d7\n"
"5:	move.l	32(%a2), (%a3)\n"
"	move.l	36(%a2), 4(%a3)\n"
"	move.l	40(%a2), 8(%a3)\n"
"	move.l	44(%a2), 12(%a3)\n"
"	move.l	0xDFEFFE, %d4\n"			/* cells $FFE-$FFF (the alias page) and BLTDDAT ($000) */
"	move.l	#0x5A5AC3C3, 0xDFEFFE\n"		/* a long whose second half is in the custom page */
"	cmp.w	#0x5A5A, 0xDFEFFE\n"
"	bne.s	6f\n"
"	cmp.w	#0xC3C3, 0xDFF000\n"
"	bne.s	6f\n"
"	bset	#4, %d7\n"
"6:	move.l	%d4, 0xDFEFFE\n"
"	movec	%vbr, %d2\n"				/* VBR 0: custom and CIA pages invalid after the next tick */
"	moveq	#0, %d0\n"
"	movec	%d0, %vbr\n"
"	move.w	0xDFF006, %d1\n"
"	move.w	#0x2000, %sr\n"
"7:	cmp.w	0xDFF006, %d1\n"
"	beq.s	7b\n"
"	ori.w	#0x0700, %sr\n"
"	lea	0xDFF1B0, %a3\n"
"	move.w	#0x0055, 14(%a3)\n"
"	tas	14(%a3)\n"				/* TAS on the custom page on VBR 0 (an invalid page) */
"	bne.s	8f\n"
"	cmp.w	#0x8055, 14(%a3)\n"
"	bne.s	8f\n"
"	bset	#5, %d7\n"
"8:	move.w	30(%a2), 14(%a3)\n"
"	move.w	#0x2600, %sr\n"			/* IPL 6: no level 6 handler reads ICR; the timers count on reads */
"	move.b	0xBFDF00, %d5\n"			/* CIA-B CRB */
"	move.b	#0x00, 0xBFDF00\n"
"	move.b	#0x40, 0xBFD600\n"			/* TB latch $0040 */
"	move.b	#0x00, 0xBFD700\n"
"	tst.b	0xBFDD00\n"
"	move.b	#0x19, 0xBFDF00\n"			/* one-shot, load, start */
"	move.l	#200000, %d1\n"
"9:	btst	#0, 0xBFDF00\n"			/* START cleared at the underflow */
"	beq.s	10f\n"
"	subq.l	#1, %d1\n"
"	bne.s	9b\n"
"10:	movem.w	0xBFDD00, %d0-%d1\n"			/* MOVEM.W from ICR: ICR in bits 15-8 of d0 */
"	btst	#9, %d0\n"
"	beq.s	11f\n"
"	bset	#6, %d7\n"
"11:	move.b	0xBFDD00, %d1\n"			/* read again: cleared by the MOVEM's read */
"	btst	#1, %d1\n"
"	bne.s	12f\n"
"	bset	#7, %d7\n"
"12:	move.b	%d5, 0xBFDF00\n"
"	ori.w	#0x0700, %sr\n"
"	movec	%d2, %vbr\n"
"	move.w	%d3, %sr\n"
"	move.l	%d7, %d0\n"
"	rte\n"
"p1_cmp:	moveq	#3, %d1\n"				/* Z: the 16 bytes at a3 are the line at a2 */
"	move.l	%a2, %a0\n"
"	move.l	%a3, %a1\n"
"13:	cmpm.l	(%a0)+, (%a1)+\n"
"	dbne	%d1, 13b\n"
"	rts\n"
"	.data\n"
"	.even\n"
"p1_pat:	.word	0x0123, 0x0456, 0x0789, 0x0ABC, 0x0DEF, 0x0135, 0x0246, 0x0357\n"
"p1_buf:	.space	64\n"
"	.text\n");

/* a cell of the extension's diagnostic table (diag.h): its address, 0 when absent */
static u32 dx_addr(unsigned id)
{
	const struct dx_tab *t = (const struct dx_tab *)RTGINFO[DX_SLOT];
	u32 p, i;
	if (!t || t->magic != DX_MAGIC) return 0;
	for (p = 0; p < t->nparts && p < 8; p++)
		for (i = 0; i < t->part[p].n; i++) if (t->part[p].ent[i].id == id) return t->part[p].ent[i].addr;
	return 0;
}

u32 supcall(void);                      /* sc_arg[0](sc_arg[1], sc_arg[2], sc_arg[3]) in supervisor mode, its result */
u32 rdwr(volatile u32 *p, u32 wr);      /* a long read at p, and with wr the value written back by the next instruction */
__asm__(
"	.globl	supcall\n"
"supcall:\n"
"	movem.l	%d2-%d7/%a2-%a6, -(%sp)\n"
"	move.l	4.w, %a6\n"
"	lea	1f(%pc), %a5\n"
"	jsr	-30(%a6)\n"
"	movem.l	(%sp)+, %d2-%d7/%a2-%a6\n"
"	rts\n"
"1:	lea	sc_arg(%pc), %a0\n"
"	move.l	12(%a0), -(%sp)\n"
"	move.l	8(%a0), -(%sp)\n"
"	move.l	4(%a0), -(%sp)\n"
"	move.l	(%a0), %a1\n"
"	jsr	(%a1)\n"
"	lea	12(%sp), %sp\n"
"	rte\n"
"	.globl	rdwr\n"
"rdwr:	move.l	4(%sp), %a0\n"
"	tst.l	8(%sp)\n"
"	bne.s	2f\n"
"	move.l	(%a0), %d0\n"
"	rts\n"
"2:	move.l	(%a0), %d0\n"
"	move.l	%d0, (%a0)\n"
"	rts\n"
"	.data\n"
"	.even\n"
"sc_arg:	.long	0, 0, 0, 0\n"
"	.text\n");
extern volatile u32 sc_arg[4];

/* exec AllocMem (LVO -198) and FreeMem (-210); a6 saved and loaded inside the asm: GCC may keep its frame pointer
 * there (it did in _start once the Line-A step was added, and SysBase - 20 was written as a local) */
static u32 alloc_mem(u32 size, u32 req)
{
	register u32 d0 __asm__("d0") = size, d1 __asm__("d1") = req;
	__asm__ volatile("move.l %%a6, -(%%sp)\n\tmove.l 4.w, %%a6\n\tjsr -198(%%a6)\n\tmove.l (%%sp)+, %%a6"
	                 : "+d"(d0), "+d"(d1) :: "a0", "a1", "memory", "cc");
	return d0;
}
static void free_mem(u32 mem, u32 size)
{
	register u32 d0 __asm__("d0") = size;
	register u32 a1 __asm__("a1") = mem;
	__asm__ volatile("move.l %%a6, -(%%sp)\n\tmove.l 4.w, %%a6\n\tjsr -210(%%a6)\n\tmove.l (%%sp)+, %%a6"
	                 : "+d"(d0), "+a"(a1) :: "d1", "a0", "memory", "cc");
}

/* the M bit in user mode: counts of M found set by the collector after a read alone (low half) and after a read with
 * a write right behind it (high half), MB_N times each; ~0 when the collector or the memory is missing */
#define MB_N 16
static u32 mbit_user(void)
{
	u32 fn = dx_addr(D_FN_MOD_PAGES), mem, pg, k, wr, set[2] = { 0, 0 };
	if (!fn || !(mem = alloc_mem(8192, 2))) return ~0u;          /* MEMF_CHIP */
	pg = (mem + 0xFFF) & ~0xFFFu;                                  /* a page wholly inside the block */
	for (wr = 0; wr < 2; wr++)
		for (k = 0; k < MB_N; k++) {
			sc_arg[0] = fn; sc_arg[1] = pg; sc_arg[2] = pg + 0x1000; sc_arg[3] = 0;
			(void)supcall();                                      /* M cleared, the page flushed */
			(void)rdwr((volatile u32 *)(pg + 64 * k), wr);
			if (supcall()) set[wr]++;
		}
	free_mem(mem, 8192);
	return set[1] << 16 | set[0];
}

/* Line-A sites: eight subroutines 16 bytes apart from al_base, each a write and "move.w ccr,d0; rts"; al_call(k, a0, v)
 * runs subroutine k with a0 and d1 = a1 = v and returns the CCR after the write. al_vbr0() in supervisor mode at IPL
 * 7 on VBR 0: site 0 with $2468 into BLTAFWM, then the A-line word $A123 with al_h0 written at $28; bit 0: BLTAFWM
 * $2468, bit 1: al_h0 reached. */
u32 al_call(u32 k, u32 a0, u32 v);
u32 al_vbr0(void);
__asm__(
"	.globl	al_call, al_vbr0, al_base\n"
"al_call:	move.l	4(%sp), %d0\n"
"	lsl.l	#4, %d0\n"
"	lea	al_base(%pc), %a1\n"
"	add.l	%d0, %a1\n"
"	move.l	%a1, -(%sp)\n"
"	move.l	12(%sp), %a0\n"
"	move.l	16(%sp), %d1\n"
"	move.l	%d1, %a1\n"
"	rts\n"						/* into subroutine k, which returns to the caller */
"	.balignw 16, 0x4E71\n"
"al_base:	move.w	%d1, 0x44(%a0)\n"		/* 0: BLTAFWM */
"	move.w	%ccr, %d0\n"
"	rts\n"
"	.balignw 16, 0x4E71\n"
"	move.l	%d1, 0x48(%a0)\n"			/* 1: BLTCPT */
"	move.w	%ccr, %d0\n"
"	rts\n"
"	.balignw 16, 0x4E71\n"
"	move.w	#0x4000, 0x9A(%a0)\n"		/* 2: INTENA, the master bit off */
"	move.w	%ccr, %d0\n"
"	rts\n"
"	.balignw 16, 0x4E71\n"
"	move.w	#0xC000, 0xDFF09A\n"		/* 3: INTENA, the master bit on */
"	move.w	%ccr, %d0\n"
"	rts\n"
"	.balignw 16, 0x4E71\n"
"	move.l	#0x12345678, 0x4C(%a0)\n"		/* 4: BLTBPT */
"	move.w	%ccr, %d0\n"
"	rts\n"
"	.balignw 16, 0x4E71\n"
"	move.w	%a1, 0x46(%a0)\n"			/* 5: BLTALWM */
"	move.w	%ccr, %d0\n"
"	rts\n"
"	.balignw 16, 0x4E71\n"
"	move.w	2(%a1), 0x44(%a0)\n"			/* 6: BLTAFWM from d16(As) */
"	move.w	%ccr, %d0\n"
"	rts\n"
"	.balignw 16, 0x4E71\n"
"	move.l	-4(%a1), 0x4C(%a0)\n"			/* 7: BLTBPT from d16(As) */
"	move.w	%ccr, %d0\n"
"	rts\n"
"al_vbr0:	movem.l	%d2-%d7/%a2-%a6, -(%sp)\n"
"	move.l	4.w, %a6\n"
"	lea	1f(%pc), %a5\n"
"	jsr	-30(%a6)\n"
"	movem.l	(%sp)+, %d2-%d7/%a2-%a6\n"
"	rts\n"
"1:	move.w	%sr, %d6\n"
"	ori.w	#0x0700, %sr\n"
"	movec	%vbr, %d2\n"
"	move.l	%d2, %a0\n"
"	move.l	0xC28(%a0), %d7\n"			/* exec's handler for vector 10 (vecs.h VBR_EXEC) */
"	moveq	#0, %d0\n"
"	movec	%d0, %vbr\n"
"	lea	2f(%pc), %a0\n"
"	move.l	%a0, 0x28.w\n"
"	moveq	#0, %d3\n"
"	lea	0xDFF000, %a0\n"
"	move.w	#0x2468, %d1\n"
"	bsr.w	al_base\n"
"	.short	0xA123\n"
"	move.l	%d7, 0x28.w\n"
"	movec	%d2, %vbr\n"
"	moveq	#0, %d0\n"
"	cmp.w	#0x2468, 0xDFF044\n"
"	bne.s	3f\n"
"	moveq	#1, %d0\n"
"3:	or.l	%d3, %d0\n"
"	move.w	%d6, %sr\n"
"	rte\n"
"2:	moveq	#2, %d3\n"					/* al_h0: the other A-line word, stepped over */
"	addq.l	#2, 2(%sp)\n"
"	rte\n");
#define R16(a) (*(volatile unsigned short *)(a))
#define R32(a) (*(volatile u32 *)(a))
/* the checks of the message in _start, bit 0 first; ~0 when the diagnostic table has no Line-A function */
static u32 aline_test(void)
{
	u32 fn = dx_addr(D_FN_ALINE), nc = dx_addr(D_ALINE_N), base, k, ok = 0, r = 0, n0, c, c2;
	unsigned short o[8], buf[2], m[4] = { 0x0123, 0x8765, 0x4321, 0 };
	if (!fn || !nc) return ~0u;
	__asm__ volatile("lea al_base(%%pc), %0" : "=a"(base));
	for (k = 0; k < 8; k++) o[k] = R16(base + 16 * k);
	for (k = 0; k < 8; k++) { sc_arg[0] = fn; sc_arg[1] = base + 16 * k; sc_arg[2] = 1; ok += supcall(); }
	for (k = 0; k < 8; k++) if ((R16(base + 16 * k) & 0xF800) != 0xA000) ok = 0;
	if (ok == 8) r |= 1;
	n0 = R32(nc);
	c = al_call(0, 0xDFF000, 0x8001);
	if (R16(0xDFF044) == 0x8001) r |= 2;
	c2 = al_call(0, 0xDFF000, 0);
	if ((c & 0x0F) == 0x08 && (c2 & 0x0F) == 0x04 && R16(0xDFF044) == 0) r |= 4;
	(void)al_call(1, 0xDFF000, 0x13572468);
	if (R32(0xDFF048) == 0x13572468) r |= 8;
	(void)al_call(2, 0xDFF000, 0);
	if (!(R16(0xDFF01C) & 0x4000)) r |= 16;
	(void)al_call(3, 0, 0);
	if (R16(0xDFF01C) & 0x4000) r |= 32;
	(void)al_call(4, 0xDFF000, 0);
	if (R32(0xDFF04C) == 0x12345678) r |= 64;
	(void)al_call(5, 0xDFF000, 0x0FF0);
	if (R16(0xDFF046) == 0x0FF0) r |= 128;
	buf[0] = buf[1] = 0;
	(void)al_call(0, (u32)buf - 0x44, 0x5A5A);
	if (buf[0] == 0x5A5A && !buf[1]) r |= 256;
	sc_arg[0] = (u32)al_call; sc_arg[1] = 0; sc_arg[2] = 0xDFF000; sc_arg[3] = 0x7777;
	(void)supcall();
	if (R16(0xDFF044) == 0x7777) r |= 512;
	if (R32(nc) - n0 >= 9) r |= 1024;
	c = al_call(6, 0xDFF000, (u32)m);
	if (R16(0xDFF044) == 0x8765 && (c & 0x0F) == 0x08) r |= 1 << 14;
	(void)al_call(7, 0xDFF000, (u32)(m + 2));
	if (R32(0xDFF04C) == 0x01238765) r |= 1 << 15;
	k = al_vbr0();
	r |= (k & 3) << 11;
	for (k = 0, ok = 0; k < 8; k++) { sc_arg[0] = fn; sc_arg[1] = base + 16 * k; sc_arg[2] = 0; ok += supcall(); }
	for (k = 0; k < 8; k++) if (R16(base + 16 * k) != o[k]) ok = 0;
	if (ok == 8) r |= 1 << 13;
	return r;
}

static void hx(char *p, u32 v, int n) { while (n--) { p[n] = "0123456789ABCDEF"[v & 15]; v >>= 4; } }

int _start(void) __attribute__((section(".text.entry")));    /* offset 0: the load file's entry (mkhunk.py) */
int _start(void)
{
	static char msg[] = "[traptest] IPL after the instruction: ?\n";
	static char lof[] = "[traptest] LOF values with LACE: ?\n";
	static char stk[] = "[traptest] bytes below sp (write): ???\n";
	static char icr[] = "[traptest] ICR cleared by a read: ?, TB flag seen: ?\n";
	u32 r;
	say("[traptest] start\n");
	r = twotrap();
	msg[38] = (char)('0' + (r & 7));
	say(msg);
	lof[33] = (char)('0' + (((r >> 16) & 3) == 3 ? 2 : ((r >> 16) & 3) ? 1 : 0));
	say(lof);
	stk[35] = (char)('0' + ((r >> 8) & 0xFF) / 100); stk[36] = (char)('0' + ((r >> 8) & 0xFF) / 10 % 10); stk[37] = (char)('0' + ((r >> 8) & 0xFF) % 10);
	say(stk);
	icr[34] = (r >> 24) == 1 ? 'y' : 'n'; icr[51] = (r >> 24) & 1 ? 'y' : 'n';
	say(icr);
	{
		static char l6[] = "[traptest] level 6 handler: ????????, frame SR ????, handler SR ????, vector ????\n";
		hx(l6 + 28, l6_c, 8); hx(l6 + 47, l6_sr >> 16, 4); hx(l6 + 64, l6_sr & 0xFFFF, 4); hx(l6 + 77, l6_fv, 4);
		say(l6);
	}
	{
		static char cl[] = "[traptest] CIA-B TB at IPL 6: seen ?, cleared by a read ?; INTREQR EXTER at IPL 7: ?\n";
		cl[35] = cl_res[0] & 1 ? 'y' : 'n'; cl[56] = cl_res[0] == 1 ? 'y' : 'n'; cl[83] = cl_res[1] ? 'y' : 'n';
		say(cl);
	}
	{
		static char cg[] = "[traptest] CIA-B TB one-shot polled after 52 ms without a read: window seen ?\n";
		cg[76] = cl_res[2] == 1 ? 'y' : cl_res[2] == 2 ? '-' : 'n';
		say(cg);
	}
	{
		static char p1[] = "[traptest] MOVE16 into the custom page: ?, TAS there: ?; into page 0: ?, TAS there: ?; long across into the custom page: ?; TAS on the custom page on VBR 0: ?; MOVEM.W of ICR: TB seen ?, cleared ?\n";
		char *p;
		r = p1a();
		for (p = p1; *p; p++) if (*p == '?') { *p = (r & 1) ? 'y' : 'n'; r >>= 1; }
		say(p1);
	}
	{
		static char mb[] = "[traptest] M bit at the start: ?; in user mode set after a read ?? of 16, after a read then a write ?? of 16\n";
		u32 a = dx_addr(D_MBIT_SELF);
		mb[31] = a ? (char)('0' + (*(volatile u32 *)a & 7)) : '-';
		r = mbit_user();
		if (r == ~0u) say("[traptest] M bit in user mode: no collector in the diagnostic table or no chip memory\n");
		else {
			mb[64] = (char)('0' + (r & 0xFFFF) / 10); mb[65] = (char)('0' + (r & 0xFFFF) % 10);
			mb[100] = (char)('0' + (r >> 16) / 10); mb[101] = (char)('0' + (r >> 16) % 10);
			say(mb);
		}
	}
	{
		static char al[] = "[traptest] Line-A: sites made ?, BLTAFWM word ?, N and Z ?, long ?, INTENA off ?, on ?, immediate long ?, An source ?, RAM ?, supervisor mode ?, writes counted ?; on VBR 0: site ?, another A-line word to the handler at $28 ?; sites put back ?; d16(As) source: word ?, long ?\n";
		char *p;
		r = aline_test();
		if (r == ~0u) say("[traptest] Line-A: no Line-A function in the diagnostic table\n");
		else { for (p = al; *p; p++) if (*p == '?') { *p = (r & 1) ? 'y' : 'n'; r >>= 1; } say(al); }
	}
	/* Paula's serial port taken by a SERPER write (9600 baud) on the console's channel, whose Tx
	 * buffer emptied before the Tx interrupt was enabled; the console's next byte on channel B (Mac
	 * ROM start) makes qemu raise the SCC line for channel A's Tx interrupt (devices/serial.c
	 * macser_irq): the program goes on and counts 50 frames */
	*(volatile unsigned short *)0xDFF032 = 368;
	{
		u32 n = 0, v = *(volatile unsigned short *)0xDFF004 & 1, l = *(volatile unsigned short *)0xDFF006 >> 8, w;
		while (n < 50) {
			w = *(volatile unsigned short *)0xDFF006 >> 8;
			if (w < l) n++;
			l = w;
		}
		(void)v;
	}
	say("[traptest] SERPER written, 50 frames later\n");
	return 0;
}
