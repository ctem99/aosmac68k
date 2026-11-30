/* cd.device for CD32 programs on a SCSI CD-ROM drive: device skeleton (RomTag, RTF_AUTOINIT,
 * the six device vectors) around cdd.c. The commands are those of devices/cd.h (CD32 cd.device V40);
 * cdd.c carries them out in a device task through macscsi.device.
 * Layout: exec/libraries.i (struct Library), exec/resident.i (struct Resident), exec/io.i. */
	.equ	LN_TYPE, 8
	.equ	LN_NAME, 10
	.equ	LIB_FLAGS, 14
	.equ	LIB_VERSION, 20
	.equ	LIB_REVISION, 22
	.equ	LIB_IDSTRING, 24
	.equ	cd_SegList, 34
	.equ	cd_SIZEOF, 38
	.equ	VERSION, 40
	.equ	REVISION, 1

	.section .head, "ax"
	moveq	#-1, %d0		/* not an executable */
	rts
romtag:
	.word	0x4AFC
	.long	romtag
	.long	endcode
	.byte	0x80			/* RTF_AUTOINIT */
	.byte	VERSION
	.byte	3			/* NT_DEVICE */
	.byte	0
	.long	devname
	.long	idstring
	.long	inittable
	.globl	devname
devname:  .asciz "cd.device"
	.ascii	"$VER: "
idstring: .asciz "cd.device 40.1 (30.11.2026)\r\n"
	.even
inittable:
	.long	cd_SIZEOF
	.long	functable
	.long	0
	.long	initroutine
functable:
	.long	dev_open, dev_close, dev_expunge, dev_null, dev_beginio, dev_abortio
	.long	-1

initroutine:				/* d0 = base, a0 = segment list, a6 = exec */
	move.l	%d0, %a1
	move.b	#3, LN_TYPE(%a1)
	move.l	#devname, LN_NAME(%a1)
	move.b	#6, LIB_FLAGS(%a1)	/* LIBF_SUMUSED | LIBF_CHANGED */
	move.w	#VERSION, LIB_VERSION(%a1)
	move.w	#REVISION, LIB_REVISION(%a1)
	move.l	#idstring, LIB_IDSTRING(%a1)
	move.l	%a0, cd_SegList(%a1)
	rts

dev_open:				/* a6 device, a1 ioreq, d0 unit, d1 flags */
	movem.l	%d2-%d7/%a2-%a6, -(%sp)
	move.l	%d1, -(%sp)
	move.l	%d0, -(%sp)
	move.l	%a1, -(%sp)
	move.l	%a6, -(%sp)
	jsr	cd_open
	lea	16(%sp), %sp
	movem.l	(%sp)+, %d2-%d7/%a2-%a6
	rts
dev_close:				/* a6 device, a1 ioreq; the device stays loaded: returns 0 */
	movem.l	%d2-%d7/%a2-%a6, -(%sp)
	move.l	%a1, -(%sp)
	move.l	%a6, -(%sp)
	jsr	cd_close
	addq.l	#8, %sp
	movem.l	(%sp)+, %d2-%d7/%a2-%a6
	moveq	#0, %d0
	rts
dev_expunge:				/* the device task keeps running: never unloaded */
dev_null:
	moveq	#0, %d0
	rts
dev_beginio:				/* a6 device, a1 ioreq */
	movem.l	%d0-%d7/%a0-%a6, -(%sp)
	move.l	%a1, -(%sp)
	jsr	cd_beginio
	addq.l	#4, %sp
	movem.l	(%sp)+, %d0-%d7/%a0-%a6
	rts
dev_abortio:				/* a6 device, a1 ioreq; d0 = 0 when the request was found */
	movem.l	%d1-%d7/%a0-%a6, -(%sp)
	move.l	%a1, -(%sp)
	jsr	cd_abortio
	addq.l	#4, %sp
	movem.l	(%sp)+, %d1-%d7/%a0-%a6
	rts

/* u32 lvo_call(u32 base, s32 lvo, u32 *regs): regs = d0, d1, a0, a1, a2, a3 */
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

/* void int_call(u32 code, u32 data, u32 node): an interrupt-server style call (exec/interrupts.i:
 * a1 = is_Data, a5 = is_Code, a6 = SysBase); a2 = the CDXL node for CD_READXL */
	.globl	int_call
int_call:
	movem.l	%d2-%d7/%a2-%a6, -(%sp)
	move.l	48(%sp), %a5
	move.l	52(%sp), %a1
	move.l	56(%sp), %a2
	move.l	4.w, %a6
	jsr	(%a5)
	movem.l	(%sp)+, %d2-%d7/%a2-%a6
	rts

/* device task entry (AddTask initial PC): runs cd_task, which does not return */
	.globl	task_entry
task_entry:
	jsr	cd_task
	rts
