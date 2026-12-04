/* Hardware probe: TEST set (self-tests) and CACHE set.
 * Blitter: register map and rules of the Amiga Hardware Reference Manual, chapter 6 (BLTCON0 ASH
 * 15-12, USEA/B/C/D 11-8, LF 7-0; BLTCON1 BSH 15-12, DESC bit 1, FCI bit 2, IFE bit 3, EFE bit 4,
 * LINE bit 0, SIGN bit 6, octant bits SUD 4, SUL 3, AUL 2 (hardware/blit.h); line set-up: BLTAPTL =
 * 4*dmin - 2*dmax, BLTAMOD = 4*(dmin - dmax), BLTBMOD = 4*dmin, height dmax + 1, width 2); the
 * reference applies FWM to the first and LWM to the last word of each row, shifts the masked A word
 * (the bits shifted out of the last word of a row enter the first word of the next row),
 * fills right to left with the carry (inclusive: out = bit | carry; exclusive: out = bit ^ carry;
 * carry ^= bit). graphics.library OwnBlitter -456, WaitBlit -228, DisownBlitter -462.
 * Copper: COP2LC $084, COPJMP2 $08A; the next vertical blank restarts the list at COP1LC (HRM 2).
 * Paula: AUD0LC $0A0, AUD0LEN $0A4, AUD0PER $0A6, AUD0VOL $0A8, DMACON $096 (SETCLR, DMAEN, AUD0EN).
 * Cache: exec CacheControl (-648, CACRF_EnableI 1, CACRF_EnableD $100); page cache mode in the page
 * descriptor bits 6-5 (MC68040 UM 3.2.5: 00 write-through, 01 copyback), then CPUSHA and PFLUSHA. */
#include "hwp.h"

#define CUST 0xDFF000u
static void cw(u32 off, u16 v) { R16(CUST + off) = v; }
static void cwl(u32 off, u32 v) { R32(CUST + off) = v; }
static void own(void) { lc(GfxBase, -456, (u32[9]){ 0 }); }
static void wblit(void) { lc(GfxBase, -228, (u32[9]){ 0 }); }
static void disown(void) { lc(GfxBase, -462, (u32[9]){ 0 }); }

static u16 minterm(u16 a, u16 b, u16 c, u8 lf)
{
	u16 d = 0;
	int i;
	for (i = 0; i < 8; i++) if (lf & (1 << i)) d |= (u16)((i & 4 ? a : ~a) & (i & 2 ? b : ~b) & (i & 1 ? c : ~c));
	return d;
}

/* reference of a non-line blit on word arrays (offsets in words, modulos in words) */
struct rb { const u16 *a, *b, *c; u16 *d; int w, h, amod, bmod, cmod, dmod; u16 con0, con1, fwm, lwm; };
static void ref_blit(struct rb *r)
{
	int desc = r->con1 & 2, ash = r->con0 >> 12, bsh = r->con1 >> 12, x, y, st = desc ? -1 : 1;
	int pa = 0, pb = 0, pc = 0, pd = 0;
	u16 prevA = 0, prevB = 0;                           /* bits shifted out of one row go into the next (HRM 6) */
	for (y = 0; y < r->h; y++) {
		u16 fc = (r->con1 >> 2) & 1;
		for (x = 0; x < r->w; x++) {
			u16 ai = r->a[pa], bi = r->b ? r->b[pb] : 0, ci = r->c ? r->c[pc] : 0, as, bs, dd;
			if (x == 0) ai &= r->fwm;
			if (x == r->w - 1) ai &= r->lwm;
			if (!desc) { as = (u16)((((u32)prevA << 16) | ai) >> ash); bs = (u16)((((u32)prevB << 16) | bi) >> bsh); }
			else { as = (u16)((((u32)ai << 16) | prevA) >> (16 - ash)); bs = (u16)((((u32)bi << 16) | prevB) >> (16 - bsh)); }
			prevA = ai; prevB = bi;
			dd = minterm(as, bs, ci, (u8)r->con0);
			if (r->con1 & 0x18) {
				u16 o = 0;
				int j;
				for (j = 0; j < 16; j++) {
					u16 bit = (dd >> j) & 1;
					o |= (u16)(((r->con1 & 8) ? (bit | fc) : (bit ^ fc)) << j);
					fc ^= bit;
				}
				dd = o;
			}
			r->d[pd] = dd;
			pa += st; pb += st; pc += st; pd += st;
		}
		pa += st * r->amod; pb += st * r->bmod; pc += st * r->cmod; pd += st * r->dmod;
	}
}

