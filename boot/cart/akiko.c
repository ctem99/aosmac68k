/* Akiko trace (test builds: make AKIKO=1 absent, AKIKO=2 present): the CD32's Akiko registers at
 * $B80000 (WinUAE akiko.cpp register list, CD32 hardware notes) are an invalid page; each access
 * by a program faults (chip.c acc_fault_c), is logged, and the instruction runs once more on the
 * page made valid, traced (trace_c), with the register's value in the page's RAM cell.
 * AKIKO=1: no Akiko (ID reads 0, as on a machine without one); the trace shows which programs look.
 * AKIKO=2: ID $C0CACAFE at $B80000, the chunky-to-planar register at $B80038 (eight longs of
 * chunky pixels written, eight longs of bitplanes read: plane 0 first, pixel 0 in bit 31), the
 * NVRAM I2C lines at $B80030 reading high (no device answers), the CD registers holding what was
 * written and no CD interrupt (INTREQ $B80004 reads 0).
 * The first 48 accesses are logged one by one, then a count per register at every power of two. */
#include "vecs.h"
#include "../memmap.h"
#ifdef AKIKO

#define F16(o) (*(volatile u16 *)(frame + (o)))
#define F32(o) (*(volatile u32 *)(frame + (o)))
#define AK ((volatile u32 *)0x00B80000)

static volatile u32 *pte_ak;
static u32 ak_valid;                /* the page's resident descriptor; invalid: memmap.h MM_NEVER (erratum 12) */
static u32 ak_reg[16];              /* last written value per long register */
static u32 c2p_in[8], c2p_out[8];
static u8 c2p_w, c2p_r, c2p_conv;
static u32 ak_n, ak_rd[16], ak_wr[16];
static u32 tr_fa, tr_size;
static int tr_on;

static void page(int valid)
{
	*pte_ak = valid ? ak_valid : MM_NEVER;
	__asm__ volatile("nop\n\tpflusha" ::: "memory");
}

void akiko_init(volatile u32 *pte)
{
	pte_ak = pte;
	/* noncachable serialized (M68040 UM 3.2.4, CM 10) when resident, invalid (PDT 00) until traced; written before mmu_on
	 * enables translation, so no ATC flush here (this runs in user mode) */
	ak_valid = (*pte_ak & ~0x63u) | 0x41u;
	*pte_ak = MM_NEVER;
	puts_("[akiko] $B80000 page traced, Akiko ");
	puts_(AKIKO == 2 ? "present (ID, C2P)\n" : "absent\n");
}

static void c2p_convert(void)
{
	int i;
	for (i = 0; i < 8; i++) c2p_out[i] = 0;
	for (i = 0; i < 256; i++)
		if (c2p_in[7 - (i >> 5)] & (1u << (i & 31))) c2p_out[i & 7] |= 1u << (i >> 3);
	c2p_conv = 0; c2p_r = 0; c2p_w = 0;
}

static void count(u32 fa, int wr, u32 size, u32 v, u32 pc)
{
	u32 r = (fa >> 2) & 15, i;
	ak_n++;
	if (wr) ak_wr[r]++; else ak_rd[r]++;
	if (ak_n <= 48) {
		puts_(wr ? "[akiko] write $" : "[akiko] read $"); hex(fa, 8);
		puts_(size == 1 ? ".b " : size == 2 ? ".w " : ".l "); hex(v, 8); puts_(" pc $"); hex(pc, 8); puts_("\n");
	}
	if (!(ak_n & (ak_n - 1)) && ak_n >= 64) {
		puts_("[akiko] "); dec_(ak_n); puts_(" accesses; reads");
		for (i = 0; i < 16; i++) if (ak_rd[i]) { puts_(" $"); hex(i * 4, 2); puts_(":"); dec_(ak_rd[i]); }
		puts_("; writes");
		for (i = 0; i < 16; i++) if (ak_wr[i]) { puts_(" $"); hex(i * 4, 2); puts_(":"); dec_(ak_wr[i]); }
		puts_("\n");
	}
}

/* the access fault on the Akiko page: 1 when taken (the caller arms the trace) */
int akiko_fault(u32 frame, u32 fa, u16 ssw)
{
	u32 size = (ssw >> 5) & 3, off = fa & 0xFFC, v = 0;
	size = size == 0 ? 4 : size == 1 ? 1 : 2;
	if (!pte_ak || tr_on) return 0;
	page(1);
	if (ssw & 0x0100) {                                  /* read: the value into the cell */
		if (off == 0x00) v = AKIKO == 2 ? 0xC0CACAFEu : 0;
		else if (AKIKO == 2 && off == 0x38) {
			if (c2p_conv) c2p_convert();
			v = c2p_out[c2p_r & 7];
			if ((fa & 3) + size >= 4) c2p_r++;        /* the access reaching the last byte moves on */
		} else if (AKIKO == 2 && off == 0x30) v = 0xC0C0C0C0u | ak_reg[12];
		else if (AKIKO == 2 && off == 0x04) v = 0;
		else v = AKIKO == 2 ? ak_reg[off >> 2] : 0;
		AK[off >> 2] = v;
		count(fa, 0, size, v, F32(2));
	} else count(fa, 1, size, 0, F32(2));
	tr_fa = fa; tr_size = size; tr_on = 1 + !(ssw & 0x0100);
	return 1;
}

/* after the traced instruction: 1 when it was the Akiko one */
int akiko_traced(void)
{
	u32 off;
	if (!tr_on) return 0;
	off = tr_fa & 0xFFC;
	if (tr_on == 2) {                                    /* a write: the cell's new value */
		u32 v = AK[off >> 2];
		ak_reg[off >> 2] = v;
		if (AKIKO == 2 && off == 0x38 && (tr_fa & 3) + tr_size >= 4) {
			c2p_in[c2p_w++ & 7] = v;
			c2p_conv = 1;
		}
	}
	tr_on = 0;
	page(0);
	return 1;
}
#endif
