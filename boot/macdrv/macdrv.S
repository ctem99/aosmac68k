/* Disk driver of the driver partition: the Macintosh ROM loads it from an Apple partition map and calls
 * its first byte, it installs a Device Manager driver for its SCSI ID and adds the disk's Apple_HFS
 * partition to the drive queue. The ROM then reads the boot blocks of that partition through it, and
 * the File Manager mounts the volume (Mac profile, Machine reports). Disks and CD-ROM drives with
 * logical blocks of 512, 1024, 2048 or 4096 bytes are served as 512-byte blocks.
 *
 * What the ROM expects (SuperMario OS/SCSIMgr/SCSIBoot.a SCSILoad/OpenIt, OS/SCSIMgr4pt3/BootItt.c
 * ScanDrive/LoadDriver, BootItt.a JmpToDrvr):
 *  - block 0 holds the driver descriptor map ('ER', sbBlkSize +2, sbDrvrCount +16, descriptors from +18:
 *    ddBlock, ddSize, ddType 1 = Mac OS); the ROM reads ddSize blocks of sbBlkSize bytes from ddBlock;
 *  - the partition map entry "Apple_Driver" named "Macintosh..." with pmPyPartStart = ddBlock holds
 *    pmBootSize (+96) and pmBootCksum (+116), the checksum of the driver's first pmBootSize bytes (add
 *    each byte, rotate the word left by 1; 0 becomes $FFFF). An old-style driver ("Apple_Driver", not
 *    "Apple_Driver43") is entered with D5 = SCSI ID and A0 = the first Apple_HFS map entry, read as 512
 *    bytes at the drive's own logical block numbers: its start and size are in the drive's blocks.
 *  - the driver installs itself at refNum ~(32 + ID) and returns (RTS).
 * Device Manager (Inside Macintosh: Devices; OS/DeviceMgr.a): _DrvrInstall A03D (D0 refNum, A0 driver)
 * creates a cleared DCE; dCtlDriver +0, dCtlFlags +4 (dOpened = bit 5 of the low byte, dRAMBased = bit 6),
 * dCtlPosition +16, dCtlStorage +20. Routines get A0 = parameter block (ioTrap +6, ioBuffer +32,
 * ioReqCount +36, ioActCount +40, ioVRefNum/drive +22, csCode +26, csParam +28) and A1 = DCE, and end
 * through jIODone ($8FC) unless ioTrap bit 9 (immediate) is set. _AddDrive A04E: D0 = drive number << 16 |
 * refNum, A0 = drive queue element (qLink, qType 1 = size in dQDrvSz2:dQDrvSz, dQDrive +6, dQRefNum +8,
 * dQFSID +10, dQDrvSz +12, dQDrvSz2 +14), preceded by the bytes write protect, disk in place, installed,
 * sides (Inside Macintosh: Files, "The Drive Queue").
 * SCSI Manager (_SCSIDispatch A815, SCSI.a selectors): Get 1, Select 2, Cmd 3, Complete 4, Read 5,
 * Write 6, RBlind 8, WBlind 9. Data moves with a transfer instruction block: scInc one logical block,
 * scLoop -10 for the block count, scStop, so the SCSI Manager waits for the target at every block
 * boundary of a blind transfer. A blind transfer that fails switches the drive to polled transfers. */

	.equ	G_ID, 0			/* w: SCSI ID */
	.equ	G_SHIFT, 2		/* w: log2(logical block size / 512) */
	.equ	G_START, 4		/* l: first 512-byte block of the partition on the drive */
	.equ	G_SIZE, 8		/* l: 512-byte blocks of the partition */
	.equ	G_BOUNCE, 12		/* l: one logical block (block sizes above 512) */
	.equ	G_POLLED, 16		/* w: 1 after a blind transfer failed */
	.equ	G_STAT, 18		/* w: SCSIComplete status */
	.equ	G_MSG, 20		/* w: SCSIComplete message */
	.equ	G_CDB, 22		/* 10 bytes */
	.equ	G_TIB, 32		/* 3 instructions of 10 bytes */
	.equ	G_BUF, 62		/* 36 bytes: INQUIRY, READ CAPACITY, REQUEST SENSE */
	.equ	G_DQE, 100		/* drive flags (4 bytes), then the drive queue element (16 bytes) */
	.equ	G_LEN, 120

	.equ	MAXBLK, 128		/* logical blocks per command */

	.macro	SCSI sel
	move.w	#\sel, -(%sp)
	.short	0xA815
	.endm

	.text
	.globl	_start