/* line reference: the HRM algorithm in plane coordinates (rowbytes 8, 64 x 40) */
static void ref_line(u16 *pl, int x1, int y1, int x2, int y2)
{
	int dx = x2 > x1 ? x2 - x1 : x1 - x2, dy = y2 > y1 ? y2 - y1 : y1 - y2, xm = dx >= dy, dmax = xm ? dx : dy, dmin = xm ? dy : dx;
	int err = 4 * dmin - 2 * dmax, sx = x2 >= x1 ? 1 : -1, sy = y2 >= y1 ? 1 : -1, x = x1, y = y1, i;
	for (i = 0; i <= dmax; i++) {
		pl[y * 4 + (x >> 4)] |= (u16)(0x8000 >> (x & 15));
		if (err >= 0) { if (xm) y += sy; else x += sx; err += 4 * (dmin - dmax); }
		else err += 4 * dmin;
		if (xm) x += sx; else y += sy;
	}
}
static void hw_line(u16 *pl, int x1, int y1, int x2, int y2)
{
	int dx = x2 > x1 ? x2 - x1 : x1 - x2, dy = y2 > y1 ? y2 - y1 : y1 - y2, xm = dx >= dy, dmax = xm ? dx : dy, dmin = xm ? dy : dx;
	s32 ap = 4 * dmin - 2 * dmax;
	u16 con1 = (u16)(1 | (ap < 0 ? 0x40 : 0) | (xm ? 0x10 : 0) |
	                 (xm ? ((x2 < x1 ? 4 : 0) | (y2 < y1 ? 8 : 0)) : ((y2 < y1 ? 4 : 0) | (x2 < x1 ? 8 : 0))));
	u32 start = (u32)pl + (u32)y1 * 8 + (u32)(x1 >> 4) * 2;
	own(); wblit();
	cw(0x040, (u16)(((x1 & 15) << 12) | 0x0BCA)); cw(0x042, con1);
	cw(0x044, 0xFFFF); cw(0x046, 0xFFFF); cw(0x074, 0x8000); cw(0x072, 0xFFFF);
	cw(0x060, 8); cw(0x066, 8); cw(0x062, (u16)(4 * dmin)); cw(0x064, (u16)(4 * (dmin - dmax)));
	cwl(0x050, (u32)ap); cwl(0x048, start); cwl(0x054, start);
	cw(0x058, (u16)(((dmax + 1) << 6) | 2));
	wblit(); disown();
}

static void cmp_report(int name, const u16 *got, const u16 *ref, u32 n, u32 *fails)
{
	u32 i, bad = 0, first = 0;
	char ex[100];
	for (i = 0; i < n; i++) if (got[i] != ref[i]) { if (!bad) first = i; bad++; }
	ex[0] = 0;
	if (bad) { sfmt(ex, sizeof ex, S_BL_DIFF, bad, n, first, got[first], ref[first]); (*fails)++; }
	P(S_BL_LINE, T(name), T(bad ? S_FAIL : S_PASS), ex);
}

static void hw_blit(u32 a, u32 b, u32 c, u32 d, int w, int h, int amod, int bmod, int cmod, int dmod, u16 con0, u16 con1, u16 fwm, u16 lwm)
{
	own(); wblit();
	cw(0x040, con0); cw(0x042, con1); cw(0x044, fwm); cw(0x046, lwm);
	cwl(0x050, a); cwl(0x04C, b); cwl(0x048, c); cwl(0x054, d);
	cw(0x064, (u16)(amod * 2)); cw(0x062, (u16)(bmod * 2)); cw(0x060, (u16)(cmod * 2)); cw(0x066, (u16)(dmod * 2));
	cw(0x058, (u16)((h << 6) | w));
	wblit(); disown();
}

