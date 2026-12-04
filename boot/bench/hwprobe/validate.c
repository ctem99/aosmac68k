/* Hardware probe: VALIDATE, the AmigaOS part of the Full Check (docs/diagnostics.md "Full check"). One item line
 * each: status (PASS, FAIL, CHECK = to be judged by the user or not measurable here), measured value,
 * expected range. Read-only by default; WRITE adds the SCSI write test on the scratch area (report.h),
 * POWEROFF switches the Mac off at the end (soft power, VIA2 port B bit 2 as amiga/shutdown.c), KEYS=n
 * the seconds of the key window (10). The report goes to S:Probe/Validate.txt and into slot 1 of
 * "Full check.txt" on the HFS partition; the Mac part (slot 0, written before AmigaOS by the hardware
 * test, hwtest/check.c) is appended to S:Probe/Validate.txt as recorded. PENDING: only when stage 2
 * ran the Mac part at this Mac startup (HWINFO[22] bit 2; the bit is cleared), for S:User-Startup.
 * Timing reference: the Mac clock chip through battclock.resource (ReadBattClock, LVO -12, one-second
 * steps), polled in a busy loop; VIA1 timer 2 (783360 Hz), the extension's VIA1 tick (diag.h
 * D_TICKS; 783360 / 200 = 3917 Hz), timer.device ReadEClock (LVO -60) and GetSysTime (LVO -66, struct
 * timeval), CIA-A TOD (the vertical blank count, hardware/cia.i) against it. CIA-B TOD (lines) within
 * a frame as timers.c measures it. Sound: the sound chip status register $804 (bit 0 FIFO A, bit 2
 * FIFO B less than half full, cart/devices/audio.c), audio.device (tone, tone_ch in sound.c),
 * Paula's interrupt rate (test.c paula_rate). Custom-chip write trap: INTENA ($DFF09A) written with 0
 * (no bit set or cleared; HRM "Interrupts"), counted by the extension (D_WFAULTS). ADB: the
 * extension's transaction log (diag.h D_ADB_LOG): Talk R0 replies of address 2 carry two key codes,
 * bit 7 = released; F11 = $67 (cart/adb.c: Left Amiga). */
#include "hwp.h"
#include "../../report.h"
#include "../../sccclk.h"

static u32 np, nf, nc;
static void item(int st, int name, const char *meas, const char *exp)
{
	static const u16 sw[3] = { S_VA_PASS, S_VA_FAIL, S_VA_CHECK };
	if (st == 0) np++; else if (st == 1) nf++; else nc++;
	P(S_VA_LINE, T(sw[st]), T(name), meas, exp);
	out_flush();
}
enum { PASS, FAIL, CHECK };
#define M(...) sfmt(m, sizeof m, __VA_ARGS__)
#define X(...) sfmt(x, sizeof x, __VA_ARGS__)

/* ---------------- timers against the clock chip ---------------- */
struct snap { u32 tick, tod_a, clk; u64 ec; u32 sec, usec; };
static u32 tod(u32 base) { return ((u32)R8(base + 0x200) << 16) | ((u32)R8(base + 0x100) << 8) | R8(base); }
static u32 rtc(u32 rb) { return lc(rb, -12, (u32[9]){ 0 }); }
static void take(struct snap *s, struct clk *k)
{
	u32 tv[2] = { 0, 0 };
	s->clk = clk_poll(k);
	s->tick = dx_get(D_TICKS, 0);
	s->ec = eclock(0);
	s->tod_a = tod(0xBFE801);
	if (TimerBase) lc(TimerBase, -66, (u32[9]){ [RA0] = (u32)tv });
	s->sec = tv[0]; s->usec = tv[1];
}
static int edge(u32 rb, struct clk *k)
{
	u32 s0 = rtc(rb), t0 = clk_poll(k);
	while (rtc(rb) == s0) if (clk_poll(k) - t0 > VIA_HZ + VIA_HZ / 2) return -1;
	return 0;
}
static void timing(void)
{
	char m[64], x[64];
	u32 rb = EXEC(-498, [RA1] = (u32)T(S_RES_BATT)), secs = O.secs ? O.secs : 5, fq, n, s0;
	struct snap a, b;
	struct clk k;
	head(S_VA_H_TIMERS);
	if (!rb) { item(FAIL, S_VA_I_RTC, T(S_VA_V_NORES), T(S_VA_E_RTC)); return; }
	eclock(&fq);
	P(S_VA_WAIT, secs);
	out_flush();
	Forbid();
	clk_start(&k);
	if (edge(rb, &k)) { Permit(); item(FAIL, S_VA_I_RTC, T(S_VA_V_STOPPED), T(S_VA_E_RTC)); return; }
	take(&a, &k);
	s0 = rtc(rb);
	for (n = 0; n < secs; n++) if (edge(rb, &k)) break;
	take(&b, &k);
	Permit();
	if (n < secs) { item(FAIL, S_VA_I_RTC, T(S_VA_V_STOPPED), T(S_VA_E_RTC)); return; }
	{
		u32 y = 1978 + s0 / 31557600u;
		M(S_VA_V_YEAR, y);
		item(y >= 2000 ? PASS : CHECK, S_VA_I_RTC, m, T(S_VA_E_RTC));
	}
	{
		u32 hz = (b.clk - a.clk) / secs;
		s32 ppm = (s32)(((long long)hz - VIA_HZ) * 1000000 / VIA_HZ);
		M(S_VA_V_HZPPM, hz, ppm);
		item(ppm > -5000 && ppm < 5000 ? PASS : FAIL, S_VA_I_VIACLK, m, T(S_VA_E_VIACLK));
	}
	if (dx_ok()) {
		u32 t100 = (b.tick - a.tick) * 100 / secs;
		M(S_VA_V_HZ2, t100);
		item(t100 > 387700 && t100 < 395600 ? PASS : FAIL, S_VA_I_TICK, m, T(S_VA_E_TICK));
	} else item(FAIL, S_VA_I_TICK, T(S_R_NODIAG), T(S_VA_E_TICK));
	if (fq) {
		u32 r = (u32)((b.ec - a.ec) / secs);
		s32 ppm = (s32)(((long long)r - fq) * 1000000 / fq);
		M(S_VA_V_ECLK, r, ppm); X(S_VA_E_ECLK, fq);
		item(ppm > -10000 && ppm < 10000 ? PASS : FAIL, S_VA_I_ECLK, m, x);
	} else item(FAIL, S_VA_I_ECLK, T(S_IOE_OPENFAIL), T(S_VA_E_ECLK0));
	{
		u32 d = ((b.tod_a - a.tod_a) & 0xFFFFFF) * 100 / secs;
		M(S_VA_V_HZ2, d);
		item((d > 4900 && d < 5100) || (d > 5880 && d < 6120) ? PASS : FAIL, S_VA_I_TODA, m, T(S_VA_E_TODA));
	}
	{
		s32 d = -1;
		u32 t = 0, tries, b0;
		struct clk c;
		for (tries = 0; tries < 10 && d < 0; tries++) {
			clk_start(&c);
			b0 = tod(0xBFD800);
			while ((t = clk_poll(&c)) < VIA_HZ / 200) ;
			d = (s32)(((tod(0xBFD800) - b0) & 0xFFFFFF) << 8) >> 8;
		}
		d = (s32)(((long long)d * VIA_HZ) / (t ? t : 1));
		M(S_VA_V_LPS, d);
		item((d > 15150 && d < 16100) ? PASS : FAIL, S_VA_I_TODB, m, T(S_VA_E_TODB));
	}
	if (TimerBase) {
		s32 us = (s32)((b.sec - a.sec) * 1000000u + b.usec - a.usec), ppm = (s32)(((long long)us - (long long)secs * 1000000) / (s32)secs);
		M(S_VA_V_DRIFT, ppm, secs);
		item(ppm > -1000 && ppm < 1000 ? PASS : FAIL, S_VA_I_DRIFT, m, T(S_VA_E_DRIFT));
	}
}

