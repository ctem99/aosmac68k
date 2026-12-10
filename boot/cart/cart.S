/* aosmac68k Mac cartridge: "virtual ECS v0" (DESIGN.md D2/D3/D5, PLAN step 3).
 * In RAM at $F00000 = CART_LOWER; stock Kickstart 3.1 40.063 at $F80000.
 * File-grounded constants:
 *  - DIAG_CART $1111, INITOFFSET 2, CART bounds: exec/romconstants.i, constants.i
 *  - struct Resident layout, RTC_MATCHWORD $4AFC, RTF_COLDSTART 1: exec/resident.h
 *  - REGSAVE = movem.l d0/d1/a0/a1/a5/a6,-(sp); IFINT = movem.l IV(a6),a1/a5; move.l a6,-(sp);
 *    pea _LVOExitIntr(a6); jmp (a5): exec/interrupts.asm 190-235
 *  - _LVOExitIntr = -36 (exec_lib.sfd via sfd_lvo.py); IntVects at ExecBase+$54, IV_SIZE 12
 *    (exec/execbase.i, interrupts.i); INTB_PORTS 3, INTB_VERTB 5, INTB_EXTER 13 (hardware/intbits.i)
 *  - VIA1 $50F00000, regs every $200: T1CL $800, IFR $1A00 (Linux asm/mac_via.h)
 *  - qemu q800 after reset is in GLUE "A/UX mode": VIA1 -> IPL 6 (hw/m68k/q800-glue.c)
 */
	.equ	VIA1,     0x50F00000
	.equ	vT1CL,    0x0800
	.equ	vIFR,     0x1A00
	.equ	CUSTOM,   0x00DFF000
	.equ	LVOExitIntr, -36

	.section .cart, "awx"
	.globl	cart_start
cart_start:
	.word	0x1111
	jmp	cart_early
	.org	cart_start + 8
aros_putc_slot:				/* $F00008: the AROS ROM's DebugPutChar jumps here (stage2.c aros_fix) */
	jmp	aros_putc

	.even
romtag:
	.word	0x4AFC
	.long	romtag
	.long	romtag_end		/* exec resumes its ROM scan here, so the next RomTag is found */
	.byte	1		/* RTF_COLDSTART */
	.byte	40
	.byte	0		/* NT_UNKNOWN */
	.byte	90		/* after exec setup, before graphics (65) */
	.long	rt_name
	.long	rt_id
	.long	rt_init

romtag_end:

	.even
scsitag:
	.word	0x4AFC
	.long	scsitag
	.long	scsitag_end
	.byte	1		/* RTF_COLDSTART */
	.byte	40
	.byte	3		/* NT_DEVICE */
	.byte	10		/* like Kickstart's scsi.device: after expansion (110), before strap (-60) */
	.long	scsi_name
	.long	scsi_id
	.long	scsi_rtinit
scsitag_end:
scsi_name: .asciz "macscsi.device"
scsi_id:   .asciz "macscsi.device 40.2 (30.11.2026)\r\n"
	.even
scsi_rtinit:
	movem.l	%d2-%d7/%a2-%a6, -(%sp)
	jsr	scsi_init
	movem.l	(%sp)+, %d2-%d7/%a2-%a6
	moveq	#0, %d0
	rts

#ifdef RELEASE
rt_name: .asciz	"machw"
rt_id:	 .asciz	"machw 0.3 (30.11.2026)\r\n"
#else
rt_name: .asciz	"aosmac68k.vecs"
rt_id:	 .asciz	"aosmac68k.vecs 0.3 (30.11.2026) virtual ECS/CIA v0, real-Mac handoff\r\n"
#endif
	.even

cart_early:
	move.w	#0x2700, %sr		/* IPL 7, as the loader enters for a cold boot: a ColdReboot gets here at
					 * its caller's level, and a VIA1 tick inside vecs_early ran on half-reset
					 * cartridge state (cart_state) and exec's 1 KB TEMP_SUP_STACK */
	movem.l	%d0-%d1/%a0-%a1, -(%sp)
	jsr	vecs_early
	movem.l	(%sp)+, %d0-%d1/%a0-%a1
	jmp	(%a5)

rt_init:
	movem.l	%d2-%d7/%a2-%a6, -(%sp)
	jsr	vecs_init
	movem.l	(%sp)+, %d2-%d7/%a2-%a6
	moveq	#0, %d0
	rts

/* Own interrupt stack: the handlers below run their C code on istack (vbr.c), not on the stack of
 * the interrupted code. A program that took the machine over keeps its supervisor stack where it
 * wants (Laser Squad: at $690, below its own code at $400); the C code of a VIA1 tick (renderer,
 * floppy DMA, diagnostics) needs hundreds of bytes and wrote over that program. With ISTACK, the
 * exception frame and the 16 bytes of saved registers stay on the interrupted stack; with ISTACKM
 * (below), the frame alone. ISTACK reg: reg = the
 * stack pointer before; sp moves to istack unless it is there already (nested), the old sp is
 * pushed there; "move.l (%sp), %sp" goes back. */
.macro ISTACK reg
	cmp.l	#istack, %sp
	blo.s	8f
	cmp.l	#istack + ISTACK_SIZE, %sp
	bls.s	9f
8:	lea	istack + ISTACK_SIZE, %sp
9:	move.l	\reg, -(%sp)
.endm
/* ISTACKM tmp: the same without a register: the old sp goes through the long tmp, one per handler
 * (a handler of another level may take over only before the handler's first instruction). The
 * handlers that use it keep their saved registers on istack, so that only the exception frame
 * goes on the interrupted stack: a program that points sp at its data (Turrican 3's sound mixer
 * at IPL 4: sp on a volume table, its saved sp 148 bytes below the table, its level 6 handler
 * using 80 of them) has room for no more than the hardware would put there. The access fault
 * frame (format 7, 60 bytes; M68040 User's Manual 8.4.6) is already more than a 68000 stacks. */
.macro ISTACKM tmp, slot
#ifndef RELEASE
	bset	#0, ist_busy + \slot
	beq.s	6f
	addq.l	#1, ist_reent + 4 * \slot
6:
#endif
	move.l	%sp, \tmp
	cmp.l	#istack, %sp
	blo.s	8f
	cmp.l	#istack + ISTACK_SIZE, %sp
	bls.s	9f
8:	lea	istack + ISTACK_SIZE, %sp
9:	move.l	\tmp, -(%sp)
#ifndef RELEASE
	bclr	#0, ist_busy + \slot
