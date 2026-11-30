/* aos31mac68k stage 1: Macintosh boot blocks (1024 bytes, logical blocks 0-1 of the Apple_HFS partition).
 *
 * Model: EMILE first/first.S + first/scsi.i (tools/macintosh/emile): read the payload with the ROM's
 * SCSI Manager (absolute READ(10)), so the partition driver is not involved; then jump to it.
 * File-grounded facts:
 *  - The ROM executes boot blocks with JSR BBEntry(A6), A6 = boot blocks in RAM, D7 = I/O param block
 *    (SuperMario OS/StartMgr/StartBoot.a 344-355). bbVersion $4418 as in EMILE and System 7.
 *  - Low memory (SuperMario Interfaces/AIncludes/SysEqu.a): SysZone $2A6, ApplZone $2AA, TheZone $118,
 *    ROMBase $2AE, CPUFlag $12F, BootDrive $210 (drive number), DrvQHdr $308 (QHdr: qHead at +2).
 *  - Drive queue element: qLink 0, qType 4, dQDrive 6, dQRefNum 8. SCSI drivers sit at unit 32+ID,
 *    refNum = -(unit+1).
 *  - Traps (Traps.a): _SetApplBase A057, _MaxApplZone A063, _NewPtr A11E, _SysError A9C9,
 *    _SCSIDispatch A815 (selectors: Get 1, Select 2, Cmd 3, Complete 4, Read 5), _StripAddress A055,
 *    _ReadXPRam A051, _WriteXPRam A052.
 *  - 32-bit mode switch: PRAM $8A |= 5, then ROMBase+$90 (EMILE first/32bitmode.i).
 * SysError IDs on failure: 101 NewPtr, 102 SCSIGet, 103 SCSISelect, 104 SCSICmd/Read, 105 status,
 * 106 bad payload magic.
 */
	.equ	SysZone,  0x2A6
	.equ	ApplZone, 0x2AA
	.equ	TheZone,  0x118
	.equ	ROMBase,  0x2AE
	.equ	CPUFlag,  0x12F
	.equ	BootDrive,0x210
	.equ	DrvQHdr,  0x308
	.equ	CHUNK,    64		/* blocks per READ(10) */

	.macro	SCSIDISP sel
	move.w	#\sel, -(%sp)
	.short	0xA815
	move.w	(%sp)+, %d0
	.endm

	.text
	.globl	_start
_start:
bbID:		.short	0x4C4B
bbEntry:	bra.w	start
bbVersion:	.short	0x4418
bbPageFlags:	.short	0
	.macro	pstr s
1:	.byte	3f - 2f
2:	.ascii	"\s"
3:	.fill	16 - (3b - 1b), 1, 0
	.endm
#ifdef RELEASE
	/* the standard names of Inside Macintosh's boot block table (bbSysName .. bbScrapName) */
	pstr	"System"
	pstr	"Finder"
	pstr	"MacsBug"
	pstr	"Disassembler"
	pstr	"StartUpScreen"
	pstr	"Finder"
	pstr	"Clipboard"
#else
	pstr	"aos31mac68k"
	pstr	"stage1"
	pstr	"Kickstart 3.1"
	pstr	"on Macintosh"
	pstr	"68040"
	pstr	"boot blocks"
	pstr	"v0"
#endif
bbCntFCBs:	.short	10
bbCntEvts:	.short	20
bb128K:		.long	0x00004300
bb256K:		.long	0x00008000
bbSysHeap:	.long	0x00020000

	.align	2
start:
	/* 32-bit addressing is needed (EMILE first/32bitmode.i) */
	move.l	ROMBase, %a0
	move.w	8(%a0), %d1
	cmp.w	#0x0178, %d1
	bls.s	ok32
	cmp.b	#1, CPUFlag
	bls.s	ok32
	moveq	#-1, %d0
	.short	0xA055			/* _StripAddress */
	cmp.l	#-1, %d0
	beq.s	ok32
	lea	pram(%pc), %a0
	move.l	#0x0001008A, %d0
	.short	0xA051			/* _ReadXPRam: 1 byte at $8A */
	lea	pram(%pc), %a0
	or.b	#5, (%a0)
	move.l	#0x0001008A, %d0
	.short	0xA052			/* _WriteXPRam */
	move.l	ROMBase, %a0
	jmp	0x90(%a0)		/* restart in 32-bit mode */
ok32:
	/* application zone above a 128K system heap, as EMILE; allocate there */
	move.l	SysZone, %a0
	add.l	bbSysHeap(%pc), %a0
	.short	0xA057			/* _SetApplBase */
	move.l	ApplZone, TheZone
	.short	0xA063			/* _MaxApplZone */
	move.l	p_alloc(%pc), %d0
	.short	0xA11E			/* _NewPtr */
	tst.w	%d0
	bne	e_newptr
	move.l	%a0, %d0
	beq	e_newptr
	addq.l	#3, %d0
	and.l	#0xFFFFFFFC, %d0
	move.l	%d0, %a4		/* a4 = payload base */

	/* SCSI ID of the boot drive: BootDrive -> drive queue -> refNum -> unit - 32 */
	move.w	p_unit(%pc), %d6
	move.w	BootDrive, %d1
	move.l	DrvQHdr+2, %a1
1:	move.l	%a1, %d0
	beq.s	3f
	cmp.w	6(%a1), %d1
	beq.s	2f
	move.l	(%a1), %a1
	bra.s	1b
