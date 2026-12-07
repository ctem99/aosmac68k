/* Hardware test (hwtest/; docs/diagnostics.md "Hardware test"): entry, CPU control registers, exception
 * catching, Mac trap glue. Linked at 0 and relocated by stage 2 (mkimg.py); runs in supervisor mode.
 * Exceptions: ht_vectors (256 slots, all to ht_exc) is the vector table while a test runs under
 * ht_try; an exception ends the test: SP and the saved registers of ht_try are restored and ht_try
 * returns the vector number (68040 User's Manual, section 8: format word bits 0-11 = vector offset;
 * access fault frame format 7: effective address at +20, SSW at +12). */
	.section .text.entry, "ax"
	.globl	ht_entry
ht_entry:		/* long ht_entry(struct hwctx *): own stack, ht_main, back */
	movem.l	%d2-%d7/%a2-%a6, -(%sp)
	move.l	48(%sp), %d0
	move.l	%sp, ht_caller_sp
	lea	ht_stack_top, %sp
	move.l	%d0, -(%sp)
	jsr	ht_main
	move.l	ht_caller_sp, %sp
	movem.l	(%sp)+, %d2-%d7/%a2-%a6
	rts

	.text
/* u32 cr_get(int r) / void cr_set(int r, u32 v): 0 CACR, 1 TC, 2 VBR, 3 ITT0, 4 ITT1, 5 DTT0, 6 DTT1,
 * 7 URP, 8 SRP, 9 MMUSR, 10 SR (set: the whole SR) */
	.globl	cr_get
cr_get:	move.l	4(%sp), %d1
	lsl.w	#2, %d1
	jmp	1f(%pc, %d1.w)
1:	bra.w	10f
	bra.w	11f
	bra.w	12f
	bra.w	13f
	bra.w	14f
	bra.w	15f
	bra.w	16f
	bra.w	17f
	bra.w	18f
	bra.w	19f
	moveq	#0, %d0
	move.w	%sr, %d0
	rts
10:	movec	%cacr, %d0
	rts
11:	movec	%tc, %d0
	rts
12:	movec	%vbr, %d0
	rts
13:	movec	%itt0, %d0
	rts
14:	movec	%itt1, %d0
	rts
15:	movec	%dtt0, %d0
	rts
16:	movec	%dtt1, %d0
	rts
17:	movec	%urp, %d0
	rts
18:	movec	%srp, %d0
	rts
19:	movec	%mmusr, %d0
	rts

	.globl	cr_set
cr_set:	move.l	4(%sp), %d1
	move.l	8(%sp), %d0
	lsl.w	#2, %d1
	jmp	1f(%pc, %d1.w)
1:	bra.w	10f
	bra.w	11f
	bra.w	12f
	bra.w	13f
	bra.w	14f
	bra.w	15f
	bra.w	16f
	bra.w	17f
	bra.w	18f
	bra.w	19f
	move.w	%d0, %sr
	rts
10:	movec	%d0, %cacr
	rts
11:	movec	%d0, %tc
	rts
12:	movec	%d0, %vbr
	rts
13:	movec	%d0, %itt0
	rts
14:	movec	%d0, %itt1
	rts
15:	movec	%d0, %dtt0
	rts
16:	movec	%d0, %dtt1
	rts
17:	movec	%d0, %urp
	rts
18:	movec	%d0, %srp
	rts
19:	movec	%d0, %mmusr
	rts

/* u32 ht_ipl7(void): interrupts masked; returns the SR before. void ht_setsr(u32) restores it */
	.globl	ht_ipl7
ht_ipl7: moveq	#0, %d0
	move.w	%sr, %d0
	ori.w	#0x0700, %sr
	rts
	.globl	ht_setsr
ht_setsr: move.l 4(%sp), %d0
	move.w	%d0, %sr
	rts

/* u32 ht_ptest(u32 addr, int write): PTESTR / PTESTW with DFC = 5 (supervisor data); returns MMUSR */
	.globl	ht_ptest
ht_ptest:
	move.l	4(%sp), %a0
	moveq	#5, %d1
	movec	%d1, %dfc
	tst.l	8(%sp)
	bne.s	1f
	ptestr	(%a0)
	bra.s	2f
1:	ptestw	(%a0)
2:	movec	%mmusr, %d0
	rts
	.globl	ht_cpusha
ht_cpusha: cpusha %bc
	rts
	.globl	ht_cinva
ht_cinva: cinva	%bc
	rts
	.globl	ht_pflusha
ht_pflusha: pflusha
	rts
	.globl	ht_cpushl
ht_cpushl:		/* void ht_cpushl(u32 a): the data cache line of a written back and invalidated */
	move.l	4(%sp), %a0
	cpushl	%dc, (%a0)
	rts
	.globl	ht_cinvl
ht_cinvl:		/* void ht_cinvl(u32 a): the data cache line of a invalidated (not written back) */
	move.l	4(%sp), %a0
	cinvl	%dc, (%a0)
	rts
	.globl	ht_move16
ht_move16:		/* void ht_move16(void *dst, const void *src): one 16-byte MOVE16 (both 16-byte aligned) */
	move.l	4(%sp), %a1
	move.l	8(%sp), %a0
	move16	(%a0)+, (%a1)+
	rts

/* F-line counter of t_fpu (cpu.c): counts, then the handler that was in the slot (ht_fl_old), frame unchanged */
	.globl	ht_fl_count