/* ---------------- sound ---------------- */
struct fd { u32 ms, n, bits, ticks; };
static u32 feed_sv(u32 a)
{
	struct fd *f = (struct fd *)a;
	struct clk k;
	u32 lim = f->ms * (VIA_HZ / 1000), i;
	u8 s;
	{ u8 v = R8(ASC + 0x803); R8(ASC + 0x803) = (u8)(v | 0x80); R8(ASC + 0x803) = (u8)(v & 0x7F); }
	for (i = 0; i < 1024; i++) { R8(ASC) = 0x80; R8(ASC + 0x400) = 0x80; }
	(void)R8(ASC + 0x804);
	clk_start(&k);
	while (clk_poll(&k) < lim) {
		s = R8(ASC + 0x804);
		f->bits |= s;
		if (!(s & 0x05)) continue;
		for (i = 0; i < 256; i++) { R8(ASC) = 0x80; R8(ASC + 0x400) = 0x80; }
		f->n += 256;
	}
	f->ticks = k.acc;
	return 0;
}
static void sound(void)
{
	static const u16 hz[4] = { 440, 554, 659, 880 };
	char m[64], x[64];
	const struct dx_ent *lk = dx_find(D_DEV_LOCK);
	u32 i, meas, fn = dx_get(D_FN_SNDVARIANT, 0);
	s32 e;
	head(S_VA_H_SOUND);
	M(S_VA_V_HEX2, (u32)R8(ASC + 0x800));
	item((R8(ASC + 0x800) & 0xF0) == 0xB0 ? PASS : CHECK, S_VA_I_SNDCHIP, m, T(S_VA_E_EASC));
	if (lk && dx_ok()) {
		struct fd f;
		mset(&f, 0, sizeof f);
		f.ms = 500;
		Forbid();
		if (!R8(lk->addr)) {
			R8(lk->addr) = 1;
			sv_set = 0x2500; sv(feed_sv, (u32)&f); sv_set = 0x2700;
			R8(lk->addr) = 0;
		}
		Permit();
		M(S_VA_V_BITS, f.bits & 0x0F);
		item((f.bits & 0x05) ? PASS : FAIL, S_VA_I_ASCBITS, m, T(S_VA_E_ASCBITS));
		{
			u32 rate = f.ticks ? (u32)(((u64)f.n * VIA_HZ) / f.ticks) : 0;
			M(S_VA_V_RATE, rate);
			item(rate > 21600 && rate < 22900 ? PASS : FAIL, S_VA_I_ASCRATE, m, T(S_VA_E_ASCRATE));
		}
	} else item(FAIL, S_VA_I_ASCRATE, T(S_R_NODIAG), T(S_VA_E_ASCRATE));
	P(S_VA_LISTEN);
	out_flush();
	for (i = 0; i < 4; i++) {
		u32 s0 = dx_get(D_SAMPLES, 0);
		if (fn) ((void (*)(int))fn)((int)i + 1);
		e = tone(hz[i], 600, &meas);
		s0 = dx_get(D_SAMPLES, 0) - s0;
		M(S_VA_V_TONE, hz[i], meas, meas ? s0 * 1000u / meas : 0);
		X(S_VA_E_TONE, i + 1);
		item(e ? FAIL : CHECK, S_VA_I_TONE440 + (int)i, e ? ioerr_text(e) : m, x);
		Delay(15);
	}
	if (fn) ((void (*)(int))fn)(1);
	e = tone_ch(440, 700, 1, &meas);
	item(e ? FAIL : CHECK, S_VA_I_LEFT, e ? ioerr_text(e) : T(S_VA_V_LEFT), T(S_VA_E_HEARD));
	Delay(15);
	e = tone_ch(880, 700, 2, &meas);
	item(e ? FAIL : CHECK, S_VA_I_RIGHT, e ? ioerr_text(e) : T(S_VA_V_RIGHT), T(S_VA_E_HEARD));
	e = tone(523, 1000, &meas);
	M(S_VA_V_MS, meas);
	item(!e && meas > 850 && meas < 1150 ? PASS : FAIL, S_VA_I_AUDIODEV, e ? ioerr_text(e) : m, T(S_VA_E_AUDIODEV));
	item(CHECK, S_VA_I_SPEAKER, T(S_VA_V_SPEAKER), T(S_VA_E_HEARD));
	{
		u32 got, want;
		if (paula_rate(&got, &want)) item(FAIL, S_VA_I_PAULA, T(S_IOE_OPENFAIL), T(S_VA_E_PAULA));
		else { M(S_VA_V_IRQS, got, want); item(want && got * 10 >= want * 9 && got * 10 <= want * 11 ? PASS : FAIL, S_VA_I_PAULA, m, T(S_VA_E_PAULA)); }
	}
}

