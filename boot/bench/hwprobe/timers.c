/* Hardware probe: TIMERS and ADB sets.
 * VIA (Synertek SY6522 data sheet; Mac register spacing $200): T1 latch $0C00/$0E00, T2 counter high
 * $1200 (read without side effect), ACR $1600, PCR $1800, IER $1C00. VIA clock 783360 Hz (Quadra:
 * C7M / 10). CIA TOD cells of the extension: CIA-A $BFE801/$BFE901/$BFEA01, CIA-B $BFD800/$BFD900/$BFDA00
 * (hardware/cia.i). timer.device: struct timerequest = IORequest + tv_secs (+32) + tv_micro (+36);
 * TR_ADDREQUEST = 9, UNIT_MICROHZ 0, UNIT_VBLANK 1 (devices/timer.h). battclock.resource ReadBattClock
 * LVO -12: seconds since 1978-01-01 (resources/battclock.h). DateStamp (dos LVO -192): days, minutes, ticks.
 * ADB: requests and the reply log through the extension (cart/adb.c adb_req / adb_log, diag.h): Talk
 * R3 = (address << 4) | $0F; reply bytes: R3 high byte = exceptional event, SRQ enable, address;
 * low byte = handler ID (Inside Macintosh: Devices, ADB Manager). */
#include "hwp.h"