ht_fl_count:
	addq.l	#1, ht_fl_n
	move.l	ht_fl_old, -(%sp)
	rts

/* int ht_try(void (*fn)(void *), void *arg): fn(arg) at IPL 7 with ht_vectors as the vector table; 0,
 * or the vector number of an exception that ended it (its frame in ht_exc_*). VBR and SR are restored
 * either way. Stack: 11 registers, SR, VBR (52 bytes), then the return address, fn, arg. */
	.globl	ht_try
ht_try:	movem.l	%d2-%d7/%a2-%a6, -(%sp)
	moveq	#0, %d0
	move.w	%sr, %d0
	move.l	%d0, -(%sp)
	ori.w	#0x0700, %sr
	movec	%vbr, %d0
	move.l	%d0, -(%sp)
	move.l	%sp, ht_try_sp
	lea	ht_vectors, %a0
	movec	%a0, %vbr
	move.l	60(%sp), -(%sp)
	move.l	60(%sp), %a0
	jsr	(%a0)
	addq.l	#4, %sp
	moveq	#0, %d0
ht_try_out:
	move.l	(%sp)+, %d1
	movec	%d1, %vbr
	clr.l	ht_try_sp
	move.l	(%sp)+, %d1
	move.w	%d1, %sr
	movem.l	(%sp)+, %d2-%d7/%a2-%a6
	rts

/* every slot of ht_vectors: the frame is recorded, then back to ht_try (when it is active) through an
 * RTE to ht_recover, so the CPU ends its exception as usual: the stacked PC is replaced, and in an
 * access fault frame the write-back valid bits (WB3S +14, WB2S +16, WB1S +18: bit 7, in the low byte) are cleared, so
 * nothing is written on the way out (MC68040 User's Manual 8.4.6) */
	.globl	ht_exc
ht_exc:	ori.w	#0x0700, %sr
	moveq	#0, %d0
	move.w	6(%sp), %d0
	move.l	%d0, ht_exc_fmt
	and.w	#0x0FFF, %d0
	lsr.w	#2, %d0
	move.l	%d0, ht_exc_vec
	move.l	2(%sp), ht_exc_pc
	clr.l	ht_exc_addr
	clr.l	ht_exc_ssw
	move.w	6(%sp), %d1
	and.w	#0xF000, %d1
	cmp.w	#0x7000, %d1
	bne.s	1f
	move.l	20(%sp), ht_exc_addr
	moveq	#0, %d1
	move.w	12(%sp), %d1
	move.l	%d1, ht_exc_ssw
	andi.b	#0x7F, 15(%sp)
	andi.b	#0x7F, 17(%sp)
	andi.b	#0x7F, 19(%sp)
1:	addq.l	#1, ht_exc_count
	tst.l	ht_try_sp
	beq.s	2f
	move.l	#ht_recover, 2(%sp)
	rte
2:	bra.s	2b			/* exception outside ht_try: stop here (the screen shows the last test) */
ht_recover:
	move.l	ht_try_sp, %sp
	move.l	ht_exc_vec, %d0
	bra	ht_try_out

/* void ht_restart(u32 rombase, u32 urp, u32 srp): the Mac restarts through its ROM (ShutDownMgr.a
 * ShutRestart ends in JMP ROMHeader.ReStart, offset $0A); caches and MMU off first, transparent
 * translation off, VBR 0, URP and SRP as the ROM had them (the caller has put the ROM's vectors back
 * at $0) */
	.globl	ht_restart
ht_restart:
	ori.w	#0x0700, %sr
	moveq	#5, %d1			/* a PTEST: qemu (target/m68k helper.c HELPER(ptest)) clears its */
	movec	%d1, %dfc		/* fault status there; after an MMU fault it keeps the ATC bit for */
	suba.l	%a0, %a0		/* later bus errors, which the ROM's slot probing then misreads */
	ptestr	(%a0)
	move.l	4(%sp), %a0
	cpusha	%bc
	moveq	#0, %d0
	movec	%d0, %cacr
	cinva	%bc
	pflusha
	movec	%d0, %tc
	movec	%d0, %itt0
	movec	%d0, %itt1
	movec	%d0, %dtt0
	movec	%d0, %dtt1
	movec	%d0, %vbr
	move.l	8(%sp), %d0		/* the ROM's own table pointers at entry */
	movec	%d0, %urp
	move.l	12(%sp), %d0
	movec	%d0, %srp
	pflusha
	jmp	0x0A(%a0)

#include "../mactrap.inc"

	.bss
	.align	4
	.globl	ht_caller_sp, ht_try_sp, ht_exc_vec, ht_exc_pc, ht_exc_addr, ht_exc_ssw, ht_exc_fmt, ht_exc_count
ht_caller_sp:	.long	0
ht_try_sp:	.long	0
ht_exc_vec:	.long	0
ht_exc_pc:	.long	0
ht_exc_addr:	.long	0
ht_exc_ssw:	.long	0
ht_exc_fmt:	.long	0
ht_exc_count:	.long	0
	.globl	ht_fl_n, ht_fl_old
ht_fl_n:	.long	0
ht_fl_old:	.long	0
	.align	16
ht_stack:	.space	24576
	.globl	ht_stack_top
ht_stack_top:
	.align	16
	.globl	ht_vectors
ht_vectors:	.space	1024