/* ---------------- caches ---------------- */
static void caches(void)
{
	char m[64];
	u32 r[16], cacr0, raw, a, n = 0, i, k, ok = 1, t[3], pd[132], pv[132];
	u8 *buf;
	head(S_VA_H_CACHE);
	sv(cpu_regs, (u32)r);
	cacr0 = CacheControl(0, 0);
	raw = AllocMem(512 * 1024 + 8192, MEMF_FAST);
	if (!raw) raw = AllocMem(512 * 1024 + 8192, MEMF_PUBLIC);
	if (!raw) { item(FAIL, S_VA_I_CACHE, T(S_R_NOMEM), T(S_VA_E_CACHE)); return; }
	buf = (u8 *)((raw + 4095) & ~4095u);
	if ((r[1] & 0x8000) && !(r[1] & 0x4000))
		for (a = (u32)buf; a < (u32)buf + 512 * 1024 && n < 132; a += 4096) { pd[n] = pdesc(r[6], a); if (!pd[n]) { ok = 0; break; } pv[n] = R32(pd[n]); n++; }
	else ok = 0;
	for (k = 0; k < 3 && ok; k++) {
		sv(cache_push, 0);
		for (i = 0; i < n; i++) safe_wr(pd[i], 4, (pv[i] & ~0x60u) | (k == 0 ? 0x20 : k == 1 ? 0x00 : 0x40));
		sv(cache_push, 0);
		t[k] = bench(1, buf) + bench(3, buf);
	}
	if (n) { sv(cache_push, 0); for (i = 0; i < n; i++) safe_wr(pd[i], 4, pv[i]); sv(cache_push, 0); }
	CacheControl(cacr0, 0xFFFFFFFF);
	FreeMem(raw, 512 * 1024 + 8192);
	if (!ok) { item(FAIL, S_VA_I_CACHE, T(S_CH_R_PT), T(S_VA_E_CACHE)); return; }
	M(S_VA_V_CACHE, t[0] / 1000, t[1] / 1000, t[2] / 1000);
	item(t[2] * 2 >= t[0] * 3 && t[1] >= t[0] ? PASS : FAIL, S_VA_I_CACHE, m, T(S_VA_E_CACHE));
}

/* ---------------- custom-chip write trap, renderer ---------------- */
static u32 trap_sv(u32 a)
{
	u32 *r = (u32 *)a, i;
	struct clk k;
	clk_start(&k);
	for (i = 0; i < 2000; i++) { R16(0xDFF09A) = 0x0000; if ((i & 63) == 0) clk_poll(&k); }
	r[0] = clk_poll(&k);
	return 0;
}
static void emulation(void)
{
	char m[64];
	u32 r[1], w0 = dx_get(D_WFAULTS, 0), w;
	head(S_VA_H_EMU);
	sv_set = 0x2000; sv(trap_sv, (u32)r); sv_set = 0x2700;
	w = dx_get(D_WFAULTS, 0) - w0;
	{
		u32 ns = (u32)(((u64)r[0] * 1000000u) / VIA_HZ / 2);     /* ns per write: clocks * 1e9 / VIA_HZ / 2000 */
		M(S_VA_V_TRAP, ns / 1000, ns % 1000 / 10, w);
		item(dx_ok() && w >= 2000 && ns < 50000 ? PASS : FAIL, S_VA_I_TRAP, m, T(S_VA_E_TRAP));
	}
	if (dx_ok()) {
		u32 c0 = dx_get(D_RND_CLK, 0), n0 = dx_get(D_RENDERS, 0), f0 = dx_get(D_FRAMES, 0), c, n, f;
		Delay(100);
		c = dx_get(D_RND_CLK, 0) - c0; n = dx_get(D_RENDERS, 0) - n0; f = dx_get(D_FRAMES, 0) - f0;
		M(S_VA_V_FRAMES, f / 2);
		item(f >= 96 && f <= 124 ? PASS : FAIL, S_VA_I_FRAMES, m, T(S_VA_E_FRAMES));
		if (!n) item(CHECK, S_VA_I_RENDER, T(S_VA_V_NORENDER), T(S_VA_E_RENDER));
		else {
			u32 us = (u32)(((u64)c * 1000000u) / VIA_HZ / n);
			M(S_VA_V_RENDER, us / 1000, us % 1000 / 10, n, dx_get(D_RND_MAX, 0) * 1000u / (VIA_HZ / 1000u));
			item(us < 20000 ? PASS : FAIL, S_VA_I_RENDER, m, T(S_VA_E_RENDER));
		}
	}
}

