/* Hardware probe: DAFB set (HWProbe DAFB) and the 50 Hz display trial (HWProbe DISPLAY50),
 * analysis/gap-plan.md H2 (docs/diagnostics.md "DAFB set").
 * Sources:
 * - Apple, DAFB II specification, drawing 343S0128-A (bitsavers DAFBII_ACDC.pdf), "[DAFB2]": 6.5.4 page mode
 *   (rows of 256 longs, Table 12), 6.5.5 block write (a write with block write enabled stores colour register
 *   byte n into byte n of longword m of the 16-byte block where data bit 8n+m is 1; one colour register per VRAM
 *   bank, read at the address it is written at), 6.6.1 Configuration +$10 (bit 0 word interleave, 1 row
 *   interleave, 2 interlace, 3 convolution, 4 video refresh, 7-5 refresh count, 8 CAS width, 9 RAS width, 10 RAS
 *   precharge, 11 page mode write access: a 1 adds a clock), block write enable +$14 bit 0, page mode enable
 *   +$18 bit 0, reset +$20 (bit 1 VRAM state machine: "an access to VRAM, colour register operations included,
 *   while it is held in reset hangs the DAFB"), 6.6.2.1 Swatch interrupt mask +$104 and status +$108 (bit 0 VBL,
 *   bit 1 animation line, bit 2 cursor line), "access to" +$10C / +$110 / +$114 clears the cursor / animation /
 *   VBL source, cursor line +$118 and animation line +$11C in whole lines, 6.6.2.3 the vertical registers
 *   +$14C-$164 in half-lines from a zero point inside vertical sync (VHLINE the half-lines of a field, even when
 *   not interlaced, VSYNC = VHLINE - 2 when not interlaced), current line +$16C in whole lines, "read until two
 *   consecutive reads return the same line number"; 6.6.3 the AC842 CLUT on data bits 7-0.
 * - Apple, HardwarePrivateEqu.a (System 7.1): the register offsets. DAFBDriver.a (System 7.1): the Mac OS driver
 *   reads DAFB_PgMdEn (bit 0) and Swatch_VFP (& $FFF, "strip off junk") and takes its slot interrupt from the
 *   cursor line (Swatch_CrsrLine = VFP / 2 + 1, mask dafbEnableVInts $4, cleared through Swatch_ClrCrsrInt
 *   +$10C); DepVideoEqu.a: dafbEnableVInts $4, dafbIntStatusBit 2. qemu hw/display/macfb.c models that bit 2
 *   only (a 16.6258 ms timer while mask bit 2 is set, cleared through +$10C) and keeps every other register as
 *   written.
 * The DAFB's slot interrupt reaches the CPU through VIA2, whose IER the takeover clears (stage2.c) and the
 *   extension's level 2 handler clears again (cart/vecs.c); the tests poll the status register.
 * Everything that writes VRAM or a DAFB register runs at IPL 7 (sv with sv_set $2700) and puts back what it
 * found before it returns: the VRAM test area (saved to RAM), the colour registers, page mode, block write, the
 * interrupt mask and line registers. Every span at IPL 7 stays below 60 ms (the tick's catch-up limit,
 * speed.c FRAME). */
#include "hwp.h"

u32 lcx(u32 base, s32 lvo, const u32 *r);           /* rt.S: d0-d7, a0-a5 */

#define DREG(o) (*(volatile u32 *)(DAFB + (o)))
#define VRAM0 0xF9000000u
#define W25 19584u                                  /* 25 ms of VIA1 timer 2 clocks */
#define AREA 8192u                                  /* the VRAM test area: 8 rows of 1 KB */
#define BWN 640u                                    /* its first bytes for the block write map */

static volatile u32 sink;
static u32 c2us(u32 clk) { return (u32)(((u64)clk * 1000000u) / VIA_HZ); }
static u32 hz100(u32 clk) { return clk ? (u32)(((u64)VIA_HZ * 100u + clk / 2) / clk) : 0; }   /* period -> Hz x 100 */
static const char *yn(int v) { return T(v ? S_DF_YES : S_DF_NO); }

/* the current line: read until two reads agree ([DAFB2] 6.6.2.3), at most 8 reads */
static u32 cur_line(void)
{
	u32 a = DREG(0x16C) & 0x7FF, b, i;
	for (i = 0; i < 8; i++) { b = DREG(0x16C) & 0x7FF; if (b == a) break; a = b; }
	return a;
}