_start:
	bra.w	install

	.align	2
drvr:	.byte	0x4F, 0			/* dReadEnable, dWritEnable, dCtlEnable, dStatEnable, dNeedLock */
	.short	0, 0, 0			/* drvrDelay, drvrEMask, drvrMenu */
	.short	d_open - drvr, d_prime - drvr, d_ctl - drvr, d_stat - drvr, d_close - drvr
	.byte	9
	.ascii	".SCSIDisk"
	.align	2

d_open:	moveq	#0, %d0
	rts
d_close: moveq	#-24, %d0		/* closErr: stays open */
	rts

/* Control: killIO (1) succeeds; everything else is controlErr. */
d_ctl:	moveq	#0, %d0
	cmp.w	#1, 26(%a0)
	beq.s	finish
	moveq	#-17, %d0
	bra.s	finish

/* Status: drvStsCode (8) returns the track word (0) and the 20 bytes from the drive flags through
 * dQDrvSz2; everything else is statusErr. */
d_stat:	moveq	#-18, %d0
	cmp.w	#8, 26(%a0)
	bne.s	finish
	movem.l	%a2-%a3, -(%sp)
	move.l	20(%a1), %a2		/* dCtlStorage */
	lea	28(%a0), %a3
	clr.w	(%a3)+
	lea	G_DQE(%a2), %a2
	moveq	#4, %d1
1:	move.l	(%a2)+, (%a3)+
	dbra	%d1, 1b
	movem.l	(%sp)+, %a2-%a3
	moveq	#0, %d0
finish:	btst	#1, 6(%a0)		/* ioTrap bit 9: immediate, no IODone */
	bne.s	1f
	move.l	0x8FC, -(%sp)		/* jIODone (A1 = DCE, D0 = result) */
1:	rts

/* Prime: dCtlPosition and ioReqCount in whole 512-byte blocks of the partition. */
d_prime:
	movem.l	%d3-%d7/%a0-%a5, -(%sp)
	move.l	%a1, %a2
	move.l	%a0, %a4
	move.l	20(%a2), %a3
	moveq	#0, %d7			/* bytes moved */
	moveq	#0, %d6
	cmp.b	#3, 7(%a4)		/* ioTrap $A003: _Write */
	seq	%d6
	neg.b	%d6			/* d6 = 1: write */
	move.l	16(%a2), %d3		/* dCtlPosition */
	move.l	36(%a4), %d4		/* ioReqCount */
	move.l	32(%a4), %a5		/* ioBuffer */
	moveq	#-50, %d0		/* paramErr */
	move.l	%d3, %d1
	or.l	%d4, %d1
	and.w	#511, %d1
	bne	p_end
	moveq	#9, %d1
	lsr.l	%d1, %d3
	lsr.l	%d1, %d4
	move.l	%d3, %d1
	add.l	%d4, %d1
	cmp.l	G_SIZE(%a3), %d1
	bhi	p_end
	moveq	#-44, %d0		/* wPrErr */
	tst.b	%d6
	beq.s	1f
	tst.b	G_DQE(%a3)
	bmi	p_end
1:	add.l	G_START(%a3), %d3
p_loop:	moveq	#0, %d0
	tst.l	%d4
	beq	p_end
	move.w	G_SHIFT(%a3), %d5
	moveq	#1, %d2
	lsl.l	%d5, %d2		/* 512-byte blocks per logical block */
	move.l	%d2, %d1
	subq.l	#1, %d1
	and.l	%d3, %d1		/* d1 = offset inside the logical block */
	bne.s	p_part
	cmp.l	%d2, %d4
	blo.s	p_part
	/* whole logical blocks straight to or from the caller's buffer */
	move.l	%d4, %d1
	lsr.l	%d5, %d1
	cmp.l	#MAXBLK, %d1
	bls.s	1f
	move.l	#MAXBLK, %d1
