/* Hardware test: ADB. While the Mac ROM runs: the ADB Manager's device table (Inside Macintosh:
 * Devices, CountADBs, GetIndADB: ADBDataBlock devType, origADBAddr). Afterwards: polled transactions on
 * the Quadra's VIA1 shift register with the ADB transceiver's state lines ST0/ST1 (VIA1 PB4/PB5) and
 * /CTLR_IRQ (PB3), the sequence of Linux drivers/macintosh/via-macii.c as cart/adb.c runs it from the
 * shift register interrupt, here with VIA1 IFR bit 2 polled at IPL 7. Talk R3 ((address << 4) | $0F)
 * answers with the device's address and handler ID. */
#include "hwtest.h"

#define vBufB 0x0000
#define vDirB 0x0400
#define vSR   0x1400
#define vACR  0x1600
#define vIFR  0x1A00
#define ST_CMD  0x00
#define ST_EVEN 0x10
#define ST_ODD  0x20
#define ST_IDLE 0x30
#define ST_MASK 0x30
#define CTLR_IRQ 0x08
#define SR_EXT  0x0c
#define SR_OUT  0x10
#define SR_CTRL 0x1c

void adb_rom(int items)
{
	long n = mac_countadbs(), i;
	int kbd = 0, mouse = 0;
	char m[48];
	for (i = 1; i <= n; i++) {
		u8 blk[10];
		long a;
		mset(blk, 0, sizeof blk);
		a = mac_getindadb((u32)i, blk);
		if (a < 0) continue;
		o_line(T_L_ADBDEV, (u32)a, blk[1], blk[0]);
		if (blk[1] == 2) kbd = 1;
		if (blk[1] == 3) mouse = 1;
	}
	o_item(kbd ? ST_PASS : ST_FAIL, T_I_ADBKBD, kbd ? T_V_PRESENT : T_V_ABSENT, T_E_PRESENT);
	o_item(mouse ? ST_PASS : ST_FAIL, T_I_ADBMOUSE, mouse ? T_V_PRESENT : T_V_ABSENT, T_E_PRESENT);
	(void)items; (void)m;
}

static int inited;
static void set_st(u8 st) { R8(VIA1 + vBufB) = (u8)((R8(VIA1 + vBufB) & ~ST_MASK) | st); }
static int sr_wait(void)
{
	struct clk k;
	clk_start(&k);
	while (!(R8(VIA1 + vIFR) & 0x04)) if (clk_poll(&k) > VIA_HZ / 100) return -1;
	return 0;
}
static void adb_idle(void)
{
	u8 x;
	R8(VIA1 + vACR) &= (u8)~SR_OUT;
	x = R8(VIA1 + vSR); (void)x;
	set_st(ST_IDLE);
}
static void adb_init(void)
{
	u8 x;
	R8(VIA1 + vDirB) = (u8)((R8(VIA1 + vDirB) | ST_EVEN | ST_ODD) & ~CTLR_IRQ);
	R8(VIA1 + vBufB) |= ST_IDLE;
	R8(VIA1 + vACR) = (u8)((R8(VIA1 + vACR) & ~SR_CTRL) | SR_EXT);
	x = R8(VIA1 + vSR); (void)x;
	spin_us(5000);
	if (R8(VIA1 + vIFR) & 0x04) { x = R8(VIA1 + vSR); (void)x; }
	inited = 1;
}

/* one transaction; reply = the data bytes; returns their count, -1 when the device did not answer
 * (bus timeout) or the transceiver did not respond */