/* ---------------- serial ---------------- */
static u32 scc_base(void) { return HWINFO[0] == HW_MAGIC && HWINFO[8] ? HWINFO[8] : SCC_DEF; }
static void wr(u32 c, u8 r, u8 v) { R8(c) = r; R8(c) = v; }
struct st { u32 ctl, dat, ext, n, got, bad, clocks, toggles, khz; };
static u32 loop_sv(u32 a)
{
	struct st *s = (struct st *)a;
	struct clk k;
	u32 i, t, lim = VIA_HZ / 16, last;
	u8 c;
	wr(s->ctl, 4, 0x44); wr(s->ctl, 3, 0xC0); wr(s->ctl, 5, 0x60); wr(s->ctl, 11, 0x50); wr(s->ctl, 14, 0x00);
	wr(s->ctl, 12, 10); wr(s->ctl, 13, 0);
	wr(s->ctl, 14, (u8)(s->ext ? 0x01 : 0x11));
	wr(s->ctl, 3, 0xC1); wr(s->ctl, 5, 0xEA);
	for (i = 0; i < 8; i++) { R8(s->ctl) = 0; if (!(R8(s->ctl) & 1)) break; c = R8(s->dat); }
	R8(s->ctl) = 0x30;
	clk_start(&k);
	for (i = 0; i < s->n; i++) {
		u8 want = (u8)(i * 37 + 0x55);
		t = clk_poll(&k);
		while (!(R8(s->ctl) & 4)) if (clk_poll(&k) - t > lim) goto out;
		R8(s->dat) = want;
		t = clk_poll(&k);
		while (!(R8(s->ctl) & 1)) if (clk_poll(&k) - t > lim) goto out;
		c = R8(s->dat);
		s->got++;
		if (c != want) s->bad++;
		s->clocks = clk_poll(&k);
	}
out:
	if (s->ext) s->khz = sccclk_measure((volatile u8 *)s->ctl, (volatile u8 *)s->dat, &s->toggles);   /* sccclk.h */
	(void)last;
	wr(s->ctl, 14, 0x00); wr(s->ctl, 15, 0x00); wr(s->ctl, 4, 0x44); wr(s->ctl, 11, 0x50); wr(s->ctl, 14, 0x00);
	wr(s->ctl, 12, 0x0A); wr(s->ctl, 13, 0x00); wr(s->ctl, 14, 0x01); wr(s->ctl, 10, 0x00);
	wr(s->ctl, 3, 0xC1); wr(s->ctl, 5, 0xEA); wr(s->ctl, 1, 0x00);
	R8(s->ctl) = 0x10; R8(s->ctl) = 0x10; R8(s->ctl) = 0x30;
	return 0;
}
static u32 tx_sv(u32 a)            /* channel B as set up: 16 NUL characters, timed to the last one sent */
{
	struct st *s = (struct st *)a;
	struct clk k;
	u32 i, t;
	clk_start(&k);
	for (i = 0; i < 16; i++) {
		t = clk_poll(&k);
		while (!(R8(s->ctl) & 4)) if (clk_poll(&k) - t > VIA_HZ / 16) return 0;
		if (i == 1) clk_start(&k);
		R8(s->dat) = 0;
	}
	t = clk_poll(&k);
	R8(s->ctl) = 1;
	while (!(R8(s->ctl) & 1)) { R8(s->ctl) = 1; if (clk_poll(&k) - t > VIA_HZ / 16) break; }   /* RR1 bit 0: all sent */
	s->clocks = clk_poll(&k); s->got = 15;
	return 0;
}
static void serial(void)
{
	char m[64];
	u32 b = scc_base(), u;
	head(S_VA_H_SERIAL);
	for (u = 0; u < 2; u++) {
		struct st s;
		int busy = dx_ok() && dx_get(D_S_OPENS, (int)u), console = u == 1 && dx_ok() && !dx_get(D_UNIT1_OK, 0);
		mset(&s, 0, sizeof s);
		s.ctl = b + (u ? 0 : 2); s.dat = b + (u ? 4 : 6);
		if (busy) { item(CHECK, S_VA_I_BAUDA + (int)u, T(S_VA_V_OPEN), T(S_VA_E_BAUD)); continue; }
		if (console) {
			sv(tx_sv, (u32)&s);
			u32 rate = s.clocks ? (u32)(((u64)s.got * 10u * VIA_HZ) / s.clocks) : 0;
			M(S_VA_V_BAUD, rate);
			item(rate > 9310 && rate < 9890 ? PASS : FAIL, S_VA_I_BAUDB, m, T(S_VA_E_BAUD));
			item(CHECK, S_VA_I_PLUGB, T(S_VA_V_CONSOLE), T(S_VA_E_PLUG));
			continue;
		}
		s.n = 24; s.ext = 0;
		sv(loop_sv, (u32)&s);
		{
			u32 rate = s.clocks ? (u32)(((u64)s.got * 10u * VIA_HZ) / s.clocks) : 0;
			M(S_VA_V_LOOP, s.got, s.bad, rate);
			item(s.got == 24 && !s.bad && rate > 9310 && rate < 9890 ? PASS : FAIL, S_VA_I_BAUDA + (int)u, m, T(S_VA_E_BAUD));
		}
		{
			struct st e;
			mset(&e, 0, sizeof e);
			e.ctl = s.ctl; e.dat = s.dat; e.n = 8; e.ext = 1;
			sv(loop_sv, (u32)&e);
			M(S_VA_V_PLUG, e.got, e.bad);
			item(!e.got ? CHECK : e.got == 8 && !e.bad ? PASS : FAIL, S_VA_I_PLUGA + (int)u, e.got ? m : T(S_VA_V_NOPLUG), T(S_VA_E_PLUG));
			if (e.khz) M(S_VA_V_CLOCK, e.khz, e.toggles); else M(S_VA_V_TOGGLES, e.toggles);
			item(CHECK, S_VA_I_CLKA + (int)u, e.toggles >= SCCCLK_TOGGLES ? m : T(S_VA_V_NOCLOCK), T(S_VA_E_EXTCLK));
		}
	}
}

