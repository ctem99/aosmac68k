/* aos31mac68k stage 2 entry + takeover (position independent; loaded anywhere by stage 1).
 * Header layout is read by stage1.S (magic at +4) and filled by mkimage.py.
 * Entered with JSR from the boot blocks: a0 = base, d0 = SCSI ID, d1 = 1 when only stage 2 was read,
 * d2 = stage 1's error then. gate.c (68000 code) decides first; s2_exit returns to the boot blocks,
 * which return to the ROM (the Mac then starts from its next startup device). Until gate() has
 * found a 68040, only 68000 instructions run here. */
	.section .text.entry, "ax"
	.globl	_start
_start:
	bra.w	1f
	.long	0x414F5342		/* +4  'AOSB' */
hdr_alloc:	.long	0		/* +8  total bytes incl. bss (mkimage.py) */
hdr_cart_off:	.long	0		/* +12 offset of cart image in the payload */
hdr_cart_len:	.long	0		/* +16 */
hdr_ks_off:	.long	0		/* +20 offset of the 512K Kickstart */
hdr_ks_len:	.long	0		/* +24 */
hdr_file_len:	.long	0		/* +28 payload file bytes */
hdr_cfg_lba:	.long	0		/* +32 absolute LBA of the boot settings block (bootcfg.h), 0 = none */
hdr_s2_len:	.long	0		/* +36 bytes of the stage 2 file part (the copy on the HFS volume) */
hdr_alloc2:	.long	0		/* +40 bytes stage 1 allocates when only stage 2 is read */
1:	lea	s2_sp(%pc), %a1
	move.l	%sp, (%a1)		/* the return address into the boot blocks is at (sp) */
	move.l	%d2, -(%sp)		/* stage 1's error when only stage 2 was read */
	move.l	%d1, -(%sp)		/* 1: only stage 2 was read */
	move.l	%d0, -(%sp)		/* SCSI ID */
	pea	_start(%pc)		/* base */
	bsr.w	gate
	tst.l	%d0
	bne.s	s2_exit
	bsr.l	stage2_main		/* (base, SCSI ID): returns only through s2_exit or the takeover */

/* void s2_exit(void): back to the boot blocks, with the stack they called stage 2 with */
	.globl	s2_exit
s2_exit:
	move.l	s2_sp(%pc), %sp
	rts
	.align	2
s2_sp:	.long	0

	.text
/* u32 ptest_r(u32 addr): 68040 PTESTR with DFC = 5 (supervisor data); returns MMUSR */
	.globl	ptest_r
ptest_r:
	move.l	4(%sp), %a0
	moveq	#5, %d1
	movec	%d1, %dfc
	ptestr	(%a0)
	movec	%mmusr, %d0
	rts

	.globl	get_tc
get_tc:	movec	%tc, %d0
	rts
	.globl	get_vbr
get_vbr: movec	%vbr, %d0
	rts
	.globl	get_cacr
get_cacr: movec	%cacr, %d0
	rts
	.globl	get_sr
get_sr:	moveq	#0, %d0
	move.w	%sr, %d0
	rts

/* u32 fsave_reset(void): FRESTORE of a null frame puts the FPU into its reset state, and FSAVE in
 * that state writes a null frame, first long 0 (M68000 Family Programmer's Reference Manual,
 * FRESTORE and FSAVE; a 68040 frame is a version byte, a size byte and size bytes more). Returns
 * the first long of the saved frame; the frame is taken off the stack. AmigaOS exec stores the FPU
 * registers at a task switch only for a frame that is not null (Kickstart 40.063 $F815CC), so a
 * non-null frame here costs every task 112 bytes of stack at each switch. The Mac OS FPU state is
 * not used after the takeover. */
	.globl	fsave_reset
fsave_reset:
	clr.l	-(%sp)
	frestore (%sp)+
	fsave	-(%sp)
	move.l	(%sp), %d0
	moveq	#0, %d1
	move.b	1(%sp), %d1
	addq.l	#4, %d1
	add.l	%d1, %sp
	rts
	.globl	get_tt
get_tt:	/* get_tt(u32 *out4): itt0 itt1 dtt0 dtt1 */
	move.l	4(%sp), %a0
	movec	%itt0, %d0
	move.l	%d0, (%a0)+
	movec	%itt1, %d0
	move.l	%d0, (%a0)+
	movec	%dtt0, %d0
	move.l	%d0, (%a0)+
	movec	%dtt1, %d0
	move.l	%d0, (%a0)+
	rts

