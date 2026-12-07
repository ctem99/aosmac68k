/* Hardware test: CPU, FPU, MMU and caches of the 68040 (MC68040 User's Manual: sections 3 (MMU: root
 * table 128 entries for logical bits 31-25, pointer tables 128 entries for bits 24-18, page tables 64
 * entries for bits 17-12 with 4 KB pages; table descriptors resident when bits 1-0 = %1x, page
 * descriptors when %01; page descriptor bits: 2 WP, 3 U, 4 M, 6-5 cache mode, 31-12 physical page;
 * MMUSR bit 0 R, bits 31-12 physical address), 4 (caches: CPUSHL, CINVL, CACR bit 31 DE, bit 15 IE),
 * transparent translation registers: logical base 31-24, mask 23-16, E 15, S field 14-13 (%1x =
 * either mode), CM 6-5). Expected values of the integer and floating-point instructions were computed
 * on the host (Python: integers exactly, IEEE double results of math.sin etc.); the floating-point
 * functions of M68040 UM table 9-10 (FSIN etc.) are not in the MC68040's FPU: each takes the F-line
 * vector, which the Mac ROM points at its 68040 FPSP while the ROM's vectors are in place; they are a
 * separate item ("FPU functions (FPSP)", results within 4 units in the last place, the F-line exceptions
 * counted). */
#include "hwtest.h"

static u32 nbad;
static void cmp(const char *what, u32 got, u32 want) { if (got != want) { nbad++; o_line(T_L_CPUBAD, what, got, want); } }

void t_cpu(void)
{
	char m[48];
	u32 hi, lo, q, r, n = 0;
	nbad = 0;
	o_head(T_H_CPU);
	__asm__ volatile("mulu.l %3,%0:%1" : "=d"(hi), "=d"(lo) : "1"(0xDEADBEEFu), "d"(0x12345678u)); n += 2;
	cmp(T_OP_MULU, hi, 0x0FD5BDEE); cmp(T_OP_MULU, lo, 0x5621CA08);
	__asm__ volatile("muls.l %3,%0:%1" : "=d"(hi), "=d"(lo) : "1"((u32)-123456789), "d"(987654321u)); n += 2;
	cmp(T_OP_MULS, hi, 0xFE4ECEEB); cmp(T_OP_MULS, lo, 0x0400AC7B);
	r = 0x123; q = 0x456789AB;
	__asm__ volatile("divu.l %2,%0:%1" : "+d"(r), "+d"(q) : "d"(0x12345u)); n += 2;
	cmp(T_OP_DIVU, q, 0x0100005B); cmp(T_OP_DIVU, r, 0x24);
	r = 0xFFFFFFFE; q = 0xDCBA9877;                /* -0x123456789 */
	__asm__ volatile("divs.l %2,%0:%1" : "+d"(r), "+d"(q) : "d"(1000u)); n += 2;
	cmp(T_OP_DIVS, q, 0xFFB56F42); cmp(T_OP_DIVS, r, 0xFFFFFEA7);
	{ u32 v = 0x12345678, o; __asm__ volatile("bfextu %1{#4:#12},%0" : "=d"(o) : "d"(v)); n++; cmp(T_OP_BFEXTU, o, 0x234); }
	{ u32 v = 0x00F00000, o; __asm__ volatile("bfffo %1{#0:#32},%0" : "=d"(o) : "d"(v)); n++; cmp(T_OP_BFFFO, o, 8); }
	{ u32 v = 0xFFFFFFFF; __asm__ volatile("bfins %1,%0{#8:#4}" : "+d"(v) : "d"(5u)); n++; cmp(T_OP_BFINS, v, 0xFF5FFFFF); }
	{ u32 a = 0x45, b = 0x38; __asm__ volatile("andi.b #0xEF,%%ccr\n\tabcd %1,%0" : "+d"(a) : "d"(b) : "cc"); n++; cmp(T_OP_ABCD, a & 0xFF, 0x83); }
	{ u32 a = 0x45, b = 0x38; __asm__ volatile("andi.b #0xEF,%%ccr\n\tsbcd %1,%0" : "+d"(a) : "d"(b) : "cc"); n++; cmp(T_OP_SBCD, a & 0xFF, 0x07); }
	{
		static volatile u32 cell;
		u32 cmpv = 5, upd = 9;
		cell = 5;
		__asm__ volatile("cas.l %0,%2,%1" : "+d"(cmpv), "+m"(cell) : "d"(upd));
		n++; cmp(T_OP_CAS, cell, 9);
	}
	{
		static u32 src[8] __attribute__((aligned(16))), dst[8] __attribute__((aligned(16)));
		u32 i;
		for (i = 0; i < 4; i++) { src[i] = 0x01020304u * (i + 1); dst[i] = 0; }
		ht_move16(dst, src);
		n++; cmp(T_OP_MOVE16, dst[0] ^ dst[1] ^ dst[2] ^ dst[3], src[0] ^ src[1] ^ src[2] ^ src[3]);
	}
	{
		u32 ah = 0xFFFFFFFF, al = 0xFFFFFFFF, bh = 0, bl = 1;
		__asm__ volatile("add.l %3,%1\n\taddx.l %2,%0" : "+d"(ah), "+d"(al) : "d"(bh), "d"(bl) : "cc");
		n++; cmp(T_OP_ADDX, ah | al, 0);
	}
	{
		static const u32 bounds[2] = { 10, 20 };
		u32 c1, c2, v1 = 15, v2 = 25;
		__asm__ volatile("cmp2.l %1,%2\n\tscs %0" : "=d"(c1) : "m"(bounds[0]), "d"(v1) : "cc");
		__asm__ volatile("cmp2.l %1,%2\n\tscs %0" : "=d"(c2) : "m"(bounds[0]), "d"(v2) : "cc");
		n++; cmp(T_OP_CMP2, (c1 & 0xFF) | ((c2 & 0xFF) << 8), 0xFF00);
	}
	sfmt(m, sizeof m, T_V_OFN, n - nbad, n);
	o_item(nbad ? ST_FAIL : ST_PASS, T_I_CPUINT, m, T_E_ALLRESULTS);
	sfmt(m, sizeof m, T_V_HEX8X2, cr_get(CR_CACR), cr_get(CR_VBR));
	o_line(T_L_CPUREGS, cr_get(CR_CACR), cr_get(CR_TC), cr_get(CR_VBR));
}