1:	move.l	%d3, %d0
	lsr.l	%d5, %d0
	move.l	%a5, %a0
	move.l	%d6, %d2
	bsr	xfer
	bne	p_err
	lsl.l	%d5, %d1		/* 512-byte blocks moved */
	add.l	%d1, %d3
	sub.l	%d1, %d4
	moveq	#9, %d0
	lsl.l	%d0, %d1
	add.l	%d1, %a5
	add.l	%d1, %d7
	bra.s	p_loop
	/* part of a logical block: through the bounce buffer (read, change, write back) */
p_part:	sub.l	%d1, %d2		/* 512-byte blocks left in this logical block */
	cmp.l	%d4, %d2
	bls.s	1f
	move.l	%d4, %d2
1:	movem.l	%d1-%d2, -(%sp)
	move.l	%d3, %d0
	lsr.l	%d5, %d0
	moveq	#1, %d1
	move.l	G_BOUNCE(%a3), %a0
	moveq	#0, %d2
	bsr	xfer
	movem.l	(%sp)+, %d1-%d2
	bne.s	p_err
	moveq	#9, %d0
	lsl.l	%d0, %d1
	move.l	G_BOUNCE(%a3), %a0
	add.l	%d1, %a0		/* the 512-byte blocks wanted in the bounce buffer */
	move.l	%a5, %a1
	tst.b	%d6
	beq.s	1f
	exg	%a0, %a1
1:	move.l	%d2, %d1
	lsl.l	#7, %d1			/* longs */
	bra.s	3f
2:	move.l	(%a0)+, (%a1)+
3:	dbra	%d1, 2b
	tst.b	%d6
	beq.s	4f
	movem.l	%d1-%d2, -(%sp)
	move.l	%d3, %d0
	lsr.l	%d5, %d0
	moveq	#1, %d1
	move.l	G_BOUNCE(%a3), %a0
	moveq	#1, %d2
	bsr	xfer
	movem.l	(%sp)+, %d1-%d2
	bne.s	p_err
4:	add.l	%d2, %d3
	sub.l	%d2, %d4
	moveq	#9, %d0
	lsl.l	%d0, %d2
	add.l	%d2, %a5
	add.l	%d2, %d7
	bra	p_loop
p_err:	moveq	#-36, %d0		/* ioErr */
p_end:	move.l	%d7, 40(%a4)		/* ioActCount */
	add.l	%d7, 16(%a2)		/* dCtlPosition */
	move.l	%a2, %a1
	movem.l	(%sp)+, %d3-%d7/%a0-%a5
	bra	finish

/* xfer: d0 = logical block, d1 = logical blocks, a0 = buffer, d2 = 1 write / 0 read; a3 = globals.
 * READ(10)/WRITE(10), up to 3 attempts; a CHECK CONDITION is cleared with REQUEST SENSE before the next.
 * Returns d0 = 0 (Z set) or -1; keeps every other register. */
xfer:	movem.l	%d1-%d7/%a0-%a2/%a4, -(%sp)
	move.l	%d0, %d3
	move.l	%d1, %d4
	move.l	%a0, %a4
	move.l	%d2, %d6
	moveq	#3, %d7
x_try:	lea	G_CDB(%a3), %a2
	move.w	#0x2800, (%a2)
	tst.b	%d6
	beq.s	1f
	move.w	#0x2A00, (%a2)
1:	move.l	%d3, 2(%a2)
	clr.b	6(%a2)
	move.b	%d4, 8(%a2)		/* transfer length by bytes: on the 68000 a word at an odd address */
	move.w	%d4, %d0		/* takes an address error (MC68000 User's Manual, "Address Error") */
	lsr.w	#8, %d0
	move.b	%d0, 7(%a2)
	clr.b	9(%a2)
	moveq	#2, %d0
	lsl.l	#8, %d0
	move.w	G_SHIFT(%a3), %d5
	lsl.l	%d5, %d0		/* logical block size */
	move.l	%a4, %a0
	move.l	%d4, %d2
	moveq	#8, %d5			/* SCSIRBlind */
	tst.w	G_POLLED(%a3)
	beq.s	2f
	moveq	#5, %d5			/* SCSIRead */