static void blit_tests(void)
{
	u16 *m = (u16 *)AllocMem(4096, MEMF_CHIP | MEMF_CLEAR), *ref, *A, *B, *C, *D;
	u32 i, fails = 0;
	static const struct { int x1, y1, x2, y2, name; } ln[5] = {
		{ 3, 5, 40, 5, S_BL_T6 }, { 10, 2, 10, 30, S_BL_T7 }, { 20, 0, 50, 30, S_BL_T8 }, { 0, 3, 60, 20, S_BL_T9 }, { 30, 39, 21, 0, S_BL_T10 } };
	head(S_H_BLIT);
	if (!m || !GfxBase) { notdone(S_NOT_RUN, S_BL_O, T(S_R_NOMEM)); FreeMem((u32)m, 4096); return; }
	A = m; B = m + 256; C = m + 512; D = m + 768; ref = m + 1024;         /* 160 words each at most */
	for (i = 0; i < 60; i++) { A[i] = (u16)(i * 0x1357 + 0x2468); B[i] = (u16)(i * 0x0F0F ^ 0xA5A5); C[i] = (u16)(i * 0x3C3C + 0x0101); }
	{
		struct rb r = { A, 0, 0, ref, 4, 10, 2, 0, 0, 2, 0x49F0, 0x0000, 0x0FFF, 0xFFF0 };
		for (i = 0; i < 60; i++) D[i] = ref[i] = 0;
		ref_blit(&r);
		hw_blit((u32)A, 0, 0, (u32)D, 4, 10, 2, 0, 0, 2, 0x49F0, 0x0000, 0x0FFF, 0xFFF0);
		cmp_report(S_BL_T1, D, ref, 60, &fails);
	}
	{
		struct rb r = { A + 59, 0, 0, ref + 59, 4, 10, 2, 0, 0, 2, 0x39F0, 0x0002, 0xFFFF, 0xFFFF };
		for (i = 0; i < 60; i++) D[i] = ref[i] = 0;
		ref_blit(&r);
		hw_blit((u32)(A + 59), 0, 0, (u32)(D + 59), 4, 10, 2, 0, 0, 2, 0x39F0, 0x0002, 0xFFFF, 0xFFFF);
		cmp_report(S_BL_T2, D, ref, 60, &fails);
	}
	{
		struct rb r = { A, B, C, ref, 5, 10, 1, 1, 1, 1, 0x2FCA, 0x5000, 0xFFFF, 0xFFFF };
		for (i = 0; i < 60; i++) D[i] = ref[i] = 0;
		ref_blit(&r);
		hw_blit((u32)A, (u32)B, (u32)C, (u32)D, 5, 10, 1, 1, 1, 1, 0x2FCA, 0x5000, 0xFFFF, 0xFFFF);
		cmp_report(S_BL_T3, D, ref, 60, &fails);
	}
	for (i = 0; i < 2; i++) {
		u32 k;
		u16 con1 = (u16)(0x0002 | (i ? 0x10 : 0x08));
		struct rb r = { A + 59, 0, 0, ref + 59, 6, 10, 0, 0, 0, 0, 0x09F0, con1, 0xFFFF, 0xFFFF };
		for (k = 0; k < 60; k++) { A[k] = (u16)((k % 6 == 1) ? 0x0810 : (k % 6 == 4) ? 0x4002 : 0); D[k] = ref[k] = 0; }
		ref_blit(&r);
		hw_blit((u32)(A + 59), 0, 0, (u32)(D + 59), 6, 10, 0, 0, 0, 0, 0x09F0, con1, 0xFFFF, 0xFFFF);
		cmp_report(i ? S_BL_T5 : S_BL_T4, D, ref, 60, &fails);
	}
	for (i = 0; i < 5; i++) {
		u32 k;
		for (k = 0; k < 160; k++) D[k] = ref[k] = 0;
		ref_line(ref, ln[i].x1, ln[i].y1, ln[i].x2, ln[i].y2);
		hw_line(D, ln[i].x1, ln[i].y1, ln[i].x2, ln[i].y2);
		cmp_report(ln[i].name, D, ref, 160, &fails);
	}
	FreeMem((u32)m, 4096);
}

