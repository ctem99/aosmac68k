/* Hardware probe, FLOPPY set: SWIM / SWIM2 floppy controller of the Quadra 800 ($50F1E000;
 * Linux arch/m68k/mac/config.c MAC_FLOPPY_QUADRA $5001E000, the same chip through the $40000 I/O
 * mirror), registers and sequences after Linux drivers/block/swim.c and swim_asm.S:
 *  - ISM registers every $200: write data, mark, CRC, parameter, phase, setup, mode0 (clear bits),
 *    mode1 (set bits); read data, mark, error, parameter, phase, setup, status (mode), handshake;
 *  - IWM to ISM: read Q7L, Q6L, motor off, Q6H, then write $57 $17 $57 $57 to Q7H (set_swim_mode);
 *    ISM test: the phase register returns $F5 $F6 $F7 as written (get_swim_mode);
 *  - drive lines: phase bits 0-2 = CA0-CA2, VIA1 port A bit 5 = SEL (HeadSel), sensed on handshake
 *    bit 3 (low = asserted) after 10 us (swim_select, swim_readbit); commands by an LSTRB pulse
 *    (phase bit 3) (swim_action); EJECT ($007) is never issued here;
 *  - MFM read: mode0 = ACTION|WRITE cleared, CLFIFO pulse, error register read, mode1 = ACTION; bytes
 *    when handshake bit 7 (one byte) is set; bit 0 = the byte in front is a mark byte (MAME
 *    src/devices/machine/swim2.cpp handshake read). Mode bit 4 (write) is never set.
 * Set-ups tried per track: setup $28 (IBM drive, FCLK/2: Linux fast_fclk for the Quadra 800) and $20
 * (FCLK), each with mode bit 5 (HDSEL) off and on; MAME swim2.cpp derives the cell time from setup
 * bits 2-3 (16 or 31 clocks), so one of the two FCLK settings is the 250 kbit/s rate and the other
 * the 500 kbit/s rate depending on the chip clock. The Amiga sync word $4489 is the MFM mark byte $A1
 * (an $A1 data byte with a missing clock bit), so Amiga tracks show as mark bytes $A1 $A1 followed by
 * the odd and even halves of the sector header long (Amiga trackdisk format: info long, label,
 * header and data checksums, data; odd bits first). */
#include "hwp.h"

#define SW(r)  (SWIM + (r) * 0x200)            /* write registers 0-7 */
#define SR_(r) (SWIM + 0x1000 + (r) * 0x200)   /* read registers 0-7 */
enum { R_DATA, R_MARK, R_ERR, R_PARAM, R_PHASE, R_SETUP, R_MODE, R_HAND };
enum { W_DATA, W_MARK, W_CRC, W_PARAM, W_PHASE, W_SETUP, W_MODE0, W_MODE1 };
#define VIA1_ORA (VIA1 + 0x1E00)
#define HEADSEL 0x20
#define LSTRB 0x08
#define RELAX 0x03
#define PDIR 0xF0
enum { A_SEEKPOS = 0x000, A_STEP = 0x001, A_MOTORON = 0x002, A_SEEKNEG = 0x004, A_MOTOROFF = 0x006, A_SETMFM = 0x101 };
enum { L_STEPPING = 0x001, L_MOTORON = 0x002, L_TACHO = 0x103, L_DRIVE = 0x007, L_DISKIN = 0x100, L_TRACK0 = 0x102,
       L_READY = 0x106, L_HD = 0x107, L_RD0 = 0x004, L_RD1 = 0x104 };

static void w8(u32 a, u8 v) { R8(a) = v; }
static u8 r8(u32 a) { return R8(a); }

static int ism_test(u8 *got)
{
	static const u8 t[3] = { 0xF5, 0xF6, 0xF7 };
	int i, ok = 1;
	for (i = 0; i < 3; i++) { w8(SW(W_PHASE), t[i]); got[i] = r8(SR_(R_PHASE)); if (got[i] != t[i]) ok = 0; }
	return ok;
}
static u32 to_ism_sv(u32 unused)
{
	(void)unused;
	(void)r8(SWIM + 0x1C00); (void)r8(SWIM + 0x1800); (void)r8(SWIM + 0x1000); (void)r8(SWIM + 0x1A00);
	w8(SWIM + 0x1E00, 0x57); w8(SWIM + 0x1E00, 0x17); w8(SWIM + 0x1E00, 0x57); w8(SWIM + 0x1E00, 0x57);
	return 0;
}
static u32 to_iwm_sv(u32 unused)
{
	(void)unused;
	w8(SW(W_MODE0), 0x08); w8(SW(W_MODE0), 0x86); w8(SW(W_MODE0), 0x40);
	(void)r8(SWIM + 0x1C00);
	return 0;
}