/* ---- registers as found ---- */
struct rgd { u16 off, name; };
static const struct rgd dreg[] = {
	{ 0x00, S_DF_N_VBH }, { 0x04, S_DF_N_VBL }, { 0x08, S_DF_N_ROWW }, { 0x0C, S_DF_N_CLK }, { 0x10, S_DF_N_CFG },
	{ 0x14, S_DF_N_BWE }, { 0x18, S_DF_N_PME }, { 0x1C, S_DF_N_SENSE }, { 0x20, S_DF_N_RESET }, { 0x24, S_DF_N_SCSI0 },
	{ 0x28, S_DF_N_SCSI1 }, { 0x2C, S_DF_N_TEST },
};
static const struct rgd sreg[] = {
	{ 0x100, S_DF_N_MODE }, { 0x104, S_DF_N_IMASK }, { 0x108, S_DF_N_ISTAT }, { 0x10C, S_DF_N_CLRC }, { 0x110, S_DF_N_CLRA },
	{ 0x114, S_DF_N_CLRV }, { 0x118, S_DF_N_CLINE }, { 0x11C, S_DF_N_ALINE }, { 0x120, S_DF_N_CTEST }, { 0x124, S_DF_N_HSERR },
	{ 0x128, S_DF_N_HLFLN }, { 0x12C, S_DF_N_HEQ }, { 0x130, S_DF_N_HSP }, { 0x134, S_DF_N_HBWAY }, { 0x138, S_DF_N_HBRST },
	{ 0x13C, S_DF_N_HBP }, { 0x140, S_DF_N_HAL }, { 0x144, S_DF_N_HFP }, { 0x148, S_DF_N_HPIX }, { 0x14C, S_DF_N_VHLINE },
	{ 0x150, S_DF_N_VSYNC }, { 0x154, S_DF_N_VBPEQ }, { 0x158, S_DF_N_VBP }, { 0x15C, S_DF_N_VAL }, { 0x160, S_DF_N_VFP },
	{ 0x164, S_DF_N_VFPEQ }, { 0x168, S_DF_N_TADJ }, { 0x16C, S_DF_N_CURL },
};
static u32 rv[0x170 / 4];                          /* bits 11-0 as read, by offset / 4 */
static u8 rok[0x170 / 4];                          /* read without a fault */

static int show(const struct rgd *r, u32 n)
{
	u32 i, v;
	int bad = 0;
	for (i = 0; i < n; i++) {
		u32 o = r[i].off;
		if (o >= 0x10C && o <= 0x114) { P(S_DF_REGSKIP, T(r[i].name), o, T(S_DF_R_CLEARS)); continue; }
		v = safe_rd(DAFB + o, 4);
		if (safe_fault) { P(S_DF_REGSKIP, T(r[i].name), o, T(S_R_FAULT)); bad = 1; continue; }
		rv[o / 4] = v & 0xFFF; rok[o / 4] = 1;
		P(S_DF_REG, T(r[i].name), o, v & 0xFFF, v);
	}
	return bad;
}

/* the vertical registers form a field ([DAFB2] figure 61: each a half-line from the zero point inside sync) */
struct vt { u32 vh, vs, vbpeq, vbp, val, vfp, vfpeq; };
static int vt_get(struct vt *v)
{
	static const u16 o[7] = { 0x14C, 0x150, 0x154, 0x158, 0x15C, 0x160, 0x164 };
	u32 *d = &v->vh, i, x;
	for (i = 0; i < 7; i++) { x = safe_rd(DAFB + o[i], 4); if (safe_fault) return -1; d[i] = x & 0xFFF; }
	return 0;
}
static int vt_ok(const struct vt *v)
{
	return v->vh && v->vbpeq < v->vbp && v->vbp < v->val && v->val < v->vfp && v->vfp < v->vfpeq &&
		v->vfpeq < v->vs && v->vs < v->vh;
}

/* ---- current line ---- */
struct ln { u32 n, mn, mx, chg, clk, v0; };
static u32 line_sv(u32 arg)
{
	struct ln *l = (struct ln *)arg;
	struct clk c;
	u32 v, p;
	l->n = 1; l->chg = 0;
	p = l->v0 = l->mn = l->mx = cur_line();
	clk_start(&c);
	while ((l->clk = clk_poll(&c)) < W25) {
		v = cur_line(); l->n++;
		if (v != p) { l->chg++; p = v; }
		if (v < l->mn) l->mn = v;
		if (v > l->mx) l->mx = v;
	}
	return 0;
}

/* ---- interrupts ---- */
static const u16 clr_at[3] = { 0x10C, 0x110, 0x114 };
static void clr_all(void) { DREG(0x10C) = 0; DREG(0x110) = 0; DREG(0x114) = 0; }
struct irq { u32 bit, got, at, line, st, clr, per, again; };
/* mask = the bit alone, the three sources cleared; wait up to 25 ms for the bit; the clear addresses in turn
 * until one clears it; then up to 25 ms for the next assertion (the period). Mask 0 at the end. */