/* ---------------- copper ---------------- */
void cop_server(void);
struct cops { u32 n; u16 t2[8], vh[8]; };
static void copper_test(void)
{
	u16 *cl = (u16 *)AllocMem(32, MEMF_CHIP);
	u8 is[22];
	struct cops cs;
	u32 old2 = ((u32)R16(CUST + 0x084) << 16) | R16(CUST + 0x086), i;
	head(S_H_COPT);
	if (!cl) { notdone(S_NOT_RUN, S_CT_O, T(S_R_NOMEM)); return; }
	if (RTGINFO[0] == 0x52544749 && RTGINFO[6]) { notdone(S_NOT_MEASURED, S_CT_O, T(S_CT_R_RTG)); FreeMem((u32)cl, 32); return; }
	cl[0] = 0x6401; cl[1] = 0xFFFE; cl[2] = 0x009C; cl[3] = 0x8010;
	cl[4] = 0xC801; cl[5] = 0xFFFE; cl[6] = 0x009C; cl[7] = 0x8010;
	cl[8] = 0xFFFF; cl[9] = 0xFFFE;
	mset(&cs, 0, sizeof cs);
	mset(is, 0, sizeof is);
	is[8] = 2; *(u32 *)(is + 14) = (u32)&cs; *(u32 *)(is + 18) = (u32)cop_server;
	EXEC(-168, [RD0] = 4, [RA1] = (u32)is);              /* AddIntServer(INTB_COPER) */
	Delay(1);
	cwl(0x084, (u32)cl);
	cw(0x08A, 0);
	Delay(3);
	cwl(0x084, old2);
	EXEC(-174, [RD0] = 4, [RA1] = (u32)is);              /* RemIntServer */
	P(S_CT_RES, cs.n);
	for (i = 0; i < cs.n && i < 8; i++) P(S_CT_EV, i, cs.vh[i], cs.t2[i]);
	if (cs.n >= 2) P(S_CT_GAP, (u32)((u16)(cs.t2[0] - cs.t2[1])) * 1000000u / VIA_HZ);
	P(S_CT_RESTORE, old2);
	FreeMem((u32)cl, 32);
}

/* ---------------- Paula DMA ---------------- */
/* Paula channel 0 DMA through the extension (cart/paula.c): its audio interrupts in 1 s against
 * 3546895 / (period * length) per second; returns 0 or -1, *got and *want the counts */
int paula_rate(u32 *got, u32 *want)
{
	u8 io[68], map[1] = { 1 };
	s8 *w = (s8 *)AllocMem(64, MEMF_CHIP);
	u32 port = CreateMsgPort(), i, c0, fq, ms;
	s32 e;
	u64 e0;
	int r = -1;
	*got = *want = 0;
	if (!w || !port || !dx_ok()) goto out;
	for (i = 0; i < 64; i++) w[i] = (s8)(i < 32 ? 60 : -60);
	mset(io, 0, 68);
	io[8] = 5; *(u32 *)(io + 14) = port; *(u16 *)(io + 18) = 68; *(u32 *)(io + 34) = (u32)map; *(u32 *)(io + 38) = 1;
	e = (s32)(s8)OpenDevice(T(S_DEV_AUDIO), 0, (u32)io, 0);
	if (e) goto out;
	cwl(0x0A0, (u32)w); cw(0x0A4, 32); cw(0x0A6, 254); cw(0x0A8, 48);
	c0 = dx_get(D_AUD_IRQS, 0);
	e0 = eclock(&fq);
	cw(0x096, 0x8201);
	Delay(50);
	cw(0x096, 0x0001);
	ms = ms_since(e0, fq);
	cw(0x0A8, 0);
	*got = dx_get(D_AUD_IRQS, 0) - c0;
	*want = ms * (3546895u / (254u * 64u)) / 1000u;
	*(u32 *)(io + 24) = 1;
	CloseDevice((u32)io);
	r = 0;
out:
	FreeMem((u32)w, 64);
	DeleteMsgPort(port);
	return r;
}