#endif
.endm
/* Nesting counter per ISTACKM slot (development builds; analysis/pitfalls.md 4.5): ist_busy[slot] is set from
 * before the save into the slot to after the push of its value, ist_reent[slot] counts the entries that found it
 * set, that is a nested entry of the same handler that overwrote the slot before the outer one pushed it (slots:
 * 0 l6_sp, 1 acc_sp, 2 trace_sp, 3 scc_sp, 4 al_sp). The handlers below cannot do that: each raises the IPL to 7
 * at its first instruction or is entered at its level, and no instruction of the window faults; the counter is
 * for new handlers on the shared stack (vbr.c istack_check reports a change, docs/cartridge.md "Interrupt
 * stack"). Below the frame the stack is filled with a pattern and its lowest 64 bytes are a canary (vbr.c). */
	.equ	ISTACK_SIZE, 16384
/* FIRSTINSN pc, ipl: an interrupt taken before the first instruction of acc_fault or trace_hook (an
 * exception leaves the IPL where it was, and the CPU takes a pending interrupt at that instruction
 * boundary) counts as IPL 7, the level that instruction sets. Nothing is dispatched into the Amiga
 * level there. Dispatched code would run on the interrupted stack under the 60-byte access fault
 * frame, and its own custom writes would fault before the pending one is emulated. The next tick
 * dispatches what is pending. */
.macro FIRSTINSN pc, ipl
	cmp.l	#acc_fault, \pc
	beq.s	7f
	cmp.l	#trace_hook, \pc
	bne.s	8f
7:	moveq	#7, \ipl
8:
.endm

	.globl	l6_handler
l6_handler:
	ISTACKM	l6_sp, 0			/* interrupted stack: the frame alone (SR 0, PC 2, format/vector 6) */
	movem.l	%d0-%d1/%a0-%a1, -(%sp)		/* istack: 16 | the interrupted sp */
	lea	VIA1, %a0
	move.b	vIFR(%a0), %d0
	btst	#2, %d0			/* VIA1 shift register: ADB byte done */
	beq.s	1f
	movem.l	%d2-%d7/%a2-%a6, -(%sp)
	jsr	adb_sr_int
	movem.l	(%sp)+, %d2-%d7/%a2-%a6
	lea	VIA1, %a0
	move.b	vIFR(%a0), %d0
	btst	#6, %d0
	beq.w	.Ldone
1:	btst	#6, %d0
	beq.w	.Lother
	move.b	vT1CL(%a0), %d1		/* reading T1C-L clears the T1 flag */
	move.l	16(%sp), %a1
	movem.l	%d2-%d7/%a2-%a6, -(%sp)
	moveq	#0, %d2
	move.w	6(%a1), %d2
	move.l	2(%a1), %d3
	moveq	#0, %d4
	move.w	(%a1), %d4
	lsr.w	#8, %d4
	and.l	#7, %d4				/* IPL of the interrupted code */
	FIRSTINSN %d3, %d4
	move.l	%d2, -(%sp)
	move.l	%d3, -(%sp)
	move.l	%d4, -(%sp)
	jsr	vecs_service		/* (ipl, pc, fv): d0 = INTREQ bit to dispatch, or -1 */
	lea	12(%sp), %sp
	movem.l	(%sp)+, %d2-%d7/%a2-%a6
	tst.l	%d0
	bmi.w	.Ldone
/* dispatch of INTREQ bit d0 into the Amiga level (disp_sr, disp_vec, disp_prog set): on istack, the
 * saved d0-d1/a0-a1 on top of the interrupted sp, the interrupt frame alone on the interrupted
 * stack; also entered from scc_irq */
	.globl	l6_disp
l6_disp:
	move.w	%d0, disp_bit
	movem.l	(%sp)+, %d0-%d1/%a0-%a1
	move.l	(%sp), %sp
	tst.l	disp_prog
	bne.w	.Lprog
	/* enter exec's dispatch for that bit exactly as exec's DOINT/IFINT would */
	movem.l	%d0/%d1/%a0/%a1/%a5/%a6, -(%sp)	/* REGSAVE */
	move.l	4.w, %a6
	move.w	disp_bit, %d1
	move.w	%d1, %d0
	mulu.w	#12, %d0
	lea	0x54(%a6), %a0
	add.w	%d0, %a0			/* &IntVects[bit] */
	movem.l	(%a0), %a1/%a5			/* IV_DATA, IV_CODE */
	moveq	#1, %d0
	lsl.l	%d1, %d0
	move.l	%d0, %d1			/* d1 = INTF mask, as DOINT leaves it */
	lea	CUSTOM, %a0
	move.l	%a5, %d0
	beq.w	.Lnoserver
	move.l	%a6, -(%sp)
	pea	LVOExitIntr(%a6)
	move.w	disp_sr, %sr			/* run the Amiga handler at its own level, so ticks nest */
	jmp	(%a5)
.Lnoserver:
	movem.l	(%sp)+, %d0/%d1/%a0/%a1/%a5/%a6
	rte
/* a program's own handler in the Amiga vector table for this level (vbr.c): entered as the CPU
 * enters an autovector, on the VIA1 frame with its vector offset rewritten ($60 + 4n, format 0),
 * at the level's IPL */
.Lprog:
	move.w	disp_vec, 6(%sp)
	move.l	disp_prog, -(%sp)
	move.w	disp_sr, %sr
	rts
.Lother:
	and.b	#0x7f, %d0
	move.b	%d0, vIFR(%a0)		/* clear any other VIA1 flag (1 bits clear) */
	move.l	16(%sp), %a1		/* counted as unexpected at its level, 1 or 6 (vecs.c irq_unexp) */
	move.w	6(%a1), %d1
	and.w	#0x1c, %d1			/* vector offset $64 or $78: 4 x level */
	lea	irq_unexp, %a1
	addq.l	#1, (%a1, %d1.w)
.Ldone:
	movem.l	(%sp)+, %d0-%d1/%a0-%a1
	move.l	(%sp), %sp
	rte

/* ICR read-clear stubs (8520 ICR reads clear the flags; RAM cells cannot).
 * The early hook rewrites every "move.b $BFED01.l,Dn" / "move.b $BFDD00.l,Dn" (6 bytes) in the
 * Kickstart image in RAM into "jsr icr_rd_{a,b}_dn.l" (6 bytes). Each stub: read, clear, set CCR
 * like the original MOVE (tst.b), return. */
	.macro	ICRSTUB cia, addr, n
	.globl	icr_rd_\cia\()_d\n
