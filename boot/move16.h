/* MOVE16 line copies and fills (analysis/gap-plan.md G8), shared by the cartridge (cart/vecs.c: the renderer's row
 * output, its row moves and row fills; cart/chip.c rtg_shadow through vecs.c's copy) and Mac.card (p96/card.c: board
 * memory saved and put back, BlitRect, FillRect). Header only; u32 from the includer. M16_DEFINE: the file defines
 * m16_lines and m16_fill (cart/vecs.c for the cartridge, with M16_SCOPE empty so that chip.c reaches them; p96/card.c
 * static); the others get their declarations. m16_copy is inline in each caller, and a copy of many rows a constant
 * distance apart tests once (m16_can) and calls m16_lines per row: in qemu (-icount, an instruction a time step) a
 * call and the tests per row of 256 bytes made HWProbe SPEED's Mac.card copy 864 -> 1011 us with MOVE16 and 1077 us
 * without.
 *
 * MOVE16 (Ax)+,(Ay)+ moves the 16-byte line at Ax to the line at Ay, both taken as 16-byte aligned (M68040 UM 7.4.2,
 * 7.4.4: one line read and one line write, burst or burst-inhibited); a run of them adds 8 clocks each (UM 10.5,
 * note d). It allocates no data-cache line for a read or write miss, reads a hit (valid or dirty) from the cache, and a
 * write hit invalidates the line and writes memory (UM 4.3.3): coherent with the data cache in every cache mode, so
 * no push comes before or after it. On the DAFB II the video RAM takes a line write as a burst, 11 clocks for 16
 * bytes against 20 for four long writes ([R] BN6, DAFB II specification Table 12); the gain is measured on the
 * Quadra (HWProbe SPEED with and without, M16_OFF).
 * Its limits (MC68040DE_D, NXP's documentation clarification for the 2E42K mask set, items 4, 5, 12; UM 3.2.1):
 * - Ax = Ay copies a line over itself and increments once (item 5): a copy with d = s is never done here.
 * - source and destination in one copyback line of a write-protected page can lose dirty data (item 4): the
 *   destinations here are the frame buffer, board memory and RAM buffers, never a protected page.
 * - a MOVE16 write to an invalid page can invalidate a dirty line (item 12): every invalid descriptor points at
 *   MM_NEVER (memmap.h, analysis/gap-plan.md P1b).
 * - the table search of a MOVE16 write can corrupt the line when the descriptors are copyback (UM 3.2.1): the tables
 *   are noncachable serialized (memmap.h MM_NCS).
 * - a NOP before the first MOVE16 of a run, as Apple's BlockMove68040 has it ("sync the pipeline for defective
 *   68040s", OS/MemoryMgr/BlockMove.a), so that the writes before it (a line just built, a pattern) are done.
 * Only (d - s) a multiple of 16 lets the lines of both meet; the bytes before the first whole line of the
 * destination and after its last go as bytes and longs. The MOVE16 instructions stay in m16_lines and m16_fill (noinline,
 * noclone): net/chkops.py accepts them there only (--allow m16_lines:MOVE16,m16_fill:MOVE16). Without auto-increment
 * (no-auto-inc-dec): m68k-elf-gcc 16.2 -O2 made "move.l (a0)+,(0,a1,a0.l)" of the byte and long loops here, the
 * miscompile net/chkautoinc.py reports. */
#ifndef MOVE16_H
#define MOVE16_H
#ifndef M16_SCOPE
#define M16_SCOPE static
#endif

/* the switch: not 0 = no MOVE16, the callers' long and MOVEM loops (the A/B on the Quadra; HWProbe SPEED sets it for
 * its "MOVE16 off" values). RTGINFO[16] in the handoff page (cart/vecs.c sets it to 0 at each start), read by the
 * cartridge and by Mac.card at each call; diag.h D_MOVE16 names it. */
#define M16_OFF (*(volatile u32 *)0x00F7F140)
#define M16_MIN 48                      /* bytes below which the alignment and the NOP cost more than the lines gain */

