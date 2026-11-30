/* RomTags and register glue of trackdisk.device (cart/floppy/trackdisk.c). exec finds the RomTags by
 * scanning the cartridge like ROM; Kickstart's trackdisk.device is disabled by romdev_patch().
 * Sources: exec/resident.h; exec device vectors Open, Close, Expunge, Null, BeginIO, AbortIO
 * (a6 device, a1 IORequest, d0 unit, d1 flags). The C functions keep d2-d7/a2-a6. */

	.text
	.even
tdtag:
	.word	0x4AFC
	.long	tdtag
	.long	tdtag_end
	.byte	1, 40, 3, 20		/* RTF_COLDSTART, version, NT_DEVICE, Kickstart's priority */
	.long	td_name, td_id, tdtag_init
tdtag_end:
tdtag_init:
	movem.l	%d2-%d7/%a2-%a6, -(%sp)
	jsr	td_init
	movem.l	(%sp)+, %d2-%d7/%a2-%a6
	rts

	.even
tdltag:
	.word	0x4AFC
	.long	tdltag
	.long	tdltag_end
	.byte	1, 40, 0, 5		/* after macscsi.device (10), before romboot (-40) mounts DFn: */
	.long	tdl_name, tdl_name, tdltag_init
tdltag_end:
tdltag_init:
	movem.l	%d2-%d7/%a2-%a6, -(%sp)
	jsr	tdl_init
	movem.l	(%sp)+, %d2-%d7/%a2-%a6
	moveq	#0, %d0
	rts

	.globl	td_vectors
	.even
td_vectors:
	.long	td_open_s, td_close_s, td_zero, td_zero, td_begin_s, td_abort_s, -1
td_open_s:
	move.l	%d1, -(%sp)
	move.l	%d0, -(%sp)
	move.l	%a1, -(%sp)
	move.l	%a6, -(%sp)
	jsr	td_open
	lea	16(%sp), %sp
	rts
td_close_s:
	move.l	%a1, -(%sp)
	move.l	%a6, -(%sp)
	jsr	td_close
	addq.l	#8, %sp
td_zero:
	moveq	#0, %d0
	rts
td_begin_s:
	move.l	%a1, -(%sp)
	move.l	%a6, -(%sp)
	jsr	td_begin
	addq.l	#8, %sp
	rts
td_abort_s:
	move.l	%a1, -(%sp)
	move.l	%a6, -(%sp)
	jsr	td_abort
	addq.l	#8, %sp
	moveq	#0, %d0
	rts

	.globl	td_name, td_id
td_name: .asciz "trackdisk.device"
td_id:   .asciz "trackdisk.device 40.2 (30.11.2026) disk images in RAM\r\n"
tdl_name: .asciz "trackdisk images"
	.even
