/* freeanim.library: the CD32 library that a game opens to release the memory of the CD32 boot
 * animation (CD32 Extended ROM r40.60). It has the four standard library vectors only; here
 * OpenLibrary succeeds and nothing else happens, since no boot animation runs.
 * Layout: exec/libraries.i (struct Library), exec/resident.i (struct Resident, RTF_AUTOINIT),
 * the expunge rule of exec's MakeLibrary libraries (LIBF_DELEXP, UnLoadSeg of the segment list). */
	.equ	LN_TYPE, 8
	.equ	LN_NAME, 10
	.equ	LIB_FLAGS, 14
	.equ	LIB_NEGSIZE, 16
	.equ	LIB_POSSIZE, 18
	.equ	LIB_VERSION, 20
	.equ	LIB_REVISION, 22
	.equ	LIB_IDSTRING, 24
	.equ	LIB_OPENCNT, 32
	.equ	fa_SegList, 34
	.equ	fa_SIZEOF, 38
	.equ	VERSION, 40
	.equ	REVISION, 1
	.equ	LVO_Remove, -252
	.equ	LVO_FreeMem, -210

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
libname:  .asciz "freeanim.library"
	.ascii	"$VER: "
idstring: .asciz "freeanim.library 40.1 (30.11.2026)\r\n"
	.even
inittable:
	.long	fa_SIZEOF
	.long	functable
	.long	0
	.long	initroutine
functable:
	.long	lib_open, lib_close, lib_expunge, lib_null
	.long	-1

initroutine:				/* d0 = base, a0 = segment list, a6 = exec */
	move.l	%d0, %a1
	move.b	#9, LN_TYPE(%a1)
	move.l	#libname, LN_NAME(%a1)
	move.b	#6, LIB_FLAGS(%a1)	/* LIBF_SUMUSED | LIBF_CHANGED */
	move.w	#VERSION, LIB_VERSION(%a1)
	move.w	#REVISION, LIB_REVISION(%a1)
	move.l	#idstring, LIB_IDSTRING(%a1)
	move.l	%a0, fa_SegList(%a1)
	rts

lib_open:				/* a6 = base */
	addq.w	#1, LIB_OPENCNT(%a6)
	bclr	#3, LIB_FLAGS(%a6)	/* LIBF_DELEXP off */
	move.l	%a6, %d0
	rts

lib_close:
	moveq	#0, %d0
	subq.w	#1, LIB_OPENCNT(%a6)
	bne.s	1f
	btst	#3, LIB_FLAGS(%a6)
	bne.s	lib_expunge
1:	rts

lib_expunge:				/* a6 = base: removed when nobody has it open */
	tst.w	LIB_OPENCNT(%a6)
	beq.s	1f
	bset	#3, LIB_FLAGS(%a6)	/* LIBF_DELEXP: expunge at the last close */
	moveq	#0, %d0
	rts
1:	movem.l	%d2/%a5-%a6, -(%sp)
	move.l	%a6, %a5
	move.l	fa_SegList(%a5), %d2
	move.l	%a5, %a1
	move.l	4.w, %a6
	jsr	LVO_Remove(%a6)
	moveq	#0, %d0
	move.l	%a5, %a1
	move.w	LIB_NEGSIZE(%a5), %d0
	sub.l	%d0, %a1
	add.w	LIB_POSSIZE(%a5), %d0
	jsr	LVO_FreeMem(%a6)
	move.l	%d2, %d0		/* the segment list, for UnLoadSeg by exec's RemLibrary caller */
	movem.l	(%sp)+, %d2/%a5-%a6
	rts

lib_null:
	moveq	#0, %d0
	rts