icr_rd_\cia\()_d\n:
	move.b	\addr, %d\n
	move.l	%a0, -(%sp)
	move.l	cia\cia\()_p, %a0	/* the cell through the cartridge's window (chip.c): with the MMU on */
	clr.b	0xD00(%a0)		/* the CIA pages are write-protected, a clr.b there would trap */
	move.l	(%sp)+, %a0
	or.b	%d\n, icr_taken_\cia	/* tell vecs_service() which flags were consumed */
	tst.b	%d\n
	rts
	.endm
	.irp	n, 0,1,2,3,4,5,6,7
	ICRSTUB	a, 0x00BFED01, \n
	.endr
	.irp	n, 0,1,2,3,4,5,6,7
	ICRSTUB	b, 0x00BFDD00, \n
	.endr
/* DISABLE and ENABLE without the write trap (vecs.c patch_intena): Kickstart's "move.w #$4000,$DFF09A"
 * and "move.w #$C000,$DFF09A" (exec/ables.i DISABLE and ENABLE, 8 bytes) become "jsr intena_off.l" or
 * "jsr intena_on.l" and a NOP. The stub clears or sets INTEN in chip.c's intena with one
 * read-modify-write instruction (an interrupt comes before or after it, in user mode too), puts
 * intena into the INTENAR cell and the value into the INTENA cell as custom_write does, and leaves
 * the condition codes as the MOVE does (N = bit 15 of the value, Z, V and C clear, X kept).
 * Interrupts pending at an ENABLE are dispatched by the next VIA1 tick, as after a trapped write. */
	.globl	intena_off, intena_on
intena_off:
	andi.w	#0xBFFF, intena
	move.l	%a0, -(%sp)
	move.l	cw, %a0
	move.w	intena, 0x1C(%a0)
	move.w	#0x4000, 0x9A(%a0)
	move.l	(%sp)+, %a0
	andi.b	#0xF0, %ccr
	rts
intena_on:
	ori.w	#0x4000, intena
	move.l	%a0, -(%sp)
	move.l	cw, %a0
	move.w	intena, 0x1C(%a0)
	move.w	#0xC000, 0x9A(%a0)
	move.l	(%sp)+, %a0
	andi.b	#0xF0, %ccr
	ori.b	#0x08, %ccr
	rts

	.globl	icr_stubs_a, icr_stubs_b
	.even
icr_stubs_a:	.long icr_rd_a_d0, icr_rd_a_d1, icr_rd_a_d2, icr_rd_a_d3, icr_rd_a_d4, icr_rd_a_d5, icr_rd_a_d6, icr_rd_a_d7
icr_stubs_b:	.long icr_rd_b_d0, icr_rd_b_d1, icr_rd_b_d2, icr_rd_b_d3, icr_rd_b_d4, icr_rd_b_d5, icr_rd_b_d6, icr_rd_b_d7

/* Private vector table (vbr.c): slot n of vbr_tab holds vbr_stubs + 10n until the cartridge puts a
 * handler of its own there. A stub jumps to slot n of the Amiga table (vbr_amiga) with the
 * exception frame untouched: a0 is kept, the slot offset is replaced by the handler on the stack. */
	.globl	vbr_stubs
	.even
vbr_stubs:
	.set	vn, 0
	.rept	256
	move.l	#(vn * 4), -(%sp)
	bra.w	vbr_common
	.set	vn, vn + 1
	.endr
vbr_common:
	move.l	%a0, -(%sp)		/* these three first, as they are: bench/hwprobe/snap.c reads the */
	move.l	4(%sp), %a0		/* Amiga table's address from the add */
	add.l	vbr_amiga, %a0
	tst.l	vbr_amiga
	bne.s	2f
	move.l	%d0, -(%sp)		/* the Amiga table is page 0: a guarded slot has its value in */
	move.l	%a0, %d0		/* vbr_low[0] (VBR on vbr_tab) or vbr_low[1] (VBR 0), at the */
	lsr.l	#2, %d0			/* index vbr_guard[slot] - 1 (vbr.c) */
	lea	vbr_guard, %a0
	move.b	(%a0, %d0.l), %d0
	beq.s	1f
	and.l	#0xFF, %d0
	lsl.l	#2, %d0
	lea	vbr_low - 4, %a0
	add.l	%d0, %a0
	movec	%vbr, %d0
	tst.l	%d0
	bne.s	3f
	lea	64(%a0), %a0
3:	move.l	(%a0), 8(%sp)
	move.l	(%sp)+, %d0
	move.l	(%sp)+, %a0
	rts
1:	move.l	(%sp)+, %d0
	move.l	4(%sp), %a0		/* the slot offset (the Amiga table is at 0) */
2:	move.l	(%a0), 4(%sp)
	move.l	(%sp)+, %a0
	rts

/* Privileged helpers for code exec runs in user mode (resident init runs in the exec task, user mode):
 * exec Supervisor() (LVO -30) runs a5 in supervisor mode, d0-d7/a0-a4 pass through, ends with RTE. */
	.globl	super_vbr
super_vbr:			/* void super_vbr(u32 table) */
	move.l	4(%sp), %d0
	movem.l	%a5-%a6, -(%sp)
	move.l	4.w, %a6
	lea	1f(%pc), %a5
	jsr	-30(%a6)
	movem.l	(%sp)+, %a5-%a6
	rts
1:	movec	%d0, %vbr
	rte
	.globl	super_fn
super_fn:			/* u32 super_fn(u32 (*fn)(u32), u32 arg): fn(arg) in supervisor mode */
	move.l	4(%sp), %a0
	move.l	8(%sp), %d0
	movem.l	%a5-%a6, -(%sp)
	move.l	4.w, %a6
	lea	1f(%pc), %a5
	jsr	-30(%a6)
	movem.l	(%sp)+, %a5-%a6
	rts
1:	move.l	%d0, -(%sp)
	jsr	(%a0)
	addq.l	#4, %sp
	rte
	.globl	super_flush
super_flush:			/* void super_flush(void): push and invalidate both caches */
	movem.l	%a5-%a6, -(%sp)
	move.l	4.w, %a6
	lea	1f(%pc), %a5
	jsr	-30(%a6)
	movem.l	(%sp)+, %a5-%a6
	rts
1:	cpusha	%bc
	rte

