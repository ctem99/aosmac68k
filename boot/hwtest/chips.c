/* Hardware test: VIA, SCC, sound chip, clock chip and parameter RAM, SONIC Ethernet, slot declaration
 * ROMs.
 *  - VIA (Synertek SY6522 data sheet; Mac register spacing $200): T1 latches $0C00/$0E00 read back as
 *    written; IER bit 7 reads 1, writes with bit 7 set or clear the written bits; T1 one-shot: IFR
 *    bit 6 after the loaded count; T2 counts down at 783360 Hz.
 *  - SCC (Zilog Z85C30 / ESCC User Manual UM010903): RR12/RR13 read WR12/WR13, RR2 of channel A the
 *    vector of WR2, RR15 the bits of WR15; WR14 bit 4 local loopback; channel A control +2, data +6,
 *    channel B control +0, data +4; TC = 115200 / baud - 2 for the 3.6864 MHz RTxC clock in x16 mode
 *    (stage2.c scc_chan); RR0 bit 3 DCD (GPi), bit 5 CTS (HSKi, also TRxC on the Mac ports: MIDI
 *    interfaces drive their clock there; Guide to the Macintosh Family Hardware, "Serial I/O Ports").
 *  - Sound chip at $50F14000 (cart/devices/audio.c: FIFO A +$000 left, FIFO B +$400 right, $801 mode,
 *    $803 FIFO control, $804 status, bit 0 A and bit 2 B less than half full, $806 volume).
 *  - Clock chip on VIA1 port B (bit 0 data, 1 clock, 2 enable): Linux arch/m68k/mac/misc.c
 *    via_rtc_send/via_rtc_recv/via_rtc_command; seconds registers 0-3 (command $81 + 4n, register 0
 *    the low byte), extended parameter RAM read: $B8 | (a >> 5), then (a & $1F) << 2, low bits %01.
 *  - SONIC DP83932 at $50F0A000, address PROM at $50F08000 (Linux drivers/net/ethernet/natsemi/
 *    macsonic.c, sonic.h; qemu hw/m68k/q800.c and hw/net/dp8393x.c): registers 4 bytes apart, 32-bit
 *    data path (DCR DW), descriptors with one 16-bit field per long; MAC loopback (RCR LB0) with
 *    promiscuous receive; the PROM holds the address bit-reversed per byte.
 *  - Slot declaration ROMs (Designing Cards and Drivers for the Macintosh Family, chapter 8, "Format
 *    block"): the CRC over fhLength bytes of the byte lanes, the CRC field counted as 0, each step
 *    sum = rol(sum, 1) + byte; the Slot Manager's sReadInfo ($10) and sReadFHeader ($13). */
#include "hwtest.h"
#include "../sccclk.h"

extern u32 snd_attr;
#define VR(b, r) (*(volatile u8 *)((b) + (r) * 0x200))

/* ---------------- VIA ---------------- */
static int via_regs(u32 b, char *why)
{
	static const u8 pat[4] = { 0x55, 0xAA, 0x00, 0xFF };
	u32 i;
	u8 l0 = VR(b, 6), h0 = VR(b, 7), ier0 = VR(b, 14), v;
	for (i = 0; i < 4; i++) {
		VR(b, 6) = pat[i]; VR(b, 7) = (u8)~pat[i];
		if (VR(b, 6) != pat[i] || VR(b, 7) != (u8)~pat[i]) { sfmt(why, 48, T_V_LATCH, pat[i], VR(b, 6)); goto bad; }
	}
	VR(b, 14) = 0x7F;
	if ((v = VR(b, 14)) != 0x80) { sfmt(why, 48, T_V_IER, 0x80u, v); goto bad; }
	VR(b, 14) = 0x82;
	if ((v = VR(b, 14)) != 0x82) { sfmt(why, 48, T_V_IER, 0x82u, v); goto bad; }
	VR(b, 14) = 0x02;
	VR(b, 6) = l0; VR(b, 7) = h0; VR(b, 14) = (u8)(ier0 | 0x80);
	return 0;
bad:
	VR(b, 6) = l0; VR(b, 7) = h0; VR(b, 14) = 0x7F; VR(b, 14) = (u8)(ier0 | 0x80);
	return -1;
}