static void paula_test(void)
{
	u8 io[68], map[1] = { 1 };
	s8 *w = (s8 *)AllocMem(64, MEMF_CHIP);
	u32 port = CreateMsgPort(), i, c0, fq, ms;
	s32 e;
	u64 e0;
	head(S_H_PAULAT);
	if (!w || !port) { notdone(S_NOT_RUN, S_PA_O, T(S_R_NOMEM)); goto out; }
	for (i = 0; i < 64; i++) w[i] = (s8)(i < 32 ? 60 : -60);
	mset(io, 0, 68);
	io[8] = 5; *(u32 *)(io + 14) = port; *(u16 *)(io + 18) = 68; *(u32 *)(io + 34) = (u32)map; *(u32 *)(io + 38) = 1;
	e = (s32)(s8)OpenDevice(T(S_DEV_AUDIO), 0, (u32)io, 0);
	if (e) { notdone(S_NOT_ALLOCATED, S_PA_O, ioerr_text(e)); goto out; }
	cwl(0x0A0, (u32)w); cw(0x0A4, 32); cw(0x0A6, 254); cw(0x0A8, 48);
	c0 = dx_get(D_AUD_IRQS, 0);
	e0 = eclock(&fq);
	cw(0x096, 0x8201);
	Delay(50);
	cw(0x096, 0x0001);
	ms = ms_since(e0, fq);
	cw(0x0A8, 0);
	P(S_PA_RES, 254u, 32u, dx_get(D_AUD_IRQS, 0) - c0, ms, 3546895u / (254u * 64u));
	*(u32 *)(io + 24) = 1;
	CloseDevice((u32)io);
out:
	FreeMem((u32)w, 64);
	DeleteMsgPort(port);
}

/* ---------------- fast RAM ---------------- */
static void mem_test(void)
{
	static u32 blk[64][2];
	u32 nb = 0, i, a, errs = 0, kb = 0, cap = O.size ? O.size * 1024 : 0xFFFFFFFF, fq;
	u64 e0;
	head(S_H_MEMT);
	while (nb < 64 && kb * 1024 < cap) {
		u32 lg = AvailMem(MEMF_FAST | MEMF_LARGEST), sz;
		if (AvailMem(MEMF_FAST) < 0x180000 || lg < 0x20000) break;
		sz = lg - 0x10000; if (sz > 0x400000) sz = 0x400000; if (sz > cap - kb * 1024) sz = cap - kb * 1024;
		sz &= ~0xFFFu;
		if (!sz) break;
		a = AllocMem(sz, MEMF_FAST);
		if (!a) break;
		blk[nb][0] = a; blk[nb][1] = sz; nb++; kb += sz >> 10;
	}
	e0 = eclock(&fq);
	for (i = 0; i < nb && !brk(); i++) {
		volatile u32 *p = (volatile u32 *)blk[i][0];
		u32 n = blk[i][1] / 4, k, be = 0, pass;
		for (k = 0; k < 32; k++) { p[0] = 1u << k; if (p[0] != 1u << k) { if (be < 4) P(S_MT_ERR, (u32)p, p[0], 1u << k); be++; } }
		for (pass = 0; pass < 2; pass++) {
			u32 x = pass ? 0xFFFFFFFF : 0;
			for (k = 0; k < n; k++) p[k] = ((u32)(p + k) ^ 0x55AA33CC) ^ x;
			for (k = 0; k < n; k++) { u32 v = p[k], want = ((u32)(p + k) ^ 0x55AA33CC) ^ x; if (v != want) { if (be < 4) P(S_MT_ERR, (u32)(p + k), v, want); be++; } }
		}
		P(S_MT_BLK, blk[i][0], blk[i][0] + blk[i][1] - 1, be);
		errs += be;
	}
	P(S_MT_SUM, kb, ms_since(e0, fq), nb, errs);
	for (i = 0; i < nb; i++) FreeMem(blk[i][0], blk[i][1]);
}

