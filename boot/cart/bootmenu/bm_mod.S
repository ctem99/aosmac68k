/* aos31mac68k: assembly helpers of the Early Startup Control module (bootmenu.c) */
	.text

/* RawDoFmt PutChProc for bm_gcc.h sprintf: d0 = character, a3 = buffer pointer */
	.globl	bm_putch
bm_putch:
	move.b	%d0, (%a3)+
	rts