/* 68040 MMU on (through Supervisor, since resident init runs in user mode):
 * void mmu_on(u32 srp, u32 urp, u32 tt0, u32 tt1): SRP=srp, URP=urp, DTT0=ITT0=tt0, DTT1=ITT1=tt1,
 * TC=$8000 (E, 4K) */
	.globl	mmu_on
mmu_on:
	movem.l	%d2-%d4/%a5-%a6, -(%sp)
	move.l	24(%sp), %d0
	move.l	28(%sp), %d4
	move.l	32(%sp), %d2
	move.l	36(%sp), %d3
	move.l	4.w, %a6
	lea	1f(%pc), %a5
	jsr	-30(%a6)
	movem.l	(%sp)+, %d2-%d4/%a5-%a6
	rts
1:	ori.w	#0x0700, %sr
	cpusha	%bc
	pflusha
	movec	%d4, %urp
	movec	%d0, %srp
	movec	%d2, %dtt0
	movec	%d2, %itt0
	movec	%d3, %dtt1
	movec	%d3, %itt1
	move.l	#0x8000, %d0
	movec	%d0, %tc
	pflusha
	cpusha	%bc		/* push, not only invalidate: DE may already be on (exec CacheControl) */
	nop
	movec	%cacr, %d0	/* data cache on (DE, bit 31) besides the instruction cache (IE, bit 15): */
	and.l	mmu_cacr_and, %d0	/* exec's TypeOfCPU leaves DE off (exceptions.asm 545-549); RAM */
	or.l	mmu_cacr_or, %d0	/* pages copyback or write-through, caches as CPU Caches says */
	movec	%d0, %cacr	/* (chip.c mmu_enable) */
	nop
	rte

/* void mmu_boot(u32 root): translation on the boot tables (../memmap.h: no write protection), the TT
 * registers as memmap.h MM_TT0/MM_TT1. Supervisor mode, IPL 7 (vecs_early). Both table sets map the
 * block alike, and the -kernel bench's first start (MMU off) has the block at its own address, so
 * the code here runs on. */
	.globl	mmu_boot
mmu_boot:
	move.l	4(%sp), %d0
	cpusha	%bc
	nop
	pflusha
	movec	%d0, %urp
	movec	%d0, %srp
	move.l	#0x403FC040, %d1
	movec	%d1, %itt0
	movec	%d1, %dtt0
	move.l	#0x807FC040, %d1
	movec	%d1, %itt1
	movec	%d1, %dtt1
	move.l	#0x8000, %d1
	movec	%d1, %tc
	pflusha
	nop
	rts

/* exec GoAway (MagicResetCode, exceptions.asm 893-899: RESET, JMP to ColdStart), redirected here by
 * vecs.c patch_goaway. IPL 7 first (the Mac's interrupt sources survive RESET), then the data cache
 * pushed and switched off: exec's ColdStart writes its stack before TypeOfCPU (exceptions.asm 507-536)
 * clears CACR and runs CINVA without a push, so with copyback pages a dirty line, a stacked return
 * address included, would be lost. ColdReboot has pushed already (CacheControl(0,-1), exceptions.asm
 * 880-883); CrashReset (Alert dead end) reaches GoAway without it (exceptions.asm 877). RESET and
 * JMP share a longword, as in MagicResetCode. The boot tables (../memmap.h, root in the layout
 * record at $F7FC18) replace the full tables before RESET: exec's ColdStart puts its stack in page 0
 * (TEMP_SUP_STACK) before the cartridge's early hook, and page 0 is write protected in the full
 * tables (chip.c, vbr.c vbr_guard_low). Both map the block alike, so the code here runs on. */
	.globl	goaway
	.balignw 4, 0x4E71
goaway:
	move.w	#0x2700, %sr
	nop
	cpusha	%bc
	nop
	moveq	#0, %d0
	movec	%d0, %cacr
	nop
	jsr	cpu_rom_reset	/* exec's AttnFlags reads as Kickstart has them (m68k.c, CPU Options); */
				/* on the full tables, which map the stack wherever it is */
	move.l	0x00F7FC18, %d0		/* struct mm_rec boot_root */
	movec	%d0, %urp
	movec	%d0, %srp
	pflusha
	nop
	movea.l	0x00F80004, %a0
	subq.l	#2, %a0
	.balignw 4, 0x4E71
	reset
	jmp	(%a0)

/* access fault (vector 2): custom-page and CIA-page writes are emulated, everything else goes on to
 * the old vector. IPL 7 first: an access fault leaves the IPL where the faulting code had it, and a
 * VIA tick taken inside the handler dispatched Amiga interrupt code (level 3) whose own custom/CIA
 * writes faulted in turn and overwrote the pending trace state (chip.c tracing): the first
 * instruction's trace then arrived unclaimed and exec raised Alert $80000009. RTE restores the SR. */
	.globl	acc_fault, acc_orig
acc_fault:
	ori.w	#0x0700, %sr
	ISTACKM	acc_sp, 1
	movem.l	%d0-%d1/%a0-%a1, -(%sp)
	move.l	16(%sp), -(%sp)			/* the frame */
	jsr	acc_fault_c
	addq.l	#4, %sp
	tst.l	%d0
	movem.l	(%sp)+, %d0-%d1/%a0-%a1
	move.l	(%sp), %sp
	beq.s	1f
	rte
1:	move.l	acc_orig, -(%sp)
	rts

/* Bus errors that code expects (analysis/pitfalls.md 4.2; Linux __ex_table): fix_tab lists {first, end, resume}:
 * a bus error (TEA, SSW ATC = 0) whose stacked PC lies in [first, end) resumes at resume, with the registers as
 * they were at the fault (chip.c fix_fault, which counts it in fix_tea_c). The stacked PC of a read fault is the
 * reading instruction, which has changed no register (RTE would restart it; a read of a serialized page is aborted
 * only by a bus error on that read, M68040 UM 7.7); that of a write fault is the instruction executing when the
 * bus error came, a later one (UM 8.2.1), so a range with writes to a device ends with a NOP, which waits for every
 * pending bus cycle (UM 7.7). Terminated by 0.
 *
 * Pseudo-DMA moves of scsi.c esp_blind through the 53C96's port at $50F10100 (Quadra 800: Linux
 * drivers/scsi/mac_esp.c; qemu hw/m68k/q800.c ESP_PDMA). The port answers with a bus error when the chip has no
 * data (read) or no room (write) within the bus timeout (NetBSD sys/arch/mac68k/obio/esp.c, the comment before
 * esp_quick_dma_go): a target that pauses or changes phase inside a 512-byte block.
 * u8 *pdma_in_l(u8 *dst, u32 n), pdma_in_w: n bytes (a multiple of 4, of 2) from the port into dst by long, word
 * moves; return dst + the bytes moved, all n or those read before the faulted read (a0 as it was before it, as
 * Linux mac_esp.c MAC_ESP_PDMA_LOOP counts them).
 * pdma_out_l(const u8 *src, u32 n), pdma_out_w: n bytes from src to the port; after a bus error the bytes the chip
 * took are its transfer counter's (esp_blind, as mac_esp_send_pdma_cmd does after the FIFO has emptied). */
	.globl	pdma_in_l, pdma_in_w, pdma_out_l, pdma_out_w, fix_tab
	.macro	PDMA_X8 insn
	\insn
	\insn
	\insn
	\insn
	\insn
	\insn
	\insn
	\insn
	.endm
	.macro	PDMA_FN name, sh, insn, sync
