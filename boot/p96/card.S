/* Mac.card: Picasso96 board driver for the aosmac68k Mac framebuffer (gas syntax).
 * Library skeleton after P96CardDevelop HardWare/PiccoloSD64.card.asm: RomTag, RTF_AUTOINIT, the two
 * extra vectors FindCard (-30) / InitCard (-36). BoardInfo callbacks get register arguments
 * (a0 = BoardInfo, ...; P96_Driver_Development): the trivial ones are written here and keep every
 * register, the others are stubs around card.c that keep d1/a0/a1.
 * Offsets: struct Library (exec/libraries.i), BoardInfo/ModeInfo (card.h, from boardinfo.h/settings.h). */
	.equ	LN_TYPE, 8
	.equ	LN_NAME, 10
	.equ	LIB_FLAGS, 14
	.equ	LIB_VERSION, 20
	.equ	LIB_REVISION, 22
	.equ	LIB_IDSTRING, 24
	.equ	LIB_OPENCNT, 32
	.equ	card_SegList, 44
	.equ	card_Name, 48
	.equ	card_SIZEOF, 52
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
	.byte	9			/* NT_LIBRARY */
	.byte	0
	.long	libname
	.long	idstring
	.long	inittable
libname:  .asciz "Mac.card"
cardname: .asciz "Mac"
	.byte	0
	.ascii	"$VER: "
idstring: .asciz "Mac.card 1.0 (30.11.2026)\r\n"
	.even
inittable:
	.long	card_SIZEOF
	.long	functable
	.long	0			/* no InitStruct table: initroutine fills the base */
	.long	initroutine
functable:
	.long	lib_open, lib_close, lib_null, lib_null
	.long	FindCard, InitCard
	.long	-1

initroutine:				/* d0 = base, a0 = seglist, a6 = exec */
	move.l	%d0, %a1
	move.b	#9, LN_TYPE(%a1)
	move.l	#libname, LN_NAME(%a1)
	move.b	#6, LIB_FLAGS(%a1)	/* LIBF_SUMUSED | LIBF_CHANGED */
	move.w	#VERSION, LIB_VERSION(%a1)
	move.w	#REVISION, LIB_REVISION(%a1)
	move.l	#idstring, LIB_IDSTRING(%a1)
	move.l	%a0, card_SegList(%a1)
	move.l	#cardname, card_Name(%a1)
	rts
lib_open:
	addq.w	#1, LIB_OPENCNT(%a6)
	move.l	%a6, %d0
	rts
lib_close:
	subq.w	#1, LIB_OPENCNT(%a6)
lib_null:				/* Expunge too: the card stays loaded */
	moveq	#0, %d0
	rts

FindCard:				/* a0 = BoardInfo */
	move.l	%a0, -(%sp)
	jbsr	find_card
	addq.l	#4, %sp
	rts
InitCard:				/* a0 = BoardInfo, a1 = ToolTypes */
	move.l	%a0, -(%sp)
	jbsr	init_card
	addq.l	#4, %sp
	rts

/* ---- BoardInfo callbacks ---- */
	.globl	cb_SetSwitch, cb_SetColorArray, cb_SetGC, cb_SetPanning, cb_CalcBPR, cb_CalcMem
	.globl	cb_GetCompat, cb_ResolvePC, cb_GetPC, cb_nop, cb_zero
cb_SetSwitch:				/* a0 bi, d0.w state -> d0.w old state */
	movem.l	%d1/%a0-%a1, -(%sp)
	ext.l	%d0
	move.l	%d0, -(%sp)
	move.l	%a0, -(%sp)
	jbsr	set_switch
	addq.l	#8, %sp
	movem.l	(%sp)+, %d1/%a0-%a1
	rts
cb_SetColorArray:			/* a0 bi, d0.w start, d1.w count */
	movem.l	%d0-%d1/%a0-%a1, -(%sp)
	and.l	#0xffff, %d1
	and.l	#0xffff, %d0
	move.l	%d1, -(%sp)
	move.l	%d0, -(%sp)
	move.l	%a0, -(%sp)
	jbsr	set_color_array
	lea	12(%sp), %sp
	movem.l	(%sp)+, %d0-%d1/%a0-%a1
	rts
cb_SetGC:				/* a0 bi, a1 ModeInfo, d0 border */
	move.l	%a1, BI_ModeInfo(%a0)
	move.w	%d0, BI_Border(%a0)
	rts
