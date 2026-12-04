/* Hardware test: floppy controller and drives. SWIM / SWIM2 at $50F1E000, the sequences of
 * bench/hwprobe/floppy.c (Linux drivers/block/swim.c and swim_asm.S; SWIM Chip User's Reference,
 * Apple, rev. 1.5, 1988): ISM registers every $200 (reads +$1000), the IWM-to-ISM switch, the phase
 * register test ($F5 $F6 $F7 read back), drive lines CA0-CA2 in the phase register and SEL on VIA1 PA5,
 * sensed on handshake bit 3 (low = asserted), commands by an LSTRB pulse; EJECT is never issued.
 * Handshake register bits (User's Reference p. 25): 7 one FIFO byte ready (read) or free (write),
 * 5 error, 0 mark; mode bits: 0 clear FIFO, 1/2 drive 1/2, 3 action, 4 write, 7 motor.
 * The SuperDrive turns at 300 rpm in MFM mode (SETMFM); its TACH line gives 60 pulses a revolution.
 * Write test (D held, then W at the start screen, and a disk the user confirms as scratch with S): one
 * MFM track written on cylinder 79, head 0, through the ISM write path (gap, sync zeros, three $A1 marks
 * from the mark register, 4096 pattern bytes), read back with the ISM and compared. */
#include "hwtest.h"

#define SW(r)  (SWIM + (r) * 0x200)
#define SRD(r) (SWIM + 0x1000 + (r) * 0x200)
enum { R_DATA, R_MARK, R_ERR, R_PARAM, R_PHASE, R_SETUP, R_MODE, R_HAND };
enum { W_DATA, W_MARK, W_CRC, W_PARAM, W_PHASE, W_SETUP, W_MODE0, W_MODE1 };
#define IW(o) (SWIM + (o))
enum { I_MTROFF = 0x1000, I_Q6L = 0x1800, I_Q6H = 0x1A00, I_Q7L = 0x1C00, I_Q7H = 0x1E00 };
#define VIA1_ORA (VIA1 + 0x1E00)
#define HEADSEL 0x20
#define LSTRB 0x08
#define RELAX 0x03
#define PDIR 0xF0
enum { A_SEEKPOS = 0x000, A_STEP = 0x001, A_MOTORON = 0x002, A_SEEKNEG = 0x004, A_MOTOROFF = 0x006, A_SETMFM = 0x101 };
enum { L_STEPPING = 0x001, L_MOTORON = 0x002, L_TACHO = 0x103, L_DRIVE = 0x007, L_DISKIN = 0x100, L_TRACK0 = 0x102,
       L_WPROT = 0x006, L_HD = 0x107, L_RD0 = 0x004 };
static const u8 pt_dd16[16] = { 0x36, 0x20, 0x60, 0x60, 0x34, 0x34, 0x3A, 0x3A, 0x62, 0x62, 0x36, 0x36, 0x97, 0x3A, 0x57, 0x7A };