/* ---------------- SCSI read verify ---------------- */
s32 scmd(u32 io, const u8 *cdb, u32 clen, u8 *buf, u32 len, int rd, u32 *act, u8 *st);
u32 scsi_open(u32 id, u32 io, s32 *err);
int inquiry(u32 io, u8 *b, char *ven, char *prod, char *rev, int show);
static void scsi_verify(void)
{
	u32 id, io[12], kb = O.size ? O.size : 2048, act;
	u8 *b1 = (u8 *)AllocMem(65536 * 2, MEMF_PUBLIC), st;
	char v[10], p[18], r[6];
	s32 e;
	head(S_H_SCSIV);
	if (!b1) { notdone(S_NOT_RUN, S_SC_O_RATE, T(S_R_NOMEM)); return; }
	for (id = 0; id < 7 && !brk(); id++) {
		u32 off, bad = 0, same;
		u8 cdb[10] = { 0x28, 0, 0, 0, 0, 0, 0, 0, 128, 0 };
		if (!scsi_open(id, (u32)io, &e)) continue;
		if (inquiry((u32)io, b1, v, p, r, 0) != 0) { CloseDevice((u32)io); continue; }
		for (off = 0; off < kb; off += 64) {
			u32 k;
			*(u16 *)((u32)io + 28) = 2; io[10] = (u32)b1; io[9] = 65536; io[11] = off * 1024;
			if (DoIO((u32)io)) break;
			io[10] = (u32)(b1 + 65536);
			if (DoIO((u32)io)) break;
			for (k = 0; k < 128; k++) if (mcmp(b1 + k * 512, b1 + 65536 + k * 512, 512)) bad++;
		}
		*(u16 *)((u32)io + 28) = 2; io[10] = (u32)b1; io[9] = 65536; io[11] = 0;
		DoIO((u32)io);
		e = scmd((u32)io, cdb, 10, b1 + 65536, 65536, 1, &act, &st);
		same = !e && !st && act == 65536 && !mcmp(b1, b1 + 65536, 65536);
		P(S_SV_RES, id, off, bad, T(same ? S_SV_SAME : S_SV_DIFF));
		CloseDevice((u32)io);
	}
	FreeMem((u32)b1, 65536 * 2);
}

s32 tone(u32 hz, u32 ms, u32 *meas);
void timers_measure(void);
void serial_loop(int ext);
void set_test(void)
{
	u32 meas, s0;
	s32 e;
	blit_tests(); if (brk()) return;
	copper_test(); if (brk()) return;
	head(S_H_CIAT); timers_measure(); if (brk()) return;
	head(S_H_AUDT);
	s0 = dx_get(D_SAMPLES, 0);
	e = tone(1000, 1000, &meas);
	P(S_TONE, 1000u, 1000u, e, meas, dx_get(D_SAMPLES, 0) - s0);
	paula_test(); if (brk()) return;
	serial_loop(0); if (brk()) return;
	mem_test(); if (brk()) return;
	scsi_verify();
}

/* ---------------- CACHE ---------------- */
u32 bench(int k, u8 *buf)                           /* microseconds, timed on VIA1 timer 2 (polled between 4 KB chunks) */
{
	u32 r, i, j, s = 0;
	struct clk c;
	volatile u32 sink;
	clk_start(&c);
	if (k == 0) { u32 x = 1, y = 3; for (j = 0; j < 64; j++) { for (i = 0; i < 65536; i++) { x += y; y ^= x >> 3; } clk_poll(&c); } sink = x + y; }
	else if (k == 1) { for (r = 0; r < 1024; r++) { for (i = 0; i < 1024; i++) s += ((volatile u32 *)buf)[i]; clk_poll(&c); } sink = s; }
	else if (k == 2) { for (r = 0; r < 8; r++) for (j = 0; j < 131072; j += 1024) { for (i = j; i < j + 1024; i++) s += ((volatile u32 *)buf)[i]; clk_poll(&c); } sink = s; }
	else if (k == 3) { for (r = 0; r < 8; r++) for (j = 0; j < 131072; j += 1024) { for (i = j; i < j + 1024; i++) ((volatile u32 *)buf)[i] = i; clk_poll(&c); } }
	else { for (r = 0; r < 8; r++) for (j = 0; j < 65536; j += 1024) { for (i = j; i < j + 1024; i++) ((volatile u32 *)buf)[65536 + i] = ((volatile u32 *)buf)[i]; clk_poll(&c); } }
	(void)sink;
	return (u32)(((u64)clk_poll(&c) * 1000000u) / VIA_HZ);
}