void t_via(void)
{
	char m[48], why[48];
	u32 k;
	o_head(T_H_VIA);
	for (k = 0; k < 2; k++) {
		u32 b = k ? VIA2 : VIA1;
		int r = via_regs(b, why);
		o_item(r ? ST_FAIL : ST_PASS, k ? T_I_VIA2REG : T_I_VIA1REG, r ? why : T_V_ASWRITTEN, T_E_ASWRITTEN);
	}
	{       /* VIA2 T1 one-shot of 7834 clocks (10 ms), timed on VIA1 T2 */
		struct clk c;
		u8 acr = VR(VIA2, 11);
		u32 t = 0;
		VR(VIA2, 11) = (u8)(acr & 0x3F);
		VR(VIA2, 4) = (u8)(7834 & 0xFF);
		clk_start(&c);
		VR(VIA2, 5) = (u8)(7834 >> 8);
		while (!(VR(VIA2, 13) & 0x40) && (t = clk_poll(&c)) < VIA_HZ / 10) ;
		(void)VR(VIA2, 4);                           /* reading T1C-L clears IFR bit 6 */
		VR(VIA2, 11) = acr;
		sfmt(m, sizeof m, T_V_CLOCKS, t);
		o_item(t > 7834 - 160 && t < 7834 + 160 ? ST_PASS : ST_FAIL, T_I_VIA2T1, m, T_E_VIA2T1);
	}
	{
		u16 a = t2(); spin_us(100);
		sfmt(m, sizeof m, T_V_HEX4X2, a, t2());
		o_item(a != t2() ? ST_PASS : ST_FAIL, T_I_VIA1T2, m, T_E_COUNTING);
	}
}

/* ---------------- SCC ---------------- */
static void wr(u32 ctl, u8 r, u8 v) { R8(ctl) = r; R8(ctl) = v; }
static u8 rr(u32 ctl, u8 r) { R8(ctl) = r; return R8(ctl); }
static void scc_restore(u32 ctl)        /* stage 2's set-up (stage2.c scc_chan): 9600 8N1 */
{
	R8(ctl) = 0x30;
	wr(ctl, 14, 0x00); wr(ctl, 15, 0x00); wr(ctl, 4, 0x44); wr(ctl, 11, 0x50); wr(ctl, 14, 0x00);
	wr(ctl, 12, 0x0A); wr(ctl, 13, 0x00); wr(ctl, 14, 0x01); wr(ctl, 10, 0x00);
	wr(ctl, 3, 0xC1); wr(ctl, 5, 0xEA); wr(ctl, 1, 0x00);
	R8(ctl) = 0x10; R8(ctl) = 0x10; R8(ctl) = 0x30;
}
struct lb { u32 sent, got, bad, clocks; };
static void loop(u32 base, int chan_a, u32 baud, int ext, u32 n, struct lb *l)
{
	u32 ctl = base + (chan_a ? 2 : 0), dat = base + (chan_a ? 6 : 4), tc = 115200u / baud - 2, i, t, lim = VIA_HZ / 16;
	struct clk k;
	mset(l, 0, sizeof *l);
	wr(ctl, 4, 0x44); wr(ctl, 3, 0xC0); wr(ctl, 5, 0x60); wr(ctl, 11, 0x50); wr(ctl, 14, 0x00);
	wr(ctl, 12, (u8)tc); wr(ctl, 13, (u8)(tc >> 8));
	wr(ctl, 14, (u8)(ext ? 0x01 : 0x11));
	wr(ctl, 3, 0xC1); wr(ctl, 5, 0xEA);
	for (i = 0; i < 8; i++) { R8(ctl) = 0; if (!(R8(ctl) & 1)) break; (void)R8(dat); }
	R8(ctl) = 0x30;
	clk_start(&k);
	for (i = 0; i < n; i++) {
		u8 want = (u8)(i * 37 + 0x55), c;
		t = clk_poll(&k);
		while (!(R8(ctl) & 4)) if (clk_poll(&k) - t > lim) goto out;
		R8(dat) = want;
		l->sent++;
		t = clk_poll(&k);
		while (!(R8(ctl) & 1)) if (clk_poll(&k) - t > lim) goto out;
		c = R8(dat);
		l->got++;
		if (c != want) l->bad++;
		l->clocks = clk_poll(&k);
	}
out:
	scc_restore(ctl);
}