/* ---------------- ADB ---------------- */
static void adb(void)
{
	char m[64];
	const struct dx_ent *rq = dx_find(D_ADB_REQ), *lg = dx_find(D_ADB_LOG);
	u32 a, n0, i, kbd = 0, mouse = 0, secs = O.keys ? O.keys : 10, seen, downs = 0, ups = 0, f11d = 0, f11u = 0;
	u8 held[128];
	head(S_VA_H_ADB);
	if (!dx_ok() || !rq || !lg) { item(FAIL, S_VA_I_ADBDEV, T(S_R_NODIAG), T(S_VA_E_ADBDEV)); return; }
	for (a = 2; a < 4; a++) {
		u8 c = (u8)((a << 4) | 0x0F);
		int w;
		n0 = dx_get(D_ADB_LOG_N, 0);
		R8(rq->addr) = c;
		for (w = 0; w < 50 && !(a == 2 ? kbd : mouse); w++) {
			Delay(1);
			for (i = n0; i != dx_get(D_ADB_LOG_N, 0); i++) {
				const struct dx_adb *e = (const struct dx_adb *)(lg->addr + (i % DX_ADB_N) * lg->stride);
				if (e->cmd == c && e->len >= 2 && e->len != 0xFF) { if (a == 2) kbd = e->b[1] ? e->b[1] : 1; else mouse = e->b[1] ? e->b[1] : 1; }
			}
		}
	}
	M(S_VA_V_HANDLER, kbd); item(kbd ? PASS : FAIL, S_VA_I_ADBKBD, kbd ? m : T(S_VA_V_ABSENT), T(S_VA_E_PRESENT));
	M(S_VA_V_HANDLER, mouse); item(mouse ? PASS : FAIL, S_VA_I_ADBMOUSE, mouse ? m : T(S_VA_V_ABSENT), T(S_VA_E_PRESENT));
	P(S_VA_KEYS, secs);
	out_flush();
	if (RTGINFO[8]) ((void (*)(const char *))RTGINFO[8])(T(S_VA_CONKEYS));   /* the extension's console (development builds) */
	mset(held, 0, sizeof held);
	seen = dx_get(D_ADB_LOG_N, 0);
	for (i = 0; i < secs * 50 && !brk(); i++) {
		u32 now = dx_get(D_ADB_LOG_N, 0), j;
		Delay(1);
		if (now - seen > DX_ADB_N) seen = now - DX_ADB_N;
		for (; seen != now; seen++) {
			const struct dx_adb *e = (const struct dx_adb *)(lg->addr + (seen % DX_ADB_N) * lg->stride);
			if (e->cmd != 0x2C || e->len == 0xFF || e->len < 2) continue;
			for (j = 0; j < 2; j++) {
				u8 k = e->b[j];
				if (k == 0xFF) continue;
				if (k & 0x80) { ups++; held[k & 0x7F] = 0; if ((k & 0x7F) == 0x67) f11u = 1; }
				else { downs++; held[k] = 1; if (k == 0x67) f11d = 1; }
			}
		}
	}
	for (i = 0; i < 50; i++) {                       /* one second more for the releases of keys still down */
		u32 now = dx_get(D_ADB_LOG_N, 0), j;
		Delay(1);
		if (now - seen > DX_ADB_N) seen = now - DX_ADB_N;
		for (; seen != now; seen++) {
			const struct dx_adb *e = (const struct dx_adb *)(lg->addr + (seen % DX_ADB_N) * lg->stride);
			if (e->cmd != 0x2C || e->len == 0xFF || e->len < 2) continue;
			for (j = 0; j < 2; j++) if (e->b[j] != 0xFF && (e->b[j] & 0x80) && held[e->b[j] & 0x7F]) { ups++; held[e->b[j] & 0x7F] = 0; }
		}
	}
	{
		u32 stuck = 0;
		for (i = 0; i < 128; i++) stuck += held[i];
		M(S_VA_V_KEYS, downs, ups, stuck);
		item(!downs ? CHECK : stuck ? FAIL : PASS, S_VA_I_KEYUP, downs ? m : T(S_VA_V_NOKEYS), T(S_VA_E_KEYUP));
		item(f11d && f11u ? PASS : CHECK, S_VA_I_F11, f11d && f11u ? T(S_VA_V_F11) : T(S_VA_V_NOF11), T(S_VA_E_F11));
	}
}