static int ism_test(void)
{
	static const u8 t[3] = { 0xF5, 0xF6, 0xF7 };
	int i;
	for (i = 0; i < 3; i++) { R8(SW(W_PHASE)) = t[i]; if (R8(SRD(R_PHASE)) != t[i]) return 0; }
	return 1;
}
static void to_ism(void)
{
	(void)R8(IW(I_Q7L)); (void)R8(IW(I_Q6L)); (void)R8(IW(I_MTROFF)); (void)R8(IW(I_Q6H));
	R8(IW(I_Q7H)) = 0x57; R8(IW(I_Q7H)) = 0x17; R8(IW(I_Q7H)) = 0x57; R8(IW(I_Q7H)) = 0x57;
}
static void to_iwm(void) { R8(SW(W_MODE0)) = 0x08; R8(SW(W_MODE0)) = 0x86; R8(SW(W_MODE0)) = 0x40; (void)R8(IW(I_Q7L)); }
static void sel(u32 s)
{
	u8 a = R8(VIA1_ORA);
	R8(SW(W_PHASE)) = RELAX | PDIR;
	R8(VIA1_ORA) = (u8)((s & 0x100) ? (a | HEADSEL) : (a & ~HEADSEL));
	R8(SW(W_PHASE)) = (u8)((s & 7) | PDIR);
}
static int line(u32 s) { sel(s); spin_us(10); return (R8(SRD(R_HAND)) & 0x08) == 0; }
static void action(u32 a)
{
	if ((a & 0x107) == 0x007) return;
	sel(a); spin_us(1);
	R8(SW(W_PHASE)) = (u8)(LSTRB | (a & 7) | PDIR); spin_us(2);
	R8(SW(W_PHASE)) = (u8)((a & 7) | PDIR); spin_us(1);
}
static void drive(u32 d)
{
	if (d == 1) { R8(SW(W_MODE0)) = 0x04; R8(SW(W_MODE1)) = 0x02; R8(SW(W_MODE1)) = 0x80; }
	else if (d == 2) { R8(SW(W_MODE0)) = 0x02; R8(SW(W_MODE1)) = 0x04; R8(SW(W_MODE1)) = 0x80; }
	else { R8(SW(W_MODE0)) = 0x02; R8(SW(W_MODE0)) = 0x04; R8(SW(W_MODE0)) = 0x80; }
	spin_us(1);
}

static int swim2, ism0;
static u8 via_a, setup0;
static int enter(void)
{
	via_a = R8(VIA1_ORA);
	ism0 = ism_test();
	if (!ism0) { to_ism(); if (!ism_test()) return -1; }
	setup0 = R8(SRD(R_SETUP));
	to_iwm(); swim2 = ism_test();
	if (!swim2) to_ism();
	return 0;
}
static void leave(void)
{
	drive(0);
	R8(SW(W_SETUP)) = setup0;
	R8(SW(W_PHASE)) = RELAX | PDIR;
	if (!ism0 && !swim2) to_iwm();
	R8(VIA1_ORA) = (u8)((R8(VIA1_ORA) & ~HEADSEL) | (via_a & HEADSEL));
}

void swim_probe(int items)
{
	u32 sr = ht_ipl7(), present, disk, hd, wp;
	char m[48];
	if (enter()) { ht_setsr(sr); o_item(ST_FAIL, T_I_SWIM, T_V_NOISM, T_E_SWIM); return; }
	o_item(ST_PASS, T_I_SWIM, swim2 ? T_V_SWIM2 : T_V_SWIM1, T_E_SWIM);
	drive(1);
	present = (u32)line(L_DRIVE); disk = (u32)line(L_DISKIN); hd = (u32)line(L_HD); wp = (u32)line(L_WPROT);
	leave();
	ht_setsr(sr);
	o_item(present ? ST_PASS : ST_FAIL, T_I_FDDRIVE, present ? T_V_PRESENT : T_V_ABSENT, T_E_PRESENT);
	sfmt(m, sizeof m, T_V_DISK, disk ? (hd ? T_HD : T_DD) : T_NODISK, wp ? T_WPROT : "");
	o_item(ST_CHECK, T_I_FDMEDIA, m, T_E_FDMEDIA);
	(void)items;
}

static void wait_ms(u32 ms) { spin_us(ms * 1000); }

static void step_to(u32 *cur, u32 cyl)
{
	struct clk k;
	if (*cur == cyl) return;
	action(cyl > *cur ? A_SEEKPOS : A_SEEKNEG);
	while (*cur != cyl) {
		action(A_STEP); spin_us(150);
		clk_start(&k); while (line(L_STEPPING) && clk_poll(&k) < VIA_HZ / 50) ;
		if (cyl > *cur) (*cur)++; else (*cur)--;
	}
	wait_ms(30);
}