static int scc_regs(u32 ctl, int chan_a, char *why)
{
	static const u8 pat[3] = { 0x55, 0xAA, 0x3C };
	u32 i;
	u8 v;
	for (i = 0; i < 3; i++) {
		wr(ctl, 12, pat[i]); wr(ctl, 13, (u8)~pat[i]);
		if ((v = rr(ctl, 12)) != pat[i] || rr(ctl, 13) != (u8)~pat[i]) { sfmt(why, 48, T_V_RR12, pat[i], v); return -1; }
	}
	wr(ctl, 15, 0x88);
	if (((v = rr(ctl, 15)) & 0xFA) != 0x88) { sfmt(why, 48, T_V_RR15, 0x88u, v); wr(ctl, 15, 0); return -1; }
	wr(ctl, 15, 0x00);
	if (chan_a) {
		wr(ctl, 2, 0xA5);
		if ((v = rr(ctl, 2)) != 0xA5) { sfmt(why, 48, T_V_RR2, 0xA5u, v); return -1; }
		wr(ctl, 2, 0x00);
	}
	return 0;
}

void t_scc(void)
{
	static const u32 bauds[3] = { 9600, 38400, 57600 };
	u32 base = C->scc, ch, i, toggles;
	char m[64], why[48], nm[48];
	o_head(T_H_SCC);
	for (ch = 0; ch < 2; ch++) {
		u32 ctl = base + (ch == 0 ? 2 : 0);
		const char *port = ch == 0 ? T_PORT_MODEM : T_PORT_PRINTER;
		int r = scc_regs(ctl, ch == 0, why);
		scc_restore(ctl);
		sfmt(nm, sizeof nm, T_I_SCCREG, port);
		o_item(r ? ST_FAIL : ST_PASS, nm, r ? why : T_V_ASWRITTEN, T_E_ASWRITTEN);
		for (i = 0; i < 3; i++) {
			struct lb l;
			u32 rate;
			loop(base, ch == 0, bauds[i], 0, 24, &l);
			rate = l.clocks ? (u32)(((u64)l.got * 10u * VIA_HZ) / l.clocks) : 0;
			sfmt(nm, sizeof nm, T_I_SCCLOOP, port, bauds[i]);
			sfmt(m, sizeof m, T_V_LOOP, l.got, l.sent, l.bad, rate);
			sfmt(why, sizeof why, T_E_LOOP, bauds[i]);
			o_item(l.got == 24 && !l.bad && rate > bauds[i] * 97 / 100 && rate < bauds[i] * 103 / 100 ? ST_PASS : ST_FAIL, nm, m, why);
		}
		{
			struct lb l;
			loop(base, ch == 0, 9600, 1, 8, &l);
			sfmt(nm, sizeof nm, T_I_SCCPLUG, port);
			sfmt(m, sizeof m, T_V_PLUG, l.got, l.sent, l.bad);
			o_item(!l.got ? ST_CHECK : (l.got == 8 && !l.bad ? ST_PASS : ST_FAIL), nm, l.got ? m : T_V_NOPLUG, T_E_PLUG);
		}
		{       /* clock on TRxC (HSKi): sccclk.h, shared with stage 2 and serial.device */
			u32 khz = sccclk_measure((volatile u8 *)ctl, (volatile u8 *)(base + (ch == 0 ? 6 : 4)), &toggles);
			scc_restore(ctl);
			sfmt(nm, sizeof nm, T_I_SCCCLK, port);
			if (khz) sfmt(m, sizeof m, T_V_CLOCK, khz, toggles); else sfmt(m, sizeof m, T_V_TOGGLES, toggles);
			o_item(ST_CHECK, nm, toggles >= SCCCLK_TOGGLES ? m : T_V_NOCLOCK, T_E_EXTCLK);
		}
	}
}

