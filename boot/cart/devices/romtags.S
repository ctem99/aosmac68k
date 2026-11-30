/* aos31mac68k: RomTags and register glue of the Mac-native Kickstart module replacements
 * (cart/devices/). exec finds these RomTags by scanning the cartridge like ROM; the Kickstart module
 * of the same name is disabled by romdev_patch() (romdev.c).
 * Sources: exec/resident.h; exec Supervisor() LVO -30 (a5 = routine, d0-d7/a0-a4 pass through, RTE). */

	.text
	.even
bctag:
	.word	0x4AFC
	.long	bctag
	.long	bctag_end
	.byte	1		/* RTF_COLDSTART */
	.byte	40
	.byte	8		/* NT_RESOURCE */
	.byte	70		/* same priority as the Kickstart module */
	.long	bc_name
	.long	bc_id
	.long	bc_rtinit
bctag_end:
	.globl	bc_name, bc_id
bc_name: .asciz "battclock.resource"
bc_id:   .asciz "battclock.resource 40.1 (30.11.2026)\r\n"
	.even
bc_rtinit:
	movem.l	%d2-%d7/%a2-%a6, -(%sp)
	jsr	battclock_init
	movem.l	(%sp)+, %d2-%d7/%a2-%a6
	rts

/* battclock.resource vectors (MakeLibrary, -1 terminated): Reset -6, Read -12, Write -18.
 * The C functions keep d2-d7/a2-a6. */
	.globl	bc_vectors
	.even
bc_vectors:
	.long	bc_reset, bc_read, bc_write, -1
bc_reset:
	jmp	battclock_reset
bc_read:
	jmp	battclock_read
bc_write:			/* d0 = seconds since 1 Jan 1978 */
	move.l	%d0, -(%sp)
	jsr	battclock_write
	addq.l	#4, %sp
	rts

/* u32 rtc_super(u32 (*fn)(u32), u32 arg): run fn(arg) in supervisor mode with all interrupts masked
 * (IPL 7); the RTE of Supervisor() restores the caller's SR. */
	.globl	rtc_super
rtc_super:
	movem.l	%a5-%a6, -(%sp)
	move.l	12(%sp), %a0
	move.l	16(%sp), %d0
	move.l	4.w, %a6
	lea	rtc_super_sv(%pc), %a5
	jsr	-30(%a6)
	movem.l	(%sp)+, %a5-%a6
	rts
rtc_super_sv:
	ori.w	#0x0700, %sr
	move.l	%d0, -(%sp)
	jsr	(%a0)
	addq.l	#4, %sp
	rte

/* ---- devices: RomTags, MakeLibrary vectors (Open, Close, Expunge, Null, BeginIO, AbortIO) and the
 * register glue to the C functions p_open(base, ioreq, unit, flags), p_close(base, ioreq),
 * p_begin(base, ioreq), p_abort(base, ioreq). The C functions keep d2-d7/a2-a6. ---- */
.macro ROMTAG tag, type, pri, name, id, init
	.even
\tag:
	.word	0x4AFC
	.long	\tag
	.long	\tag\()_end
	.byte	1, 40, \type, \pri		/* RTF_COLDSTART */
	.long	\name, \id, \tag\()_init
\tag\()_end:
\tag\()_init:
	movem.l	%d2-%d7/%a2-%a6, -(%sp)
	jsr	\init
	movem.l	(%sp)+, %d2-%d7/%a2-%a6
	rts
.endm

.macro DEVVEC p
	.globl	\p\()_vectors
	.even
\p\()_vectors:
	.long	\p\()_open_s, \p\()_close_s, dev_zero, dev_zero, \p\()_begin_s, \p\()_abort_s, -1
\p\()_open_s:			/* a6 device, a1 ioreq, d0 unit, d1 flags */
	move.l	%d1, -(%sp)
	move.l	%d0, -(%sp)
	move.l	%a1, -(%sp)
	move.l	%a6, -(%sp)
	jsr	\p\()_open
	lea	16(%sp), %sp
	rts
\p\()_close_s:
	move.l	%a1, -(%sp)
	move.l	%a6, -(%sp)
	jsr	\p\()_close
	addq.l	#8, %sp
	rts
\p\()_begin_s:
	move.l	%a1, -(%sp)
	move.l	%a6, -(%sp)
	jsr	\p\()_begin
	addq.l	#8, %sp
	rts
\p\()_abort_s:
	move.l	%a1, -(%sp)
	move.l	%a6, -(%sp)
	jsr	\p\()_abort
	addq.l	#8, %sp
	rts
.endm

dev_zero:
	moveq	#0, %d0
	rts

	ROMTAG	audtag, 3, 30, aud_name, aud_id, macaudio_init
	ROMTAG	sertag, 3, 29, ser_name, ser_id, macser_init
	ROMTAG	partag, 3, 28, par_name, par_id, macpar_init
	DEVVEC	macaudio
	DEVVEC	macser
	DEVVEC	macpar
	.globl	aud_name, aud_id, ser_name, ser_id, par_name, par_id
aud_name: .asciz "audio.device"
aud_id:   .asciz "audio.device 40.1 (30.11.2026) native, Mac sound chip\r\n"
ser_name: .asciz "serial.device"
ser_id:   .asciz "serial.device 40.1 (30.11.2026) Mac SCC modem and printer port\r\n"
par_name: .asciz "parallel.device"
par_id:   .asciz "parallel.device 40.1 (30.11.2026) no hardware\r\n"
#ifdef DEV_SNDTEST
	ROMTAG	sndtag, 0, -55, snd_name, snd_name, dev_sndtest
snd_name: .asciz "devices.sndtest"
	.even
#endif
#ifdef DEV_SELFTEST
	ROMTAG	sttag, 0, -55, st_name, st_name, dev_selftest
st_name:  .asciz "devices.selftest"
#endif
	.even