#ifdef M16_DEFINE
/* n bytes from s to d upward, (d - s) a multiple of 16, n >= M16_MIN (m16_copy's tests) */
M16_SCOPE __attribute__((noinline, noclone, unused, optimize("Os", "no-auto-inc-dec"))) void m16_lines(u32 d, u32 s, u32 n)
{
	u32 k;
	for (; d & 3; d++, s++, n--) *(volatile u8 *)d = *(const volatile u8 *)s;
	for (; d & 15; d += 4, s += 4, n -= 4) *(volatile u32 *)d = *(const volatile u32 *)s;
	k = n >> 5;
	__asm__ volatile("nop\n\ttst.l %2\n\tbeq.s 2f\n"
	                 "1:\tmove16 (%0)+,(%1)+\n\tmove16 (%0)+,(%1)+\n\tsubq.l #1,%2\n\tbne.s 1b\n"
	                 "2:\tbtst #4,%3\n\tbeq.s 3f\n\tmove16 (%0)+,(%1)+\n3:"
	                 : "+a"(s), "+a"(d), "+d"(k) : "d"(n) : "memory", "cc");
	for (n &= 15; n >= 4; d += 4, s += 4, n -= 4) *(volatile u32 *)d = *(const volatile u32 *)s;
	for (; n; d++, s++, n--) *(volatile u8 *)d = *(const volatile u8 *)s;
}

/* h rows of n bytes from d on, bpr bytes apart, set to v, a long of whole pixels (d on a pixel's boundary: the bytes
 * and words before the first whole line take v's low byte or word): MOVE16 from a pattern of two lines on the stack.
 * 1 done, 0 not done (the switch off, rows too short): the caller fills. */
M16_SCOPE __attribute__((noinline, noclone, unused, optimize("Os", "no-auto-inc-dec"))) int m16_fill(u32 d, u32 v, u32 n, u32 h, u32 bpr)
{
	u32 pt[12], p = ((u32)pt + 15) & ~15u, i;
	if (M16_OFF || n < M16_MIN) return 0;
	for (i = 0; i < 8; i++) ((volatile u32 *)p)[i] = v;
	__asm__ volatile("nop" ::: "memory");          /* the pattern written before MOVE16 reads it */
	for (; h; h--, d += bpr) {
		u32 a = d, m = n, k, q = p;
		if (a & 1) { *(volatile u8 *)a = (u8)v; a++; m--; }
		if (a & 2) { *(volatile u16 *)a = (u16)v; a += 2; m -= 2; }
		for (; a & 15; a += 4, m -= 4) *(volatile u32 *)a = v;
		k = m >> 5;
		__asm__ volatile("tst.l %2\n\tbeq.s 2f\n"
		                 "1:\tmove16 (%0)+,(%1)+\n\tmove16 (%0)+,(%1)+\n\tlea -32(%0),%0\n\tsubq.l #1,%2\n\tbne.s 1b\n"
		                 "2:\tbtst #4,%3\n\tbeq.s 3f\n\tmove16 (%0)+,(%1)+\n3:"
		                 : "+a"(q), "+a"(a), "+d"(k) : "d"(m) : "memory", "cc");
		for (m &= 15; m >= 4; a += 4, m -= 4) *(volatile u32 *)a = v;
		if (m & 2) { *(volatile u16 *)a = (u16)(v >> 16); a += 2; }
		if (m & 1) *(volatile u8 *)a = (u8)(v >> 24);
	}
	return 1;
}
#else
void m16_lines(u32 d, u32 s, u32 n);
int m16_fill(u32 d, u32 v, u32 n, u32 h, u32 bpr);
#endif

/* n bytes from s to d upward by MOVE16 lines when (d - s) is a multiple of 16, d != s and the copy is safe upward (d
 * below s, or the two apart: each line is read whole before it is written); 1 done, 0 not done (the switch off, too
 * short, the lines do not meet, or an overlap that needs a downward copy): the caller copies. */
static inline __attribute__((always_inline, unused)) int m16_can(u32 d, u32 s, u32 n)
{
	return !(M16_OFF || n < M16_MIN || ((d ^ s) & 15) || d == s || (d > s && d < s + n));
}
static inline __attribute__((always_inline, unused)) int m16_copy(u32 d, u32 s, u32 n)
{
	if (!m16_can(d, s, n)) return 0;
	m16_lines(d, s, n);
	return 1;
}
#endif