static void ymd(u32 days, u32 *y, u32 *m, u32 *d)       /* days since 1978-01-01 */
{
	static const u8 ml[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
	u32 yy = 1978, mm = 0, dl;
	for (;;) { dl = (yy % 4 == 0 && (yy % 100 || yy % 400 == 0)) ? 366 : 365; if (days < dl) break; days -= dl; yy++; }
	for (mm = 0; mm < 12; mm++) {
		dl = ml[mm] + (mm == 1 && (yy % 4 == 0 && (yy % 100 || yy % 400 == 0)) ? 1 : 0);
		if (days < dl) break;
		days -= dl;
	}
	*y = yy; *m = mm + 1; *d = days + 1;
}

static u32 tod(u32 base, u32 step) { return ((u32)R8(base + 2 * step) << 16) | ((u32)R8(base + step) << 8) | R8(base); }

static void treq(u32 unit, u32 ms)
{
	u8 io[40];
	u32 port = CreateMsgPort();
	struct clk k;
	mset(io, 0, 40);
	io[8] = 5; *(u32 *)(io + 14) = port; *(u16 *)(io + 18) = 40;
	if (!port || OpenDevice(T(S_DEV_TIMER), unit, (u32)io, 0)) { DeleteMsgPort(port); notdone(S_NOT_RUN, S_TM_O_REQ, T(S_IOE_OPENFAIL)); return; }
	*(u16 *)(io + 28) = 9;
	*(u32 *)(io + 32) = ms / 1000; *(u32 *)(io + 36) = (ms % 1000) * 1000;
	clk_start(&k);
	SendIO((u32)io);
	while (!CheckIO((u32)io)) clk_poll(&k);
	WaitIO((u32)io);
	P(S_TM_REQ, unit, ms, (u32)(((u64)clk_poll(&k) * 1000u) / VIA_HZ));
	CloseDevice((u32)io);
	DeleteMsgPort(port);
}

void timers_measure(void)
{
	struct clk k;
	u32 tk0 = dx_get(D_TICKS, 0), ta0 = tod(0xBFE801, 0x100), ds0[3], ds1[3], fq, v2 = 0, n;
	u8 h2 = R8(VIA2 + 0x1200), h;
	u64 e0 = eclock(&fq), e1;
	int moved = 0;
	DOS(-192, [RD1] = (u32)ds0);
	clk_start(&k);
	while ((n = clk_poll(&k)) < VIA_HZ) {
		h = R8(VIA2 + 0x1200);
		if (h != h2) { v2 += (u8)(h2 - h); h2 = h; moved = 1; }
	}
	e1 = eclock(0);
	DOS(-192, [RD1] = (u32)ds1);
	P(S_TM_MEAS, n, (u32)(((u64)n * 1000u) / VIA_HZ));
	if (moved) P(S_TM_VIA2, v2 * 256u, (u32)(((u64)v2 * 256u * 10000u) / n));
	else P(S_TM_VIA2NC);
	if (dx_ok()) { u32 d = dx_get(D_TICKS, 0) - tk0; P(S_TM_TICK, d, (u32)(((u64)d * VIA_HZ * 100u) / n)); }
	if (fq) P(S_TM_ECLK, (u32)(e1 - e0), fq, (u32)(((e1 - e0) * VIA_HZ * 10000u) / ((u64)n * fq)));
	{ s32 d = (s32)(((tod(0xBFE801, 0x100) - ta0) & 0xFFFFFF) << 8) >> 8; P(S_TM_TODA, d, (s32)(((long long)d * VIA_HZ) / n)); }
	{
		/* graphics.library sets the CIA-B TOD to the current line at every vertical blank
		 * (graphics/c/misc.asm 210-212), so it is measured within a frame: 5 ms (< 20 ms), again
		 * when a vertical blank fell in between (the count went down) */
		s32 d = -1;
		u32 t = 0, tries, b0;
		for (tries = 0; tries < 10 && d < 0; tries++) {
			clk_start(&k);
			b0 = tod(0xBFD800, 0x100);
			while ((t = clk_poll(&k)) < VIA_HZ / 200) ;
			d = (s32)(((tod(0xBFD800, 0x100) - b0) & 0xFFFFFF) << 8) >> 8;
		}
		P(S_TM_TODB, d, (u32)(((u64)t * 1000000u) / VIA_HZ), (s32)(((long long)d * VIA_HZ) / (t ? t : 1)));
	}
	P(S_TM_DOS, (ds1[0] - ds0[0]) * 4320000u + (ds1[1] - ds0[1]) * 3000u + ds1[2] - ds0[2]);
	treq(0, 500);
	treq(1, 500);
}

void set_timers(void)
{
	u32 l = R8(VIA1 + 0x0C00) | ((u32)R8(VIA1 + 0x0E00) << 8), rb, ds[3], y, m, d;
	head(S_H_TIMERS);
	P(S_TM_T1, l, (u32)((VIA_HZ * 100u) / (l + 2)));
	P(S_TM_ACR, T(K_VIA1), R8(VIA1 + 0x1600), R8(VIA1 + 0x1C00), R8(VIA1 + 0x1800));
	P(S_TM_ACR, T(K_VIA2), R8(VIA2 + 0x1600), R8(VIA2 + 0x1C00), R8(VIA2 + 0x1800));
	timers_measure();
	rb = EXEC(-498, [RA1] = (u32)T(S_RES_BATT));
	if (!rb) { notdone(S_NOT_READ, S_TM_O_RTC, T(S_R_NORES)); return; }
	{
		u32 s = lc(rb, -12, (u32[9]){ 0 }), sys;
		ymd(s / 86400u, &y, &m, &d);
		P(S_TM_RTC, s, y, m, d, (s % 86400u) / 3600u, (s % 3600u) / 60u, s % 60u);
		DOS(-192, [RD1] = (u32)ds);
		sys = ds[0] * 86400u + ds[1] * 60u + ds[2] / 50u;
		ymd(ds[0], &y, &m, &d);
		P(S_TM_SYS, y, m, d, ds[1] / 60u, ds[1] % 60u, (ds[2] / 50u) % 60u, (s32)(s - sys));
	}
}

/* ---------------- ADB ---------------- */
static void adb_pkt(const struct dx_adb *e, u32 t0)
{
	char b[40];
	u32 i, n = e->len == 0xFF ? 0 : e->len > 8 ? 8 : e->len, cmd = e->cmd & 0x0C;
	b[0] = 0;
	if (e->len == 0xFF) scpy(b, T(S_AD_TO), sizeof b);
	else for (i = 0; i < n; i++) sfmt(b + 3 * i, sizeof b - 3 * i, S_F_HEXSP, e->b[i]);
	P(S_AD_PKT, (u32)(((u64)(e->tick - t0) * 255u) / 1000u), e->cmd, e->cmd >> 4,
	  T(cmd == 0x0C ? S_AD_TALK : cmd == 0x08 ? S_AD_LISTEN : S_AD_FLUSH), e->cmd & 3, b);
}

void set_adb(void)
{
	const struct dx_ent *rq = dx_find(D_ADB_REQ), *lg = dx_find(D_ADB_LOG);
	u32 a, n0, i, secs = O.secs ? O.secs : 5, seen, t0, tos = 0;
	head(S_H_ADB);
	if (!dx_ok() || !rq || !lg) { notdone(S_NOT_RUN, S_AD_O, T(S_R_NODIAG)); return; }
	for (a = 1; a < 16; a++) {
		u8 c = (u8)((a << 4) | 0x0F);
		int found = 0, w;
		n0 = dx_get(D_ADB_LOG_N, 0);
		R8(rq->addr) = c;
		for (w = 0; w < 10 && !found; w++) {
			Delay(1);
			for (i = n0; i != dx_get(D_ADB_LOG_N, 0); i++) {
				const struct dx_adb *e = (const struct dx_adb *)(lg->addr + (i % DX_ADB_N) * lg->stride);
				if (e->cmd != c) continue;
				if (e->len == 0xFF) P(S_AD_NONE, a);
				else if (e->len >= 2) P(S_AD_DEV, a, e->b[1], e->b[0], e->b[1]);
				else P(S_AD_NOREP, a);
				found = 1;
				break;
			}
		}
		if (!found) {
			if (R8(rq->addr) == c) { R8(rq->addr) = 0; notdone(S_NOT_SENT, S_AD_O, T(S_AD_R_NOTAKE)); return; }
			P(S_AD_NOREP, a);
		}
		if (brk()) return;
	}
	P(S_AD_CAP, secs);
	out_flush();
	n0 = seen = dx_get(D_ADB_LOG_N, 0);
	t0 = dx_get(D_TICKS, 0);
	for (i = 0; i < secs * 50 && !brk(); i++) {
		u32 now = dx_get(D_ADB_LOG_N, 0);
		Delay(1);
		if (now - seen > DX_ADB_N) { P(S_AD_LOST, now - seen - DX_ADB_N); seen = now - DX_ADB_N; }
		for (; seen != now; seen++) {
			const struct dx_adb *e = (const struct dx_adb *)(lg->addr + (seen % DX_ADB_N) * lg->stride);
			if (e->len == 0xFF && (e->cmd & 0x0F) == 0x0C) { tos++; continue; }
			adb_pkt(e, t0);
		}
	}
	P(S_AD_TOC, tos);
	P(S_AD_CNT, seen - n0, dx_get(D_ADB_KEYS, 0), dx_get(D_ADB_MOUSE, 0), dx_get(D_ADB_SR, 0), dx_get(D_ADB_REPLIES, 0),
	  dx_get(D_ADB_BTN, 0), dx_get(D_ADB_STATE, 0), dx_get(D_ADB_LAST_STATUS, 0), dx_get(D_ADB_LAST_POLL, 0));
	P(S_AD_MOUSE, dx_get(D_MOUSE_X, 0), dx_get(D_MOUSE_Y, 0), dx_get(D_MOUSE_LEFT, 0), dx_get(D_MOUSE_RIGHT, 0));
}