/* line sense (swim_select + swim_readbit) at IPL 7; VIA1 PA5 is restored by the caller */
static void sel(u32 s)
{
	u8 a = r8(VIA1_ORA);
	w8(SW(W_PHASE), RELAX | PDIR);
	w8(VIA1_ORA, (u8)((s & 0x100) ? (a | HEADSEL) : (a & ~HEADSEL)));
	w8(SW(W_PHASE), (u8)((s & 7) | PDIR));
}
static int line(u32 s) { sel(s); spin_us(10); return (r8(SR_(R_HAND)) & 0x08) == 0; }
static u32 line_sv(u32 s) { return (u32)line(s); }
static int rline(u32 s) { return (int)sv(line_sv, s); }
static u32 action_sv(u32 a)
{
	if ((a & 0x107) == 0x007) return 0;                 /* EJECT: never */
	sel(a); spin_us(1);
	w8(SW(W_PHASE), (u8)(LSTRB | (a & 7) | PDIR)); spin_us(2);
	w8(SW(W_PHASE), (u8)((a & 7) | PDIR)); spin_us(1);
	return 0;
}
static void action(u32 a) { sv(action_sv, a); }
static u32 drive_sv(u32 d)
{
	if (d == 1) { w8(SW(W_MODE0), 0x04); w8(SW(W_MODE1), 0x02); w8(SW(W_MODE1), 0x80); }
	else if (d == 2) { w8(SW(W_MODE0), 0x02); w8(SW(W_MODE1), 0x04); w8(SW(W_MODE1), 0x80); }
	else { w8(SW(W_MODE0), 0x02); w8(SW(W_MODE0), 0x04); w8(SW(W_MODE0), 0x80); }
	spin_us(1);
	return 0;
}
static void drive(u32 d) { sv(drive_sv, d); }

/* one capture window at IPL 7: bytes and their mark flags, at most n bytes or ms milliseconds */
struct cap { u8 *b, *mk; u32 n, max, ms; };
static u32 cap_sv(u32 a)
{
	struct cap *c = (struct cap *)a;
	struct clk k;
	u32 lim = c->ms * (VIA_HZ / 1000), it = 0;
	w8(SW(W_MODE0), 0x18); w8(SW(W_MODE1), 0x01); w8(SW(W_MODE0), 0x01);
	(void)r8(SR_(R_ERR));
	w8(SW(W_MODE1), 0x08);
	clk_start(&k);
	while (c->n < c->max) {
		u8 h = r8(SR_(R_HAND));
		if (h & 0x80) { c->mk[c->n] = h & 1; c->b[c->n] = r8(SR_(R_MARK)); c->n++; }
		if ((++it & 15) == 0 && clk_poll(&k) > lim) break;
	}
	w8(SW(W_MODE0), 0x08);
	return 0;
}

static u32 interleave(u16 odd, u16 even)
{
	u32 l = 0;
	int i;
	for (i = 0; i < 16; i++) { l |= (u32)((odd >> (15 - i)) & 1) << (31 - 2 * i); l |= (u32)((even >> (15 - i)) & 1) << (30 - 2 * i); }
	return l;
}

static void lines_report(u32 d)
{
	static const u16 nm[16] = { S_FL_L0, S_FL_L1, S_FL_L2, S_FL_L3, S_FL_L4, S_FL_L5, S_FL_L6, S_FL_L7,
	                            S_FL_L8, S_FL_L9, S_FL_L10, S_FL_L11, S_FL_L12, S_FL_L13, S_FL_L14, S_FL_L15 };
	u32 i, s;
	drive(d);
	P(S_FL_DRIVE, T(d == 1 ? S_FL_INT : S_FL_EXT));
	u32 set = 0;
	for (i = 0; i < 16; i++) { int v; s = (i & 8 ? 0x100 : 0) | (i & 7); v = rline(s); set += (u32)v; P(S_FL_LINE, T(nm[i]), T(v ? S_FL_TRUE : S_FL_FALSE), s); }
	if (set == 0 || set == 16) P(S_FL_STUCK, T(set ? S_FL_TRUE : S_FL_FALSE));
}