2:	add.w	%d6, %d5		/* write: SCSIWBlind 9, SCSIWrite 6 */
	moveq	#10, %d1
	bsr	run
	beq.s	x_ok
	bpl.s	3f
	tst.w	G_POLLED(%a3)		/* SCSI Manager error */
	bne.s	4f
	move.w	#1, G_POLLED(%a3)	/* the blind transfer failed: polled from now on */
	bra.s	x_try
3:	cmp.w	#2, %d0			/* CHECK CONDITION */
	bne.s	4f
	bsr	sense
4:	subq.w	#1, %d7
	bne.s	x_try
	moveq	#-1, %d0
x_ok:	movem.l	(%sp)+, %d1-%d7/%a0-%a2/%a4
	tst.l	%d0
	rts

/* sense: REQUEST SENSE, 18 bytes into G_BUF (clears a UNIT ATTENTION). */
sense:	movem.l	%d0-%d2/%d5/%a0/%a2, -(%sp)
	lea	scdb(%pc), %a2
	lea	G_BUF(%a3), %a0
	moveq	#18, %d0
	moveq	#1, %d2
	moveq	#5, %d5
	moveq	#6, %d1
	bsr	run
	movem.l	(%sp)+, %d0-%d2/%d5/%a0/%a2
	rts
scdb:	.byte	0x03, 0, 0, 0, 18, 0

/* run: the command at a2 (d1 bytes); data phase with selector d5 (0: none) on a0, d2 blocks of d0
 * bytes. Returns d0 = 0 GOOD, > 0 the status byte & $1E, -1 a SCSI Manager error; Z and N set. */
run:	movem.l	%d1-%d4/%d6/%a0-%a2, -(%sp)
	move.w	%d1, %d6		/* the traps keep d3-d7/a2-a6 only (Pascal convention) */
	lea	G_TIB(%a3), %a1
	move.w	#1, (%a1)+		/* scInc a0, d0 */
	move.l	%a0, (%a1)+
	cmp.w	#7, %d5
	bhs.s	5f
	/* polled (SCSIRead, SCSIWrite): one scInc of every byte. The polled transfer waits for each byte,
	 * and the Plus ROM's SCSI Manager ends an scLoop one byte short (MAME macplus: the second block of
	 * a READ(10) waits for a byte the target never sends). */
	mulu.w	%d2, %d0
	move.l	%d0, (%a1)+
	bra.s	6f
5:	move.l	%d0, (%a1)+
	move.w	#5, (%a1)+		/* scLoop -10, d2 */
	moveq	#-10, %d0
	move.l	%d0, (%a1)+
	move.l	%d2, (%a1)+
6:	move.w	#7, (%a1)+		/* scStop */
	clr.l	(%a1)+
	clr.l	(%a1)
	moveq	#40, %d3		/* SCSIGet again while the SCSI Manager is busy */
1:	clr.w	-(%sp)
	SCSI	1
	move.w	(%sp)+, %d0
	beq.s	2f
	subq.w	#1, %d3
	bne.s	1b
	bra.s	r_err
2:	clr.w	-(%sp)
	move.w	G_ID(%a3), -(%sp)
	SCSI	2			/* SCSISelect */
	move.w	(%sp)+, %d0
	bne.s	r_err
	clr.w	-(%sp)
	move.l	%a2, -(%sp)
	move.w	%d6, -(%sp)
	SCSI	3			/* SCSICmd */
	move.w	(%sp)+, %d4
	bne.s	3f
	tst.w	%d5
	beq.s	3f
	clr.w	-(%sp)
	pea	G_TIB(%a3)
	move.w	%d5, -(%sp)
	.short	0xA815			/* SCSIRead, SCSIWrite, SCSIRBlind or SCSIWBlind */
	move.w	(%sp)+, %d4
3:	clr.w	-(%sp)
	pea	G_STAT(%a3)
	pea	G_MSG(%a3)
	move.l	#600, -(%sp)		/* 10 s: CD-ROM drives spin up */
	SCSI	4			/* SCSIComplete */
	move.w	(%sp)+, %d0
	or.w	%d4, %d0
	bne.s	r_err
	moveq	#0x1E, %d0
	and.w	G_STAT(%a3), %d0
	bra.s	r_end