/* ---------------- sound chip ---------------- */
static u32 feed(u32 ms, u32 hz_l, u32 hz_r, u32 *bytes)
{
	struct clk k;
	u32 lim = ms * (VIA_HZ / 1000), ph_l = 0, ph_r = 0, n = 0, i;
	u8 s;
	{ u8 v = R8(ASC + 0x803); R8(ASC + 0x803) = (u8)(v | 0x80); R8(ASC + 0x803) = (u8)(v & 0x7F); }
	for (i = 0; i < 1024; i++) { R8(ASC) = 0x80; R8(ASC + 0x400) = 0x80; }
	(void)R8(ASC + 0x804);
	clk_start(&k);
	while (clk_poll(&k) < lim) {
		s = R8(ASC + 0x804);
		if (!(s & 0x05)) continue;
		for (i = 0; i < 256; i++) {
			u8 l = 0x80, r = 0x80;
			if (hz_l) { ph_l += hz_l * 65536u / 22254u; l = (u8)((ph_l & 0x8000) ? 0x80 + 48 : 0x80 - 48); }
			if (hz_r) { ph_r += hz_r * 65536u / 22254u; r = (u8)((ph_r & 0x8000) ? 0x80 + 48 : 0x80 - 48); }
			R8(ASC) = l; R8(ASC + 0x400) = r;
		}
		n += 256;
	}
	*bytes = n;
	return k.acc;
}

void t_asc(void)
{
	char m[48];
	u32 v, vol, mode, ok = 1, n, clocks, rate;
	o_head(T_H_ASC);
	if (peek(ASC + 0x800, 1, &v)) { o_item(ST_FAIL, T_I_SNDCHIP, T_V_NOTREAD, T_E_EASC); return; }
	sfmt(m, sizeof m, T_V_HEX2, v);
	o_item((v & 0xF0) == 0xB0 ? ST_PASS : ST_CHECK, T_I_SNDCHIP, m, T_E_EASC);
	vol = R8(ASC + 0x806); mode = R8(ASC + 0x801);
	R8(ASC + 0x806) = 0x40; if (R8(ASC + 0x806) != 0x40) ok = 0;
	R8(ASC + 0x806) = 0xA0; if (R8(ASC + 0x806) != 0xA0) ok = 0;
	R8(ASC + 0x806) = (u8)vol;
	if (mode != 1) { R8(ASC + 0x801) = 1; if (R8(ASC + 0x801) != 1) ok = 0; }
	o_item(ok ? ST_PASS : ST_FAIL, T_I_ASCREG, ok ? T_V_ASWRITTEN : T_V_DIFFERS, T_E_ASWRITTEN);
	clocks = feed(500, 0, 0, &n);
	rate = clocks ? (u32)(((u64)n * VIA_HZ) / clocks) : 0;
	sfmt(m, sizeof m, T_V_RATE, rate);
	o_item(rate > 21600 && rate < 22900 ? ST_PASS : ST_FAIL, T_I_ASCRATE, m, T_E_ASCRATE);
}

void t_sound(void)
{
	u32 n;
	o_head(T_H_SOUNDOUT);
	R8(ASC + 0x806) = 0xA0;
	feed(700, 440, 0, &n);
	feed(150, 0, 0, &n);
	feed(700, 0, 880, &n);
	feed(150, 0, 0, &n);
	o_item(ST_CHECK, T_I_SOUNDL, T_V_PLAYED440, T_E_HEARD);
	o_item(ST_CHECK, T_I_SOUNDR, T_V_PLAYED880, T_E_HEARD);
	o_item(ST_CHECK, T_I_SOUNDIN, (snd_attr & (1u << 5)) ? T_V_INPUT : T_V_NOINPUT, T_E_SOUNDIN);   /* gestaltHasSoundInputDevice */
}

/* ---------------- clock chip and parameter RAM ---------------- */
#define RTC_DATA 0x01
#define RTC_CLK  0x02
#define RTC_ENB  0x04
static void rtc_send(u8 d)
{
	u8 reg = (u8)(R8(VIA1) & ~(RTC_CLK | RTC_DATA));
	int i;
	for (i = 0; i < 8; i++) {
		u8 bit = (u8)((d & 0x80) ? 1 : 0);
		d = (u8)(d << 1);
		R8(VIA1) = (u8)(reg | bit);
		R8(VIA1) = (u8)(reg | bit | RTC_CLK);
	}
}
static u8 rtc_recv(void)
{
	u8 reg = (u8)(R8(VIA1) & ~RTC_CLK), d = 0;
	int i;
	R8(VIA1 + 0x400) &= (u8)~RTC_DATA;
	for (i = 0; i < 8; i++) {
		R8(VIA1) = reg;
		R8(VIA1) = (u8)(reg | RTC_CLK);
		d = (u8)((d << 1) | (R8(VIA1) & RTC_DATA));
	}
	R8(VIA1 + 0x400) |= RTC_DATA;
	return d;
}
static u8 rtc_cmd(u32 cmd)
{
	u8 d;
	cmd = (cmd & ~3u) | 1;
	R8(VIA1) = (u8)((R8(VIA1) | RTC_CLK) & ~RTC_ENB);
	if (cmd & 0xFF00) { rtc_send((u8)(cmd >> 8)); rtc_send((u8)cmd); }
	else rtc_send((u8)cmd);
	d = rtc_recv();
	R8(VIA1) |= RTC_ENB;
	return d;
}
static u32 rtc_seconds(void)
{
	u32 s = 0, i;
	for (i = 0; i < 4; i++) s |= (u32)rtc_cmd(0x80 | ((0 + i) << 2)) << (8 * i);
	return s;
}
static u8 xpram_rd(u32 a) { return rtc_cmd(((u32)(0x80 | (14 << 2)) << 8) | ((a & 0xE0) << 3) | ((a & 0x1F) << 2)); }

