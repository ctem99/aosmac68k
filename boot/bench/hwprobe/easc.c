/* Hardware probe: sound chip set (HWProbe EASC), analysis/gap-plan.md H4 (possibilities.md section 5 question 8,
 * BN7; docs/diagnostics.md "PDMA, EASC and NMI sets").
 * Registers ([EASC]: bitsavers mess/Enhanced_Apple_Sound_Chip_EASC.html; NetBSD sys/arch/mac68k/obio/ascreg.h 1.5):
 * $800 version ($B0; NetBSD reads recorded samples at FIFO_A_ALT $1000 on version $BB, at $000 otherwise), $801
 * mode (1 FIFO), $803 bit 7 FIFO clear, $804 FIFO status (bit 0 A half, 1 A full/empty, 2 B half, 3 B full/empty),
 * $806 volume, $807 clock rate, $80A channel A play/record (bit 0 record, bit 1 22 kHz against 11 kHz); per FIFO
 * (A +$F00, B +$F20): +0/+1 write pointer, +2/+3 read pointer, +4/+5 sample-rate time increment, +6 left and +7
 * right volume (Apple's "scale"), +8 FIFO control, +9 interrupt control.
 * Apple's set-up (System 7.1 SndPrimitives.a BatmanInitSoundHW/FinishBatmanInit, lines 704-735): scale A $7F/$00
 * and B $00/$7F ("pan channel A full left"), interrupt control 1 ("mask sound interrupts"; [EASC] calls bit 0 an
 * enable), $80A = 2 ("play mode at 22KHz"), FIFO control 0 ("force Batman to do mode-change housekeeping"),
 * increment $812F ("22.254.5454 kHz"), FIFO control $80 ("Sample Rate Conversion"; [EASC]: CD-XA decompression).
 * Every step writes in that order and puts back what it found; interrupt control is not written.
 * The rate of an increment: an output engine at 44100 Hz with a 16-bit fraction gives 44100 x increment / 65536
 * ($812F: 22254.4 Hz), an inference (possibilities.md section 1.1) that each step measures two ways: the bytes
 * FIFO B takes, refilled by 256 whenever status bit 2 shows it less than half full, between the first and the last
 * refill; and the movement of the read pointers. Record: the movement of A's write pointer over the first 40 ms
 * after a clear (1024 samples last 46 ms at 22 kHz), the status bits per 1 ms, 512 samples read at the end.
 * qemu hw/audio/asc.c takes 22257 bytes a second whatever the increment, keeps $80A and the +$F00 registers as
 * written (the pointers do not move) and has no record path.
 * Every step runs at IPL 5 under Forbid with the extension's mixer held (devs.h dev_lock), as the SOUND set's
 * timeline; the VIA1 tick (IPL 6) goes on. */
#include "hwp.h"

#define XA 0xF00
#define XB 0xF20
static const s8 sine[32] = { 0, 20, 38, 56, 71, 83, 92, 98, 100, 98, 92, 83, 71, 56, 38, 20,
                             0, -20, -38, -56, -71, -83, -92, -98, -100, -98, -92, -83, -71, -56, -38, -20 };

struct found { u8 r80a, f08, f28, sa[2], sb[2]; u16 ia, ib; };
static struct found F;

struct es {
	/* in */
	u16 inc; u8 rec, tone, al, ar, bl, br; u32 ms, ptr_ms;
	/* out */
	u32 fed_a, fed_b, refills, tr0, tr1, nms, bitn[4], bitfirst[4], pt, pa_w, pa_r, pb_r, pa_w_ch, pb_r_ch;
	u8 sc[4], rd[512];
	u32 phase;
};

static u16 ptr(u32 base, u32 o) { return (u16)(((R8(ASC + base + o) << 8) | R8(ASC + base + o + 1)) & 0x3FF); }
static u8 sample(struct es *x, int on)
{
	u8 v = 0x80;
	if (on) { v = (u8)(0x80 + sine[(x->phase >> 16) & 31]); x->phase += 41463u; }    /* 440 Hz at 22254.5 Hz: 440 x 32 x 65536 / 22254.5 */
	return v;
}
static void setup(u8 r80a, u16 inc_a, u16 inc_b, u8 al, u8 ar, u8 bl, u8 br)
{
	u8 c = R8(ASC + 0x803);
	R8(ASC + 0x80A) = r80a;
	R8(ASC + XA + 8) = 0; R8(ASC + XB + 8) = 0;
	R16(ASC + XA + 4) = inc_a; R16(ASC + XB + 4) = inc_b;
	R8(ASC + XA + 6) = al; R8(ASC + XA + 7) = ar; R8(ASC + XB + 6) = bl; R8(ASC + XB + 7) = br;
	R8(ASC + XA + 8) = F.f08; R8(ASC + XB + 8) = F.f28;
	R8(ASC + 0x803) = c | 0x80; R8(ASC + 0x803) = c & 0x7F;          /* FIFO pointers pulsed, other bits kept */
}