/* ---- FPU (with the Mac ROM's vectors) ---- */
union dv { double d; u32 w[2]; };
static int ulp_ok(double got, u32 wh, u32 wl, u32 tol)
{
	union dv g;
	u64 a, b;
	g.d = got;
	a = ((u64)g.w[0] << 32) | g.w[1];
	b = ((u64)wh << 32) | wl;
	return (a > b ? a - b : b - a) <= tol;
}
static double dbl(u32 h, u32 l) { union dv u; u.w[0] = h; u.w[1] = l; return u.d; }
void t_fpu(void)
{
	static const struct { char name[8]; u32 xh, xl, yh, yl, rh, rl; u8 op, tol; } t[] = {
		{ "FADD", 0x3FF80000, 0, 0x40020000, 0, 0x400E0000, 0, 0, 0 },
		{ "FMUL", 0x400921F9, 0xF01B866E, 0xC0040000, 0, 0xC01F6A78, 0x6C22680A, 1, 0 },
		{ "FDIV", 0x3FF00000, 0, 0x40080000, 0, 0x3FD55555, 0x55555555, 2, 0 },
		{ "FSQRT", 0x40000000, 0, 0, 0, 0x3FF6A09E, 0x667F3BCD, 3, 0 },
		/* from here on M68040 UM table 9-10: unimplemented on the MC68040, an F-line exception each (vector 11,
		 * format $2, UM 9.6.1), emulated by the FPSP behind the ROM's vector: they need the FPSP */
		{ "FSIN", 0x3FE00000, 0, 0, 0, 0x3FDEAEE8, 0x744B05F0, 4, 4 },
		{ "FCOS", 0x3FF00000, 0, 0, 0, 0x3FE14A28, 0x0FB5068C, 5, 4 },
		{ "FTAN", 0x3FE66666, 0x66666666, 0, 0, 0x3FEAF406, 0xC2FC78AD, 6, 4 },
		{ "FATAN", 0x40000000, 0, 0, 0, 0x3FF1B6E1, 0x92EBBE45, 7, 4 },
		{ "FETOX", 0x3FF00000, 0, 0, 0, 0x4005BF0A, 0x8B145769, 8, 4 },
		{ "FLOGN", 0x40240000, 0, 0, 0, 0x40026BB1, 0xBBB55516, 9, 4 },
		{ "FTWOTOX", 0x3FE00000, 0, 0, 0, 0x3FF6A09E, 0x667F3BCD, 10, 4 },
		{ "FASIN", 0x3FD33333, 0x33333333, 0, 0, 0x3FD38015, 0x9E14F6FE, 11, 4 },
	};
	enum { NHW = 4 };                  /* t[0..3] in the FPU, the rest through the FPSP */
	u32 i, bad = 0, n = NEL(t), vbr, fl, size, inrom, sr, k;
	char m[48];
	int ok;
	o_head(T_H_FPU);
	if (gestalt(0x66707520, &ok) == 0 || !ok) { o_item(ST_FAIL, T_I_FPU, T_V_ABSENT, T_E_ALLRESULTS); return; }
	vbr = cr_get(CR_VBR);
	fl = R32(vbr + 0x2C);
	size = gestalt(0x726F6D20, &ok);
	if (!ok || !size) size = 0x100000;
	inrom = fl - C->rombase < size;
	for (k = 0; k < 2; k++) {
		u32 lo = k ? NHW : 0, hi = k ? n : NHW;
		bad = 0;
		if (k) {
			if (!inrom) { o_line(T_L_FLINE, fl, T_V_OUTROM, 0); o_item(ST_CHECK, T_I_FPSP, T_V_FLNOT, T_E_FPSP); break; }
			ht_fl_n = 0; ht_fl_old = fl;
			sr = ht_ipl7(); R32(vbr + 0x2C) = (u32)ht_fl_count; ht_setsr(sr);
		}
		for (i = lo; i < hi; i++) {
			double x = dbl(t[i].xh, t[i].xl), y = dbl(t[i].yh, t[i].yl), r = 0;
			switch (t[i].op) {
			case 0: r = x + y; break;
			case 1: r = x * y; break;
			case 2: r = x / y; break;
			case 3: __asm__ volatile("fsqrt.x %1,%0" : "=f"(r) : "f"(x)); break;
			case 4: __asm__ volatile("fsin.x %1,%0" : "=f"(r) : "f"(x)); break;
			case 5: __asm__ volatile("fcos.x %1,%0" : "=f"(r) : "f"(x)); break;
			case 6: __asm__ volatile("ftan.x %1,%0" : "=f"(r) : "f"(x)); break;
			case 7: __asm__ volatile("fatan.x %1,%0" : "=f"(r) : "f"(x)); break;
			case 8: __asm__ volatile("fetox.x %1,%0" : "=f"(r) : "f"(x)); break;
			case 9: __asm__ volatile("flogn.x %1,%0" : "=f"(r) : "f"(x)); break;
			case 10: __asm__ volatile("ftwotox.x %1,%0" : "=f"(r) : "f"(x)); break;
			case 11: __asm__ volatile("fasin.x %1,%0" : "=f"(r) : "f"(x)); break;
			}
			if (!ulp_ok(r, t[i].rh, t[i].rl, t[i].tol)) { union dv g; g.d = r; bad++; o_line(T_L_FPUBAD, t[i].name, g.w[0], g.w[1], t[i].rh, t[i].rl); }
		}
		if (k) {
			sr = ht_ipl7(); R32(vbr + 0x2C) = fl; ht_setsr(sr);
			o_line(T_L_FLINE, fl, T_V_INROM, ht_fl_n);
		}
		sfmt(m, sizeof m, T_V_OFN, hi - lo - bad, hi - lo);
		o_item(bad ? ST_FAIL : ST_PASS, k ? T_I_FPSP : T_I_FPU, m, k ? T_E_FPSP : T_E_FPU);
	}
}