/* Mac traps (OS traps: results in d0/a0) */
	.globl	mac_gestalt
mac_gestalt:		/* long mac_gestalt(u32 sel, u32 *resp) */
	movem.l	%d2/%a2, -(%sp)
	move.l	12(%sp), %d0
	.short	0xA1AD			/* _Gestalt */
	move.l	16(%sp), %a1
	move.l	%a0, (%a1)
	ext.l	%d0
	movem.l	(%sp)+, %d2/%a2
	rts
	.globl	mac_control
mac_control:		/* short mac_control(void *pb) */
	movem.l	%d2/%a2, -(%sp)
	move.l	12(%sp), %a0
	.short	0xA004			/* _Control */
	ext.l	%d0
	movem.l	(%sp)+, %d2/%a2
	rts

	.globl	mac_status
mac_status:		/* short mac_status(void *pb) */
	movem.l	%d2/%a2, -(%sp)
	move.l	12(%sp), %a0
	.short	0xA005			/* _Status */
	ext.l	%d0
	movem.l	(%sp)+, %d2/%a2
	rts
	.globl	mac_slot
mac_slot:		/* long mac_slot(u32 selector, void *spBlock): _SlotManager (Slots.a selectors) */
	movem.l	%d2/%a2, -(%sp)
	move.l	12(%sp), %d0
	move.l	16(%sp), %a0
	.short	0xA06E			/* _SlotManager */
	movem.l	(%sp)+, %d2/%a2
	rts
/* long mac_file(u32 op, void *pb): File Manager call on an IOParam block (FSEqu.a), synchronous;
 * op 0 _Open A000, 1 _Close A001, 2 _Write A003, 3 _Create A008, 4 _GetEOF A011, 5 _FlushVol A013,
 * 6 _MountVol A00F, 7 _UnmountVol A00E.
 * Each table entry is the trap word and a branch (4 bytes). Returns ioResult (d0.w, extended). */
	.globl	mac_file
mac_file:
	movem.l	%d2/%a2, -(%sp)
	move.l	12(%sp), %d0
	move.l	16(%sp), %a0
	lsl.w	#2, %d0
	jmp	1f(%pc, %d0.w)
1:	.short	0xA000
	bra.s	2f
	.short	0xA001
	bra.s	2f
	.short	0xA003
	bra.s	2f
	.short	0xA008
	bra.s	2f
	.short	0xA011
	bra.s	2f
	.short	0xA013
	bra.s	2f
	.short	0xA00F
	bra.s	2f
	.short	0xA00E
	nop
2:	ext.l	%d0
	movem.l	(%sp)+, %d2/%a2
	rts
	.globl	mac_initfs
mac_initfs:		/* long mac_initfs(u32 fcbs): _InitFS A06C (trashes a2, Boot1.a InitializeFileSystem) */
	movem.l	%d2/%a2, -(%sp)
	move.l	12(%sp), %d0
	.short	0xA06C
	ext.l	%d0
	movem.l	(%sp)+, %d2/%a2
	rts
	.globl	mac_readxpram
mac_readxpram:		/* long mac_readxpram(u32 count << 16 | start, void *buf): _ReadXPRam A051 */
	movem.l	%d2/%a2, -(%sp)
	move.l	12(%sp), %d0
	move.l	16(%sp), %a0
	.short	0xA051
	ext.l	%d0
	movem.l	(%sp)+, %d2/%a2
	rts
	.globl	mac_countadbs
mac_countadbs:		/* long mac_countadbs(void): _CountADBs A077 */
	movem.l	%d2/%a2, -(%sp)
	.short	0xA077
	ext.l	%d0
	movem.l	(%sp)+, %d2/%a2
	rts
	.globl	mac_getindadb
mac_getindadb:		/* long mac_getindadb(u32 index, void *ADBDataBlock): _GetIndADB A078, ADB address or an error */
	movem.l	%d2/%a2, -(%sp)
	move.l	12(%sp), %d0
	move.l	16(%sp), %a0
	.short	0xA078
	ext.w	%d0
	ext.l	%d0
	movem.l	(%sp)+, %d2/%a2
	rts
/* long trap_impl(u32 trap): 1 when the trap's address differs from _Unimplemented's ($A89F).
 * _GetOSTrapAddress A346 / _GetToolTrapAddress A746 (Traps.a; bit 11 of the trap word: Toolbox trap) */
	.globl	trap_impl