static u32 step_sv(u32 a)
{
	struct es *x = (struct es *)a;
	struct clk k;
	u32 dur = x->ms * (VIA_HZ / 1000), pdur = x->ptr_ms * (VIA_HZ / 1000), now, next = 0, nextp = 0, i, b;
	u16 aw, ar, br, v;
	u8 acc = 0;
	setup(x->rec, x->inc, x->inc, x->al, x->ar, x->bl, x->br);
	x->sc[0] = R8(ASC + XA + 6); x->sc[1] = R8(ASC + XA + 7); x->sc[2] = R8(ASC + XB + 6); x->sc[3] = R8(ASC + XB + 7);
	for (i = 0; i < 512; i++) {
		if (!x->rec) { R8(ASC + (x->fed_a & 0x3FF)) = sample(x, x->tone == 1); x->fed_a++; }
		R8(ASC + 0x400 + (x->fed_b & 0x3FF)) = sample(x, x->tone == 2); x->fed_b++;
	}
	aw = ptr(XA, 0); ar = ptr(XA, 2); br = ptr(XB, 2);
	clk_start(&k);
	for (;;) {
		u8 s;
		now = clk_poll(&k);
		if (now > dur) break;
		s = R8(ASC + 0x804);
		acc |= s;
		if (s & 4) {                                    /* FIFO B less than half full: 256 bytes more */
			if (!x->refills) x->tr0 = now;
			x->tr1 = now; x->refills++;
			for (i = 0; i < 256; i++) {
				if (!x->rec) { R8(ASC + (x->fed_a & 0x3FF)) = sample(x, x->tone == 1); x->fed_a++; }
				R8(ASC + 0x400 + (x->fed_b & 0x3FF)) = sample(x, x->tone == 2); x->fed_b++;
			}
		}
		if (now >= nextp && now <= pdur) {               /* the pointers every 1 ms within the pointer window */
			nextp += VIA_HZ / 1000;
			v = ptr(XA, 0); if (v != aw) x->pa_w_ch++; x->pa_w += (u16)(v - aw) & 0x3FF; aw = v;
			v = ptr(XA, 2); x->pa_r += (u16)(v - ar) & 0x3FF; ar = v;
			v = ptr(XB, 2); if (v != br) x->pb_r_ch++; x->pb_r += (u16)(v - br) & 0x3FF; br = v;
			x->pt = now;
		}
		if (now >= next) {
			for (b = 0; b < 4; b++) if ((acc >> b) & 1) { if (!x->bitn[b]) x->bitfirst[b] = x->nms; x->bitn[b]++; }
			acc = 0; x->nms++; next += VIA_HZ / 1000;
		}
	}
	if (x->rec) for (i = 0; i < 512; i++) x->rd[i] = R8(ASC + (i & 0x3FF));
	setup(F.r80a, F.ia, F.ib, F.sa[0], F.sa[1], F.sb[0], F.sb[1]);
	return 0;
}

static const struct dx_ent *lk;
static int audio_idle(void)
{
	int c;
	for (c = 0; c < 4; c++) if (dx_get(D_A_CUR, c) || dx_get(D_P_MODE, c)) return 0;
	return 1;
}
/* one step with the mixer held: 0, or -1 (the mixer busy: reported) */
static int run_step(struct es *x)
{
	Forbid();
	if (R8(lk->addr)) { Permit(); notdone(S_NOT_RUN, S_EA_O_STEP, T(S_SN_R_LOCK)); return -1; }
	R8(lk->addr) = 1;
	sv_set = 0x2500;
	sv(step_sv, (u32)x);
	sv_set = 0x2700;
	R8(lk->addr) = 0;
	Permit();
	return 0;
}

