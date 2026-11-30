/* Hardware probe: SERIAL set. SCC Z85C30 (Zilog SCC/ESCC User Manual UM010903, sections 5.1-5.2;
 * register access through the WR0 pointer at IPL 7), base from HWINFO[8] (cart/devices/serial.c:
 * channel A control +2, data +6; channel B control +0, data +4), baud rate generator from RTxC =
 * 3.6864 MHz in x16 mode: TC = 115200 / baud - 2. Local loopback = WR14 bit 4. Channel A is used only
 * while serial.device unit 0 is closed; afterwards it gets the loader's set-up (stage2.c scc_chan:
 * WR15 0, WR4 $44, WR11 $50, WR14 0, TC 10, WR14 1, WR10 0, WR3 $C1, WR5 $EA, WR1 0). Channel B
 * carries the debug console and is not used. */
#include "hwp.h"

void scc_regs(void);
static u32 scc_base(void)
{
	if (HWINFO[0] == HW_MAGIC && HWINFO[8]) return HWINFO[8];
	if (dx_ok() && dx_get(D_SCC_BASE, 0)) return dx_get(D_SCC_BASE, 0);
	return SCC_DEF;
}

struct lb { u32 base, tc, n, ext, sent, got, bad, rr1, clocks; };
static void wr(volatile u8 *c, u8 r, u8 v) { *c = r; *c = v; }
static u32 loop_sv(u32 a)
{
	struct lb *l = (struct lb *)a;
	volatile u8 *ctl = (volatile u8 *)(l->base + 2), *dat = (volatile u8 *)(l->base + 6);
	struct clk k;
	u32 i, lim = VIA_HZ / 16, t;
	u8 c;
	wr(ctl, 4, 0x44); wr(ctl, 3, 0xC0); wr(ctl, 5, 0x60); wr(ctl, 11, 0x50); wr(ctl, 14, 0x00);
	wr(ctl, 12, (u8)l->tc); wr(ctl, 13, (u8)(l->tc >> 8));
	wr(ctl, 14, (u8)(l->ext ? 0x01 : 0x11));
	wr(ctl, 3, 0xC1); wr(ctl, 5, 0xEA);
	for (i = 0; i < 8; i++) { *ctl = 0; if (!(*ctl & 1)) break; c = *dat; }
	*ctl = 0x30;
	clk_start(&k);
	for (i = 0; i < l->n; i++) {
		u8 want = (u8)(i == 0 ? 0x55 : i == 1 ? 0xAA : i == 2 ? 0x00 : i == 3 ? 0xFF : (u8)(i * 37));
		t = clk_poll(&k);
		while (!(*ctl & 4)) if (clk_poll(&k) - t > lim) goto out;
		*dat = want;
		l->sent++;
		t = clk_poll(&k);
		while (!(*ctl & 1)) if (clk_poll(&k) - t > lim) goto out;
		*ctl = 1; l->rr1 |= *ctl & 0x70;
		c = *dat;
		l->got++;
		if (c != want) l->bad++;
		l->clocks = clk_poll(&k);
	}
out:
	*ctl = 0x30;
	wr(ctl, 14, 0x00);
	wr(ctl, 15, 0x00); wr(ctl, 4, 0x44); wr(ctl, 11, 0x50); wr(ctl, 14, 0x00);
	wr(ctl, 12, 0x0A); wr(ctl, 13, 0x00); wr(ctl, 14, 0x01); wr(ctl, 10, 0x00);
	wr(ctl, 3, 0xC1); wr(ctl, 5, 0xEA); wr(ctl, 1, 0x00);
	*ctl = 0x10; *ctl = 0x10; *ctl = 0x30;
	return 0;
}

void serial_loop(int ext)
{
	static const u32 bauds[7] = { 300, 1200, 2400, 9600, 19200, 38400, 57600 };
	u32 i, any = 0;
	head(ext ? S_H_SEREXT : S_H_SERLOOP);
	if (dx_ok() && dx_get(D_S_OPENS, 0)) { notdone(S_NOT_RUN, S_SE_O, T(S_SE_R_OPEN)); return; }
	for (i = 0; i < 7; i++) {
		struct lb l;
		u32 n = bauds[i] / 120;
		mset(&l, 0, sizeof l);
		l.base = scc_base(); l.tc = 115200u / bauds[i] - 2; l.ext = (u32)ext;
		l.n = n < 1 ? 1 : n > 32 ? 32 : n;
		sv(loop_sv, (u32)&l);
		P(S_SE_LINE, bauds[i], l.tc, l.sent, l.got, l.bad, l.rr1 ? 1u : 0u, l.rr1,
		  l.clocks ? (u32)(((u64)l.got * 10u * VIA_HZ) / l.clocks) : 0u);
		any += l.got;
		Delay(1);
	}
	if (ext && !any) P(S_SE_NOEXT);
	P(S_SE_RESTORE);
}

void set_serial(void)
{
	u32 u;
	scc_regs();
	if (dx_ok()) {
		P(S_NL);
		for (u = 0; u < 2; u++)
			P(S_SE_STATE, u, T(dx_get(D_S_ON, (int)u) ? S_SE_ON : S_SE_OFF), dx_get(D_S_OPENS, (int)u), dx_get(D_S_BAUD, (int)u),
			  dx_get(D_S_READLEN, (int)u), dx_get(D_S_STOPBITS, (int)u), dx_get(D_S_SERFLAGS, (int)u), dx_get(D_S_WR3, (int)u),
			  dx_get(D_S_WR4, (int)u), dx_get(D_S_WR5, (int)u), dx_get(D_S_TC, (int)u),
			  (dx_get(D_S_RBH, (int)u) - dx_get(D_S_RBT, (int)u)) % (dx_get(D_S_RBSIZE, (int)u) ? dx_get(D_S_RBSIZE, (int)u) : 1),
			  dx_get(D_S_RBSIZE, (int)u), dx_get(D_S_ERR, (int)u));
		P(S_SE_CNT, dx_get(D_SER_RX, 0), dx_get(D_SER_TX, 0), T(dx_get(D_UNIT1_OK, 0) ? S_SE_AVAIL : S_SE_CONS), dx_get(D_DEF_BAUD, 0));
	}
	serial_loop(0);
	if (O.extloop) serial_loop(1);
	else notdone(S_NOT_RUN, S_SE_O, T(S_SE_R_NOEXT));
}