cb_SetPanning:				/* a0 bi, a1 memory, d0 width, d1 xoff, d2 yoff, d7 format */
	move.w	%d1, BI_XOffset(%a0)
	move.w	%d2, BI_YOffset(%a0)
	movem.l	%d0-%d2/%a0-%a1, -(%sp)
	and.l	#0xffff, %d2
	and.l	#0xffff, %d1
	move.l	%d2, -(%sp)
	move.l	%d1, -(%sp)
	move.l	%a1, -(%sp)
	move.l	%a0, -(%sp)
	jbsr	set_panning
	lea	16(%sp), %sp
	movem.l	(%sp)+, %d0-%d2/%a0-%a1
	rts
cb_CalcBPR:				/* a0 bi, d0.w width, d7 format -> d0.w bytes per row */
	movem.l	%d1/%a0-%a1, -(%sp)
	and.l	#0xffff, %d0
	move.l	%d7, -(%sp)
	move.l	%d0, -(%sp)
	jbsr	calc_bpr
	addq.l	#8, %sp
	movem.l	(%sp)+, %d1/%a0-%a1
	rts
/* The drawing entries: card.c gets the caller's registers d0-d7/a0-a6 as one block and returns -1 for a
 * case it leaves to rtg.library's routine, which then runs with the registers unchanged. All registers
 * are kept. */
	.globl	cb_FillRect, cb_InvertRect, cb_BlitRect, cb_BlitTemplate, cb_BlitPattern
	.globl	cb_BlitPlanar2Chunky, cb_BlitPlanar2Direct
	.macro	DRAW name, func, dflt
\name:
	movem.l	%d0-%d7/%a0-%a6, -(%sp)
	move.l	%sp, -(%sp)
	jbsr	\func
	addq.l	#4, %sp
	tst.l	%d0
	movem.l	(%sp)+, %d0-%d7/%a0-%a6	/* movem keeps the condition codes */
	bmi.s	1f
	rts
1:	move.l	\dflt(%a0), -(%sp)
	rts
	.endm
	DRAW	cb_FillRect, fill_rect, BI_FillRectDefault
	DRAW	cb_BlitRect, blit_rect, BI_BlitRectDefault
	DRAW	cb_BlitPlanar2Chunky, blit_p2c, BI_BlitPlanar2ChunkyDefault
	DRAW	cb_InvertRect, invert_rect, BI_InvertRectDefault
	DRAW	cb_BlitTemplate, blit_template, BI_BlitTemplateDefault
	DRAW	cb_BlitPattern, blit_pattern, BI_BlitPatternDefault
	DRAW	cb_BlitPlanar2Direct, blit_p2d, BI_BlitPlanar2DirectDefault
/* rtg.library's masked copies, hunk 1 + $ED1A and + $EEA8 (card.c patch_mask_copy): card.c gets the
 * caller's registers as one block and returns -1 for a case it leaves to rtg.library's routine, which
 * then runs with the registers unchanged through its trampoline (mc_tramp). All registers are kept. */
	.globl	cb_MaskCopy8, cb_MaskCopyD
	.macro	MASKC name, func, tramp
\name:
	movem.l	%d0-%d7/%a0-%a6, -(%sp)
	move.l	%sp, -(%sp)
	jbsr	\func
	addq.l	#4, %sp
	tst.l	%d0
	movem.l	(%sp)+, %d0-%d7/%a0-%a6	/* movem keeps the condition codes */
	bmi.s	1f
	rts
1:	move.l	\tramp, -(%sp)
	rts
	.endm
	MASKC	cb_MaskCopy8, mask_copy8, mc_tramp
	MASKC	cb_MaskCopyD, mask_copyd, mc_tramp+4
/* rtg.library's MoveSprite patch, hunk 4 + $401C (card.c patch_ps): a JMP to here at the start of the soft
 * sprite steps, A7 at its frame. card.c ps_move gets the registers as one block and the frame above them;
 * the routine goes on at + $4106 (ps_back) with every register as it came. */
	.globl	cb_PsMove
cb_PsMove:
	movem.l	%d0-%d7/%a0-%a6, -(%sp)
	move.l	%sp, -(%sp)
	jbsr	ps_move
	addq.l	#4, %sp
	movem.l	(%sp)+, %d0-%d7/%a0-%a6
	move.l	ps_back, -(%sp)
	rts
