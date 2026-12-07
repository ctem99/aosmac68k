/* Mac OS trap glue shared by stage 2 (stage2.S) and the hardware test (hwtest/hwtest.S): each routine
 * takes C arguments on the stack, saves d2/a2 (the traps may change them) and returns the trap's
 * result in d0. Included as source, so each program links its own copy. */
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
	.globl	mac_read
mac_read:		/* long mac_read(void *pb): _Read A002 (Device Manager, synchronous); ioResult */
	movem.l	%d2/%a2, -(%sp)
	move.l	12(%sp), %a0
	.short	0xA002
	ext.l	%d0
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
	.globl	mac_spl7
mac_spl7:		/* u32 mac_spl7(void): interrupt mask 7, the previous SR (boot blocks run in supervisor mode) */
	moveq	#0, %d0
	move.w	%sr, %d0
	ori.w	#0x0700, %sr
	rts
	.globl	mac_setsr
mac_setsr:		/* void mac_setsr(u32 sr) */
	move.w	6(%sp), %sr
	rts
	.globl	mac_hidecursor
mac_hidecursor:
	movem.l	%d2/%a2, -(%sp)
	.short	0xA852			/* _HideCursor */
	movem.l	(%sp)+, %d2/%a2
	rts
	.globl	mac_restart
mac_restart:		/* the end of ShutDownMgr.a ShutRestart: JMP ROMHeader.ReStart ($0A, StartBoot)
			 * of ROMBase ($2AE). ShutRestart's CallRoutines/BlankDesktop need the
			 * Toolbox, which boot blocks run before: _ShutDown ends in a bus error there.
			 * On the $067C ROMs $0A is JMP $8C: MOVE #$2700,SR, then $90 (caches and MMU
			 * off, RESET), so the ROM's startup runs at interrupt level 7 as after a reset
			 * exception. Used by the Display Mode restart (stage2.c) and the gate's switch
			 * to 32-bit addressing (gate.c). */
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