static void track_reads(u32 d)
{
	static const u8 setups[4] = { 0x28, 0x28, 0x20, 0x20 };
	u32 v, w, i, t0, steps, best = 0, bestm = 0, cyl = O.cyl > 79 ? 79 : O.cyl, hd = O.head & 1;
	u8 *buf[4];
	u8 *mk = 0;
	u32 cnt[4], marks[4];
	struct clk k;
	u64 e0;
	u32 fq;
	drive(d);
	if (!rline(L_DRIVE)) { notdone(S_NOT_RUN, S_FL_O_MOTOR, T(S_FL_R_NODRIVE)); return; }
	if (!rline(L_DISKIN)) { notdone(S_NOT_RUN, S_FL_O_DISK, T(S_FL_R_NODISK)); return; }
	P(S_FL_MOVES, T(d == 1 ? S_FL_INT : S_FL_EXT), cyl, hd);
	action(A_MOTORON);
	e0 = eclock(&fq);
	t0 = 0;
	while (!rline(L_MOTORON) && (t0 = ms_since(e0, fq)) < 2000) Delay(1);
	if (!rline(L_MOTORON)) { notdone(S_NOT_RUN, S_FL_O_MOTOR, T(S_FL_R_NOMOTOR)); goto off; }
	t0 = ms_since(e0, fq);
	{
		u32 trans = 0, lt = (u32)rline(L_TACHO), c;
		clk_start(&k);
		while (clk_poll(&k) < VIA_HZ / 2) { c = (u32)rline(L_TACHO); if (c != lt) { trans++; lt = c; } }
		P(S_FL_MOTORON, t0, trans, trans * 2);
	}
	action(A_SETMFM);
	action(A_SEEKNEG);
	for (steps = 0; steps < 100 && !rline(L_TRACK0); steps++) {
		action(A_STEP); spin_us(150);
		clk_start(&k); while (rline(L_STEPPING) && clk_poll(&k) < VIA_HZ / 50) ;
		Delay(1);
	}
	if (!rline(L_TRACK0)) { notdone(S_NOT_RUN, S_FL_O_DISK, T(S_FL_R_RECAL)); goto off; }
	P(S_FL_RECAL, steps);
	action(A_SEEKPOS);
	for (i = 0; i < cyl; i++) {
		action(A_STEP); spin_us(150);
		clk_start(&k); while (rline(L_STEPPING) && clk_poll(&k) < VIA_HZ / 50) ;
	}
	Delay(2);
	P(S_FL_SEEK, cyl, cyl, T(rline(L_READY) ? S_FL_YES : S_FL_NO));
	sv(line_sv, hd ? L_RD1 : L_RD0);                       /* head select via the select lines */
	mk = (u8 *)AllocMem(4 * 16384, MEMF_PUBLIC | MEMF_CLEAR);
	for (v = 0; v < 4; v++) buf[v] = (u8 *)AllocMem(16384, MEMF_PUBLIC | MEMF_CLEAR);
	if (!mk || !buf[0] || !buf[1] || !buf[2] || !buf[3]) { notdone(S_NOT_RUN, S_FL_O_DISK, T(S_R_NOMEM)); goto fre; }
	for (v = 0; v < 4; v++) {
		struct cap c;
		int first = -1;
		w8(SW(W_SETUP), setups[v]);
		if (v & 1) w8(SW(W_MODE1), 0x20); else w8(SW(W_MODE0), 0x20);
		cnt[v] = marks[v] = 0;
		for (w = 0; w < 3; w++) {
			c.b = buf[v] + cnt[v]; c.mk = mk + v * 16384 + cnt[v]; c.n = 0; c.max = 16384 - cnt[v]; c.ms = 60;
			if (!c.max) break;
			sv(cap_sv, (u32)&c);
			cnt[v] += c.n;
			Delay(1);
		}
		for (i = 0; i < cnt[v]; i++) if (mk[v * 16384 + i]) { marks[v]++; if (first < 0) first = (int)i; }
		{ char fm[40]; fm[0] = 0; if (first >= 0) sfmt(fm, sizeof fm, S_FL_FIRST, (u32)first); P(S_FL_VAR, v + 1, setups[v], T(v & 1 ? S_ON : S_OFF), cnt[v], marks[v], fm); }
		if (first >= 0) {
			u8 *b = buf[v];
			u32 j = (u32)first;
			while (j < cnt[v] && mk[v * 16384 + j]) j++;
			if (j + 8 <= cnt[v]) {
				char t[40];
				sfmt(t, sizeof t, S_F_HEX8B, b[j], b[j + 1], b[j + 2], b[j + 3], b[j + 4], b[j + 5], b[j + 6], b[j + 7]);
				P(S_FL_AFTER, t);
				if (b[j - 1] == 0xA1 && j + 4 <= cnt[v] && (b[j] == 0x55 || b[j] == 0x54)) {
					u32 l = interleave(be16(b + j), be16(b + j + 2));
					P(S_FL_AMIGA, l >> 24, (l >> 16) & 0xFF, (l >> 8) & 0xFF, l & 0xFF);
				} else if (b[j] == 0xFE && j + 5 <= cnt[v]) P(S_FL_IBMID, b[j + 1], b[j + 2], b[j + 3], b[j + 4]);
			}
		}
		if (marks[v] > bestm) { bestm = marks[v]; best = v; }
		if (brk()) break;
	}
	w8(SW(W_MODE0), 0x20);
	if (bestm) {
		char path[40];
		u32 e, n = 0;
		sfmt(path, sizeof path, S_FL_CAPPATH, cyl, hd);
		e = save_file(path, buf[best], cnt[best]);
		if (e) notdone(S_NOT_WRITTEN, S_FL_SAVEFAIL, dos_reason(e));
		else P(S_FL_BEST, best + 1, path, cnt[best]);
		P(S_FL_MARKS);
		for (i = 0; i < cnt[best] && n < 64; i++) if (mk[best * 16384 + i]) { P(S_FL_OFF, i); n++; }
		P(S_NL);
	} else P(S_FL_NOMARK);
fre:
	for (v = 0; v < 4; v++) FreeMem((u32)buf[v], 16384);
	FreeMem((u32)mk, 4 * 16384);
off:
	action(A_MOTOROFF);
	w8(SW(W_PHASE), RELAX | PDIR);
}