/* void ps_copy(u8 *d, s32 dbpr, const u8 *s, s32 sbpr, u32 n, s32 h) (card.c ps_move): h rows of n bytes,
 * n up to 259; each row as up to 3 bytes to the first longword boundary of the first row's d, longwords,
 * up to 3 bytes, through jumps into the unrolled moves (entry points worked out once for all rows) */
	.globl	ps_copy
ps_copy:
	movem.l	%d2-%d4/%a2-%a4, -(%sp)
	move.l	28(%sp), %a1
	move.l	32(%sp), %d2
	move.l	36(%sp), %a0
	move.l	40(%sp), %d3
	move.l	44(%sp), %d0
	move.l	48(%sp), %d4
	subq.l	#1, %d4
	bmi.w	9f
	sub.l	%d0, %d2		/* strides from the end of a row */
	sub.l	%d0, %d3
	move.l	%a1, %d1
	neg.l	%d1
	and.l	#3, %d1			/* bytes to the longword boundary */
	cmp.l	%d0, %d1
	bls.s	1f
	move.l	%d0, %d1
1:	sub.l	%d1, %d0
	add.l	%d1, %d1		/* 2 bytes a MOVE */
	lea	3f(%pc), %a2
	sub.l	%d1, %a2
	move.l	%d0, %d1
	lsr.l	#2, %d1
	add.l	%d1, %d1
	lea	4f(%pc), %a3
	sub.l	%d1, %a3
	and.l	#3, %d0
	add.l	%d0, %d0
	lea	5f(%pc), %a4
	sub.l	%d0, %a4
2:	jmp	(%a2)
	move.b	(%a0)+, (%a1)+
	move.b	(%a0)+, (%a1)+
	move.b	(%a0)+, (%a1)+
3:	jmp	(%a3)
	.rept	64
	move.l	(%a0)+, (%a1)+
	.endr
4:	jmp	(%a4)
	move.b	(%a0)+, (%a1)+
	move.b	(%a0)+, (%a1)+
	move.b	(%a0)+, (%a1)+
5:	add.l	%d3, %a0
	add.l	%d2, %a1
	dbra	%d4, 2b
9:	movem.l	(%sp)+, %d2-%d4/%a2-%a4
	rts
	.globl	call_regs
call_regs:				/* u32 call_regs(void *fn, struct regs *r): fn with the registers of r, its d0 */
	movem.l	%d2-%d7/%a2-%a6, -(%sp)
	move.l	48(%sp), %d0
	move.l	52(%sp), %a1
	pea	1f(%pc)
	move.l	%d0, -(%sp)
	movem.l	(%a1), %d0-%d7/%a0-%a6
	rts				/* into fn, which returns to 1: */
1:	movem.l	(%sp)+, %d2-%d7/%a2-%a6
	rts

/* AllocCardMem (a0 bi, d0 size, d1 force, d2 system, d3 bytes per row, a1 ModeInfo, d7 format -> d0
 * memory): rtg.library's allocator with the size rounded up to 32 bytes, so every chunk of the board
 * memory starts on a 32-byte step from the frame buffer base, the unit of the DAFB video base
 * (card.c dafb_base). rtg.library asks for BytesPerRow * Height + 1 bytes for a screen and places chunks
 * in 16-byte steps; boardinfo.h BIB_NEEDSALIGNMENT names the overloaded allocator as the way for
 * alignment. Installed by init_card with the video RAM alone. */
	.globl	cb_AllocCardMem, acm_orig
cb_AllocCardMem:
	add.l	#31, %d0
	and.l	#-32, %d0
	move.l	acm_orig, -(%sp)
	rts
	.even
acm_orig:	.long	0
cb_CalcMem:				/* a0 bi, a1 memory -> d0 */
	move.l	%a1, %d0
	rts
cb_GetCompat:				/* -> d0 mask: the board's one format (card.c card_formats) */
	move.l	card_formats, %d0
	rts
cb_ResolvePC:				/* a0 bi, a1 ModeInfo, d0 clock -> d0 index */
	move.b	#98, MI_Numerator(%a1)
	move.b	#14, MI_Denominator(%a1)
	move.l	card_pclk, MI_PixelClock(%a1)
	moveq	#0, %d0
	rts
cb_GetPC:				/* -> d0 Hz: the dot clock of the Mac's mode (card.c mac_timing) */
	move.l	card_pclk, %d0
	rts
cb_zero:
	moveq	#0, %d0