static u8 pram_rom[256];
static int pram_rom_ok;
u32 snd_attr;
void t_rtc_rom(void)
{
	int ok;
	pram_rom_ok = !mac_readxpram((256u << 16) | 0, pram_rom);
	snd_attr = gestalt(0x736E6420, &ok);
}

void t_rtc(void)
{
	char m[64];
	u32 s0, s1, i, diff = 0, first = 256;
	struct clk k;
	o_head(T_H_RTC);
	s0 = rtc_seconds();
	clk_start(&k);
	while (clk_poll(&k) < VIA_HZ + VIA_HZ / 5) ;
	s1 = rtc_seconds();
	sfmt(m, sizeof m, T_V_SECS, s0, s1);
	o_item(s1 == s0 + 1 || s1 == s0 + 2 ? ST_PASS : ST_FAIL, T_I_RTCREAD, m, T_E_RTCREAD);
	if (!pram_rom_ok) { o_item(ST_FAIL, T_I_PRAMDIRECT, T_V_NOTREAD, T_E_PRAMSAME); return; }
	for (i = 0; i < 256; i++) if (xpram_rd(i) != pram_rom[i]) { diff++; if (first == 256) first = i; }
	sfmt(m, sizeof m, T_V_PRAMDIFF, diff, first == 256 ? 0 : first);
	o_item(diff ? ST_FAIL : ST_PASS, T_I_PRAMDIRECT, diff ? m : T_V_SAME, T_E_PRAMSAME);
	o_item(pram_rom[12] == 'N' && pram_rom[13] == 'u' && pram_rom[14] == 'M' && pram_rom[15] == 'c' ? ST_PASS : ST_FAIL,
	       T_I_PRAM, pram_rom[12] == 'N' ? T_V_VALID : T_V_INVALID, T_E_PRAM);
}

/* ---------------- SONIC ---------------- */
static u8 rev8(u8 b) { u8 r = 0; int i; for (i = 0; i < 8; i++) if (b & (1 << i)) r |= (u8)(0x80 >> i); return r; }
static int apple_oui(const u8 *a)
{
	return (a[0] == 0x08 && a[1] == 0x00 && a[2] == 0x07) || (a[0] == 0x00 && a[1] == 0x05 && a[2] == 0x02) ||
	       (a[0] == 0x00 && a[1] == 0xA0 && a[2] == 0x40) || (a[0] == 0x00 && a[1] == 0x03 && a[2] == 0x93);
}
static u8 mac_addr[6];
void sonic_prom(int items)
{
	u8 p[8], a[6];
	u32 v, i, x = 0;
	char m[64];
	for (i = 0; i < 8; i++) {
		if (peek(SONIC_PROM + i, 1, &v)) { o_item(ST_FAIL, T_I_SONICPROM, T_V_NOTREAD, T_E_SONICPROM); return; }
		p[i] = (u8)v;
	}
	for (i = 0; i < 6; i++) { a[i] = rev8(p[i]); x ^= p[i]; }
	if (!apple_oui(a) && apple_oui(p)) for (i = 0; i < 6; i++) a[i] = p[i];
	mcpy(mac_addr, a, 6);
	sfmt(m, sizeof m, T_V_MAC, a[0], a[1], a[2], a[3], a[4], a[5], ((x ^ p[7]) & 0xFF) == 0xFF ? T_V_SUMOK : T_V_SUMNO);
	o_item(apple_oui(a) ? ST_PASS : ST_CHECK, T_I_SONICPROM, m, T_E_SONICPROM);
	if (items) {
		u32 sr;
		if (peek(SONIC + 0x28 * 4, 4, &sr)) o_item(ST_FAIL, T_I_SONICREG, T_V_NOTREAD, T_E_SONICREG);
		else { sfmt(m, sizeof m, T_V_HEX4, sr & 0xFFFF); o_item(ST_PASS, T_I_SONICREG, m, T_E_SONICREG); }
	}
}