static u32 hz(u32 bytes, u32 clk) { return clk ? (u32)(((u64)bytes * VIA_HZ) / clk) : 0; }

static void bits_show(const struct es *x)
{
	u32 b;
	for (b = 0; b < 4; b++) {
		if (!x->bitn[b]) P(S_SN_BIT0, b);
		else P(S_SN_BIT, b, x->bitfirst[b], x->bitn[b], x->nms);
	}
}
static void rate_show(const struct es *x)
{
	if (x->refills >= 2) P(S_EA_REFILL, x->refills, hz(256u * (x->refills - 1), x->tr1 - x->tr0));
	else P(S_EA_NOREFILL, x->refills);
	if (x->pb_r_ch) P(S_EA_PTR, T(S_EA_P_BR), x->pb_r, (u32)(((u64)x->pt * 1000u) / VIA_HZ), hz(x->pb_r, x->pt));
	else P(S_EA_PTR0, T(S_EA_P_BR));
}
static void rec_show(const struct es *x)
{
	u32 i, mn = 255, mx = 0, sum = 0, nd = 0, seen[8];
	char h[64];
	if (x->pa_w_ch) P(S_EA_PTR, T(S_EA_P_AW), x->pa_w, (u32)(((u64)x->pt * 1000u) / VIA_HZ), hz(x->pa_w, x->pt));
	else P(S_EA_PTR0, T(S_EA_P_AW));
	bits_show(x);
	mset(seen, 0, sizeof seen);
	for (i = 0; i < 512; i++) {
		u8 v = x->rd[i];
		if (v < mn) mn = v;
		if (v > mx) mx = v;
		sum += v;
		if (!(seen[v >> 5] & (1u << (v & 31)))) { seen[v >> 5] |= 1u << (v & 31); nd++; }
	}
	h[0] = 0;
	for (i = 0; i < 16; i++) sfmt(h + slen(h), sizeof h - slen(h), S_F_HEXB, x->rd[i]);
	P(S_EA_SAMPLES, mn, mx, sum / 512, nd, h);
}

static void easc_rates(void)
{
	static const u16 inc[8] = { 0, 0x2000, 0x4000, 0x8000, 0x812F, 0xC000, 0xE000, 0xFFFF };
	static struct es x;
	u32 i;
	head(S_EA_H_RATE);
	for (i = 0; i < 8 && !brk(); i++) {
		u16 v = i ? inc[i] : F.ib;
		mset(&x, 0, sizeof x);
		x.inc = v; x.rec = F.r80a & ~1u; x.al = F.sa[0]; x.ar = F.sa[1]; x.bl = F.sb[0]; x.br = F.sb[1];
		x.ms = 400; x.ptr_ms = 400;
		if (run_step(&x)) return;
		P(S_EA_INC, v, T(i ? S_EMPTY : S_EA_ASFOUND), (u32)((44100u * (u64)v * 100u) / 65536u));
		rate_show(&x);
		Delay(5);
	}
}

static void easc_pan(void)
{
	static const u8 st[6][5] = {       /* tone on A (1) or B (2), A left, A right, B left, B right */
		{ 1, 0x7F, 0, 0, 0 }, { 1, 0, 0x7F, 0, 0 }, { 1, 0x7F, 0x7F, 0, 0 }, { 1, 0x40, 0x40, 0, 0 },
		{ 2, 0, 0, 0x7F, 0 }, { 2, 0, 0, 0, 0x7F } };
	static struct es x;
	u32 i;
	head(S_EA_H_PAN);
	P(S_EA_LISTEN);
	out_flush();
	Delay(100);
	for (i = 0; i < 6 && !brk(); i++) {
		mset(&x, 0, sizeof x);
		x.inc = F.ib; x.rec = F.r80a & ~1u; x.tone = st[i][0];
		x.al = st[i][1]; x.ar = st[i][2]; x.bl = st[i][3]; x.br = st[i][4];
		x.ms = 1000; x.ptr_ms = 0;
		P(S_EA_PANSTEP, i + 1, x.tone == 1 ? 'A' : 'B', x.al, x.ar, x.bl, x.br);
		out_flush();
		if (run_step(&x)) return;
		P(S_EA_PANBACK, x.sc[0], x.sc[1], x.sc[2], x.sc[3], T(x.sc[0] == x.al && x.sc[1] == x.ar && x.sc[2] == x.bl && x.sc[3] == x.br ? S_DF_EQUAL : S_DF_DIFFER));
		Delay(25);
	}
}