trap_impl:
	movem.l	%d2/%a2, -(%sp)
	move.l	12(%sp), %d0
	btst	#11, %d0
	bne.s	1f
	and.w	#0x00FF, %d0
	.short	0xA346
	bra.s	2f
1:	and.w	#0x03FF, %d0
	.short	0xA746
2:	move.l	%a0, %a2
	move.w	#0x009F, %d0
	.short	0xA746
	moveq	#0, %d0
	cmp.l	%a0, %a2
	beq.s	3f
	moveq	#1, %d0
3:	movem.l	(%sp)+, %d2/%a2
	rts
	.globl	mac_stripaddr
mac_stripaddr:		/* u32 mac_stripaddr(u32 a): _StripAddress A055 */
	movem.l	%d2/%a2, -(%sp)
	move.l	12(%sp), %d0
	.short	0xA055
	movem.l	(%sp)+, %d2/%a2
	rts
	.globl	mac_writexpram
mac_writexpram:		/* long mac_writexpram(u32 count << 16 | start, void *buf): _WriteXPRam A052 */
	movem.l	%d2/%a2, -(%sp)
	move.l	12(%sp), %d0
	move.l	16(%sp), %a0
	.short	0xA052
	ext.l	%d0
	movem.l	(%sp)+, %d2/%a2
	rts
	.globl	mac_swapmmu
mac_swapmmu:		/* u32 mac_swapmmu(u32 mode): _SwapMMUMode A05D, d0.b 0 = 24-bit, 1 = 32-bit; the previous mode */
	movem.l	%d2/%a2, -(%sp)
	move.l	12(%sp), %d0
	.short	0xA05D
	and.l	#0xFF, %d0
	movem.l	(%sp)+, %d2/%a2
	rts
	.globl	mac_restart32
mac_restart32:		/* restart after the PRAM switch to 32-bit addressing: ROMBase+$90 (EMILE first/32bitmode.i) */
	move.l	0x2AE, %a0
	jmp	0x90(%a0)
	.globl	mac_hidecursor
mac_hidecursor:
	movem.l	%d2/%a2, -(%sp)
	.short	0xA852			/* _HideCursor */
	movem.l	(%sp)+, %d2/%a2
	rts
	.globl	mac_restart
mac_restart:		/* the end of ShutDownMgr.a ShutRestart: JMP ROMHeader.ReStart ($0A, StartBoot)
			 * of ROMBase ($2AE). ShutRestart's CallRoutines/BlankDesktop need the
			 * Toolbox, which boot blocks run before: _ShutDown ends in a bus error there. */
	ori.w	#0x0700, %sr
	move.l	0x2AE.w, %a0
	jmp	0x0A(%a0)

/* long scsi_io(u32 id, const u8 *cdb, u32 cdblen, void *buf, u32 len, u32 write): one command through
 * the SCSI Manager as stage1.S does it: SCSIGet, SCSISelect(id), SCSICmd(cdb, cdblen), SCSIRead or
 * SCSIWrite with a scInc + scStop TIB (when len), SCSIComplete (300 ticks). Selectors SCSI.a: Get 1,
 * Select 2, Cmd 3, Complete 4, Read 5, Write 6. Returns 0 (status GOOD), the status byte & $1E, or
 * -1 SCSIGet, -2 SCSISelect (no device), -3 SCSICmd, -4 data transfer, -5 SCSIComplete. */
	.globl	scsi_io
scsi_io:
	movem.l	%d2-%d7/%a2-%a4, -(%sp)		/* 36 bytes */
	lea	-24(%sp), %sp			/* TIB +0..19, stat +20, msg +22 */
	move.l	%sp, %a4
	move.l	64(%sp), %d3			/* id */
	move.l	68(%sp), %a2			/* cdb */
	move.l	72(%sp), %d4			/* cdb length */
	move.l	80(%sp), %d5			/* data length */
	move.l	84(%sp), %d6			/* write */
	move.w	#1, (%a4)			/* scInc buf, len */
	move.l	76(%sp), 2(%a4)
	move.l	%d5, 6(%a4)
	move.w	#7, 10(%a4)			/* scStop */
	clr.l	12(%a4)
	clr.l	16(%a4)
	clr.l	20(%a4)
	moveq	#-1, %d7
	clr.w	-(%sp)
	move.w	#1, -(%sp)
	.short	0xA815				/* SCSIGet */
	move.w	(%sp)+, %d0
	bne.s	9f
	moveq	#-2, %d7
	clr.w	-(%sp)
	move.w	%d3, -(%sp)
	move.w	#2, -(%sp)
	.short	0xA815				/* SCSISelect */
	move.w	(%sp)+, %d0
	bne.s	9f
	moveq	#-3, %d7
	clr.w	-(%sp)
	move.l	%a2, -(%sp)
	move.w	%d4, -(%sp)
	move.w	#3, -(%sp)
	.short	0xA815				/* SCSICmd */
	move.w	(%sp)+, %d0
	bne.s	5f
	moveq	#0, %d7
	tst.l	%d5
	beq.s	5f
	clr.w	-(%sp)
	move.l	%a4, -(%sp)
	moveq	#5, %d0				/* SCSIRead */
	tst.l	%d6
	beq.s	1f
	moveq	#6, %d0				/* SCSIWrite */