static u32 irq_sv(u32 arg)
{
	struct irq *t = (struct irq *)arg;
	struct clk c;
	u32 m = 1u << t->bit, i, now, t1;
	t->got = t->clr = t->again = 0;
	DREG(0x104) = m;
	clr_all();
	clk_start(&c);
	while ((now = clk_poll(&c)) < W25) if (DREG(0x108) & m) { t->got = 1; break; }
	if (t->got) {
		t1 = now;
		t->at = now; t->line = cur_line(); t->st = DREG(0x108) & 7;
		for (i = 0; i < 3; i++) { DREG(clr_at[i]) = 0; if (!(DREG(0x108) & m)) { t->clr = clr_at[i]; break; } }
		if (t->clr)
			while ((now = clk_poll(&c)) - t1 < W25) if (DREG(0x108) & m) { t->again = 1; t->per = now - t1; break; }
	}
	DREG(0x104) = 0;
	clr_all();
	return 0;
}
/* every source masked and cleared, 25 ms later the status */
static u32 st0_sv(u32 arg)
{
	struct clk c;
	DREG(0x104) = 0;
	clr_all();
	clk_start(&c);
	while (clk_poll(&c) < W25) ;
	*(u32 *)arg = DREG(0x108) & 7;
	return 0;
}
struct irqs { u32 mask, cl, al; };
static u32 irq_put_sv(u32 arg)                     /* the line registers and the mask back as found */
{
	struct irqs *s = (struct irqs *)arg;
	DREG(0x118) = s->cl; DREG(0x11C) = s->al;
	clr_all();
	DREG(0x104) = s->mask;
	return 0;
}
static u32 lines_sv(u32 arg) { DREG(0x118) = ((u32 *)arg)[0]; DREG(0x11C) = ((u32 *)arg)[1]; return 0; }

/* the frame period from the first bit (0 VBL, then 2 cursor line) that asserts twice; 0: none */
static u32 frame_period(u32 *bit)
{
	struct irq t;
	u16 keep = sv_set;
	u32 b;
	for (b = 0; b < 3; b += 2) {
		t.bit = b;
		sv_set = 0x2700; sv(irq_sv, (u32)&t); sv_set = keep;
		if (t.got && t.again) { *bit = b; return t.per; }
	}
	return 0;
}

/* ---- the VRAM test area ---- */
static u32 vram_end(void)
{
	u32 e = 0;
	if (RTGINFO[0] == 0x52544749u) e = RTGINFO[10];
	if (!e && HWINFO[0] == HW_MAGIC && HWINFO[1] >= 4) e = HWINFO[43];
	return e;
}
/* 8 KB on a 1 KB row boundary: the end of the video RAM when the picture does not reach it, else below the
 * picture; 0 when neither fits */
static u32 pick_area(u32 end, u32 base, u32 pic)
{
	u32 a = (end - AREA) & ~1023u;
	if (end < VRAM0 + AREA) return 0;
	if (a >= base + pic || a + AREA <= base) return a;
	a = (base - AREA) & ~1023u;
	return base >= VRAM0 + AREA ? a : 0;
}

/* colour registers, page mode, the block write map; struct shared with the supervisor routine */
struct bw {
	u32 area;
	u32 *save;                                      /* AREA bytes */
	u32 *ram;                                       /* a 16-byte aligned RAM line for MOVE16 */
	u32 cr0[4], crw[4], crr[4], pm0, pmw, pmr, bw0, bwr, wil;   /* wil: word interleave on, page mode left alone */
	u8 res[BWN];
};
static void __attribute__((noinline, noclone)) m16_line(u32 src, u32 dst)   /* one MOVE16 line */
{
	__asm__ volatile("nop\n\tmove16 (%0)+,(%1)+" : "+a"(src), "+a"(dst) :: "memory");
}
static u32 bw_sv(u32 arg)
{
	struct bw *t = (struct bw *)arg;
	volatile u32 *a = (volatile u32 *)t->area;
	volatile u8 *b = (volatile u8 *)t->area;
	u32 i, k;
	for (i = 0; i < BWN / 4; i++) t->save[i] = a[i];
	for (k = 0; k < 4; k++) t->cr0[k] = DREG(0x30 + 4 * k);
	for (k = 0; k < 4; k++) DREG(0x30 + 4 * k) = t->crw[k];
	for (k = 0; k < 4; k++) t->crr[k] = DREG(0x30 + 4 * k);
	/* DAFBDriver.a: "if word-interleave is on then ALWAYS disable page mode" */
	t->pm0 = DREG(0x18); t->pmw = (t->pm0 & 1) ^ 1;
	if (!t->wil) { DREG(0x18) = t->pmw; t->pmr = DREG(0x18); DREG(0x18) = t->pm0 & 1; }
	else t->pmr = t->pm0;
	for (i = 0; i < BWN / 4; i++) a[i] = 0xA5A5A5A5u;
	t->bw0 = DREG(0x14);
	DREG(0x14) = 1;
	t->bwr = DREG(0x14);
	for (k = 0; k < 32; k++) a[k * 4] = 1u << k;
	t->ram[0] = t->ram[1] = t->ram[2] = t->ram[3] = 0x0F0F0F0Fu;
	m16_line((u32)t->ram, t->area + 512 + 16);
	DREG(0x14) = 0;
	for (i = 0; i < BWN; i++) t->res[i] = b[i];
	for (i = 0; i < BWN / 4; i++) a[i] = t->save[i];
	DREG(0x14) = t->bw0 & 1;
	for (k = 0; k < 4; k++) DREG(0x30 + 4 * k) = t->cr0[k];
	return 0;
}