static void easc_record(void)
{
	static const u8 rv[3] = { 1, 3, 3 };
	static struct es x;
	u32 i;
	head(S_EA_H_REC);
	if (F.r80a & 1) { notdone(S_NOT_RUN, S_EA_O_REC, T(S_EA_R_RECON)); return; }
	for (i = 0; i < 3 && !brk(); i++) {
		mset(&x, 0, sizeof x);
		x.inc = F.ib; x.rec = rv[i]; x.tone = i == 2 ? 2 : 0;
		x.al = F.sa[0]; x.ar = F.sa[1]; x.bl = F.sb[0]; x.br = F.sb[1];
		x.ms = i == 2 ? 300 : 150; x.ptr_ms = 40;
		if (run_step(&x)) return;
		P(S_EA_RECSTEP, rv[i], T(rv[i] & 2 ? S_EA_22K : S_EA_11K), T(i == 2 ? S_EA_WITHB : S_EMPTY));
		rec_show(&x);
		if (i == 2) rate_show(&x);
		Delay(5);
	}
	if (R8(ASC + 0x800) == 0xBB) {                     /* NetBSD's record address on this version */
		u32 v = safe_rd(ASC + 0x1000, 1);
		if (safe_fault) P(S_EA_ALT_F); else P(S_EA_ALT, v);
	}
}

void set_easc(void)
{
	u8 ver = R8(ASC + 0x800);
	u32 i;
	head(S_EA_TITLE);
	P(S_EA_REGS, ver, R8(ASC + 0x801), R8(ASC + 0x802), R8(ASC + 0x803), R8(ASC + 0x806), R8(ASC + 0x807), R8(ASC + 0x80A), R8(ASC + 0x80F));
	for (i = 0; i < 2; i++) {
		u32 b = i ? XB : XA;
		P(S_EA_FIFO, i ? 'B' : 'A', ptr(b, 0), ptr(b, 2), R16(ASC + b + 4), R8(ASC + b + 6), R8(ASC + b + 7), R8(ASC + b + 8), R8(ASC + b + 9));
	}
	if ((ver & 0xF0) != 0xB0) { notdone(S_NOT_RUN, S_EA_O_STEP, T(S_EA_R_VER), ver); return; }
	lk = dx_find(D_DEV_LOCK);
	if (!dx_ok() || !lk) { notdone(S_NOT_RUN, S_EA_O_STEP, T(S_R_NODIAG)); return; }
	if (R8(ASC + 0x801) != 1) { notdone(S_NOT_RUN, S_EA_O_STEP, T(S_SN_R_MODE)); return; }
	if (!audio_idle()) { notdone(S_NOT_RUN, S_EA_O_STEP, T(S_SN_R_PLAY)); return; }
	F.r80a = R8(ASC + 0x80A); F.f08 = R8(ASC + XA + 8); F.f28 = R8(ASC + XB + 8);
	F.ia = R16(ASC + XA + 4); F.ib = R16(ASC + XB + 4);
	F.sa[0] = R8(ASC + XA + 6); F.sa[1] = R8(ASC + XA + 7); F.sb[0] = R8(ASC + XB + 6); F.sb[1] = R8(ASC + XB + 7);
	easc_rates();
	if (!brk()) easc_pan();
	if (!brk()) easc_record();
	P(S_EA_BACK, R8(ASC + 0x80A), R16(ASC + XA + 4), R16(ASC + XB + 4), R8(ASC + XA + 6), R8(ASC + XA + 7), R8(ASC + XB + 6),
	  R8(ASC + XB + 7), R8(ASC + XA + 8), R8(ASC + XB + 8),
	  T(R8(ASC + 0x80A) == F.r80a && R16(ASC + XA + 4) == F.ia && R16(ASC + XB + 4) == F.ib && R8(ASC + XA + 6) == F.sa[0] &&
	    R8(ASC + XA + 7) == F.sa[1] && R8(ASC + XB + 6) == F.sb[0] && R8(ASC + XB + 7) == F.sb[1] && R8(ASC + XA + 8) == F.f08 &&
	    R8(ASC + XB + 8) == F.f28 ? S_DF_ASFOUND : S_DF_DIFFER));
}