/* ---- MMU: a table walk for logical $80000000-$80004FFF ---- */
#define LA 0x80000000u
static u8 mmu_area[0x6000 + 0x1000] __attribute__((aligned(16)));
static u32 *root, *ptab, *pt, p1, p2;
static void mmu_build(void)
{
	u32 b = ((u32)mmu_area + 0xFFF) & ~0xFFFu, i;
	root = (u32 *)b; ptab = (u32 *)(b + 0x200); pt = (u32 *)(b + 0x400);
	p1 = b + 0x1000; p2 = b + 0x2000;
	for (i = 0; i < 128; i++) { root[i] = 0; ptab[i] = 0; }
	for (i = 0; i < 64; i++) pt[i] = 0;
	root[LA >> 25] = (u32)ptab | 3;
	ptab[(LA >> 18) & 0x7F] = (u32)pt | 3;
	pt[0] = p1 | 0x21;                 /* copyback */
	pt[1] = p1 | 0x41;                 /* non-cachable, serialized: the same page */
	pt[2] = p2 | 0x01;                 /* write-through */
	pt[3] = 0;                         /* invalid */
	pt[4] = p2 | 0x45;                 /* write protected */
}
static void mmu_on(void)
{
	ht_cpusha();
	cr_set(CR_ITT0, 0x007FC000);       /* $00-$7F: code, cachable */
	cr_set(CR_DTT0, 0x007FC040);       /* $00-$7F: data and I/O, non-cachable serialized */
	cr_set(CR_DTT1, 0xF00FC040);
	cr_set(CR_URP, (u32)root); cr_set(CR_SRP, (u32)root);
	ht_pflusha();
	cr_set(CR_TC, 0x8000);
}
static void mmu_off(void)
{
	ht_cpusha();
	cr_set(CR_TC, 0);
	ht_pflusha();
	cr_set(CR_ITT0, 0); cr_set(CR_DTT0, 0x500FC040); cr_set(CR_DTT1, 0xF00FC040);
}
struct mt { u32 a, v, w; };
static void rd_fn(void *p) { struct mt *t = p; t->v = R32(t->a); __asm__ volatile("nop"); }
static void wr_fn(void *p) { struct mt *t = p; R32(t->a) = t->w; __asm__ volatile("nop"); }