/* ---- VRAM timing ---- */
enum { TK_W, TK_R, TK_WS, TK_M16W, TK_M16R, TK_BW, TK_BWM, TK_N };
struct tm { u32 kind, pm, area, ram, clk, n; u32 *save; };
static void __attribute__((noinline, noclone)) m16_run(u32 src, u32 dst, u32 lines, int inc_src, int inc_dst)
{
	u32 s0 = src, d0 = dst, i;
	for (i = 0; i < lines; i++) {
		__asm__ volatile("move16 (%0)+,(%1)+" : "+a"(src), "+a"(dst) :: "memory");
		if (!inc_src) src = s0;
		if (!inc_dst) dst = d0;
	}
}
static u32 tm_sv(u32 arg)
{
	struct tm *t = (struct tm *)arg;
	volatile u32 *a = (volatile u32 *)t->area;
	u32 i, p, r, keep = DREG(0x18) & 1, x = 0;
	struct clk c;
	for (i = 0; i < AREA / 4; i++) t->save[i] = a[i];
	DREG(0x18) = t->pm;
	clk_start(&c);
	switch (t->kind) {
	case TK_W:                                     /* 4 KB x 16, eight writes a pass of the loop */
		for (p = 0; p < 16; p++)
			for (i = 0; i < 1024; i += 8) { a[i] = p; a[i + 1] = p; a[i + 2] = p; a[i + 3] = p; a[i + 4] = p; a[i + 5] = p; a[i + 6] = p; a[i + 7] = p; }
		t->n = 16 * 1024;
		break;
	case TK_R:
		for (p = 0; p < 16; p++)
			for (i = 0; i < 1024; i += 8) x += a[i] + a[i + 1] + a[i + 2] + a[i + 3] + a[i + 4] + a[i + 5] + a[i + 6] + a[i + 7];
		t->n = 16 * 1024;
		break;
	case TK_WS:                                    /* column by column over the 8 rows: every write in another row */
		for (p = 0; p < 8; p++)
			for (i = 0; i < 256; i++)
				for (r = 0; r < 8; r++) a[r * 256 + i] = p;
		t->n = 8 * 256 * 8;
		break;
	case TK_M16W:                                  /* 4 KB of lines x 16 from one RAM line */
		for (p = 0; p < 16; p++) m16_run(t->ram, t->area, 256, 0, 1);
		t->n = 16 * 256;
		break;
	case TK_M16R:
		for (p = 0; p < 16; p++) m16_run(t->area, t->ram, 256, 1, 0);
		t->n = 16 * 256;
		break;
	case TK_BW:                                    /* a write per 16-byte block, every enable bit set */
		DREG(0x14) = 1;
		for (p = 0; p < 16; p++)
			for (i = 0; i < 1024; i += 32) { a[i] = 0x0F0F0F0Fu; a[i + 4] = 0x0F0F0F0Fu; a[i + 8] = 0x0F0F0F0Fu; a[i + 12] = 0x0F0F0F0Fu; a[i + 16] = 0x0F0F0F0Fu; a[i + 20] = 0x0F0F0F0Fu; a[i + 24] = 0x0F0F0F0Fu; a[i + 28] = 0x0F0F0F0Fu; }
		DREG(0x14) = 0;
		t->n = 16 * 256;
		break;
	case TK_BWM:                                   /* MOVE16 lines of enable masks */
		DREG(0x14) = 1;
		for (p = 0; p < 16; p++) m16_run(t->ram, t->area, 256, 0, 1);
		DREG(0x14) = 0;
		t->n = 16 * 256;
		break;
	}
	t->clk = clk_poll(&c);
	sink = x;
	DREG(0x18) = keep;
	for (i = 0; i < AREA / 4; i++) a[i] = t->save[i];
	return 0;
}

/* ---- CLUT ---- */
struct cl { u8 r[3][768]; int mode, use_nop; };
static void clut_read(u8 *d)
{
	u32 i;
	DREG(0x200) = 0;
	for (i = 0; i < 768; i++) d[i] = *(volatile u8 *)(DAFB + 0x213);
}
static u32 clut_sv(u32 arg)
{
	struct cl *c = (struct cl *)arg;
	u32 i;
	if (!c->mode) { clut_read(c->r[0]); clut_read(c->r[1]); return 0; }
	DREG(0x200) = 0;
	if (c->use_nop) for (i = 0; i < 768; i++) { *(volatile u8 *)(DAFB + 0x213) = c->r[0][i]; __asm__ volatile("nop"); }
	else for (i = 0; i < 768; i++) *(volatile u8 *)(DAFB + 0x213) = c->r[0][i];
	clut_read(c->r[2]);
	return 0;
}
static u32 ndiff(const u8 *a, const u8 *b, u32 n) { u32 i, d = 0; for (i = 0; i < n; i++) d += a[i] != b[i]; return d; }

/* the front screen's colours, top 8 bits of graphics.library GetRGB32 (-900: cm a0, first d0, count d1,
 * table a1); n: entries got */