int adb_talk(u32 cmd, u8 *reply)
{
	u8 buf[16], st, x;
	int rlen = 1, tmo = 0, guard;
	if (!inited) adb_init();
	R8(VIA1 + vACR) |= SR_OUT;
	R8(VIA1 + vSR) = (u8)cmd;
	set_st(ST_CMD);
	if (sr_wait()) { adb_idle(); return -1; }
	R8(VIA1 + vACR) &= (u8)~SR_OUT;
	x = R8(VIA1 + vSR); (void)x;
	if ((R8(VIA1 + vBufB) & ST_MASK) == ST_CMD) set_st(ST_EVEN);
	else R8(VIA1 + vBufB) ^= ST_MASK;
	buf[0] = (u8)cmd;
	for (guard = 0; guard < 16; guard++) {
		if (sr_wait()) { adb_idle(); return -1; }
		st = R8(VIA1 + vBufB) & (ST_MASK | CTLR_IRQ);
		x = R8(VIA1 + vSR);
		if (!(st & CTLR_IRQ)) {
			if (st == ST_EVEN && rlen == 1) tmo = 1;
			else if (!(st == ST_ODD && rlen == 2)) break;
		}
		if (rlen < 16) buf[rlen++] = x;
		R8(VIA1 + vBufB) ^= ST_MASK;
	}
	adb_idle();
	if (tmo) return -1;
	mcpy(reply, buf + 1, (u32)(rlen - 1));
	return rlen - 1;
}

/* a key or the mouse button: a Talk R0 reply of the keyboard (a key down) or the mouse (button down),
 * or a reply the transceiver autopolled on its own while the bus was idle (shift register flag with
 * /CTLR_IRQ asserted) */
int adb_activity(void)
{
	u8 r[16];
	int n;
	if ((R8(VIA1 + vIFR) & 0x04) && !(R8(VIA1 + vBufB) & CTLR_IRQ)) { (void)R8(VIA1 + vSR); adb_idle(); return 1; }
	n = adb_talk(0x2C, r);
	if (n >= 1 && ((r[0] != 0xFF && !(r[0] & 0x80)) || (n >= 2 && r[1] != 0xFF && !(r[1] & 0x80)))) return 1;
	n = adb_talk(0x3C, r);
	return n >= 1 && !(r[0] & 0x80);
}

/* before the Mac restarts: the bus left idle with no reply pending, both VIAs' interrupts off and
 * their flags cleared (as stage 2 leaves them at its takeover), so the ROM starts from a quiet state */
void adb_quiet(void)
{
	u32 i;
	for (i = 0; i < 20; i++) {
		spin_us(10000);
		if (R8(VIA1 + vIFR) & 0x04) (void)R8(VIA1 + vSR);
	}
	{ u8 r[16]; adb_talk(0x00, r); }        /* SendReset: every device to its power-up state */
	spin_us(10000);
	if (R8(VIA1 + vIFR) & 0x04) (void)R8(VIA1 + vSR);
	adb_idle();
	R8(VIA1 + 0x1C00) = 0x7F; R8(VIA1 + vIFR) = 0x7F;
	R8(VIA2 + 0x1C00) = 0x7F; R8(VIA2 + vIFR) = 0x7F;
}

void t_adb(void)
{
	u32 a;
	int kbd = 0, mouse = 0, n = 0;
	char m[48];
	o_head(T_H_ADB);
	for (a = 1; a < 16; a++) {
		u8 r[16];
		int k = adb_talk((a << 4) | 0x0F, r);
		if (k >= 2) {
			o_line(T_L_ADBR3, a, r[0] & 0x0F, r[1]);
			n++;
			if (a == 2) kbd = 1;
			if (a == 3) mouse = 1;
		}
		spin_us(2000);
	}
	sfmt(m, sizeof m, n == 1 ? T_V_DEV1 : T_V_DEVN, (u32)n);
	o_item(n ? ST_PASS : ST_FAIL, T_I_ADBTALK, m, T_E_ADBTALK);
	o_item(kbd ? ST_PASS : ST_FAIL, T_I_ADBKBD, kbd ? T_V_PRESENT : T_V_ABSENT, T_E_PRESENT);
	o_item(mouse ? ST_PASS : ST_FAIL, T_I_ADBMOUSE, mouse ? T_V_PRESENT : T_V_ABSENT, T_E_PRESENT);
}
