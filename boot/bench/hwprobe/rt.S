/* Hardware probe: entry, library calls, supervisor calls, fault-safe memory access.
 * Library call: registers per the AmigaOS 3.1 autodocs, base in a6, jsr lvo(a6).
 * Supervisor (exec LVO -30): the routine in a5 runs in supervisor mode with the caller's exception
 * frame on the supervisor stack and ends with RTE (exec/execbase autodoc).
 * Trap handler (tc_TrapCode, exec autodoc "Trap handlers"): entered in supervisor mode with the trap
 * number (long) on top of the exception frame. Access fault = 2, address error = 3. A fault inside
 * safe_rd/safe_wr discards the frame (68040 UM 8.4: format $7 access error frame = 30 words; formats
 * $0/$1 4 words, $2/$3 6 words, $4 8 words) and resumes at the recovery point in user mode with a
 * format $0 frame; any other trap goes to the previous handler. */
	.section .text.entry,"ax"
	.globl	_start
_start:
	movem.l	%d2-%d7/%a2-%a6, -(%sp)
	move.l	%d0, -(%sp)
	move.l	%a0, -(%sp)
	jsr	hwp_main
	addq.l	#8, %sp
	movem.l	(%sp)+, %d2-%d7/%a2-%a6
	rts

	.text
/* u32 lc(u32 base, s32 lvo, const u32 r[9] = d0 d1 d2 d3 d4 a0 a1 a2 a3); d1 back in r[1] */
	.globl	lc
lc:
	movem.l	%d2-%d7/%a2-%a6, -(%sp)
	move.l	48(%sp), %a6
	move.l	52(%sp), %d7
	move.l	56(%sp), %a5
	movem.l	(%a5), %d0-%d4/%a0-%a3
	jsr	0(%a6, %d7.l)
	move.l	56(%sp), %a5
	move.l	%d1, 4(%a5)
	movem.l	(%sp)+, %d2-%d7/%a2-%a6
	rts

/* u32 lcx(u32 base, s32 lvo, const u32 r[14] = d0-d7 a0-a5): as lc for calls with more registers
 * (graphics.library ClipBlit, ScrollRaster, BltBitMapRastPort); the entry goes on the stack under
 * the return address and RTS enters it, as no register is left for it */
	.globl	lcx
lcx:
	movem.l	%d2-%d7/%a2-%a6, -(%sp)
	move.l	48(%sp), %a6
	move.l	%a6, %d0
	add.l	52(%sp), %d0
	move.l	56(%sp), %a5
	pea	1f(%pc)
	move.l	%d0, -(%sp)
	movem.l	(%a5), %d0-%d7/%a0-%a5
	rts
1:	movem.l	(%sp)+, %d2-%d7/%a2-%a6
	rts

/* u32 sv(u32 (*fn)(u32), u32 arg): fn(arg) in supervisor mode with SR = sv_set ($2700 = IPL 7);
 * sv_sr = the caller's SR */
	.globl	sv, sv_sr, sv_set
sv:
	movem.l	%d2-%d7/%a2-%a6, -(%sp)
	move.l	48(%sp), %a4
	move.l	52(%sp), %d5
	move.l	4.w, %a6
	lea	sv_tramp(%pc), %a5
	jsr	-30(%a6)
	movem.l	(%sp)+, %d2-%d7/%a2-%a6
	rts
sv_tramp:
	move.w	(%sp), sv_sr
	move.w	%sr, -(%sp)
	move.w	sv_set, %sr
	move.l	%d5, -(%sp)
	jsr	(%a4)
	addq.l	#4, %sp
	move.w	(%sp)+, %sr
	rte

/* void cpu_regs(u32 out[16]): supervisor; CACR TC ITT0 ITT1 DTT0 DTT1 URP SRP VBR MMUSR USP MSP ISP SFC DFC */
	.globl	cpu_regs
cpu_regs:
	move.l	4(%sp), %a0
	movec	%cacr, %d0
	move.l	%d0, (%a0)+
	movec	%tc, %d0
	move.l	%d0, (%a0)+
	movec	%itt0, %d0
	move.l	%d0, (%a0)+
	movec	%itt1, %d0
	move.l	%d0, (%a0)+
	movec	%dtt0, %d0
	move.l	%d0, (%a0)+
	movec	%dtt1, %d0
	move.l	%d0, (%a0)+
	movec	%urp, %d0
	move.l	%d0, (%a0)+
	movec	%srp, %d0
	move.l	%d0, (%a0)+
	movec	%vbr, %d0
	move.l	%d0, (%a0)+
	movec	%mmusr, %d0
	move.l	%d0, (%a0)+
	movec	%usp, %d0
	move.l	%d0, (%a0)+
	movec	%msp, %d0
	move.l	%d0, (%a0)+
	move.l	%sp, %d0
	move.l	%d0, (%a0)+
	movec	%sfc, %d0
	move.l	%d0, (%a0)+
	movec	%dfc, %d0
	move.l	%d0, (%a0)+
	moveq	#0, %d0
	rts

/* u32 cache_push(u32 unused): supervisor; push and invalidate both caches, flush the ATC */
	.globl	cache_push
cache_push:
	nop
	cpusha	%bc
	pflusha
	nop
	moveq	#0, %d0
	rts

/* u32 safe_rd(u32 addr, u32 size): byte, word or long read; safe_fault = 1 after an access fault */
	.globl	safe_rd, safe_wr, safe_fault, safe_pc, safe_sp, trap_code, old_trap