static u32 screen_cols(u8 *rgb, u32 *n)
{
	u32 sc, cm, cnt, *tab, i;
	if (!IntBase || !GfxBase) return 0;
	sc = *(u32 *)(IntBase + 60);                    /* ib_FirstScreen */
	if (!sc) return 0;
	cm = *(u32 *)(sc + 44 + 4);                     /* ViewPort.ColorMap */
	if (!cm) return 0;
	cnt = *(u16 *)(cm + 2);                         /* ColorMap.Count */
	if (cnt > 256) cnt = 256;
	tab = (u32 *)AllocMem(256 * 12, MEMF_PUBLIC | MEMF_CLEAR);
	if (!tab) return 0;
	lcx(GfxBase, -900, (u32[14]){ [0] = 0, [1] = cnt, [8] = cm, [9] = (u32)tab });
	for (i = 0; i < cnt * 3; i++) rgb[i] = (u8)(tab[i] >> 24);
	FreeMem((u32)tab, 256 * 12);
	*n = cnt;
	return 1;
}

static void irq_part(const struct vt *v, int vok)
{
	static const u16 bn[3] = { S_DF_B0, S_DF_B1, S_DF_B2 };
	struct irqs as;
	struct irq t;
	u16 keep = sv_set;
	u32 st0 = 0, ls[2], b, per[3] = { 0, 0, 0 };
	head(S_DF_H_IRQ);
	as.mask = safe_rd(DAFB + 0x104, 4) & 7; if (safe_fault) { notdone(S_NOT_RUN, S_DF_O_IRQ, T(S_R_FAULT)); return; }
	as.cl = safe_rd(DAFB + 0x118, 4) & 0x7FF;
	as.al = safe_rd(DAFB + 0x11C, 4) & 0x7FF;
	P(S_DF_IRQ_AS, as.mask, safe_rd(DAFB + 0x108, 4) & 7, as.cl, as.al);
	sv_set = 0x2700; sv(st0_sv, (u32)&st0); sv_set = keep;
	P(S_DF_IRQ_ST0, st0);
	/* the test lines: 100 and 200 lines into the active area when the field is known, else 100 and 200 */
	ls[0] = 100; ls[1] = 200;
	if (vok) { ls[0] += v->val / 2; ls[1] += v->val / 2; }
	sv_set = 0x2700; sv(lines_sv, (u32)ls); sv_set = keep;
	P(S_DF_IRQ_LN, ls[0], ls[1]);
	for (b = 0; b < 3 && !brk(); b++) {
		t.bit = b;
		sv_set = 0x2700; sv(irq_sv, (u32)&t); sv_set = keep;
		if (!t.got) { P(S_DF_IRQ_MISS, b, T(bn[b])); continue; }
		P(S_DF_IRQ_HIT, b, T(bn[b]), c2us(t.at), t.line, t.st);
		if (!t.clr) { P(S_DF_IRQ_NOCLR); continue; }
		P(S_DF_IRQ_CLR, t.clr);
		if (t.again) { P(S_DF_IRQ_PER, c2us(t.per), hz100(t.per)); per[b] = t.per; }
		else P(S_DF_IRQ_NOPER);
	}
	sv_set = 0x2700; sv(irq_put_sv, (u32)&as); sv_set = keep;
	P(S_DF_IRQ_REST, safe_rd(DAFB + 0x104, 4) & 7, safe_rd(DAFB + 0x118, 4) & 0x7FF, safe_rd(DAFB + 0x11C, 4) & 0x7FF);
	/* the frame: VBL, else the cursor line; with VHLINE the line rate */
	b = per[0] ? 0 : 2;
	if (per[b] && vok) P(S_DF_FRAME, c2us(per[b]), hz100(per[b]), b, (u32)(((u64)(v->vh / 2) * VIA_HZ) / per[b]));
}