r_err:	moveq	#-1, %d0
r_end:	movem.l	(%sp)+, %d1-%d4/%d6/%a0-%a2
	tst.l	%d0
	rts

/* cmd_in: the command at a2 (d1 bytes), d0 bytes into G_BUF, polled; up to 3 attempts, each failure
 * followed by REQUEST SENSE. Z set when GOOD. */
cmd_in:	movem.l	%d1-%d2/%d5/%d7/%a0, -(%sp)
	move.l	%d0, %d7
	swap	%d7
	move.w	#3, %d7
1:	lea	G_BUF(%a3), %a0
	move.l	%d7, %d0
	clr.w	%d0
	swap	%d0
	moveq	#1, %d2
	moveq	#5, %d5
	bsr	run
	beq.s	2f
	bsr	sense
	subq.w	#1, %d7
	bne.s	1b
	moveq	#-1, %d0
2:	movem.l	(%sp)+, %d1-%d2/%d5/%d7/%a0
	tst.l	%d0
	rts

/* is_hfs: Z set when the map entry at a4 has pmSig 'PM' and pmParType (+48) "Apple_HFS"; d0 changed */
is_hfs:	movem.l	%a0-%a1, -(%sp)
	cmp.w	#0x504D, (%a4)
	bne.s	2f
	lea	48(%a4), %a0
	lea	hfs_t(%pc), %a1
	moveq	#9, %d0
1:	cmpm.b	(%a0)+, (%a1)+
	dbne	%d0, 1b
2:	movem.l	(%sp)+, %a0-%a1		/* MOVEM to registers keeps the condition codes */
	rts
hfs_t:	.ascii	"Apple_HFS"
	.byte	0
	.align	2

/* install: D5 = SCSI ID, A0 = the Apple_HFS partition map entry (the ROM's buffer). */
install:
	movem.l	%d1-%d7/%a0-%a6, -(%sp)
	move.l	%a0, %a4
	moveq	#7, %d6
	and.l	%d5, %d6
	cmp.w	#0x504D, (%a4)		/* pmSig 'PM' */
	bne	i_end
	move.l	#G_LEN, %d0
	.short	0xA71E			/* _NewPtr SYS CLEAR */
	move.l	%a0, %d0
	beq	i_end
	move.l	%a0, %a3
	move.w	%d6, G_ID(%a3)
	move.l	#0x00080100, G_DQE(%a3)	/* not write protected, disk in place (fixed), installed */
	/* the Plus ROM (version $0075, ROM header +8): polled transfers from the start. The Plus has no
	 * /DRQ handshake for blind transfers (Guide to the Macintosh Family Hardware, SCSI chapter), and in
	 * MAME's macplus a blind read of two blocks loses a byte at the block boundary without an error. */
	move.l	0x2AE, %a0		/* ROMBase */
	cmp.w	#0x0075, 8(%a0)
	bne.s	9f
	move.w	#1, G_POLLED(%a3)
9:
	/* INQUIRY, 5 bytes: peripheral device type 5 (CD-ROM) is write protected */
	lea	G_CDB(%a3), %a2
	move.l	#0x12000000, (%a2)
	move.w	#0x0500, 4(%a2)
	moveq	#6, %d1
	moveq	#5, %d0
	bsr	cmd_in
	bne.s	1f
	moveq	#0x1F, %d0
	and.b	G_BUF(%a3), %d0
	cmp.b	#5, %d0
	bne.s	1f
	st	G_DQE(%a3)
	/* READ CAPACITY(10): logical block size 512, 1024, 2048 or 4096; other values count as 2048 on a
	 * CD-ROM drive and 512 elsewhere (no capacity: the same) */
1:	move.l	#0x25000000, (%a2)
	clr.l	4(%a2)
	clr.w	8(%a2)
	moveq	#10, %d1
	moveq	#8, %d0
	bsr	cmd_in
	bne.s	3f
	move.l	G_BUF+4(%a3), %d0
	moveq	#0, %d1
2:	cmp.l	#512, %d0
	beq.s	4f
	lsr.l	#1, %d0
	addq.w	#1, %d1
	cmp.w	#4, %d1
	blo.s	2b
