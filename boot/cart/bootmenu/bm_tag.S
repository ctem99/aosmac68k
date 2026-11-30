/* aos31mac68k: RomTag of the Early Startup Control fork (bootmenu.c). Same name, version and priority
 * as Kickstart 3.1's bootmenu module (bootmenutag.asm: "bootmenu", RTF_COLDSTART, pri -50), whose
 * RomTag cart/devices/romdev.c disables in the RAM copy of Kickstart. */
	.text
	.globl	bm_romtag
bm_romtag:
	.word	0x4AFC			/* RTC_MATCHWORD */
	.long	bm_romtag
	.long	bm_romtag_end
	.byte	1			/* RTF_COLDSTART */
	.byte	40			/* version */
	.byte	0			/* NT_UNKNOWN */
	.byte	-50			/* priority, as the ROM's bootmenu */
	.long	bm_name
	.long	bm_idstring
	.long	bm_init
bm_romtag_end:
bm_name:	.asciz	"bootmenu"
#ifdef RELEASE
bm_idstring:	.asciz	"bootmenu 40.6 (30.11.2026)\r\n"
#else
bm_idstring:	.asciz	"bootmenu 40.6 (30.11.2026) aos31mac68k\r\n"
#endif
	.even
bm_init:
	movem.l	%d2-%d7/%a2-%a6, -(%sp)
	jsr	BootMenuInit
	movem.l	(%sp)+, %d2-%d7/%a2-%a6
	rts

/* RawDoFmt PutChProc for bm_gcc.h sprintf: d0 = character, a3 = buffer pointer */
	.globl	bm_putch
bm_putch:
	move.b	%d0, (%a3)+
	rts