static void vram_part(u32 area)
{
	static const u16 tn[TK_N] = { S_DF_TI_W, S_DF_TI_R, S_DF_TI_WS, S_DF_TI_M16W, S_DF_TI_M16R, S_DF_TI_BW, S_DF_TI_BWM };
	static const u16 tu[TK_N] = { S_DF_U_LONG, S_DF_U_LONG, S_DF_U_LONG, S_DF_U_LINE, S_DF_U_LINE, S_DF_U_WRITE, S_DF_U_LINE };
	u8 *mem;
	struct bw *t;
	struct tm m;
	u16 keep = sv_set;
	u32 k, i, spec = 0, plain = 0, bank = 4, other = 0, m16b = 0, m16lo = 0, m16hi = 0, pmn, bpo[TK_N];
	int bw_on;
	head(S_DF_H_BW, area, area + AREA - 1);
	if (rok[0x20 / 4] && (rv[0x20 / 4] & 2)) { notdone(S_NOT_RUN, S_DF_O_VRAM, T(S_DF_R_RESET)); return; }
	mem = (u8 *)AllocMem(sizeof(struct bw) + AREA + 64, MEMF_PUBLIC | MEMF_CLEAR);
	if (!mem) { notdone(S_NOT_RUN, S_DF_O_VRAM, T(S_R_NOMEM)); return; }
	t = (struct bw *)mem;
	t->area = area;
	t->wil = rv[0x10 / 4] & 1;
	t->ram = (u32 *)(((u32)(mem + sizeof(struct bw)) + 15) & ~15u);
	t->save = t->ram + 8;
	for (k = 0; k < 4; k++) t->crw[k] = 0x11121314u + k * 0x10101010u;
	sv_set = 0x2700; sv(bw_sv, (u32)t); sv_set = keep;
	for (k = 0; k < 4; k++) P(S_DF_CR, k, t->cr0[k], t->crw[k], t->crr[k]);
	if (t->wil) P(S_DF_PM_WIL, t->pm0 & 1); else P(S_DF_PM, t->pm0 & 1, t->pmw, t->pmr & 1);
	P(S_DF_BWR, t->bw0 & 1, t->bwr & 1);
	/* the map: block k got the write of data bit k */
	for (k = 0; k < 32; k++) {
		const u8 *blk = t->res + k * 16;
		u32 chg = 0, n = 0, want, j;
		for (j = 0; j < 16; j++) if (blk[j] != 0xA5) { chg |= 1u << j; n++; }
		/* plain: longword 0 holds the data, the rest untouched */
		if (be32(blk) == (1u << k) && !(chg & 0xFFF0u)) { plain++; continue; }
		/* specification: n = k / 8 (colour byte), m = k % 8 (longword) when m < 4, else nothing */
		want = (k % 8) < 4 ? 1u << ((k % 8) * 4 + k / 8) : 0;
		if (chg == want && n == (want != 0)) {
			if (!want) { spec++; continue; }
			for (j = 0; j < 4; j++) if (blk[(k % 8) * 4 + k / 8] == (u8)(t->crw[j] >> (24 - 8 * (k / 8)))) break;
			if (j < 4) { spec++; if (bank == 4) bank = j; else if (bank != j) other++; continue; }
		}
		other++;
	}
	bw_on = 0;
	if (plain == 32) P(S_DF_BW_NONE);
	else if (spec == 32 && !other) { P(S_DF_BW_SPEC, bank); bw_on = 1; }
	else {
		P(S_DF_BW_OTHER, spec, plain);
		for (k = 0; k < 32; k++) {
			const u8 *blk = t->res + k * 16;
			u32 chg = 0, j, first = 0;
			for (j = 0; j < 16; j++) if (blk[j] != 0xA5) { if (!chg) first = blk[j]; chg |= 1u << j; }
			P(S_DF_BW_BIT, k, chg, first);
		}
		bw_on = spec > 0;
	}
	for (i = 0; i < 128; i++) if (t->res[512 + i] != 0xA5) { if (!m16b) m16lo = i; m16hi = i; m16b++; }
	if (m16b) P(S_DF_BW_M16, m16b, m16lo, m16hi); else P(S_DF_BW_M16N);
	if (brk()) { FreeMem((u32)mem, sizeof(struct bw) + AREA + 64); return; }
	/* timing: page mode off and on when the register takes a write, else as found */
	head(S_DF_H_TIME);
	pmn = !t->wil && (t->pmr & 1) == t->pmw ? 2 : 1;
	if (pmn == 1) P(S_DF_T_NOPM);
	if (!bw_on) P(S_DF_T_NOBW);
	for (k = 0; k < TK_N; k++) bpo[k] = tu[k] == S_DF_U_LONG ? 4 : 16;
	bpo[TK_BWM] = m16b > 16 ? 64 : 16;
	t->ram[0] = t->ram[1] = t->ram[2] = t->ram[3] = 0x0F0F0F0Fu;
	for (k = 0; k < TK_N && !brk(); k++) {
		u32 pm;
		if ((k == TK_BW || k == TK_BWM) && !bw_on) continue;
		for (pm = 0; pm < pmn; pm++) {
			m.kind = k; m.area = area; m.ram = (u32)t->ram; m.save = t->save;
			m.pm = pmn == 2 ? pm : t->pm0 & 1;
			sv_set = 0x2700; sv(tm_sv, (u32)&m); sv_set = keep;
			P(S_DF_T, T(tn[k]), T(pmn == 1 ? S_DF_ASFOUND : pm ? S_DF_ON : S_DF_OFF),
			  m.n ? (u32)(((u64)m.clk * 1000000000u) / VIA_HZ / m.n) : 0, T(tu[k]),
			  m.clk ? (u32)(((u64)m.n * bpo[k] * VIA_HZ * 100u) / m.clk / 1000000u) : 0);
		}
	}
	FreeMem((u32)mem, sizeof(struct bw) + AREA + 64);
}

