/* Hardware probe: SOUND, SERIAL, TIMERS and ADB sets. */
#include "hwp.h"

/* ---------------- audio.device tone (AmigaOS 3.1 devices/audio.h IOAudio: io_Device 20, io_Unit 24,
 * io_Command 28, io_Flags 30, io_Error 31, ioa_AllocKey 32, ioa_Data 34, ioa_Length 38, ioa_Period 42,
 * ioa_Volume 44, ioa_Cycles 46; 68 bytes) ---------------- */
static const s8 sine[32] = { 0, 20, 38, 56, 71, 83, 92, 98, 100, 98, 92, 83, 71, 56, 38, 20,
                             0, -20, -38, -56, -71, -83, -92, -98, -100, -98, -92, -83, -71, -56, -38, -20 };
static void begin_io(u32 dev, u32 io) { lc(dev, -30, (u32[9]){ [RA1] = io }); }
/* plays hz on channels 0 and 1 for ms; returns the io_Error, *meas = measured ms */
s32 tone(u32 hz, u32 ms, u32 *meas) { return tone_ch(hz, ms, 3, meas); }
/* the same on the channels of mask: 1 = channel 0 (left), 2 = channel 1 (right), 3 = both */
s32 tone_ch(u32 hz, u32 ms, u32 mask, u32 *meas)
{
	u8 io0[68], io1[68], map[1] = { (u8)mask };
	u32 port = CreateMsgPort(), i, fq;
	s32 e;
	u64 e0;
	u8 *wave = (u8 *)AllocMem(32, MEMF_CHIP);
	*meas = 0;
	if (!port || !wave) { DeleteMsgPort(port); FreeMem((u32)wave, 32); return -100; }
	mcpy(wave, sine, 32);
	mset(io0, 0, 68);
	io0[8] = 5; *(u32 *)(io0 + 14) = port; *(u16 *)(io0 + 18) = 68;
	*(u32 *)(io0 + 34) = (u32)map; *(u32 *)(io0 + 38) = 1;
	e = (s32)(s8)OpenDevice(T(S_DEV_AUDIO), 0, (u32)io0, 0);
	if (e) { DeleteMsgPort(port); FreeMem((u32)wave, 32); return e; }
	mcpy(io1, io0, 68);
	*(u32 *)(io0 + 24) = mask & 1 ? 1 : 2; *(u32 *)(io1 + 24) = 2;
	for (i = 0; i < (mask == 3 ? 2u : 1u); i++) {
		u8 *io = i ? io1 : io0;
		*(u16 *)(io + 28) = 3; io[30] = 0x10;
		*(u32 *)(io + 34) = (u32)wave; *(u32 *)(io + 38) = 32;
		*(u16 *)(io + 42) = (u16)(3546895u / (32u * hz)); *(u16 *)(io + 44) = 64;
		*(u16 *)(io + 46) = (u16)(hz * ms / 1000u);
	}
	e0 = eclock(&fq);
	begin_io(*(u32 *)(io0 + 20), (u32)io0);
	if (mask == 3) begin_io(*(u32 *)(io1 + 20), (u32)io1);
	{       /* at most three times the tone's length and 1 s: a write that does not end is aborted */
		u32 t, lim = ms * 3 / 20 + 50;
		int late = 0;
		for (t = 0; t < lim && !(CheckIO((u32)io0) && (mask != 3 || CheckIO((u32)io1))); t++) Delay(1);
		if (!CheckIO((u32)io0)) { AbortIO((u32)io0); late = 1; }
		if (mask == 3 && !CheckIO((u32)io1)) { AbortIO((u32)io1); late = 1; }
		WaitIO((u32)io0); if (mask == 3) WaitIO((u32)io1);
		*meas = ms_since(e0, fq);
		e = late ? -2 : (s8)io0[31] ? (s8)io0[31] : mask == 3 ? (s8)io1[31] : 0;    /* -2: IOERR_ABORTED */
	}
	*(u32 *)(io0 + 24) = mask;
	CloseDevice((u32)io0);
	DeleteMsgPort(port);
	FreeMem((u32)wave, 32);
	return e;
}

/* ---------------- SOUND ---------------- */
struct tl { u32 rate, ms, n, fed; u8 v[200]; };
static u32 timeline_sv(u32 a)
{
	struct tl *x = (struct tl *)a;
	struct clk k;
	u32 dur = x->ms * (VIA_HZ / 1000), now, want, i, next = 0;
	u8 acc = 0;
	clk_start(&k);
	if (!x->rate) { for (i = 0; i < 1024; i++) { R8(ASC + (i & 0x3FF)) = 0x80; R8(ASC + 0x400 + (i & 0x3FF)) = 0x80; } x->fed = 1024; }
	for (;;) {
		now = clk_poll(&k);
		if (now > dur) break;
		if (x->rate) {
			want = (u32)(((u64)x->rate * now) / VIA_HZ);
			for (i = 0; x->fed < want && i < 64; i++, x->fed++) { R8(ASC + (x->fed & 0x3FF)) = 0x80; R8(ASC + 0x400 + (x->fed & 0x3FF)) = 0x80; }
		}
		acc |= R8(ASC + 0x804);                        /* bits seen since the last sample (reading clears them) */
		if (now >= next && x->n < 200) { x->v[x->n++] = acc; acc = 0; next += VIA_HZ / 1000; }
	}
	return 0;
}