void set_floppy(void)
{
	u8 g[3], g2[3], via_a, setup0 = 0, prm[4];
	int ism0, ism = 0, swim2 = 0, i;
	head(S_H_FLOPPY, SWIM);
	via_a = r8(VIA1_ORA);
	ism0 = ism_test(g);
	P(S_FL_PHASE, g[0], g[1], g[2]);
	P(S_FL_ENTRY, T(ism0 ? S_FL_ISM : S_FL_IWM));
	ism = ism0;
	if (!ism) { sv(to_ism_sv, 0); ism = ism_test(g2); P(S_FL_SWITCH, T(ism ? S_FL_TAKEN : S_FL_NOTTAKEN)); }
	if (ism) {
		setup0 = r8(SR_(R_SETUP));
		for (i = 0; i < 4; i++) prm[i] = r8(SR_(R_PARAM));
		w8(SW(W_MODE0), 0x00);                             /* parameter index back to 0 (swim_set_parameters) */
		P(S_FL_ISMREGS, setup0, r8(SR_(R_MODE)), r8(SR_(R_HAND)), prm[0], prm[1], prm[2], prm[3]);
		sv(to_iwm_sv, 0);
		swim2 = ism_test(g2);
		P(S_FL_BACK, T(swim2 ? S_FL_NOTTAKEN : S_FL_TAKEN));
		if (!swim2) sv(to_ism_sv, 0);
		P(S_FL_KIND, T(swim2 ? S_FL_K_SWIM2 : S_FL_K_SWIM));
		lines_report(1);
		lines_report(2);
		drive(0);
		if (O.motor) { track_reads(1); drive(0); }
		else P(S_FL_NOMOVE);
		w8(SW(W_SETUP), setup0);
		if (!ism0 && !swim2) sv(to_iwm_sv, 0);
		w8(SW(W_PHASE), RELAX | PDIR);
	} else P(S_FL_KIND, T(S_FL_K_IWM));
	w8(VIA1_ORA, (u8)((r8(VIA1_ORA) & ~HEADSEL) | (via_a & HEADSEL)));
	P(S_FL_RESTORE, r8(VIA1_ORA), setup0, T(ism0 || swim2 ? S_FL_ISMS : S_FL_IWMS));
}