safe_rd:
	move.l	4(%sp), %a0
	move.l	8(%sp), %d1
	clr.l	safe_fault
	move.l	%sp, safe_sp
	lea	8f(%pc), %a1
	move.l	%a1, safe_pc
	moveq	#0, %d0
	cmp.l	#1, %d1
	bne.s	2f
	move.b	(%a0), %d0
	bra.s	4f
2:	cmp.l	#2, %d1
	bne.s	3f
	move.w	(%a0), %d0
	bra.s	4f
3:	move.l	(%a0), %d0
4:	nop
	clr.l	safe_pc
	rts
/* u32 safe_wr(u32 addr, u32 size, u32 value): 0, or 1 after an access fault */
safe_wr:
	move.l	4(%sp), %a0
	move.l	8(%sp), %d1
	move.l	12(%sp), %d0
	clr.l	safe_fault
	move.l	%sp, safe_sp
	lea	8f(%pc), %a1
	move.l	%a1, safe_pc
	cmp.l	#1, %d1
	bne.s	2f
	move.b	%d0, (%a0)
	bra.s	4f
2:	cmp.l	#2, %d1
	bne.s	3f
	move.w	%d0, (%a0)
	bra.s	4f
3:	move.l	%d0, (%a0)
4:	nop
	clr.l	safe_pc
	moveq	#0, %d0
	rts
8:	move.l	safe_sp, %sp
	clr.l	safe_pc
	moveq	#1, %d0
	move.l	%d0, safe_fault
	moveq	#0, %d0
	rts

trap_code:
	cmp.l	#2, (%sp)
	beq.s	1f
	cmp.l	#3, (%sp)
	bne.s	9f
1:	tst.l	safe_pc
	beq.s	9f
	addq.l	#4, %sp
	moveq	#0, %d0
	move.b	6(%sp), %d0
	lsr.b	#4, %d0
	lea	fsize(%pc), %a0
	move.b	(%a0, %d0.w), %d0
	lea	(%sp, %d0.w), %a0
	move.w	(%sp), %d1
	and.w	#0x3fff, %d1
	move.w	%d1, -8(%a0)
	move.l	safe_pc, -6(%a0)
	move.w	#0x0008, -2(%a0)
	lea	-8(%a0), %sp
	rte
9:	move.l	old_trap, -(%sp)
	rts
fsize:	.byte	8, 8, 12, 12, 16, 8, 8, 60, 8, 8, 8, 8, 8, 8, 8, 8

/* COPER interrupt server (exec AddIntServer: a1 = is_Data, return with Z set): records VIA1 timer 2
 * and the VHPOSR cell for up to 8 interrupts into struct { u32 n; u16 t2[8], vh[8]; } */
	.globl	cop_server
cop_server:
	move.l	(%a1), %d0
	cmp.l	#8, %d0
	bcc.s	1f
	lea	4(%a1, %d0.l*2), %a0
	move.b	0x50F01200, (%a0)
	move.b	0x50F01000, 1(%a0)
	move.w	0xDFF006, 16(%a0)
	addq.l	#1, (%a1)
1:	moveq	#0, %d0
	rts

/* level 7 autovector handler of HWProbe NMI (nmi.c): counts its entries, keeps the stacked SR and the
 * format/vector word of the last one, and adds the VIA1 timer 2 clocks (783360 Hz, counting down) between two
 * entries with no pass of the main loop between them (nmi_mark cleared here, set by the loop) to nmi_span: the
 * time a held level 7 is taken again after each RTE (M68040 UM 8.2.9: "A level comparison also generates a
 * level 7 interrupt if the request level and mask level are at 7 and the priority mask is then set to a lower
 * level"). The cartridge enters slot 31 of the Amiga table with the exception frame unchanged
 * (docs/cartridge.md "Vector table and interrupts of programs"): SR at 0, PC at 2, format/vector at 6. */
	.globl	nmi_h, nmi_n, nmi_sr, nmi_fv, nmi_span, nmi_t2, nmi_mark
nmi_h:
	addq.l	#1, nmi_n
	move.w	(%sp), nmi_sr
	move.w	6(%sp), nmi_fv
	movem.l	%d0-%d1, -(%sp)
	moveq	#0, %d0
	move.b	0x50F01200, %d0		/* T2C-H, then T2C-L (rt.c via_t2) */
	lsl.w	#8, %d0
	move.b	0x50F01000, %d0
	move.w	nmi_t2, %d1
	move.w	%d0, nmi_t2
	tst.b	nmi_mark
	bne.s	1f
	sub.w	%d0, %d1
	and.l	#0xFFFF, %d1
	add.l	%d1, nmi_span
1:	clr.b	nmi_mark
	movem.l	(%sp)+, %d0-%d1
	rte

/* SANA-II buffer management stub (sana2.h S2_CopyToBuff/S2_CopyFromBuff): copies nothing, returns FALSE */
	.globl	bm_nop
bm_nop:
	moveq	#0, %d0
	rts

	.data
	.balign	4
safe_fault:	.long	0
safe_pc:	.long	0
safe_sp:	.long	0
old_trap:	.long	0
sv_sr:		.word	0
sv_set:		.word	0x2700
	.balign	4
nmi_n:		.long	0
nmi_span:	.long	0
nmi_sr:		.word	0
nmi_fv:		.word	0
nmi_t2:		.word	0
nmi_mark:	.byte	1
	.balign	4