static int audio_idle(void)
{
	int c;
	if (!dx_ok()) return 0;
	for (c = 0; c < 4; c++) if (dx_get(D_A_CUR, c) || dx_get(D_P_MODE, c)) return 0;
	return 1;
}

static void sound_timeline(void)
{
	static const u32 rates[4] = { 0, 22254, 11127, 44509 };
	struct tl x;
	const struct dx_ent *lk = dx_find(D_DEV_LOCK);
	u32 r, i, b;
	head(S_H_TIMELINE);
	if (!dx_ok() || !lk) { notdone(S_NOT_RUN, S_SN_O_TL, T(S_R_NODIAG)); return; }
	if (R8(ASC + 0x801) != 1) { notdone(S_NOT_RUN, S_SN_O_TL, T(S_SN_R_MODE)); return; }
	if (!audio_idle()) { notdone(S_NOT_RUN, S_SN_O_TL, T(S_SN_R_PLAY)); return; }
	for (r = 0; r < 4; r++) {
		Forbid();
		if (R8(lk->addr)) { Permit(); notdone(S_NOT_RUN, S_SN_O_TL, T(S_SN_R_LOCK)); return; }
		R8(lk->addr) = 1;                              /* the extension's tick leaves the chip alone (devs.h dev_lock) */
		mset(&x, 0, sizeof x);
		x.rate = rates[r]; x.ms = 150;
		sv_set = 0x2500;
		sv(timeline_sv, (u32)&x);
		sv_set = 0x2700;
		R8(lk->addr) = 0;
		Permit();
		if (rates[r]) { char t[24]; sfmt(t, sizeof t, S_SN_RATE, rates[r]); P(S_SN_RUN, t, x.fed, x.ms, x.n); }
		else P(S_SN_RUN, T(S_SN_FILL), x.fed, x.ms, x.n);
		for (i = 0; i < x.n; ) {
			u32 j = i;
			while (j + 1 < x.n && x.v[j + 1] == x.v[i]) j++;
			P(S_SN_TR, i, j, x.v[i]);
			i = j + 1;
		}
		for (b = 0; b < 4; b++) {
			int first = -1;
			u32 cnt = 0;
			for (i = 0; i < x.n; i++) if ((x.v[i] >> b) & 1) { if (first < 0) first = (int)i; cnt++; }
			if (first < 0) P(S_SN_BIT0, b);
			else P(S_SN_BIT, b, (u32)first, cnt, x.n);
		}
		Delay(5);
		if (brk()) return;
	}
}

static void sound_variants(void)
{
	static const u16 hz[4] = { 440, 554, 659, 880 };
	u32 fn = dx_get(D_FN_SNDVARIANT, 0), i, meas, s0;
	s32 e;
	head(S_H_VARIANTS);
	if (!dx_ok()) { notdone(S_NOT_RUN, S_SN_O_VAR, T(S_R_NODIAG)); return; }
	if (!fn) { notdone(S_NOT_RUN, S_SN_O_VAR, T(S_SN_R_NOFN)); return; }
	for (i = 0; i < 4; i++) {
		((void (*)(int))fn)((int)i + 1);
		s0 = dx_get(D_SAMPLES, 0);
		e = tone(hz[i], 600, &meas);
		s0 = dx_get(D_SAMPLES, 0) - s0;
		P(S_SN_VAR, i + 1, hz[i], 600, e, s0, meas ? s0 * 1000u / meas : 0, R8(ASC + 0x806), R8(ASC + 0x803));
		Delay(20);
		if (brk()) break;
	}
	((void (*)(int))fn)(1);
}

void set_sound(void)
{
	set_regs(T(K_ASC));
	P(S_SN_PRE, R8(ASC + 0x801), R8(ASC + 0x803), R8(ASC + 0x806), R8(ASC + 0x807));
	P(S_SN_VIA2, R8(VIA2), R8(VIA2 + 0x400));
	if (dx_ok()) {
		P(S_SN_STATE, T(dx_get(D_ASC_UP, 0) ? S_YES : S_NO), T(dx_get(D_ASC_ON, 0) ? S_ON : S_OFF), T(dx_get(D_ASC_BM, 0) ? S_YES : S_NO),
		  dx_get(D_ROM_VOL, 0), dx_get(D_ROM_FIFO, 0), dx_get(D_ASC_VOL, 0), T(dx_get(D_TIME_PACE, 0) ? S_SN_TIME : S_SN_STAT));
		P(S_SN_CNT, dx_get(D_SAMPLES, 0), dx_get(D_WRITES, 0), (s32)dx_get(D_LEVEL_EST, 0), dx_get(D_L5, 0), T(dx_get(D_ASC_DEAD, 0) ? S_YES : S_NO));
	}
	sound_timeline();
	if (brk()) return;
	sound_variants();
}