/* ---------------- video ---------------- */
static void video(void)
{
	char m[64];
	u32 v, i, d = 0, cur = HWINFO[42];
	head(S_VA_H_VIDEO);
	M(S_VA_V_MODE, cur >> 20, (cur >> 8) & 0xFFF, cur & 0xFF);
	item(cur ? PASS : FAIL, S_VA_I_VMODE, m, T(S_VA_E_VMODE));
	v = safe_rd(DAFB + 0x1C, 4) & 7;
	if (safe_fault) item(FAIL, S_VA_I_SENSE, T(S_R_FAULT), T(S_VA_E_SENSE));
	else { M(S_VA_V_NUM, v); item(v != 7 ? PASS : FAIL, S_VA_I_SENSE, m, T(S_VA_E_SENSE)); }
	for (i = 0; i < 11; i++) { u32 dm = HWINFO[i < 4 ? 44 + i : 56 + i - 4]; if (dm) d |= dm & 0xFF; }
	M(S_VA_V_DEPTHS, (d & 8) ? "8 " : "", (d & 16) ? "16 " : "", (d & 32) ? "32" : "");
	item((d & 8) ? PASS : FAIL, S_VA_I_P96, m, T(S_VA_E_P96));
	M(S_VA_V_NUM, cur & 0xFF);
	item((cur & 0xFF) == 8 || (cur & 0xFF) == 16 || (cur & 0xFF) == 32 ? PASS : FAIL, S_VA_I_P96CUR, m, T(S_VA_E_P96CUR));
}

/* ---------------- SCSI ---------------- */
static void scsi(void)
{
	char m[64], x[64], ven[10], prod[18], rev[6];
	u32 id, io[12], act;
	u8 st, *buf = (u8 *)AllocMem(65536, MEMF_PUBLIC);
	s32 e;
	int dayna = 0;
	head(S_VA_H_SCSI);
	if (!buf) { item(FAIL, S_VA_I_SCSIRD, T(S_R_NOMEM), T(S_VA_E_SCSIRD)); return; }
	for (id = 0; id < 7; id++) {
		int t;
		if (!scsi_open(id, (u32)io, &e)) continue;
		t = inquiry((u32)io, buf, ven, prod, rev, 0);
		if (t == 3 && (sieq(ven, T(S_VEN_DAYNA)) || sieq(ven, T(S_VEN_AMIGANET)))) {
			u8 c[6] = { 0x1C, 0x04, 0, 0, 76, 0 };
			dayna = 1;
			mset(buf, 0, 80);
			e = scmd((u32)io, c, 6, buf, 76, 1, &act, &st);
			if (e || st || act < 76) item(FAIL, S_VA_I_WIFI, T(S_VA_V_NOINFO), T(S_VA_E_WIFI));
			else {
				char ss[66];
				trimcpy(ss, buf + 2, 64);
				M(S_VA_V_WIFI, ss[0] ? ss : T(S_VA_V_NONET), (s32)(s8)buf[2 + 70]);
				item(ss[0] && (s8)buf[72] >= -75 ? PASS : ss[0] ? CHECK : FAIL, S_VA_I_WIFI, m, T(S_VA_E_WIFI));
			}
		} else if (t == 0) {
			u32 fq, kbs, n;
			u64 e0 = eclock(&fq), et;
			for (n = 0; n < 16; n++) {
				u8 c[10] = { 0x28, 0, 0, 0, (u8)((n * 128) >> 8), (u8)(n * 128), 0, 0, 128, 0 };
				if (scmd((u32)io, c, 10, buf, 65536, 1, &act, &st) || st) break;
			}
			et = eclock(0) - e0;
			kbs = et ? (u32)((u64)n * 64u * fq / et) : 0;
			M(S_VA_V_KBS, kbs, n);
			X(S_VA_E_SCSIRD, id);
			item(n == 16 && kbs >= 100 ? PASS : FAIL, S_VA_I_SCSIRD, m, x);
			{       /* BlueSCSI: MODE SENSE page $31 (toolbox) and LOG SENSE of the error counter pages */
				u8 c[6] = { 0x1A, 0x08, 0x31, 0, 64, 0 }, l[10] = { 0x4D, 0, 0x00, 0, 0, 0, 0, 0, 64, 0 };
				int tb = !scmd((u32)io, c, 6, buf, 64, 1, &act, &st) && !st && act > 4;
				if (tb) {
					M(S_VA_V_ID, id);
					item(PASS, S_VA_I_TOOLBOX, m, T(S_VA_E_TOOLBOX));
					if (!scmd((u32)io, l, 10, buf, 64, 1, &act, &st) && !st && act > 4) {
						u32 k, pages = buf[3], have = 0;
						for (k = 0; k < pages && k < 60; k++) if (buf[4 + k] == 0x02 || buf[4 + k] == 0x03) have = 1;
						item(have ? PASS : CHECK, S_VA_I_SDERR, have ? T(S_VA_V_PAGES) : T(S_VA_V_NOPAGES), T(S_VA_E_SDERR));
					} else item(CHECK, S_VA_I_SDERR, T(S_VA_V_NOLOG), T(S_VA_E_SDERR));
				}
			}
		}
		CloseDevice((u32)io);
	}
	if (!dayna) item(CHECK, S_VA_I_WIFI, T(S_VA_V_NODAYNA), T(S_VA_E_WIFI));
	if (O.write) {
		u32 lba, i, bad = 0, fq, kbs;
		u64 e0, et;
		u8 *b2 = (u8 *)AllocMem(65536, MEMF_PUBLIC);
		for (i = 0; i < 65536; i++) buf[i] = (u8)(i * 13 + (i >> 9));
		e0 = eclock(&fq);
		e = b2 ? scratch_rw(1, 128, buf, &lba) : -102;
		et = eclock(0) - e0;
		if (!e) e = scratch_rw(0, 128, b2, &lba);
		if (!e) for (i = 0; i < 65536; i++) if (buf[i] != b2[i]) bad++;
		kbs = et ? (u32)(64u * (u64)fq / et) : 0;                 /* E-clock ticks: a fast write takes under 1 ms */
		M(S_VA_V_WRATE, kbs, bad);
		item(!e && !bad && kbs >= 100 ? PASS : FAIL, S_VA_I_SCSIWR, e ? ioerr_text(e) : m, T(S_VA_E_SCSIWR));
		FreeMem((u32)b2, 65536);
	} else item(CHECK, S_VA_I_SCSIWR, T(S_VA_V_NOWRITE), T(S_VA_E_SCSIWR));
	FreeMem((u32)buf, 65536);
}