static void clut_part(void)
{
	struct cl *c = (struct cl *)AllocMem(sizeof(struct cl), MEMF_PUBLIC | MEMF_CLEAR);
	u8 *pal;
	u16 keep = sv_set;
	u32 i, n = 0, eq = 0, ramp = 1, d;
	head(S_DF_H_CLUT);
	if (!c) { notdone(S_NOT_RUN, S_DF_O_CLUT, T(S_R_NOMEM)); return; }
	pal = (u8 *)AllocMem(768, MEMF_PUBLIC | MEMF_CLEAR);
	sv_set = 0x2700; sv(clut_sv, (u32)c); sv_set = keep;
#define E(i) ((u32)c->r[0][(i) * 3] << 16 | (u32)c->r[0][(i) * 3 + 1] << 8 | c->r[0][(i) * 3 + 2])
	P(S_DF_CL_READ, T(ndiff(c->r[0], c->r[1], 768) ? S_DF_DIFFER : S_DF_EQUAL), E(0), E(1), E(254), E(255));
#undef E
	for (i = 0; i < 768; i++) if (c->r[0][i] != i / 3) ramp = 0;
	P(S_DF_CL_RAMP, yn(ramp));
	if (pal && RTGINFO[0] == 0x52544749u && RTGINFO[6] && RTGINFO[5] == 8 && screen_cols(pal, &n)) {
		for (i = 0; i < n; i++) eq += !ndiff(pal + i * 3, c->r[0] + i * 3, 3);
		P(S_DF_CL_PAL, eq, n);
	}
	/* written back only when the read is the palette in use: the front RTG screen's colours or the ramp */
	if (!ndiff(c->r[0], c->r[1], 768) && ((n && eq == n) || ramp)) {
		c->mode = 1; c->use_nop = 0;
		sv_set = 0x2700; sv(clut_sv, (u32)c); sv_set = keep;
		d = ndiff(c->r[0], c->r[2], 768);
		P(S_DF_CL_W, d);
		if (d) {
			c->use_nop = 1;
			sv_set = 0x2700; sv(clut_sv, (u32)c); sv_set = keep;
			P(S_DF_CL_WN, ndiff(c->r[0], c->r[2], 768));
		}
	} else P(S_DF_CL_NOW);
	if (pal) FreeMem((u32)pal, 768);
	FreeMem((u32)c, sizeof(struct cl));
}

void set_dafb(void)
{
	struct vt v;
	struct ln l;
	u16 keep = sv_set;
	u32 rom, end, base = 0, pic = 0, fb = 0, area;
	int vok = 0;
	int ri = RTGINFO[0] == 0x52544749u;
	P(S_DF_TITLE);
	rom = safe_rd(0x40800000u, 4);
	if (safe_fault) notdone(S_NOT_READ, S_DF_O_ROM, T(S_R_FAULT)); else P(S_DF_ROM, rom);
	end = vram_end();
	if (end > VRAM0) P(S_DF_VRAM, (end - VRAM0) >> 10, end - 1); else P(S_DF_VRAM_NO);
	if (ri) {
		fb = RTGINFO[1]; pic = RTGINFO[2] * RTGINFO[4];
		P(S_DF_FB, fb, RTGINFO[3], RTGINFO[4], RTGINFO[5], RTGINFO[2], yn(RTGINFO[6] != 0));
	} else P(S_DF_FB_NO);
	head(S_DF_H_REGS, DAFB);
	if (show(dreg, NEL(dreg))) { notdone(S_NOT_RUN, S_DF_O_DAFB, T(S_R_FAULT)); return; }
	base = VRAM0 + (rv[0] << 9) + ((rv[1] & 15) << 5);
	P(S_DF_VBASE, base, yn(base == fb));
	{
		u32 c = rv[0x10 / 4];
		P(S_DF_CFG, c & 1, (c >> 1) & 1, (c >> 2) & 1, (c >> 3) & 1, (c >> 4) & 1, ((c >> 5) & 7) + 1);
		P(S_DF_CFG2, (c >> 8) & 1, (c >> 9) & 1, (c >> 10) & 1, (c >> 11) & 1);
	}
	if (brk()) return;
	head(S_DF_H_SW, DAFB + 0x100);
	show(sreg, NEL(sreg));
	if (!vt_get(&v)) {
		vok = vt_ok(&v);
		P(S_DF_VERT, v.vh, v.vh / 2, T(v.vh & 1 ? S_DF_INTERL : S_DF_NONINT), v.val, v.vfp, (v.vfp - v.val) / 2, v.vs);
		P(S_DF_VORD, yn(vok));
	}
	if (brk()) return;
	head(S_DF_H_LINE);
	sv_set = 0x2700; sv(line_sv, (u32)&l); sv_set = keep;
	if (l.chg) P(S_DF_LINE, l.n, l.mn, l.mx, l.chg, (u32)(((u64)l.chg * VIA_HZ) / l.clk));
	else P(S_DF_LINE0, l.n, l.v0);
	if (brk()) return;
	irq_part(&v, vok);
	if (brk()) return;
	area = end > VRAM0 ? pick_area(end, base, pic) : 0;
	if (!area) notdone(S_NOT_RUN, S_DF_O_VRAM, T(S_DF_R_NOAREA));
	else vram_part(area);
	if (brk()) return;
	clut_part();
}