/* page descriptor address of a logical address (4 KB pages; 0 = not found) */
u32 pdesc(u32 urp, u32 la)
{
	u32 rd = R32(TAB_LOG(urp) + (la >> 25) * 4), pd, d;
	if (!(rd & 2)) return 0;
	pd = R32(TAB_LOG(rd & 0xFFFFFE00) + ((la >> 18) & 0x7F) * 4);
	if (!(pd & 2)) return 0;
	d = TAB_LOG(pd & 0xFFFFFF00) + ((la >> 12) & 0x3F) * 4;
	if ((R32(d) & 3) == 2) d = TAB_LOG(R32(d) & ~3u);
	return (R32(d) & 1) ? d : 0;
}

void set_cache(void)
{
	u32 r[16], cacr0, raw, a, i, k, n = 0, t[5], pd[132], pv[132], ok = 1;
	u8 *buf;
	static const u16 cname[5] = { S_CH_C0, S_CH_C1, S_CH_C2, S_CH_C3, S_CH_C4 };
	sv(cpu_regs, (u32)r);
	cacr0 = CacheControl(0, 0);
	head(S_H_CACHE, r[0]);
	raw = AllocMem(512 * 1024 + 8192, MEMF_FAST);
	if (!raw) raw = AllocMem(512 * 1024 + 8192, MEMF_PUBLIC);
	if (!raw) { notdone(S_NOT_RUN, S_CH_O, T(S_R_NOMEM)); return; }
	buf = (u8 *)((raw + 4095) & ~4095u);
	if (r[1] & 0x8000 && !(r[1] & 0x4000))
		for (a = (u32)buf; a < (u32)buf + 512 * 1024 && n < 132; a += 4096) { pd[n] = pdesc(r[6], a); if (!pd[n]) { ok = 0; break; } pv[n] = R32(pd[n]); n++; }
	else ok = 0;
	P(S_CH_PGM, (u32)buf, ok ? T(((pv[0] >> 5) & 3) == 0 ? S_CM_WT : ((pv[0] >> 5) & 3) == 1 ? S_CM_CB : ((pv[0] >> 5) & 3) == 2 ? S_CM_NCS : S_CM_NC) : T(S_CH_R_PT));
	P(S_CH_UNIT);
	P(S_CH_HEAD, T(S_EMPTY), T(S_CH_ALU), T(S_CH_R4), T(S_CH_R512), T(S_CH_W512), T(S_CH_CPY));
	for (k = 0; k < 5 && !brk(); k++) {
		if (k == 1) CacheControl(0, 0x100);
		if (k == 2) CacheControl(0, 0x101);
		if (k == 3) CacheControl(cacr0, 0xFFFFFFFF);
		if (k >= 3) {
			if (!ok) { notdone(S_NOT_RUN, S_CH_O, T(S_CH_R_PT)); continue; }
			sv(cache_push, 0);
			for (i = 0; i < n; i++) if (safe_wr(pd[i], 4, (pv[i] & ~0x60u) | (k == 3 ? 0x00 : 0x20))) { ok = 0; break; }
			sv(cache_push, 0);
			if (!ok) { for (i = 0; i < n; i++) safe_wr(pd[i], 4, pv[i]); sv(cache_push, 0); notdone(S_NOT_RUN, S_CH_O, T(S_CH_R_WP)); continue; }
		}
		for (i = 0; i < 5; i++) t[i] = bench((int)i, buf);
		P(S_CH_ROW, T(cname[k]), t[0], t[1], t[2], t[3], t[4]);
	}
	CacheControl(cacr0, 0xFFFFFFFF);
	if (n) { sv(cache_push, 0); for (i = 0; i < n; i++) safe_wr(pd[i], 4, pv[i]); sv(cache_push, 0); }
	sv(cpu_regs, (u32)r);
	P(S_CH_REST, r[0], n ? T(((pv[0] >> 5) & 3) == 0 ? S_CM_WT : ((pv[0] >> 5) & 3) == 1 ? S_CM_CB : ((pv[0] >> 5) & 3) == 2 ? S_CM_NCS : S_CM_NC) : T(S_CH_R_PT));
	FreeMem(raw, 512 * 1024 + 8192);
}