static u8 trk[16384], mk[16384];
static u32 ism_read(u32 max, u32 ms)
{
	struct clk k;
	u32 n = 0, lim = ms * (VIA_HZ / 1000), it = 0;
	sel(L_RD0);
	R8(SW(W_MODE0)) = 0x18; R8(SW(W_MODE1)) = 0x01; R8(SW(W_MODE0)) = 0x01;
	(void)R8(SRD(R_ERR));
	R8(SW(W_MODE1)) = 0x08;
	clk_start(&k);
	while (n < max) {
		u8 h = R8(SRD(R_HAND));
		if (h & 0x80) { mk[n] = h; trk[n++] = R8(SRD(R_MARK)); }
		if ((++it & 15) == 0 && clk_poll(&k) > lim) break;
	}
	R8(SW(W_MODE0)) = 0x08;
	return n;
}
static u8 pat(u32 i) { return (u8)((i * 7) ^ 0x5A); }
static int ism_write(void)
{
	struct clk k;
	u32 i, n = 80 + 12 + 3 + 4096 + 40, lim = VIA_HZ / 2;
	sel(L_RD0);
	R8(SW(W_MODE0)) = 0x18; R8(SW(W_MODE1)) = 0x01; R8(SW(W_MODE0)) = 0x01;
	(void)R8(SRD(R_ERR));
	R8(SW(W_MODE1)) = 0x10;                       /* write */
	R8(SW(W_DATA)) = 0x4E; R8(SW(W_DATA)) = 0x4E;
	R8(SW(W_MODE1)) = 0x08;                       /* action */
	clk_start(&k);
	for (i = 2; i < n; ) {
		if (!(R8(SRD(R_HAND)) & 0x80)) { if (clk_poll(&k) > lim) break; continue; }
		if (i < 80) R8(SW(W_DATA)) = 0x4E;
		else if (i < 92) R8(SW(W_DATA)) = 0x00;
		else if (i < 95) R8(SW(W_MARK)) = 0xA1;
		else if (i < 95 + 4096) R8(SW(W_DATA)) = pat(i - 95);
		else R8(SW(W_DATA)) = 0x4E;
		i++;
	}
	clk_start(&k);
	while (!(R8(SRD(R_HAND)) & 0x20) && clk_poll(&k) < VIA_HZ / 100) ;    /* FIFO ran empty (error bit) */
	R8(SW(W_MODE0)) = 0x18;
	(void)R8(SRD(R_ERR));
	return i == n ? 0 : -1;
}