/* ---- HWProbe DISPLAY50 ---- */
struct v50 { struct vt n, o; int back; };
static u32 v50_sv(u32 arg)
{
	struct v50 *s = (struct v50 *)arg;
	const struct vt *v = s->back ? &s->o : &s->n;
	if (!s->back) { DREG(0x14C) = v->vh; DREG(0x150) = v->vs; DREG(0x164) = v->vfpeq; DREG(0x160) = v->vfp; }
	else { DREG(0x160) = v->vfp; DREG(0x164) = v->vfpeq; DREG(0x150) = v->vs; DREG(0x14C) = v->vh; }
	return 0;
}

static void v50_now(void)
{
	struct vt v;
	if (!vt_get(&v)) P(S_D5_NOW, v.vh, v.vs, v.vbpeq, v.vbp, v.val, v.vfp, v.vfpeq);
}

void set_display50(void)
{
	struct v50 s;
	struct irqs as;
	u16 keep = sv_set;
	u32 per, per1, bit, vh, lr, secs = O.secs ? O.secs : 10, i, fh, conf = 0, inter;
	P(S_D5_TITLE);
	if (vt_get(&s.o)) { notdone(S_NOT_RUN, S_D5_O, T(S_D5_R_FAULT)); return; }
	P(S_D5_FOUND, s.o.vh, s.o.vs, s.o.vbpeq, s.o.vbp, s.o.val, s.o.vfp, s.o.vfpeq);
	if (s.o.vh & 1) { notdone(S_NOT_RUN, S_D5_O, T(S_D5_R_INTL)); return; }
	if (!vt_ok(&s.o)) { notdone(S_NOT_RUN, S_D5_O, T(S_D5_R_ORDER)); return; }
	as.mask = safe_rd(DAFB + 0x104, 4) & 7; as.cl = safe_rd(DAFB + 0x118, 4) & 0x7FF; as.al = safe_rd(DAFB + 0x11C, 4) & 0x7FF;
	per = frame_period(&bit);
	sv_set = 0x2700; sv(irq_put_sv, (u32)&as); sv_set = keep;
	if (!per) { notdone(S_NOT_RUN, S_D5_O, T(S_D5_R_PER)); return; }
	lr = (u32)(((u64)(s.o.vh / 2) * VIA_HZ) / per);
	P(S_D5_PER, c2us(per), hz100(per), bit, lr);
	if (hz100(per) < 4000 || hz100(per) > 10000) { notdone(S_NOT_RUN, S_D5_O, T(S_D5_R_RATE)); return; }
	/* 50 Hz: VHLINE x (20 ms / period), the nearest even value; 20 ms = 15667.2 VIA clocks */
	vh = 2u * (u32)(((u64)s.o.vh * 156672u + 10u * per) / (20u * per));
	s.n = s.o;
	s.n.vh = vh;
	s.n.vs = vh - (s.o.vh - s.o.vs);
	s.n.vfp = s.o.val + 1024;
	s.n.vfpeq = s.n.vfp + (s.o.vfpeq - s.o.vfp);
	P(S_D5_PLAN, s.n.vh, s.n.vh / 2, (u32)(((u64)lr * 200u + s.n.vh / 2) / s.n.vh), s.n.vs, s.n.vfp, s.n.vfpeq);
	if (vh > 0xFFF || !vt_ok(&s.n)) { notdone(S_NOT_RUN, S_D5_O, T(S_D5_R_FIT)); return; }
	out_flush();
	s.back = 0;
	sv_set = 0x2700; sv(v50_sv, (u32)&s); sv_set = keep;
	per1 = frame_period(&bit);
	sv_set = 0x2700; sv(irq_put_sv, (u32)&as); sv_set = keep;
	P(S_D5_AFTER, c2us(per1), hz100(per1));
	/* the display took it when the period is 20 ms within 2 %; else back at once */
	if (per1 < 15354u || per1 > 15981u) {
		s.back = 1;
		sv_set = 0x2700; sv(v50_sv, (u32)&s); sv_set = keep;
		per1 = frame_period(&bit);
		sv_set = 0x2700; sv(irq_put_sv, (u32)&as); sv_set = keep;
		P(S_D5_NOTAKE, c2us(per1), hz100(per1));
		v50_now();
		return;
	}
	fh = DOS(-54);                                     /* Input */
	inter = fh && DOS(-216, [RD1] = fh);              /* IsInteractive */
	if (inter) {
		P(S_D5_ASK, secs);
		out_flush();
		for (i = 0; i < secs && !conf && !brk(); i++)
			if (DOS(-204, [RD1] = fh, [RD2] = 1000000)) conf = 1;     /* WaitForChar, 1 s */
		if (conf) { char b[80]; DOS(-42, [RD1] = fh, [RD2] = (u32)b, [RD3] = sizeof b); }
	} else Delay(secs * 50);
	if (conf) { P(S_D5_KEPT); return; }
	s.back = 1;
	sv_set = 0x2700; sv(v50_sv, (u32)&s); sv_set = keep;
	per1 = frame_period(&bit);
	sv_set = 0x2700; sv(irq_put_sv, (u32)&as); sv_set = keep;
	P(inter ? S_D5_NOKEY : S_D5_NOCON, secs, c2us(per1), hz100(per1));
	v50_now();
}