\name:
	move.l	4(%sp), %a0
	move.l	8(%sp), %d0
	lea	0x50F10100, %a1
	lsr.l	#\sh, %d0			/* moves */
	moveq	#7, %d1
	and.l	%d0, %d1			/* single moves after the groups */
	lsr.l	#3, %d0				/* groups of 8 */
	bra.s	2f
\name\()_first:
1:	PDMA_X8	"\insn"
2:	dbra	%d0, 1b
	bra.s	4f
3:	\insn
4:	dbra	%d1, 3b
	.ifnb	\sync
	\sync
	.endif
\name\()_end:
	move.l	%a0, %d0
	rts
	.endm
	PDMA_FN	pdma_in_l, 2, "move.l (%a1), (%a0)+"
	PDMA_FN	pdma_in_w, 1, "move.w (%a1), (%a0)+"
	PDMA_FN	pdma_out_l, 2, "move.l (%a0)+, (%a1)", nop
	PDMA_FN	pdma_out_w, 1, "move.w (%a0)+, (%a1)", nop
	.even
fix_tab:
	.long	pdma_in_l_first, pdma_in_l_end, pdma_in_l_end
	.long	pdma_in_w_first, pdma_in_w_end, pdma_in_w_end
	.long	pdma_out_l_first, pdma_out_l_end, pdma_out_l_end
	.long	pdma_out_w_first, pdma_out_w_end, pdma_out_w_end
	.long	0

/* trace (vector 9): end of a traced write to the custom page or a CIA page (IPL 7 as above) */
	.globl	trace_hook, trace_orig
trace_hook:
	ori.w	#0x0700, %sr
	ISTACKM	trace_sp, 2
	movem.l	%d0-%d1/%a0-%a1, -(%sp)
	move.l	16(%sp), -(%sp)			/* the frame */
	jsr	trace_c
	addq.l	#4, %sp
	tst.l	%d0
	movem.l	(%sp)+, %d0-%d1/%a0-%a1
	move.l	(%sp), %sp
	beq.s	1f
	rte
1:	move.l	trace_orig, -(%sp)
	rts

/* Line-A sites (vector 10; analysis/gap-plan.md G5a, docs/cartridge.md "Line-A sites"): a write "move.w/move.l
 * Dn/An/#imm/d16(As),d16(Am)" or "...,abs.l" whose opcode word vbr.c aline_site replaced by an A-line word ($A000-$A7FF;
 * bits 2-0 Am, 6-3 the source register (D0-D7 0-7, A0-A7 8-15), 7 an immediate source, 8 long, 9 abs.l, 10 a d16(As)
 * source with As in bits 5-3, read here in supervisor mode; analysis/gap-plan.md G5b), its
 * extension words kept, is carried out here instead of through the write trap: a format 0 frame of 8 bytes on the
 * interrupted stack instead of the access fault's 60. The stacked PC, the A-line word's address (as
 * bench/hwprobe/speed.c aline_h has it), is looked up in the site set (vbr.c: {pc, A-line word << 16 | the original word} per site in vbr_tab's page, hashed
 * (pc >> 1 ^ pc >> 9) & (AL_N - 1), probed onwards; 0 ends a search, 1 is a removed site); the word at the PC must be
 * the entry's. The operands: the source register from the registers saved here (a7: USP, or the sp before the frame),
 * the immediate and the address from the extension words; the frame's PC steps past them, and N and Z of the
 * stacked SR are set as the MOVE sets them, V and C cleared, X kept. A PC in the Kickstart image ($F80000-$FFFFFF) needs
 * no entry: an A-line word $A000-$A7FF there is one of vecs.c ks_aline's sites (analysis/gap-plan.md G5b). A plain register (chip.c cus_plain) at an even
 * address of the custom page is written through the cells' alias $DFE000, the whole write; one with side effects
 * goes to custom_write (a long as two words); any other write to chip.c aline_wb, which completes it as the trap
 * completes a write-back. An A-line word that is not a site goes on to exc_hook as it came, at the IPL it came with. IPL 7 from
 * the first instruction, as acc_fault; the registers on istack (ISTACKM, slot 4). */
	.equ	AL_SET, 1024			/* vbr.c AL_SET: the site set's byte offset in vbr_tab */
	.equ	AL_N, 256			/* vbr.c AL_N: entries of 8 bytes */
	.globl	aline_hook
aline_hook:
	ori.w	#0x0700, %sr
	ISTACKM	al_sp, 4
	move.l	(%sp), -(%sp)			/* r[15], the program's a7: set below */
	movem.l	%d0-%d7/%a0-%a6, -(%sp)		/* r[0-14]; 64(sp): the interrupted sp, where the frame is */
	move.l	64(%sp), %a0
	move.l	2(%a0), %d0			/* PC: the A-line word */
	move.l	%d0, %a2
	cmp.l	#0x00F80000, %d0
	bhs.s	.Lal_hi
.Lal_hash:
	move.l	%d0, %d1
	lsr.l	#1, %d1
	move.l	%d1, %d2
	lsr.l	#8, %d2
	eor.l	%d2, %d1
	lea	vbr_tab + AL_SET, %a1
.Lal_find:
	and.l	#AL_N - 1, %d1
	cmp.l	(%a1, %d1.l*8), %d0
	beq.s	.Lal_hit
	tst.l	(%a1, %d1.l*8)
	beq.w	.Lal_pass
	addq.l	#1, %d1
	bra.s	.Lal_find