3:	moveq	#0, %d1
	tst.b	G_DQE(%a3)
	bpl.s	4f
	moveq	#2, %d1
4:	move.w	%d1, G_SHIFT(%a3)
	/* the Apple_HFS entry: the ROMs with partition map support pass it in A0 (SCSIBoot.a OpenIt); the
	 * Plus ROM passes its buffer of the map's first block, whatever its type. Any other entry: the map's
	 * blocks 1 to pmMapBlkCnt (+4) are read for the first Apple_HFS entry. */
	sub.l	%a5, %a5		/* the map block buffer, when one is taken */
	bsr	is_hfs
	beq.s	12f
	moveq	#2, %d0
	lsl.l	#8, %d0
	lsl.l	%d1, %d0
	.short	0xA51E			/* _NewPtr SYS */
	move.l	%a0, %d0
	beq	i_end
	move.l	%a0, %a5
	move.l	4(%a4), %d3		/* pmMapBlkCnt */
	moveq	#1, %d7
11:	move.l	%d7, %d0
	moveq	#1, %d1
	move.l	%a5, %a0
	moveq	#0, %d2
	bsr	xfer
	bne.s	13f
	move.l	%a5, %a4
	bsr	is_hfs
	beq.s	12f
	addq.l	#1, %d7
	cmp.l	%d3, %d7
	bls.s	11b
13:	move.l	%a5, %a0
	.short	0xA01F			/* _DisposPtr */
	bra	i_end
12:	move.w	G_SHIFT(%a3), %d1
	move.l	8(%a4), %d0		/* pmPyPartStart, logical blocks */
	lsl.l	%d1, %d0
	move.l	%d0, G_START(%a3)
	move.l	12(%a4), %d0		/* pmPartBlkCnt */
	lsl.l	%d1, %d0
	move.l	%d0, G_SIZE(%a3)
	move.l	%a5, %d2
	beq.s	14f
	move.l	%a5, %a0
	.short	0xA01F			/* _DisposPtr: d0 and a0 only (OS trap) */
	move.l	G_SIZE(%a3), %d0
14:	move.w	%d0, G_DQE+16(%a3)	/* dQDrvSz */
	swap	%d0
	move.w	%d0, G_DQE+18(%a3)	/* dQDrvSz2 */
	move.w	#1, G_DQE+8(%a3)	/* qType 1: 32-bit size */
	tst.w	%d1
	beq.s	5f
	moveq	#2, %d0
	lsl.l	#8, %d0
	lsl.l	%d1, %d0
	.short	0xA51E			/* _NewPtr SYS: the bounce buffer */
	move.l	%a0, G_BOUNCE(%a3)
	beq.s	i_end
5:	moveq	#32, %d7
	add.w	%d6, %d7		/* unit number */
	move.w	%d7, %d4
	not.w	%d4			/* refNum */
	move.w	%d4, %d0
	lea	drvr(%pc), %a0
	.short	0xA03D			/* _DrvrInstall */
	tst.w	%d0
	bne.s	i_end
	move.l	0x11C, %a0		/* UTableBase */
	lsl.w	#2, %d7
	move.l	0(%a0, %d7.w), %a0
	move.l	(%a0), %a1		/* DCE */
	lea	drvr(%pc), %a0
	move.l	%a0, (%a1)		/* dCtlDriver: a pointer (dRAMBased clear) */
	move.w	(%a0), 4(%a1)		/* dCtlFlags */
	bset	#5, 5(%a1)		/* dOpened */
	move.l	%a3, 20(%a1)		/* dCtlStorage */
	/* drive number: one above every number in the drive queue, at least 5 */
	moveq	#4, %d0
	move.l	0x30A, %a0		/* DrvQHdr.qHead */
6:	move.l	%a0, %d1
	beq.s	8f
	cmp.w	6(%a0), %d0
	bhs.s	7f
	move.w	6(%a0), %d0
7:	move.l	(%a0), %a0
	bra.s	6b
8:	addq.w	#1, %d0
	swap	%d0
	move.w	%d4, %d0
	lea	G_DQE+4(%a3), %a0
	.short	0xA04E			/* _AddDrive */
i_end:	movem.l	(%sp)+, %d1-%d7/%a0-%a6
	rts