1:	move.w	%d0, -(%sp)
	.short	0xA815
	move.w	(%sp)+, %d0
	beq.s	5f
	moveq	#-4, %d7
5:	clr.w	-(%sp)
	pea	20(%a4)
	pea	22(%a4)
	move.l	#300, -(%sp)
	move.w	#4, -(%sp)
	.short	0xA815				/* SCSIComplete */
	move.w	(%sp)+, %d0
	beq.s	6f
	tst.l	%d7
	bne.s	9f
	moveq	#-5, %d7
	bra.s	9f
6:	moveq	#0, %d0
	move.w	20(%a4), %d0
	and.w	#0x1E, %d0			/* status byte: GOOD 0, CHECK CONDITION 2 */
	beq.s	9f
	move.l	%d0, %d7
9:	move.l	%d7, %d0
	lea	24(%sp), %sp
	movem.l	(%sp)+, %d2-%d7/%a2-%a4
	rts

/* void takeover(struct handoff *h) - never returns.
 * handoff: +0 cart src, +4 cart len, +8 ks src, +12 ks len, +16 hwinfo src (256 bytes), +20 stack top,
 * +24 capability table and HWX src (512 bytes, caps.h, autocfg.h).
 * All sources must be identity mapped (checked by stage2_main with PTESTR before calling). */
	.globl	takeover
takeover:
	move.l	4(%sp), %a2
	ori.w	#0x0700, %sr
	cpusha	%bc
	moveq	#0, %d0
	movec	%d0, %cacr
	cinva	%bc
	pflusha
	movec	%d0, %tc		/* MMU off: from here on, physical addresses */
	movec	%d0, %itt0
	movec	%d0, %itt1
	movec	%d0, %dtt0
	movec	%d0, %dtt1
	pflusha
	movec	%d0, %vbr
	move.l	20(%a2), %sp
	/* zero $A00000-$FFFFFF: CIA/custom/Gayle/RTC/autoconfig cells, cart space, ROM space */
	move.l	#0x00A00000, %a0
	move.l	#0x01000000, %a1
	moveq	#0, %d0
1:	move.l	%d0, (%a0)+
	cmp.l	%a1, %a0
	blo.s	1b
	/* cart -> $F00000 */
	move.l	0(%a2), %a0
	move.l	4(%a2), %d1
	move.l	#0x00F00000, %a1
2:	move.l	(%a0)+, (%a1)+
	subq.l	#4, %d1
	bgt.s	2b
	/* Kickstart -> $F80000 */
	move.l	8(%a2), %a0
	move.l	12(%a2), %d1
	move.l	#0x00F80000, %a1
3:	move.l	(%a0)+, (%a1)+
	subq.l	#4, %d1
	bgt.s	3b
	/* hwinfo -> $F7F000 */
	move.l	16(%a2), %a0
	move.l	#0x00F7F000, %a1
	move.w	#63, %d1
4:	move.l	(%a0)+, (%a1)+
	dbra	%d1, 4b
	/* capability table and HWX -> $F7F800-$F7F9FF (caps.h CAPS_ADDR, autocfg.h HWX_OFF) */
	move.l	24(%a2), %a0
	move.l	#0x00F7F800, %a1
	move.w	#127, %d1
7:	move.l	(%a0)+, (%a1)+
	dbra	%d1, 7b
	/* low memory: no stale ExecBase at 4 (exec would try a warm start) */
	move.l	#0x400, %a0
5:	clr.l	-(%a0)
	cmp.l	#0, %a0
	bne.s	5b
	jmp	0x00F800D2		/* exec ColdStart (coldstart.asm: must be $xx00D2) */