.Lal_hi:
	cmp.l	#0x01000000, %d0
	bhs.s	.Lal_hash
	move.w	(%a2)+, %d1			/* Kickstart's sites (vecs.c ks_aline): no entry, any A-line word $A000-$A7FF */
	move.w	%d1, %d2			/* in the image is one (it has none of its own) */
	and.w	#0xF800, %d2
	cmp.w	#0xA000, %d2
	bne.w	.Lal_pass
	bra.s	.Lal_take
.Lal_hit:
	lea	(%a1, %d1.l*8), %a1		/* the entry */
	move.w	(%a2)+, %d1			/* the A-line word; a2: the extension words */
	cmp.w	4(%a1), %d1
	bne.w	.Lal_pass
.Lal_take:
	btst	#5, (%a0)			/* S of the stacked SR */
	bne.s	1f
	move.l	%usp, %a3
	move.l	%a3, 60(%sp)
	bra.s	2f
1:	addq.l	#8, 60(%sp)			/* the sp before the frame (format 0: 8 bytes) */
2:	btst	#10, %d1
	bne.s	.Lal_mem
	btst	#7, %d1
	bne.s	3f
	move.w	%d1, %d2
	lsr.w	#3, %d2
	and.w	#15, %d2
	move.l	(%sp, %d2.w*4), %d2		/* the source register */
	bra.s	.Lal_dst
3:	btst	#8, %d1
	bne.s	4f
	move.w	(%a2)+, %d2			/* #imm, word */
	bra.s	.Lal_dst
4:	move.l	(%a2)+, %d2			/* #imm, long */
	bra.s	.Lal_dst
.Lal_mem:					/* d16(As), As in bits 5-3: read here, in supervisor mode */
	move.w	%d1, %d2
	lsr.w	#3, %d2
	and.w	#7, %d2
	move.l	32(%sp, %d2.w*4), %a3		/* As */
	adda.w	(%a2)+, %a3			/* + d16 */
	tst.l	mmu_a24				/* from user mode with 24-bit addressing: the low 24 bits (chip.c aline_wb) */
	beq.s	1f
	btst	#5, (%a0)
	bne.s	1f
	move.l	%a3, %d2
	and.l	#0x00FFFFFF, %d2
	move.l	%d2, %a3
1:	btst	#8, %d1
	bne.s	2f
	move.w	(%a3), %d2
	bra.s	.Lal_dst
2:	move.l	(%a3), %d2
.Lal_dst:
	btst	#9, %d1
	bne.s	6f
	moveq	#7, %d3
	and.w	%d1, %d3
	move.l	32(%sp, %d3.w*4), %a1		/* Am */
	adda.w	(%a2)+, %a1			/* + d16 */
	bra.s	7f
6:	move.l	(%a2)+, %a1			/* abs.l */
7:	move.l	%a2, 2(%a0)			/* PC: the next instruction */
	btst	#8, %d1
	bne.s	1f
	tst.w	%d2
	bra.s	2f
1:	tst.l	%d2
2:	move.w	%ccr, %d3			/* N, Z as the MOVE sets them, V and C clear; X kept */
	and.b	#0x0F, %d3
	and.b	#0xF0, 1(%a0)
	or.b	%d3, 1(%a0)
	move.l	%a1, %d3
	sub.l	#0x00DFF000, %d3
	cmp.l	#0x200, %d3
	bhs.s	.Lal_slow			/* outside the custom registers */
	btst	#0, %d3
	bne.s	.Lal_slow
	move.l	%d3, %d6			/* the register's offset */
	lsr.w	#1, %d3				/* register n: bit n & 31 of cus_plain[n >> 5] */
	lea	cus_plain, %a3
	move.w	%d3, %d4
	lsr.w	#5, %d4
	move.l	(%a3, %d4.w*4), %d5
	btst	%d3, %d5
	beq.s	.Lal_cw
	btst	#8, %d1
	bne.s	1f
	move.w	%d2, -0x1000(%a1)		/* the cell through its alias $DFE000 */
	bra.s	.Lal_done
1:	addq.w	#1, %d3				/* a long: the next register too */
	move.w	%d3, %d4
	lsr.w	#5, %d4
	cmp.w	#8, %d4
	bhs.s	.Lal_slow
	move.l	(%a3, %d4.w*4), %d5
	btst	%d3, %d5
	beq.s	.Lal_slow
	move.l	%d2, -0x1000(%a1)
	bra.s	.Lal_done
.Lal_cw:					/* a register with side effects: custom_write(offset, word), a long as two */
	btst	#8, %d1
	beq.s	1f
	cmp.w	#0x1FC, %d6
	bhi.s	.Lal_slow
	swap	%d2
	move.l	%d2, -(%sp)
	move.l	%d6, -(%sp)
	jsr	custom_write
	addq.l	#8, %sp
	swap	%d2
	addq.l	#2, %d6
1:	move.l	%d2, -(%sp)
	move.l	%d6, -(%sp)
	jsr	custom_write
	addq.l	#8, %sp
.Lal_done:
	addq.l	#1, aline_n
	movem.l	(%sp)+, %d0-%d7/%a0-%a6
	addq.l	#4, %sp
	move.l	(%sp), %sp
	rte
.Lal_slow:
	moveq	#0, %d3
	move.w	(%a0), %d3
	move.l	%d3, -(%sp)			/* the stacked SR */
	moveq	#2, %d3				/* size as the SSW has it: 2 word, 0 long */
	btst	#8, %d1
	beq.s	1f
	moveq	#0, %d3
1:	move.l	%d3, -(%sp)
	move.l	%d2, -(%sp)
	move.l	%a1, -(%sp)
	jsr	aline_wb			/* (address, value, size, sr) */
	lea	16(%sp), %sp
	bra.s	.Lal_done
.Lal_pass:
	movem.l	(%sp)+, %d0-%d7/%a0-%a6
	addq.l	#4, %sp
	move.l	(%sp), %sp			/* the frame as the CPU stacked it */
	move.l	%d0, -(%sp)
	move.w	4(%sp), %d0
	and.w	#0x0700, %d0
	or.w	#0x2000, %d0
	move.w	%d0, %sr			/* the IPL it came with */
	move.l	(%sp)+, %d0
	jmp	exc_hook

/* u32 lvo_call(u32 base, s32 lvo, u32 regs[6] = d0, d1, a0, a1, a2, a3) */
	.globl	lvo_call