/* ---------------- floppy ---------------- */
static void floppy(void)
{
	char m[64];
	struct flck r;
	head(S_VA_H_FLOPPY);
	if (floppy_check(&r)) { item(FAIL, S_VA_I_SWIM, T(S_VA_V_NOISM), T(S_VA_E_SWIM)); }
	else {
		item(PASS, S_VA_I_SWIM, T(r.swim2 ? S_FL_K_SWIM2 : S_FL_K_SWIM), T(S_VA_E_SWIM));
		item(r.drive ? PASS : FAIL, S_VA_I_FDDRIVE, T(r.drive ? S_VA_V_PRESENT : S_VA_V_ABSENT), T(S_VA_E_PRESENT));
		item(CHECK, S_VA_I_MEDIA, T(!r.disk ? S_VA_V_NODISK : r.hd ? S_VA_V_HD : S_VA_V_DD), T(S_VA_E_MEDIA));
		if (r.disk) {
			u32 rpm = r.edges > 60 ? r.edges : r.edges * 60;
			M(S_VA_V_RPM, rpm, r.edges);
			item(!r.motor ? FAIL : rpm >= 295 && rpm <= 305 ? PASS : FAIL, S_VA_I_RPM, r.motor ? m : T(S_VA_V_NOMOTOR), T(S_VA_E_RPM));
			M(S_VA_V_STEPS, r.steps);
			item(r.recal && r.seek ? PASS : FAIL, S_VA_I_SEEK, m, T(S_VA_E_SEEK));
			M(S_VA_V_CAPTURE, r.bytes, r.marks, r.a1);
			item(CHECK, S_VA_I_CAPTURE, m, T(S_VA_E_CAPTURE));
		} else item(CHECK, S_VA_I_RPM, T(S_VA_V_NODISK), T(S_VA_E_RPM));
	}
	/* trackloader timing of the emulated drive DF0: (cart/floppy/): five raw reads synchronised to the
	 * index, each waiting for the next index (TD_RAWREAD 16, IOTDF_INDEXSYNC $10, devices/trackdisk.h) */
	{
		u8 io[56];
		u32 port = CreateMsgPort(), k, fq, t[6], buf = AllocMem(12800, MEMF_CHIP);
		mset(io, 0, sizeof io);
		io[8] = 5; *(u32 *)(io + 14) = port; *(u16 *)(io + 18) = 56;
		if (!port || !buf || OpenDevice(T(S_DEV_TRACKDISK), 0, (u32)io, 0)) item(CHECK, S_VA_I_INDEX, T(S_VA_V_NODF0), T(S_VA_E_INDEX));
		else {
			*(u16 *)(io + 28) = 14; DoIO((u32)io);                    /* TD_CHANGESTATE: io_Actual 0 = disk in */
			if (*(u32 *)(io + 32)) item(CHECK, S_VA_I_INDEX, T(S_VA_V_NODF0), T(S_VA_E_INDEX));
			else {
				u64 e0 = eclock(&fq);
				for (k = 0; k < 6; k++) {
					*(u16 *)(io + 28) = 16; io[30] = 0x10; *(u32 *)(io + 40) = buf; *(u32 *)(io + 36) = 12668; *(u32 *)(io + 44) = 0;
					DoIO((u32)io);
					t[k] = ms_since(e0, fq);
				}
				{
					u32 per = (t[5] - t[1]) / 4;
					M(S_VA_V_INDEX, per, t[0]);
					item(per >= 196 && per <= 204 && t[0] <= 400 ? PASS : FAIL, S_VA_I_INDEX, m, T(S_VA_E_INDEX));
				}
			}
			*(u16 *)(io + 28) = 9; *(u32 *)(io + 36) = 0; DoIO((u32)io);   /* TD_MOTOR off */
			CloseDevice((u32)io);
		}
		FreeMem(buf, 12800);
		DeleteMsgPort(port);
	}
}