void t_mmu(void)
{
	u32 sr, ok, r1, r2, r3, r4, r5;
	struct mt t;
	char m[64];
	o_head(T_H_MMU);
	mmu_build();
	R32(p1) = 0x11111111; R32(p2) = 0x22222222;
	mmu_on();
	sr = ht_ptest(LA, 0);
	r1 = (sr & 0xFFFFF000) == p1 && (sr & 1);
	t.a = LA + 0x2000; t.w = 0xCAFEF00D; r2 = !ht_try(wr_fn, &t);
	t.a = LA; t.w = 0x5EED1234; r2 = r2 && !ht_try(wr_fn, &t);
	t.a = LA + 0x3000; r3 = ht_try(rd_fn, &t) == 2 && ht_exc_addr == LA + 0x3000;
	t.a = LA + 0x4000; r4 = !ht_try(rd_fn, &t) && t.v == 0xCAFEF00D;
	t.w = 1; r4 = r4 && ht_try(wr_fn, &t) == 2;
	mmu_off();
	r2 = r2 && R32(p2) == 0xCAFEF00D && R32(p1) == 0x5EED1234;
	r5 = (pt[0] & 0x18) == 0x18 && (pt[2] & 0x18) == 0x18;      /* used and modified by the table walks */
	ok = r1 && r2 && r3 && r4;
	sfmt(m, sizeof m, T_V_MMU, sr, r2 ? T_OK : T_BAD, r3 ? T_OK : T_BAD, r4 ? T_OK : T_BAD);
	o_item(ok ? ST_PASS : ST_FAIL, T_I_MMU, m, T_E_MMU);
	sfmt(m, sizeof m, T_V_HEX8X2, pt[0], pt[2]);
	o_item(r5 ? ST_PASS : ST_FAIL, T_I_MMUUM, m, T_E_MMUUM);
}