lvo_call:
	movem.l	%d2-%d7/%a2-%a6, -(%sp)		/* 44 bytes */
	move.l	48(%sp), %a6
	move.l	52(%sp), %d2
	move.l	56(%sp), %a4
	movem.l	(%a4), %d0-%d1/%a0-%a3
	jsr	0(%a6, %d2.l)
	movem.l	(%sp)+, %d2-%d7/%a2-%a6
	rts

/* macscsi.device function vectors (MakeLibrary, -1 terminated): Open, Close, Expunge, Null, BeginIO, AbortIO */
	.globl	dev_vectors
	.even
dev_vectors:
	.long	dev_open, dev_close, dev_expunge, dev_null, dev_beginio, dev_abortio, -1
dev_open:			/* a6 device, a1 ioreq, d0 unit, d1 flags */
	movem.l	%d2-%d7/%a2-%a6, -(%sp)
	move.l	%d1, -(%sp)
	move.l	%d0, -(%sp)
	move.l	%a1, -(%sp)
	move.l	%a6, -(%sp)
	jsr	dev_open_c
	lea	16(%sp), %sp
	movem.l	(%sp)+, %d2-%d7/%a2-%a6
	rts
dev_close:			/* a6 device, a1 ioreq; returns seglist (0) */
	movem.l	%d2-%d7/%a2-%a6, -(%sp)
	move.l	%a1, -(%sp)
	move.l	%a6, -(%sp)
	jsr	dev_close_c
	addq.l	#8, %sp
	movem.l	(%sp)+, %d2-%d7/%a2-%a6
	rts
dev_beginio:			/* a6 device, a1 ioreq */
	movem.l	%d0-%d7/%a0-%a6, -(%sp)
	move.l	%a1, -(%sp)
	move.l	%a6, -(%sp)
	jsr	dev_beginio_c
	addq.l	#8, %sp
	movem.l	(%sp)+, %d0-%d7/%a0-%a6
	rts
	.globl	scsi_task_entry
scsi_task_entry:		/* AddTask initial PC: a C loop that never returns */
	jsr	scsi_task
	bra.s	scsi_task_entry
dev_abortio:			/* a6 device, a1 ioreq: pending TD_ADDCHANGEINT requests (scsi.c) */
	movem.l	%d1-%d7/%a0-%a6, -(%sp)
	move.l	%a1, -(%sp)
	move.l	%a6, -(%sp)
	jsr	dev_abortio_c
	addq.l	#8, %sp
	movem.l	(%sp)+, %d1-%d7/%a0-%a6
	rts
dev_expunge:
dev_null:
	moveq	#0, %d0
	rts

/* DiagArea for strap's BootPoint boot (expansion/configregs.i DiagArea; values as
 * scsidisk/init.asm DiagTable): DAC_WORDWIDE+DAC_CONFIGTIME, da_BootPoint calls dos.library's
 * RomTag init so DOS boots from the eb_MountList node strap put first. */
	.globl	diag_area
	.even
diag_area:
	.byte	0x90, 0			/* da_Config, da_Flags */
	.word	0			/* da_Size */
	.word	0			/* da_DiagPoint */
	.word	boot_point - diag_area	/* da_BootPoint */
	.word	boot_name - diag_area	/* da_Name */
	.word	0, 0
boot_point:			/* a6 = SysBase */
	lea	dos_name(%pc), %a1
	jsr	-96(%a6)		/* FindResident */
	tst.l	%d0
	beq.s	1f
	move.l	%d0, %a0
	move.l	22(%a0), %a0		/* RT_INIT */
	jsr	(%a0)
1:	rts
boot_name: .asciz "macscsi.device"
	.even
dos_name:  .asciz "dos.library"
	.even

/* Exception reporter and 68000 compatibility (vecs.c exc_report, m68k.c): exc_report returns the
 * handler to continue in, or 0: carried out, resume at the frame; 1: resume at m68k_sp (a finished
 * 68000 RTE). m68k_regs holds d0-d7/a0-a6 of the program for the emulation, which may change them. */
	.globl	exc_hook
exc_hook:
	subq.l	#4, %sp
	movem.l	%d0-%d1/%a0-%a1, -(%sp)
	movem.l	%d0-%d7/%a0-%a7, crash_regs	/* registers at the exception (crash.c) */
	move.l	%sp, %a1
	movem.l	%d0-%d7/%a0-%a6, m68k_regs
	move.l	12(%a1), m68k_regs + 36		/* a1 of the program, from its slot */
	ISTACK	%a1
	pea	20(%a1)
	jsr	exc_report
	addq.l	#4, %sp
	move.l	(%sp), %sp
	tst.l	%d0
	beq.s	2f
	cmp.l	#1, %d0
	beq.s	3f
	move.l	%d0, 16(%sp)
	movem.l	(%sp)+, %d0-%d1/%a0-%a1
	rts
2:	lea	20(%sp), %sp
	movem.l	m68k_regs, %d0-%d7/%a0-%a6
	rte
3:	move.l	m68k_sp, %sp
	movem.l	m68k_regs, %d0-%d7/%a0-%a6
	rte

/* Illegal instruction (vector 4): a MOVEC to or from VBR whose control register vbr.c set to $FFF
 * (WHDLoad's, on the virtual VBR 0) is carried out by vbr_movec on the program's registers d0-d7/a0-a6;
 * anything else goes on to exc_hook as it came. */
	.globl	movec_hook
movec_hook:
	movem.l	%d0/%a0, -(%sp)
	move.l	10(%sp), %a0			/* PC of the frame (SR 8, PC 10) */
	move.w	(%a0), %d0
	and.w	#0xFFFE, %d0
	cmp.w	#0x4E7A, %d0
	bne.s	7f				/* 7: ISTACK below uses the local labels 8 and 9 */
	move.w	2(%a0), %d0
	and.w	#0x0FFF, %d0
	cmp.w	#0x0FFF, %d0
	bne.s	7f
	movem.l	(%sp)+, %d0/%a0
	movem.l	%d0-%d7/%a0-%a6, -(%sp)		/* regs, then the frame at 60 */
	move.l	%sp, %a1
	ISTACK	%a1
	move.l	%a1, -(%sp)
	jsr	vbr_movec
	addq.l	#4, %sp
	move.l	(%sp), %sp
	movem.l	(%sp)+, %d0-%d7/%a0-%a6
	rte
7:	movem.l	(%sp)+, %d0/%a0
	jmp	exc_hook

/* exec Alert() (LVO -108) hook: print the alert number and caller, then the original */
	.globl	alert_hook