#define SR_(r) R32(SONIC + (r) * 4)
static u8 sonic_area[0x20000] __attribute__((aligned(16)));
void t_sonic(void)
{
	u32 seg = ((u32)sonic_area + 0xFFFF) & ~0xFFFFu, rra = seg, rda = seg + 0x100, tda = seg + 0x200, txb = seg + 0x400, rxb = seg + 0x1000;
	u32 i, isr = 0, len = 64, st, rl, ok;
	struct clk k;
	char m[64];
	o_head(T_H_SONIC);
	sonic_prom(1);
	if (seg + 0x8000 > (u32)sonic_area + sizeof sonic_area) return;
	mset((void *)seg, 0, 0x8000);
	SR_(0) = 0x0080;                                       /* CR: RST */
	spin_us(100);
	SR_(1) = 0x0039;                                       /* DCR: DW (32 bits), BMS, RFT1, TFT0 */
	SR_(0) = 0x0000;
	SR_(4) = 0x0000; SR_(5) = 0x7FFF;                      /* IMR off, ISR cleared */
	/* receive resource area: 4 entries of 4 longs (buffer pointer low, high, word count low, high) */
	for (i = 0; i < 4; i++) {
		u32 *e = (u32 *)(rra + 16 * i), b = rxb + i * 0x1000;
		e[0] = b & 0xFFFF; e[1] = b >> 16; e[2] = 0x800; e[3] = 0;
	}
	SR_(0x14) = rra >> 16;                                 /* URRA */
	SR_(0x15) = rra & 0xFFFF;                              /* RSA */
	SR_(0x16) = (rra + 64) & 0xFFFF;                       /* REA */
	SR_(0x17) = rra & 0xFFFF;                              /* RRP */
	SR_(0x18) = (rra + 48) & 0xFFFF;                       /* RWP */
	SR_(0x13) = 0x800 - 2;                                 /* EOBC */
	SR_(0) = 0x0100;                                       /* RRRA */
	clk_start(&k);
	while ((SR_(0) & 0x0100) && clk_poll(&k) < VIA_HZ / 100) { }
	/* receive descriptor: status, length, pointer low, high, sequence, link (EOL), in use */
	{ u32 *d = (u32 *)rda; d[0] = 0; d[1] = 0; d[2] = 0; d[3] = 0; d[4] = 0; d[5] = (rda & 0xFFFF) | 1; d[6] = 1; }
	SR_(0x0D) = rda >> 16; SR_(0x0E) = rda & 0xFFFF;       /* URDA, CRDA */
	/* transmit: a broadcast frame with a counting payload */
	for (i = 0; i < len; i++) ((u8 *)txb)[i] = i < 6 ? 0xFF : i < 12 ? mac_addr[i - 6] : (u8)(i * 7);
	{ u32 *d = (u32 *)tda; d[0] = 0; d[1] = 0; d[2] = len; d[3] = 1; d[4] = txb & 0xFFFF; d[5] = txb >> 16; d[6] = len; d[7] = (tda & 0xFFFF) | 1; }
	SR_(6) = tda >> 16; SR_(7) = tda & 0xFFFF;             /* UTDA, CTDA */
	SR_(2) = 0x0200 | 0x1000 | 0x2000;                     /* RCR: LB0 (MAC loopback), PRO, BRD */
	SR_(3) = 0;
	SR_(0) = 0x0008;                                       /* RXEN */
	SR_(0) = 0x0002;                                       /* TXP */
	clk_start(&k);
	while (clk_poll(&k) < VIA_HZ / 10) { isr |= SR_(5) & 0xFFFF; if ((isr & 0x0600) == 0x0600) break; }
	SR_(0) = 0x0004;                                       /* RXDIS */
	st = ((u32 *)rda)[0] & 0xFFFF; rl = ((u32 *)rda)[1] & 0xFFFF;
	ok = (isr & 0x0200) && (st & 1) && rl >= len && !mcmp((void *)(rxb), (void *)txb, len);   /* TXDN; RD status PRX */
	sfmt(m, sizeof m, T_V_SONICLB, isr & 0xFFFF, st, rl);
	o_item(ok ? ST_PASS : ST_FAIL, T_I_SONICLB, m, T_E_SONICLB);
	SR_(0) = 0x0080;                                       /* left in reset */
}

