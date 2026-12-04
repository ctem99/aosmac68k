/* Hardware test: RAM and video RAM, after the Mac ROM was left (MMU off: physical addresses; data cache
 * off). Every physical RAM chunk of stage 2 (hwctx.h ck[], PTESTR per page under the ROM's MMU) is a
 * bank; the payload buffer that holds this program, its data and stack (C->self, identity mapped) is
 * left out; nothing else uses RAM at this point. Per bank: the data lines (walking one and walking
 * zero at the bank's first long), the address lines (a long at every power-of-two offset, each in turn
 * written with the complement, the others checked for aliases), then March C- (van de Goor: up w0;
 * up r0 w1; up r1 w0; down r0 w1; down r1 w0; r0) with the backgrounds $00000000 and $55555555.
 * Video RAM: March C- over the video sResource's minor space (video.c), then the screen is cleared. */
#include "hwtest.h"

extern u32 vram_base, vram_size;
struct err { u32 n, addr, want, got; };
static void bad(struct err *e, u32 a, u32 want, u32 got) { if (!e->n) { e->addr = a; e->want = want; e->got = got; } e->n++; }

static int excluded(u32 a) { return a >= (C->self & ~0xFFFu) && a < ((C->self + C->self_len + 0xFFF) & ~0xFFFu); }

/* March C- over [lo, hi) (longs), background bg */
static void march(u32 lo, u32 hi, u32 bg, struct err *e)
{
	u32 a, nb = ~bg;
	volatile u32 *p;
	for (a = lo; a < hi; a += 4) R32(a) = bg;
	for (a = lo; a < hi; a += 4) { p = (volatile u32 *)a; if (*p != bg) bad(e, a, bg, *p); *p = nb; }
	for (a = lo; a < hi; a += 4) { p = (volatile u32 *)a; if (*p != nb) bad(e, a, nb, *p); *p = bg; }
	for (a = hi; a > lo; ) { a -= 4; p = (volatile u32 *)a; if (*p != bg) bad(e, a, bg, *p); *p = nb; }
	for (a = hi; a > lo; ) { a -= 4; p = (volatile u32 *)a; if (*p != nb) bad(e, a, nb, *p); *p = bg; }
	for (a = lo; a < hi; a += 4) if (R32(a) != bg) bad(e, a, bg, R32(a));
}

static void lines(u32 lo, u32 size, struct err *dl, struct err *al)
{
	u32 b, o, k;
	for (b = 0; b < 32; b++) {
		R32(lo) = 1u << b; if (R32(lo) != 1u << b) bad(dl, lo, 1u << b, R32(lo));
		R32(lo) = ~(1u << b); if (R32(lo) != ~(1u << b)) bad(dl, lo, ~(1u << b), R32(lo));
	}
	for (o = 4; o < size; o <<= 1) if (!excluded(lo + o)) R32(lo + o) = 0x55555555;
	R32(lo) = 0x55555555;
	for (o = 4; o < size; o <<= 1) {
		if (excluded(lo + o)) continue;
		R32(lo + o) = 0xAAAAAAAA;
		if (R32(lo) != 0x55555555) bad(al, lo, 0x55555555, R32(lo));
		for (k = 4; k < size; k <<= 1)
			if (k != o && !excluded(lo + k) && R32(lo + k) != 0x55555555) bad(al, lo + k, 0x55555555, R32(lo + k));
		R32(lo + o) = 0x55555555;
	}
}

static void item(const char *name, u32 lo, u32 hi, struct err *e, u32 kb)
{
	char m[64], x[48];
	if (e->n) sfmt(m, sizeof m, T_V_MEMERR, e->n, e->addr, e->want, e->got);
	else if (kb) sfmt(m, sizeof m, T_V_MEMOK, kb);
	else sfmt(m, sizeof m, T_V_NOERR);
	sfmt(x, sizeof x, T_E_MEM, lo, hi - 1);
	o_item(e->n ? ST_FAIL : ST_PASS, name, m, x);
}

void t_ram(void)
{
	u32 i, tot = 0;
	char nm[48];
	o_head(T_H_RAM);
	o_line(T_L_EXCL, C->self & ~0xFFFu, ((C->self + C->self_len + 0xFFF) & ~0xFFFu) - 1);
	for (i = 0; i < C->ck_n && i < 8; i++) {
		u32 lo = C->ck[2 * i], hi = lo + C->ck[2 * i + 1], xs = C->self & ~0xFFFu, xe = (C->self + C->self_len + 0xFFF) & ~0xFFFu;
		struct err dl, al, mc;
		u32 kb = 0;
		mset(&dl, 0, sizeof dl); mset(&al, 0, sizeof al); mset(&mc, 0, sizeof mc);
		o_line(T_L_BANK, i, lo, hi - 1);
		lines(excluded(lo) ? xe : lo, hi - (excluded(lo) ? xe : lo), &dl, &al);
		if (xs < hi && xe > lo) {
			if (lo < xs) { march(lo, xs, 0, &mc); march(lo, xs, 0x55555555, &mc); kb += (xs - lo) >> 10; }
			if (xe < hi) { march(xe, hi, 0, &mc); march(xe, hi, 0x55555555, &mc); kb += (hi - xe) >> 10; }
		} else { march(lo, hi, 0, &mc); march(lo, hi, 0x55555555, &mc); kb = (hi - lo) >> 10; }
		tot += kb;
		sfmt(nm, sizeof nm, T_I_RAMDATA, i); item(nm, lo, hi, &dl, 0);
		sfmt(nm, sizeof nm, T_I_RAMADDR, i); item(nm, lo, hi, &al, 0);
		sfmt(nm, sizeof nm, T_I_RAMMARCH, i); item(nm, lo, hi, &mc, kb);
	}
	o_line(T_L_RAMTOT, tot);
	/* the tested RAM is left zero, as the Mac finds it at power-on: its ROM restart (ht_restart) reads
	 * low memory (SysEqu.a WarmStart $CFC) to tell a warm start from a cold one */
	for (i = 0; i < C->ck_n && i < 8; i++) {
		u32 lo = C->ck[2 * i], hi = lo + C->ck[2 * i + 1], a;
		for (a = lo; a < hi; a += 4) if (!excluded(a)) R32(a) = 0;
	}
}

void t_vram(void)
{
	struct err e;
	u32 lo = vram_base, hi = vram_base + vram_size;
	mset(&e, 0, sizeof e);
	o_head(T_H_VRAM);
	if (!vram_size) { lo = C->fb_phys; hi = lo + C->fbrow * C->fbh; }
	o_line(T_L_VRAM, lo, hi - 1);
	march(lo, hi, 0, &e);
	march(lo, hi, 0x55555555, &e);
	o_cls();
	item(T_I_VRAMMARCH, lo, hi, &e, (hi - lo) >> 10);
}