alert_hook:
	movem.l	%d0-%d1/%a0-%a1, -(%sp)
	movem.l	%d0-%d7/%a0-%a7, crash_regs	/* registers at the call (crash.c) */
	move.l	16(%sp), -(%sp)
	move.l	%d7, -(%sp)
	jsr	alert_report
	addq.l	#8, %sp
	movem.l	(%sp)+, %d0-%d1/%a0-%a1
	move.l	alert_orig, -(%sp)
	rts

/* exec CacheControl() (LVO -648) hook (m68k.c cpu_apply): cache bits the CPU Caches setting leaves
 * off are not switched on (d0 cacheBits & cc_allow; the mask d1 still clears them) */
	.globl	cc_hook
cc_hook:
	and.l	cc_allow, %d0
	move.l	cc_orig, -(%sp)
	rts

/* exec Supervisor() (LVO -30) hook. 68040.library 37.30 probes the MMU with a supervisor routine
 * starting "movec dtt1,d1; and.b #$9f,d1" (4E7A 1007 C23C 009F): it sets DTT1 copyback and returns
 * nonzero when an MMU exists, after which the library installs its own Amiga-only page tables and
 * clears all TT registers (lib offsets $5EE, $9F4A, $646). Answer that probe with 0 ("68EC040, no MMU")
 * so the MMU, the TT registers and the Mac I/O mapping stay with the cartridge. */
	.globl	super_hook, super_orig
super_hook:
	cmp.l	#0x4E7A1007, (%a5)
	bne.s	1f
	cmp.l	#0xC23C009F, 4(%a5)
	bne.s	1f
	addq.l	#1, super_probe_c
	moveq	#0, %d0
	rts
1:	move.l	super_orig, -(%sp)
	rts

/* Mac level 5 (GLUE A/UX mapping: the sound chip): acknowledge it at IPL 7 (vecs.c l5_service) */
	.globl	l5_handler
l5_handler:
	move.w	#0x2700, %sr
	movem.l	%d0-%d1/%a0-%a1, -(%sp)
	move.l	%sp, %a1
	ISTACK	%a1
	jsr	l5_service
	move.l	(%sp), %sp
	movem.l	(%sp)+, %d0-%d1/%a0-%a1
	rte

/* Mac level 4 (GLUE A/UX mapping: the SCC): vecs.c scc_service (serial.device's receive interrupt) at
 * IPL 7. Its result is an INTREQ bit to dispatch into the Amiga level, as l6_handler does (l6_disp,
 * still at IPL 7, so no tick changes disp_* before the handler is entered), or -1. */
	.globl	scc_irq
scc_irq:
	move.w	#0x2700, %sr
	ISTACKM	scc_sp, 3
	movem.l	%d0-%d1/%a0-%a1, -(%sp)
	move.l	16(%sp), %a1
	moveq	#0, %d0
	move.w	(%a1), %d0
	lsr.w	#8, %d0
	and.l	#7, %d0				/* IPL of the interrupted code */
	move.l	2(%a1), %d1
	FIRSTINSN %d1, %d0
	move.l	%d0, -(%sp)
	jsr	scc_service
	addq.l	#4, %sp
	tst.l	%d0
	bpl.w	l6_disp
	movem.l	(%sp)+, %d0-%d1/%a0-%a1
	move.l	(%sp), %sp
	rte

/* Mac device interrupts at levels 2-4 (GLUE A/UX mapping): count, try to silence, return */
	.globl	macirq_hook
macirq_hook:
	movem.l	%d0-%d1/%a0-%a1, -(%sp)
	move.l	%sp, %a1
	ISTACK	%a1
	moveq	#0, %d0
	move.w	22(%a1), %d0
	move.l	%d0, -(%sp)
	jsr	macirq_report
	addq.l	#4, %sp
	move.l	(%sp), %sp
	movem.l	(%sp)+, %d0-%d1/%a0-%a1
	rte

/* Joystick layer (adb.c joy_hook): exec AddLibrary wrapper and lowlevel.library ReadJoyPort.
 * addlib_hook: AddLibrary(a1 = library), a6 = SysBase; runs exec's original, then joy_newlib(lib),
 * which patches ReadJoyPort when the library is lowlevel.library. Registers as exec leaves them. */
	.globl	addlib_hook, addlib_orig
addlib_hook:
	move.l	%a1, -(%sp)
	move.l	addlib_orig, %a0
	jsr	(%a0)
	move.l	(%sp)+, %a1
	movem.l	%d0-%d1/%a0-%a1, -(%sp)
	move.l	%a1, -(%sp)
	jsr	joy_newlib
	addq.l	#4, %sp
	movem.l	(%sp)+, %d0-%d1/%a0-%a1
	rts
/* ULONG ReadJoyPort(d0 = port), a6 = LowLevelBase: port 1 from the layer while it is on (joy_readport),
 * everything else from the original function */
	.globl	ll_readjoyport, ll_readjoyport_orig
ll_readjoyport:
	tst.b	joy_on
	beq.s	1f
	cmp.l	#1, %d0
	bne.s	1f
	movem.l	%d1/%a0-%a1, -(%sp)
	jsr	joy_readport
	movem.l	(%sp)+, %d1/%a0-%a1
	rts
1:	move.l	ll_readjoyport_orig, -(%sp)
	rts
	.even
addlib_orig:		.long	0
ll_readjoyport_orig:	.long	0

	.section .cartbss, "aw"
	.globl	icr_taken_a, icr_taken_b
icr_taken_a:	.byte	0
icr_taken_b:	.byte	0
	.even
	.globl	alert_orig
alert_orig:	.long	0
acc_orig:	.long	0
super_orig:	.long	0
	.globl	super_probe_c
super_probe_c:	.long	0
trace_orig:	.long	0
l6_sp:		.long	0			/* ISTACKM: the interrupted sp of each handler */
acc_sp:		.long	0
trace_sp:	.long	0
scc_sp:		.long	0
al_sp:		.long	0
#ifndef RELEASE
	.globl	ist_reent
ist_reent:	.long	0, 0, 0, 0, 0		/* ISTACKM: entries that found their slot in use, per slot */
ist_busy:	.byte	0, 0, 0, 0, 0		/* ISTACKM: bit 0 set while the slot holds the interrupted sp */
#endif
	.globl	disp_bit, disp_vec, disp_prog
disp_bit:	.word	0
disp_vec:	.word	0
disp_prog:	.long	0
	.even