/* ---------------- memory, Ethernet ---------------- */
static void memory(void)
{
	char m[64], x[64];
	u32 i, tot = 0, n = HWINFO[24], ex = 0, mh;
	head(S_VA_H_MEMORY);
	for (i = 0; i < n && i < 8; i++) tot += HWINFO[26 + 2 * i];
	M(n == 1 ? S_VA_V_RAM1 : S_VA_V_RAM, tot >> 10, n); X(S_VA_E_RAMG, HWINFO[12] >> 10);
	item(tot && tot == HWINFO[12] ? PASS : FAIL, S_VA_I_RAMLAYOUT, m, x);
	Forbid();
	for (mh = *(u32 *)(SysBase + 322); mh && *(u32 *)mh; mh = *(u32 *)mh) ex += *(u32 *)(mh + 24) - *(u32 *)(mh + 20);
	Permit();
	M(S_VA_V_KB, ex >> 10); X(S_VA_E_EXEC, tot >> 10);
	item(ex && ex <= tot ? PASS : FAIL, S_VA_I_EXECMEM, m, x);
}
static u8 rev8(u8 b) { u8 r = 0; int i; for (i = 0; i < 8; i++) if (b & (1 << i)) r |= (u8)(0x80 >> i); return r; }
static void ether(void)
{
	char m[64];
	u8 p[8], a[6];
	u32 i;
	head(S_VA_H_ETHER);
	for (i = 0; i < 8; i++) {
		p[i] = (u8)safe_rd(0x50F08000 + i, 1);
		if (safe_fault) { item(FAIL, S_VA_I_SONIC, T(S_R_FAULT), T(S_VA_E_SONIC)); return; }
	}
	for (i = 0; i < 6; i++) a[i] = rev8(p[i]);
	if (!(a[0] == 0x08 && a[1] == 0x00 && a[2] == 0x07) && p[0] == 0x08 && p[1] == 0x00 && p[2] == 0x07) mcpy(a, p, 6);
	M(S_VA_V_MAC, a[0], a[1], a[2], a[3], a[4], a[5]);
	item((a[0] == 0x08 && a[1] == 0x00 && a[2] == 0x07) || (a[0] == 0x00 && (a[1] == 0x05 || a[1] == 0xA0 || a[1] == 0x03)) ? PASS : CHECK, S_VA_I_SONIC, m, T(S_VA_E_SONIC));
}

/* ---------------- the set ---------------- */
static u32 hw22_sv(u32 a) { HWINFO[22] &= ~a; return 0; }
int validate_pending(void)
{
	if (HWINFO[0] != HW_MAGIC || !(HWINFO[22] & 4)) return 0;
	sv(hw22_sv, 4);
	return 1;
}

static void mark(int id) { if (RTGINFO[8]) ((void (*)(const char *))RTGINFO[8])(T(id)); }   /* development builds: progress on the console */

void set_validate(void)
{
	char m[64];
	np = nf = nc = 0;
	P(S_VA_TITLE);
	P(S_VA_SUB);
	P(S_VA_COLUMNS);
	if (!dx_ok()) notdone(S_NOT_RUN, S_VA_O_EXT, T(S_R_NODIAG));
	mark(S_VA_CON_MEM); memory(); if (brk()) return;
	mark(S_VA_CON_TIM); timing(); if (brk()) return;
	mark(S_VA_CON_EMU); emulation(); if (brk()) return;
	mark(S_VA_CON_CACHE); caches(); if (brk()) return;
	mark(S_VA_CON_SND); sound(); if (brk()) return;
	mark(S_VA_CON_SER); serial(); if (brk()) return;
	mark(S_VA_CON_ADB); adb(); if (brk()) return;
	mark(S_VA_CON_VID); video(); if (brk()) return;
	mark(S_VA_CON_SCSI); scsi(); if (brk()) return;
	mark(S_VA_CON_FD); floppy(); if (brk()) return;
	mark(S_VA_CON_ETH); ether();
	mark(S_VA_CON_END);
	head(S_VA_H_POWER);
	item(CHECK, S_VA_I_POWER, T(O.poweroff ? S_VA_V_POWEROFF : S_VA_V_NOPOWER), T(S_VA_E_POWER));
	head(S_VA_H_SUMMARY);
	sfmt(m, sizeof m, S_VA_SUMMARY, np, nf, nc);
	Pt(m);
	P(S_VA_END);
}

/* after the report file is closed: slot 1 of Full check.txt, the Mac part appended to the file, the
 * power switched off (POWEROFF) */
void validate_finish(const char *path)
{
	u8 *mac = 0;
	u32 n = 0, size = 0, fh;
	if (check_hfs(path, &mac, &n, &size) == 0) P(S_VA_HFS);
	if (mac) {
		fh = dos_open(path, 1004);                    /* MODE_READWRITE: at the end, after Seek */
		if (fh) {
			DOS(-66, [RD1] = fh, [RD2] = 0, [RD3] = 1);   /* Seek(fh, 0, OFFSET_END) */
			dos_write(fh, T(S_VA_MACPART), slen(T(S_VA_MACPART)));
			dos_write(fh, mac, n);
			dos_close(fh);
		}
		FreeMem((u32)mac, size);
	}
	out_flush();
	mark(S_VA_CON_END);
	if (O.poweroff) {
		volatile u8 *via2 = (volatile u8 *)(HWINFO[0] == HW_MAGIC && HWINFO[10] ? HWINFO[10] : VIA2);
		P(S_VA_OFF);
		out_flush();
		Delay(150);                                   /* the filesystem writes its buffers */
		via2[0x0400] |= 0x04;
		via2[0x0000] &= (u8)~0x04;
		Delay(100);
	}
}