/* ---- caches ---- */
typedef u32 (*fn0)(void);
static u16 code[16] __attribute__((aligned(16)));
void t_cache(void)
{
	u32 a, b, held, ok1, ok2, sr;
	char m[64];
	struct mt t;
	o_head(T_H_CACHE);
	cr_set(CR_CACR, 0x80008000);
	code[0] = 0x7001; code[1] = 0x4E75;                       /* moveq #1,d0; rts */
	ht_cpusha();
	a = ((fn0)(u32)code)();
	code[0] = 0x7002;                                         /* moveq #2,d0: written as data */
	ht_cpusha(); ht_cinva();
	b = ((fn0)(u32)code)();
	sfmt(m, sizeof m, T_V_ICACHE, a, b);
	o_item(a == 1 && b == 2 ? ST_PASS : ST_FAIL, T_I_ICACHE, m, T_E_ICACHE);
	mmu_build();
	mmu_on();
	t.a = LA + 0x1000; t.w = 0x11111111; ht_try(wr_fn, &t);   /* through the non-cachable alias */
	t.a = LA; ht_try(rd_fn, &t);                              /* line into the data cache */
	t.a = LA; t.w = 0x22222222; ht_try(wr_fn, &t);            /* copyback: stays in the cache */
	t.a = LA + 0x1000; ht_try(rd_fn, &t); held = t.v == 0x11111111;
	sr = ht_ipl7(); ht_cpushl(LA); ht_setsr(sr);
	ht_try(rd_fn, &t); ok1 = t.v == 0x22222222;
	t.w = 0x33333333; ht_try(wr_fn, &t);                      /* memory changed behind the cache */
	ht_cinvl(LA);
	t.a = LA; ht_try(rd_fn, &t); ok2 = t.v == 0x33333333;
	mmu_off();
	cr_set(CR_CACR, 0x00008000);
	sfmt(m, sizeof m, T_V_DCACHE, held ? T_YES : T_NO, ok1 ? T_OK : T_BAD, ok2 ? T_OK : T_BAD);
	o_item(ok1 && ok2 ? ST_PASS : ST_FAIL, T_I_DCACHE, m, T_E_DCACHE);
	{       /* speed: 64 KB read 16 times with the data cache in each mode (DTT0 cache mode, MMU off) */
		static u32 buf[16384];
		static const u32 cm[3] = { 0x20, 0x00, 0x60 };
		u32 tm[3], k, i, r, s = 0;
		struct clk c;
		for (k = 0; k < 3; k++) {
			cr_set(CR_DTT1, 0x500FC040);              /* I/O stays non-cachable; the screen is not written meanwhile */
			cr_set(CR_DTT0, 0x003FC000 | cm[k]);      /* $00-$3F: RAM */
			cr_set(CR_CACR, k == 2 ? 0x00008000 : 0x80008000);
			ht_cpusha();
			clk_start(&c);
			for (r = 0; r < 16; r++) { for (i = 0; i < 16384; i++) s += ((volatile u32 *)buf)[i]; clk_poll(&c); }
			tm[k] = clk_poll(&c);
		}
		ht_cpusha();
		cr_set(CR_DTT0, 0x500FC040); cr_set(CR_DTT1, 0xF00FC040);
		cr_set(CR_CACR, 0x00008000);
		sfmt(m, sizeof m, T_V_CSPEED, tm[0] / 784, tm[1] / 784, tm[2] / 784);
		o_item(tm[0] && tm[2] > tm[0] * 3 / 2 ? ST_PASS : ST_FAIL, T_I_CSPEED, m, T_E_CSPEED);
		(void)s;
	}
}