cb_nop:
	rts

/* graphics AllocBitMap (LVO -918) wrapper, put on top of rtg.library's patch by card.c abm_install().
 * The V40 picture.datatype of Workbench 3.1 (also ClassicWB's 40.x) remaps a picture with fewer
 * planes than the screen into AllocBitMap(w, h, screen depth, BMF_CLEAR, &screen->BitMap) and then
 * writes bitplanes into it by hand. On a P96 screen that friend makes rtg.library return a chunky
 * bitmap (Planes[3..7] = NULL), so the planar writes land at 0..$9600: ExecBase pointer, vectors,
 * and the next interrupt jumps through garbage. Picasso96's guide says the V40 datatype "is not
 * usable with chunky screens". For exactly that call (the caller's code before the return address
 * is the datatype's "lea 184(a5),a0 ... moveq #1,d3; jsr -918(a6)") the friend is dropped, so the
 * datatype gets the standard planar bitmap it writes to; rtg.library converts it when it is blitted
 * to the screen. Every other caller goes straight to the previous function.
 * In: d0 width, d1 height, d2 depth, d3 flags, a0 friend, a6 GfxBase; a1 is scratch.
 * abm_hits counts the redirected calls (for a look with a debugger or monitor). */
	.globl	abm_wrap, abm_orig, abm_hits
abm_wrap:
	cmpa.w	#0, %a0
	beq.s	9f
	move.l	(%sp), %a1
	cmp.l	#0x4EAEFC6A, -4(%a1)	/* jsr -918(a6) */
	bne.s	9f
	cmp.l	#0x00347601, -8(%a1)	/* move.l 52(a4),a6; moveq #1,d3 */
	bne.s	9f
	cmp.l	#0x24062C6C, -12(%a1)	/* move.l d6,d2 */
	bne.s	9f
	cmp.l	#0x322A0006, -16(%a1)	/* move.w 6(a2),d1 */
	bne.s	9f
	cmp.l	#0x00047200, -20(%a1)	/* move.w 4(a2),d0; moveq #0,d1 */
	bne.s	9f
	cmp.l	#0x7000302A, -24(%a1)	/* moveq #0,d0 */
	bne.s	9f
	cmp.l	#0x41ED00B8, -28(%a1)	/* lea sc_BitMap(a5),a0 */
	bne.s	9f
	suba.l	%a0, %a0
	addq.l	#1, abm_hits
9:	move.l	abm_orig, -(%sp)
	rts
	.even
abm_orig:	.long	0
abm_hits:	.long	0

/* exec calls for card.c (C convention; d0-d1/a0-a1 scratch, a6 kept) */
	.globl	exec_setfunc, exec_openlib
exec_setfunc:				/* u32 exec_setfunc(void *lib, s32 offset, void *func): SetFunction */
	move.l	%a6, -(%sp)
	move.l	8(%sp), %a1
	move.l	12(%sp), %a0
	move.l	16(%sp), %d0
	move.l	4.w, %a6
	jsr	-420(%a6)
	move.l	(%sp)+, %a6
	rts
exec_openlib:				/* void *exec_openlib(const char *name, u32 version): OpenLibrary */
	move.l	%a6, -(%sp)
	move.l	8(%sp), %a1
	move.l	12(%sp), %d0
	move.l	4.w, %a6
	jsr	-552(%a6)
	move.l	(%sp)+, %a6
	rts
	.globl	exec_alloc, exec_forbid, exec_permit
exec_alloc:				/* void *exec_alloc(u32 size): AllocMem(size, MEMF_PUBLIC) */
	move.l	%a6, -(%sp)
	move.l	8(%sp), %d0
	moveq	#1, %d1
	move.l	4.w, %a6
	jsr	-198(%a6)
	move.l	(%sp)+, %a6
	rts
exec_forbid:
	move.l	%a6, -(%sp)
	move.l	4.w, %a6
	jsr	-132(%a6)
	move.l	(%sp)+, %a6
	rts
exec_permit:
	move.l	%a6, -(%sp)
	move.l	4.w, %a6
	jsr	-138(%a6)
	move.l	(%sp)+, %a6
	rts
	.globl	exec_cacheclear
exec_cacheclear:			/* CacheClearU (exec 37) */
	move.l	%a6, -(%sp)
	move.l	4.w, %a6
	jsr	-636(%a6)
	move.l	(%sp)+, %a6
	rts