/* ---------------- slot declaration ROMs ---------------- */
struct slotrom { u8 slot, lanes; u32 top, len, crc, calc; int read; };
static struct slotrom sl[8];
static int nsl;
static u8 spb[64];
#define SPL(o) (*(u32 *)(spb + (o)))

static u32 rom_crc(struct slotrom *s, int *err)
{
	u32 a = s->top, n = 0, sum = 0, v, need = s->len, i = 0;
	static u8 buf[65536];
	*err = 0;
	if (need > sizeof buf) need = sizeof buf;
	/* the bytes in the lanes, from the top down */
	while (n < need && i < 4 * need + 16) {
		if (s->lanes & (1u << (a & 3))) {
			if (peek(a, 1, &v)) { *err = 1; return 0; }
			buf[need - 1 - n] = (u8)v;
			n++;
		}
		a--; i++;
	}
	for (i = 0; i < need; i++) {
		u8 b = (i >= need - 12 && i < need - 8) ? 0 : buf[i];   /* fhCRC: bytes 8-11 of the 20-byte format block */
		sum = ((sum << 1) | (sum >> 31)) + b;
	}
	return sum;
}

void nubus_scan(int items)
{
	static const u8 slots[7] = { 0, 9, 10, 11, 12, 13, 14 };
	u32 i;
	char m[64], nm[40];
	nsl = 0;
	for (i = 0; i < 7; i++) {
		u8 info[32], fh[20];
		long e;
		u32 k;
		if (rom_gone) break;
		mset(info, 0, sizeof info); mset(spb, 0, sizeof spb);
		spb[0x31] = slots[i]; SPL(0) = (u32)info;
		e = (s16)mac_slot(0x10, spb);
		if (e || *(s16 *)(info + 4)) continue;
		mset(fh, 0, sizeof fh); mset(spb, 0, sizeof spb);
		spb[0x31] = slots[i]; SPL(0) = (u32)fh;
		if ((s16)mac_slot(0x13, spb)) continue;
		sl[nsl].slot = slots[i]; sl[nsl].lanes = (u8)(fh[19] & 0x0F); sl[nsl].top = *(u32 *)(info + 16);
		sl[nsl].len = *(u32 *)(fh + 4); sl[nsl].crc = *(u32 *)(fh + 8);
		(void)k;
		nsl++;
	}
	for (i = 0; i < (u32)nsl; i++) {
		int err;
		sl[i].calc = rom_crc(&sl[i], &err);
		sl[i].read = !err;
		sfmt(nm, sizeof nm, T_I_SLOTROM, sl[i].slot);
		if (err) { o_item(ST_FAIL, nm, T_V_NOTREAD, T_E_SLOTCRC); continue; }
		if (!sl[i].len) { o_item(ST_CHECK, nm, T_V_NOLEN, T_E_SLOTCRC); continue; }
		sfmt(m, sizeof m, T_V_CRC, sl[i].calc, sl[i].len);
		{ char x[32]; sfmt(x, sizeof x, T_E_CRC, sl[i].crc); o_item(sl[i].calc == sl[i].crc ? ST_PASS : ST_FAIL, nm, m, x); }
	}
	if (!nsl) o_item(ST_CHECK, T_I_SLOTS, T_V_NOCARD, T_E_SLOTCRC);
	(void)items;
}

void t_nubus(void)
{
	u32 i;
	char nm[40], m[48];
	o_head(T_H_NUBUS);
	for (i = 0; i < (u32)nsl; i++) {
		int err;
		u32 c = rom_crc(&sl[i], &err);
		sfmt(nm, sizeof nm, T_I_SLOTREREAD, sl[i].slot);
		sfmt(m, sizeof m, T_V_HEX8, c);
		o_item(!err && c == sl[i].calc ? ST_PASS : ST_FAIL, nm, err ? T_V_NOTREAD : m, T_E_SAMECRC);
	}
	if (!nsl) o_item(ST_CHECK, T_I_SLOTS, T_V_NOCARD, T_E_SLOTCRC);
}
