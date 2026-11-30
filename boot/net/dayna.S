/* daynaport.device: SANA-II driver for the DaynaPORT SCSI/Link (BlueSCSI v2 Wi-Fi) on macscsi.device.
 * Device skeleton (gas syntax) as p96/card.S: RomTag RTF_AUTOINIT (exec/resident.h), init table
 * (exec InitResident/MakeLibrary), vectors Open/Close/Expunge/Null/BeginIO/AbortIO (exec/devices.h).
 * Register arguments (exec autodocs): Open a1 = IORequest, d0 = unit, d1 = flags; Close/BeginIO/AbortIO
 * a1 = IORequest; a6 = device base. The C side (dayna.c) gets them on the stack. */
	.equ	VERSION, 1
	.equ	REVISION, 0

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
	.globl	devname, idstring
devname:  .asciz "daynaport.device"
	.ascii	"$VER: "
idstring: .asciz "daynaport.device 1.0 (30.11.2026) DaynaPORT SCSI/Link on macscsi.device\r\n"
	.even
inittable:
	.long	64			/* struct Library (34) + spare */
	.long	functable
	.long	0
	.long	initroutine
functable:
	.long	dev_open, dev_close, dev_expunge, dev_null, dev_beginio, dev_abortio
	.long	-1

initroutine:				/* d0 = base, a0 = seglist, a6 = exec */
	move.l	%a0, -(%sp)
	move.l	%d0, -(%sp)
	jbsr	c_init
	addq.l	#8, %sp
	rts
dev_open:
	move.l	%d1, -(%sp)
	move.l	%d0, -(%sp)
	move.l	%a1, -(%sp)
	move.l	%a6, -(%sp)
	jbsr	c_open
	lea	16(%sp), %sp
	rts
dev_close:
	move.l	%a1, -(%sp)
	move.l	%a6, -(%sp)
	jbsr	c_close
	addq.l	#8, %sp
	rts
dev_expunge:
	move.l	%a6, -(%sp)
	jbsr	c_expunge
	addq.l	#4, %sp
	rts
dev_null:
	moveq	#0, %d0
	rts
dev_beginio:
	move.l	%a1, -(%sp)
	move.l	%a6, -(%sp)
	jbsr	c_beginio
	addq.l	#8, %sp
	rts
dev_abortio:
	move.l	%a1, -(%sp)
	move.l	%a6, -(%sp)
	jbsr	c_abortio
	addq.l	#8, %sp
	rts

	.text
/* unit task: tc_UserData (exec/tasks.i, +88) = struct unit; returning ends the task (default finalPC) */
	.globl	task_entry
task_entry:
	move.l	4.w, %a6
	move.l	276(%a6), %a0		/* ExecBase ThisTask */
	move.l	88(%a0), -(%sp)
	jbsr	c_task
	addq.l	#4, %sp
	rts

/* u32 bmcall(fn, to, from, n): SANA-II buffer management hook, a0 = to, a1 = from, d0 = n -> d0 BOOL */
	.globl	bmcall
bmcall:
	movem.l	%d2-%d7/%a2-%a6, -(%sp)
	move.l	48(%sp), %a2
	move.l	52(%sp), %a0
	move.l	56(%sp), %a1
	move.l	60(%sp), %d0
	jsr	(%a2)
	movem.l	(%sp)+, %d2-%d7/%a2-%a6
	rts
