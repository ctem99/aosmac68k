/* fdhw boot block (bench/fdhw/): loaded and entered by Kickstart's strap from DF0: (strap/boot.asm
 * SMBootBlocks: a1 = the IOStdReq of trackdisk.device unit 0, a6 = SysBase). Reads the test program
 * (blocks 2.., STAGE2_BLOCKS of them) into chip RAM and calls it as _start(io, mode); the program
 * never returns (it restarts the machine). mkadf.py writes the mode and the checksum at +4. */
	.equ	STAGE2_BLOCKS, 40
	.text
	.globl	bb
bb:	.ascii	"DOS"
	.byte	0
	.long	0			/* checksum (mkadf.py) */
	.long	880			/* root block */
	movem.l	%d2/%a2/%a6, -(%sp)
	move.l	%a1, %a2
	move.l	#STAGE2_BLOCKS * 512, %d0
	moveq	#3, %d1			/* MEMF_PUBLIC | MEMF_CHIP */
	jsr	-198(%a6)		/* AllocMem */
	tst.l	%d0
	beq.s	9f
	move.l	%d0, %d2
	move.w	#2, 28(%a2)		/* CMD_READ */
	move.l	#STAGE2_BLOCKS * 512, 36(%a2)
	move.l	%d2, 40(%a2)
	move.l	#1024, 44(%a2)
	move.l	%a2, %a1
	jsr	-456(%a6)		/* DoIO */
	tst.l	%d0
	bne.s	9f
	jsr	-636(%a6)		/* CacheClearU: the program was read by the CPU into memory */
	move.l	mode(%pc), -(%sp)	/* fdhw.c _start(io, mode) */
	move.l	%a2, -(%sp)
	move.l	%d2, %a0
	jsr	(%a0)
	addq.l	#8, %sp
9:	movem.l	(%sp)+, %d2/%a2/%a6
	moveq	#-1, %d0		/* not booted */
	rts
	.even
	.globl	mode
mode:	.long	1			/* 1 hardware test, 2 kept-image check (mkadf.py) */