void t_swim(int write)
{
	char m[64];
	u32 i, cur, steps, lt, c, edges;
	struct clk k;
	o_head(T_H_FLOPPY);
	if (enter()) { o_item(ST_FAIL, T_I_SWIM, T_V_NOISM, T_E_SWIM); return; }
	o_item(ST_PASS, T_I_SWIM, swim2 ? T_V_SWIM2 : T_V_SWIM1, T_E_SWIM);
	{       /* parameter RAM: 16 values written and read back, then restored */
		u8 p0[16];
		u32 bad = 0;
		R8(SW(W_MODE0)) = 0x00; for (i = 0; i < 16; i++) p0[i] = R8(SRD(R_PARAM));
		R8(SW(W_MODE0)) = 0x00; for (i = 0; i < 16; i++) R8(SW(W_PARAM)) = (u8)(i * 17 + 3);
		R8(SW(W_MODE0)) = 0x00; for (i = 0; i < 16; i++) if (R8(SRD(R_PARAM)) != (u8)(i * 17 + 3)) bad++;
		R8(SW(W_MODE0)) = 0x00; for (i = 0; i < 16; i++) R8(SW(W_PARAM)) = p0[i];
		sfmt(m, sizeof m, T_V_BADOF16, bad);
		o_item(bad ? ST_FAIL : ST_PASS, T_I_SWIMPRAM, bad ? m : T_V_ASWRITTEN, T_E_ASWRITTEN);
	}
	drive(1);
	if (!line(L_DRIVE)) { o_item(ST_FAIL, T_I_FDDRIVE, T_V_ABSENT, T_E_PRESENT); leave(); return; }
	o_item(ST_PASS, T_I_FDDRIVE, T_V_PRESENT, T_E_PRESENT);
	if (!line(L_DISKIN)) { o_item(ST_CHECK, T_I_FDMEDIA, T_NODISK, T_E_FDMEDIA); leave(); return; }
	sfmt(m, sizeof m, T_V_DISK, line(L_HD) ? T_HD : T_DD, line(L_WPROT) ? T_WPROT : "");
	o_item(ST_CHECK, T_I_FDMEDIA, m, T_E_FDMEDIA);
	action(A_MOTORON);
	clk_start(&k);
	while (!line(L_MOTORON) && clk_poll(&k) < VIA_HZ * 2) ;
	if (!line(L_MOTORON)) { o_item(ST_FAIL, T_I_FDMOTOR, T_V_NOMOTOR, T_E_FDRPM); goto off; }
	wait_ms(400);
	action(A_SETMFM);
	wait_ms(300);
	edges = 0; lt = (u32)line(L_TACHO);
	clk_start(&k);
	while (clk_poll(&k) < VIA_HZ) { c = (u32)line(L_TACHO); if (c != lt) { if (c) edges++; lt = c; } }
	{
		u32 rpm = edges > 60 ? edges : edges * 60;
		sfmt(m, sizeof m, T_V_RPM, rpm, edges);
		o_item(rpm >= 295 && rpm <= 305 ? ST_PASS : ST_FAIL, T_I_FDMOTOR, m, T_E_FDRPM);
	}
	action(A_SEEKNEG);
	for (steps = 0; steps < 90 && !line(L_TRACK0); steps++) {
		action(A_STEP); spin_us(150);
		clk_start(&k); while (line(L_STEPPING) && clk_poll(&k) < VIA_HZ / 50) ;
		wait_ms(3);
	}
	sfmt(m, sizeof m, T_V_STEPS, steps);
	o_item(line(L_TRACK0) ? ST_PASS : ST_FAIL, T_I_FDRECAL, m, T_E_FDRECAL);
	if (!line(L_TRACK0)) goto off;
	cur = 0;
	step_to(&cur, 79);
	step_to(&cur, 0);
	o_item(line(L_TRACK0) ? ST_PASS : ST_FAIL, T_I_FDSEEK, line(L_TRACK0) ? T_V_TRACK0 : T_V_NOTRACK0, T_E_FDSEEK);
	R8(SW(W_SETUP)) = 0x28;
	R8(SW(W_MODE0)) = 0x00; for (i = 0; i < 16; i++) R8(SW(W_PARAM)) = pt_dd16[i];
	{
		u32 n = ism_read(sizeof trk, 450), marks = 0, a1 = 0;
		for (i = 0; i < n; i++) if (mk[i] & 1) { marks++; if (trk[i] == 0xA1) a1++; }
		sfmt(m, sizeof m, T_V_CAPTURE, n, marks, a1);
		o_item(ST_CHECK, T_I_FDCAPTURE, m, T_E_FDCAPTURE);
	}
	if (write) {
		u32 t0 = ticks(), ok = 0;
		(void)t0;
		step_to(&cur, 79);
		if (line(L_WPROT)) o_item(ST_CHECK, T_I_FDWRITE, T_V_WPROT, T_E_FDWRITE);
		else {
			int w = ism_write();
			u32 n = ism_read(sizeof trk, 450), j;
			for (i = 0; i + 4096 < n; i++)
				if ((mk[i] & 1) && trk[i] == 0xA1 && !(mk[i + 1] & 1)) {
					for (j = 0; j < 4096 && trk[i + 1 + j] == pat(j); j++) ;
					if (j > ok) ok = j;
				}
			sfmt(m, sizeof m, T_V_WRITE, ok, w ? T_V_UNDERRUN : "");
			o_item(ok == 4096 ? ST_PASS : ST_FAIL, T_I_FDWRITE, m, T_E_FDWRITE);
		}
		step_to(&cur, 0);
	} else o_item(ST_CHECK, T_I_FDWRITE, T_V_NOWRITE, T_E_FDWRITE);
off:
	action(A_MOTOROFF);
	leave();
}
