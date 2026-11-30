| aos31mac68k net tools: library call helper for position-independent C (built like bench/).
| u32 lcall(void *base, s32 lvo, struct regs *r): d0-d4 and a0-a3 from r, jsr lvo(base), result d0.
	.text
	.globl	lcall
lcall:
	movem.l	%d2-%d7/%a2-%a6,-(%sp)		| 11 registers, 44 bytes
	move.l	48(%sp),%a6			| base
	move.l	52(%sp),%d7			| lvo
	move.l	56(%sp),%a5			| regs
	lea	0(%a6,%d7.l),%a4
	movem.l	(%a5),%d0-%d4
	movem.l	20(%a5),%a0-%a3
	jsr	(%a4)
	movem.l	(%sp)+,%d2-%d7/%a2-%a6
	rts
