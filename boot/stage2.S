/* aos31mac68k stage 2 entry + takeover (position independent; loaded anywhere by stage 1).
 * Header layout is read by stage1.S (magic at +4) and filled by mkimage.py. */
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
hdr_hw_blk:	.long	0		/* +36 hardware test image: absolute LBA of its first block (0 = none) */
hdr_hw_len:	.long	0		/* +40 its bytes */
hdr_hw_off:	.long	0		/* +44 its load offset in the payload buffer */
hdr_hw_room:	.long	0		/* +48 bytes there for it (code, bss, stack) */
1:	move.l	%d0, -(%sp)		/* SCSI ID */
	pea	_start(%pc)		/* base */
	bsr.l	stage2_main
	addq.l	#8, %sp
2:	bra.s	2b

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

/* void takeover(struct handoff *h) - never returns.
 * handoff: +0 cart src, +4 cart len, +8 ks src, +12 ks len, +16 hwinfo src (256 bytes), +20 stack top,
 * +24 capability table and HWX src (512 bytes, caps.h, autocfg.h), +28 the Mac ROM's vector table (1 KB, 0).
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
	/* the Mac ROM's exception vectors ($0-$3FF) -> $F7FC00 (hwctx.h ROMVEC_ADDR): a Mac restart from
	 * AmigaOS (Early Startup Control, Full Check...) puts them back first */
	move.l	28(%a2), %a0
	move.l	#0x00F7FC00, %a1
	move.w	#255, %d1
8:	move.l	(%a0)+, (%a1)+
	dbra	%d1, 8b
	/* low memory: no stale ExecBase at 4 (exec would try a warm start) */
	move.l	#0x400, %a0
5:	clr.l	-(%a0)
	cmp.l	#0, %a0
	bne.s	5b
	jmp	0x00F800D2		/* exec ColdStart (coldstart.asm: must be $xx00D2) */