2:	move.w	8(%a1), %d0
	not.w	%d0			/* unit = -refNum - 1 */
	sub.w	#32, %d0
	cmp.w	#6, %d0
	bhi.s	3f			/* unsigned: also rejects negatives */
	move.w	%d0, %d6
3:
	move.l	p_lba(%pc), %d3
	move.l	p_blocks(%pc), %d4
	move.l	%a4, %a3
	/* logical block size of the boot drive: READ CAPACITY(10) (8 bytes at +4: block length); a2 =
	 * log2(block length / 512), 0 when the command fails. A CD-ROM has 2048-byte blocks: p_lba and the
	 * chunks are multiples of 4 blocks of 512 bytes (mkimage.py, mkcd.py). */
	suba.l	%a2, %a2
	lea	cdb(%pc), %a0
	move.b	#0x25, (%a0)
	lea	tib(%pc), %a0
	move.l	%a3, 2(%a0)
	moveq	#8, %d0
	move.l	%d0, 6(%a0)
	bsr	cmd
	bne.s	2f
	move.l	4(%a3), %d0
1:	cmp.l	#512, %d0
	bls.s	2f
	lsr.l	#1, %d0
	addq.l	#1, %a2
	cmp.w	#3, %a2
	blo.s	1b
2:	lea	cdb(%pc), %a0
	move.b	#0x28, (%a0)
rd_loop:
	tst.l	%d4
	beq	rd_done
	move.l	%d4, %d5
	cmp.l	#CHUNK, %d5
	bls.s	1f
	moveq	#CHUNK, %d5
1:	move.l	%a2, %d2
	lea	cdb(%pc), %a0
	move.l	%d3, %d0
	lsr.l	%d2, %d0
	move.l	%d0, 2(%a0)		/* LBA in logical blocks */
	moveq	#1, %d1
	lsl.l	%d2, %d1
	subq.l	#1, %d1
	add.l	%d5, %d1
	lsr.l	%d2, %d1		/* logical blocks, rounded up */
	move.b	%d1, 8(%a0)		/* transfer length (<= 64): low byte */
	clr.b	7(%a0)
	lea	tib(%pc), %a0
	move.l	%a3, 2(%a0)
	lsl.l	%d2, %d1
	moveq	#9, %d0
	lsl.l	%d0, %d1
	move.l	%d1, 6(%a0)		/* bytes */
	bsr.s	cmd
	bne	die
	add.l	%d5, %d3
	sub.l	%d5, %d4
	move.l	%d5, %d0
	moveq	#9, %d1
	lsl.l	%d1, %d0
	add.l	%d0, %a3
	bra.s	rd_loop

/* cmd: SCSIGet, SCSISelect(d6), SCSICmd(cdb, 10), SCSIRead(tib), SCSIComplete(300 ticks). Returns d7 = 0
 * (Z set) or the SysError ID 102 SCSIGet, 103 SCSISelect, 104 command/read, 105 status. */
cmd:	clr.w	-(%sp)
	SCSIDISP 1			/* SCSIGet */
	moveq	#102, %d7
	tst.w	%d0
	bne.s	9f
	clr.w	-(%sp)
	move.w	%d6, -(%sp)
	SCSIDISP 2			/* SCSISelect(id) */
	moveq	#103, %d7
	tst.w	%d0
	bne.s	9f
	clr.w	-(%sp)
	pea	cdb(%pc)
	move.w	#10, -(%sp)
	SCSIDISP 3			/* SCSICmd(cdb, 10) */
	move.w	%d0, %d7
	bne.s	4f
	clr.w	-(%sp)
	pea	tib(%pc)
	SCSIDISP 5			/* SCSIRead(tib) */
	move.w	%d0, %d7
4:	clr.w	-(%sp)
	pea	stat(%pc)
	pea	msg(%pc)
	move.l	#300, -(%sp)
	SCSIDISP 4			/* SCSIComplete(stat, msg, 300 ticks) */
	or.w	%d0, %d7
	beq.s	5f
	moveq	#104, %d7
	bra.s	9f
5:	move.w	stat(%pc), %d0
	and.w	#0x1E, %d0		/* status byte: GOOD = 0 */
	beq.s	9f
	moveq	#105, %d7
9:	tst.l	%d7
	rts

rd_done:
	cmp.l	#0x414F5342, 4(%a4)	/* 'AOSB' */
	bne	e_magic
	move.l	%a4, %a0
	moveq	#0, %d0
	move.w	%d6, %d0
	jmp	(%a4)			/* stage 2: a0 = base, d0 = SCSI ID; does not return */

e_newptr: moveq	#101, %d7
	bra.s	die
e_magic: moveq	#106, %d7
die:	move.l	%d7, %d0
	.short	0xA9C9			/* _SysError */
	bra.s	die

	.align	2
cdb:	.byte	0x28, 0, 0, 0, 0, 0, 0, 0, 0, 0	/* READ(10) */
	.align	2
tib:	.short	1			/* scInc */
	.long	0, 0
	.short	7			/* scStop */
	.long	0, 0
stat:	.short	0
msg:	.short	0
pram:	.long	0
code_end:

	.org	0x3F0
p_lba:		.long	0		/* patched by mkimage.py: absolute LBA of the payload */
p_blocks:	.long	0		/* payload blocks */
p_alloc:	.long	0		/* bytes to allocate (payload + bss + 16) */
p_unit:		.short	0		/* fallback SCSI ID */
p_sig:		.short	0x414F		/* 'AO' */
