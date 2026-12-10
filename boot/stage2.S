/* aosmac68k stage 2 entry + takeover (position independent; loaded anywhere by stage 1).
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
hdr_hw_blk:	.long	0		/* +44 hardware test image: absolute LBA of its first block (0 = none) */
hdr_hw_len:	.long	0		/* +48 its bytes */
hdr_hw_off:	.long	0		/* +52 its load offset in the payload buffer */
hdr_hw_room:	.long	0		/* +56 bytes there for it (code, bss) */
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
	.globl	cache_push
cache_push:	/* void cache_push(void): both caches written back and invalidated (code was written as data) */
	cpusha	%bc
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

#include "mactrap.inc"

/* void takeover(u32 *handoff) - never returns. All addresses physical (stage2_main checked that the
 * payload buffer is identity mapped). handoff: +0 cartridge image, +4 its length, +8 Kickstart image,
 * +12 its length, +16 handoff page image (4 KB), +20 stack top, +24 block address, +28 boot tables
 * image (16 KB), +32 distance to move the payload buffer by (0: stays), +36 payload buffer, +40 its
 * length, +44 boot tables' root (memmap.h), +48 the Mac ROM's exception vectors (1 KB, physical), +52 where the extension
 * ROM image goes (512 KB after Kickstart's in the payload; 0: none). */
	.equ	BLK_TAB,   0x53000		/* memmap.h MM_BOOT_TAB - MM_BLOCK */
	.equ	BLK_HAND,  0x7F000		/* MM_HANDOFF - MM_BLOCK */
	.equ	BLK_STUB,  0x7FF00		/* MM_STUB - MM_BLOCK */
	.equ	BLK_KS,    0x80000		/* MM_KS - MM_BLOCK */
	.equ	BLK_ROMVEC, 0x4DC00		/* MM_ROMVEC - MM_BLOCK */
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
	move.l	32(%a2), %d7		/* the payload buffer overlaps the block: copy it clear of both */
	beq.s	2f
	move.l	36(%a2), %a0
	lea	(%a0, %d7.l), %a1
	move.l	40(%a2), %d1
1:	move.l	(%a0)+, (%a1)+
	subq.l	#4, %d1
	bgt.s	1b
	add.l	%d7, %a2
	lea	2f(%pc), %a0
	jmp	(%a0, %d7.l)		/* on in the copy */
2:	move.l	20(%a2), %sp
	add.l	%d7, %sp
	move.l	24(%a2), %a3		/* the block: zeroed, then filled */
	move.l	%a3, %a0
	move.l	#0x00100000 / 4, %d1
	moveq	#0, %d0
3:	move.l	%d0, (%a0)+
	subq.l	#1, %d1
	bne.s	3b
	move.l	0(%a2), %a0		/* cartridge -> block + 0 */
	add.l	%d7, %a0
	move.l	%a3, %a1
	move.l	4(%a2), %d1
4:	move.l	(%a0)+, (%a1)+
	subq.l	#4, %d1
	bgt.s	4b
	move.l	8(%a2), %a0		/* Kickstart -> block + $80000 */
	add.l	%d7, %a0
	lea	BLK_KS(%a3), %a1
	move.l	12(%a2), %d1
5:	move.l	(%a0)+, (%a1)+
	subq.l	#4, %d1
	bgt.s	5b
	move.l	52(%a2), %d1		/* the extension ROM image (after Kickstart in the payload) -> its RAM, if any */
	beq.s	51f
	move.l	%d1, %a1
	move.l	8(%a2), %a0
	add.l	%d7, %a0
	add.l	#0x80000, %a0
	move.l	#0x80000, %d1
50:	move.l	(%a0)+, (%a1)+
	subq.l	#4, %d1
	bgt.s	50b
51:	move.l	28(%a2), %a0		/* boot tables -> block + $53000 */
	add.l	%d7, %a0
	lea	BLK_TAB(%a3), %a1
	move.w	#0x4000 / 4 - 1, %d1
6:	move.l	(%a0)+, (%a1)+
	dbra	%d1, 6b
	move.l	16(%a2), %a0		/* handoff page -> block + $7F000 */
	add.l	%d7, %a0
	lea	BLK_HAND(%a3), %a1
	move.w	#0x1000 / 4 - 1, %d1
7:	move.l	(%a0)+, (%a1)+
	dbra	%d1, 7b
	/* the Mac ROM's exception vectors -> block + $4DC00 (memmap.h MM_ROMVEC): a Mac restart from
	 * AmigaOS (Early Startup Control, Full Check...) puts them back at $0 first */
	move.l	48(%a2), %a0
	lea	BLK_ROMVEC(%a3), %a1
	move.w	#255, %d1
7:	move.l	(%a0)+, (%a1)+
	dbra	%d1, 7b
	lea	mmu_switch(%pc), %a0	/* the switch -> block + $7FF00 */
	lea	BLK_STUB(%a3), %a1
	move.w	#(mmu_switch_end - mmu_switch) / 2 - 1, %d1
8:	move.w	(%a0)+, (%a1)+
	dbra	%d1, 8b
	move.l	44(%a2), %d2
	move.l	#0x403FC040, %d3	/* memmap.h MM_TT0, MM_TT1 */
	move.l	#0x807FC040, %d4
	move.l	#0x8000, %d5		/* TC: E, 4 KB pages */
	lea	BLK_STUB(%a3), %a0
	jmp	(%a0)

/* Runs from the handoff page at its physical address; the boot tables map that page at the same
 * logical address too (memmap.h alias), so the instructions after TC go on there (M68040 UM 3.1:
 * enabling translation from code whose logical and physical addresses agree). d2 root table,
 * d3/d4 TT registers, d5 TC. */
mmu_switch:
	movec	%d2, %urp
	movec	%d2, %srp
	movec	%d3, %itt0
	movec	%d3, %dtt0
	movec	%d4, %itt1
	movec	%d4, %dtt1
	pflusha
	movec	%d5, %tc
	pflusha
	nop
	move.l	#0x400, %a0		/* low memory: no stale ExecBase at 4 (exec would try a warm start) */
9:	clr.l	-(%a0)
	cmp.l	#0, %a0
	bne.s	9b
	jmp	0x00F800D2		/* exec ColdStart (coldstart.asm: must be $xx00D2) */
mmu_switch_end:
