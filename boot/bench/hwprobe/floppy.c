/* Hardware probe, FLOPPY set: SWIM / SWIM2 floppy controller of the Quadra 800 ($50F1E000;
 * Linux arch/m68k/mac/config.c MAC_FLOPPY_QUADRA $5001E000, the same chip through the $40000 I/O
 * mirror), registers and sequences after Linux drivers/block/swim.c and swim_asm.S and the SWIM Chip
 * User's Reference (Apple, rev. 1.5, 1988; archive.org "SWIMDesignDocs"):
 *  - ISM registers every $200: write data, mark, CRC, parameter, phase, setup, mode0 (clear bits),
 *    mode1 (set bits); read data, mark, error, parameter, phase, setup, status (mode), handshake;
 *  - IWM to ISM: read Q7L, Q6L, motor off, Q6H, then write $57 $17 $57 $57 to Q7H (set_swim_mode);
 *    ISM test: the phase register returns $F5 $F6 $F7 as written (get_swim_mode);
 *  - drive lines: phase bits 0-2 = CA0-CA2, VIA1 port A bit 5 = SEL (HeadSel), sensed on handshake
 *    bit 3 (low = asserted) after 10 us (swim_select, swim_readbit); commands by an LSTRB pulse
 *    (phase bit 3) (swim_action); EJECT ($007) is never issued here;
 *  - ISM read: mode0 = ACTION|WRITE cleared, CLFIFO pulse, error register read, mode1 = ACTION
 *    (User's Reference p. 32, swim_asm.S); a byte is in the FIFO when handshake bit 7 is set; handshake
 *    bit 0 = "the next byte to be read is a mark byte" (User's Reference p. 25); the mark register reads
 *    marks and data bytes without the "mark byte read from data register" error (p. 20). Mode bit 4
 *    (write) is never set.
 *
 * Amiga disks on this drive. AmigaDOS writes a DD track at 250 kbit/s (2 us MFM cells) on a drive
 * turning at 300 rpm (Amiga Hardware Reference Manual, "Disk Subsystem"): 200 ms and 6250 MFM words
 * per revolution, 11 sectors of 544 words, each $AAAA $AAAA (two zero bytes), the sync $4489 $4489,
 * then header, label, checksums and data as odd/even halves (trackdisk mfm.asm). $4489 is the MFM
 * form of $A1 with the clock bit between data bits 4 and 5 missing: the address mark of the IBM MFM
 * format, which the ISM writes from its mark register and recognises when reading (User's Reference
 * pp. 7-8, 18). The SuperDrive turns at a constant 300 rpm for MFM (the SETMFM command), and at the
 * five GCR zone speeds otherwise (User's Reference p. 6, 8). The cell width of an Amiga DD track is
 * therefore the IBM DD width.
 * Open points measured here: the ISM's correction state machine starts a read after 32 pairs of
 * minimum cells (a zero run) followed by a mark (User's Reference p. 19; MAME
 * src/devices/machine/swim1.cpp CSM_COUNT_MIN, 64 cells); an Amiga sector has only 16 minimum cells
 * before its sync; the track gap before sector 0 (encoded zero bytes; 266 in the track model of
 * cart/floppy/mfm.c) has enough. Whether a read started before the
 * gap stays in byte frame and flags the $4489 marks of the following sectors (MAME swim1.cpp keeps the
 * frame and flags every in-frame missing clock) is what captures 1-3 show; capture 6 restarts the read
 * after each sector and shows whether the ISM synchronises on the short sector preamble. The IWM read
 * path (captures 7-10) shifts in one bit per window and hands over a byte when bit 7 is 1 (User's
 * Reference p. 5; IWM Design Spec): from an MFM track it returns groups of 8 cells, each starting at a
 * 1 cell, and the zero cells between groups are dropped. Each IWM byte is stored with VIA1 T2 low
 * byte at its read, so mfmscan.py can estimate the dropped cells from the timing.
 *
 * ISM read timing: the parameter RAM holds 16 counter values in half-clocks of the ISM clock (FCLK,
 * or FCLK/2 with setup bit 3) (User's Reference pp. 13-16; MAME swim1.cpp ism_sync). Linux
 * swim_set_parameters writes $18 $41 $2E $2E $18 $18 $1B $1B $2F $2F $19 $19 $97 $1B $57 $3B, the
 * table for 2/3/4 us pulse spacing (HD, 500 kbit/s) at a 15.6672 MHz ISM clock (User's Reference
 * p. 16), and sets setup $28 (IBM drive, FCLK/2) on the Quadra 800, whose FCLK is 31.3344 MHz
 * (Linux config.c fast_fclk list). DD has 4/6/8 us pulse spacing: each timing value is doubled for
 * FCLK/2 and quadrupled for FCLK, with the internal delays of 3 clocks (MIN) and 2 clocks (the others)
 * kept (User's Reference p. 15), and the correction multiplier is 65536 / (32 * t2). The SWIM2 has no
 * such table: MAME src/devices/machine/swim2.cpp takes the cell from setup bits 2-3 (16, 31, 31, 63
 * clocks), so setup $28 is the 2 us cell there and IWM captures do not apply (no IWM register set).
 *
 * qemu (hw/block/swim.c, version 11.1.2): register sets only. The IWM-to-ISM switch, the phase
 * register, the mode bits and the parameter RAM work; the data, mark, error and setup registers read
 * 0; the handshake register reads $08 only while the phase register holds $77 and 0 otherwise; in the
 * IWM set only the all-ones register reads $FF, data and status read 0; there is no drive and no
 * disk data. Under qemu every status line reads asserted, the motor and seek run without effect,
 * every ISM capture holds 0 bytes and the IWM mode register does not read back.
 *
 * Capture file S:Probe/Track_<cyl>_<head>_<capture>.bin, big-endian (mfmscan.py reads it):
 *   0 "SWCP", 4 version 1 (u16), 6 header size 64 (u16), 8 cylinder, 9 head, 10 capture 1-10,
 *   11 kind (1 ISM, 2 IWM), 12 setup register (ISM) or IWM mode register, 13 ISM mode register during
 *   the read, 14 parameter table (0 at entry, 1 DD at FCLK/2, 2 DD at FCLK, 3 HD at FCLK/2, 255 none),
 *   15 per-byte array kind (1 ISM handshake register before the byte, 2 VIA1 T2 low byte at the byte),
 *   16 byte count n (u32), 20 data offset (u32), 24 per-byte array offset (u32), 28 read time in VIA1
 *   T2 clocks of 783360 Hz (u32), 32 parameter RAM (16 bytes), 48 error register at the end, 49
 *   handshake register at the end, 50 controller (1 SWIM, 2 SWIM2), 51 read restarts (u8), 52-63 0;
 *   then n data bytes and n per-byte values. */
#include "hwp.h"

#define SW(r)  (SWIM + (r) * 0x200)            /* write registers 0-7 */
#define SR_(r) (SWIM + 0x1000 + (r) * 0x200)   /* read registers 0-7 */
enum { R_DATA, R_MARK, R_ERR, R_PARAM, R_PHASE, R_SETUP, R_MODE, R_HAND };
enum { W_DATA, W_MARK, W_CRC, W_PARAM, W_PHASE, W_SETUP, W_MODE0, W_MODE1 };
/* IWM register set: a read of an address sets or clears one state bit (Linux struct iwm) */
#define IW(o) (SWIM + (o))
enum { I_PH0L = 0x0000, I_PH0H = 0x0200, I_PH1L = 0x0400, I_PH1H = 0x0600, I_PH2L = 0x0800, I_PH2H = 0x0A00,
       I_PH3L = 0x0C00, I_PH3H = 0x0E00, I_MTROFF = 0x1000, I_MTRON = 0x1200, I_INTDRV = 0x1400,
       I_Q6L = 0x1800, I_Q6H = 0x1A00, I_Q7L = 0x1C00, I_Q7H = 0x1E00 };
#define VIA1_ORA (VIA1 + 0x1E00)
#define VIA1_T2L (VIA1 + 0x1000)
#define HEADSEL 0x20
#define LSTRB 0x08
#define RELAX 0x03
#define PDIR 0xF0
enum { A_SEEKPOS = 0x000, A_STEP = 0x001, A_MOTORON = 0x002, A_SEEKNEG = 0x004, A_MOTOROFF = 0x006, A_SETMFM = 0x101 };
enum { L_STEPPING = 0x001, L_MOTORON = 0x002, L_TACHO = 0x103, L_DRIVE = 0x007, L_DISKIN = 0x100, L_TRACK0 = 0x102,
       L_READY = 0x106, L_HD = 0x107, L_RD0 = 0x004, L_RD1 = 0x104 };

#define CAP_MAX  65536u     /* bytes per capture: IWM at 1 us windows gives about 56000 in CAP_MS */
#define CAP_MS   450u       /* two revolutions at 300 rpm and 50 ms */
#define SEC_BYTES 540u      /* Amiga sector after its two mark bytes: 270 MFM longs, 2 bytes each */
#define HDR_SIZE 64u
#define CYLS     80u

/* parameter tables (see the header comment); index order MIN, MULT, SSL, SSS, SLL, SLS, RPT, CSLS,
 * LSL, LSS, LLL, LLS, LATE/NORMAL, TIME0, EARLY/NORMAL, TIME1 (User's Reference p. 13) */
static const u8 pt_hd16[16] = { 0x18, 0x41, 0x2E, 0x2E, 0x18, 0x18, 0x1B, 0x1B, 0x2F, 0x2F, 0x19, 0x19, 0x97, 0x1B, 0x57, 0x3B };
static const u8 pt_dd16[16] = { 0x36, 0x20, 0x60, 0x60, 0x34, 0x34, 0x3A, 0x3A, 0x62, 0x62, 0x36, 0x36, 0x97, 0x3A, 0x57, 0x7A };
static const u8 pt_dd32[16] = { 0x72, 0x10, 0xC4, 0xC4, 0x6C, 0x6C, 0x78, 0x78, 0xC8, 0xC8, 0x70, 0x70, 0x97, 0x78, 0x57, 0xF8 };
static u8 prm0[16];                            /* parameter RAM at entry, restored at the end */
static int fl_swim2, fl_break;
/* fl_break: 1 = Ctrl-C seen (brk() clears the signal, so it is kept here), 2 = ISM set not taken
 * back after the IWM captures (no ISM register access after that) */
static int stop(void) { if (!fl_break && brk()) fl_break = 1; return fl_break; }

enum { FK_ISM = 1, FK_IWM = 2 };
enum { PT_FOUND, PT_DD16, PT_DD32, PT_HD16, PT_NONE = 255 };
/* captures: ISM setup bit 5 = IBM drive (pulses), bit 4 = error correction machine, bit 3 = FCLK/2,
 * bit 2 clear = MFM (User's Reference p. 22); IWM mode bit 0 latch, 1 asynchronous, 2 timer off,
 * 3 fast (2 us cells at FCLK/7 or FCLK/8 = 1 MHz), 4 = FCLK/8 (p. 12) */
static const struct fmode { u8 kind, setup, ptab, restart; u16 name; } fm[] = {
	{ FK_ISM, 0x28, PT_DD16, 0, S_FL_MN_DD16 },
	{ FK_ISM, 0x38, PT_DD16, 0, S_FL_MN_DD16E },
	{ FK_ISM, 0x20, PT_DD32, 0, S_FL_MN_DD32 },
	{ FK_ISM, 0x28, PT_HD16, 0, S_FL_MN_HD16 },
	{ FK_ISM, 0x28, PT_FOUND, 0, S_FL_MN_FOUND },
	{ FK_ISM, 0x28, PT_DD16, 1, S_FL_MN_RESTART },
	{ FK_IWM, 0x1F, PT_NONE, 0, S_FL_MN_IWM_F8 },
	{ FK_IWM, 0x17, PT_NONE, 0, S_FL_MN_IWM_S8 },
	{ FK_IWM, 0x0F, PT_NONE, 0, S_FL_MN_IWM_F7 },
	{ FK_IWM, 0x07, PT_NONE, 0, S_FL_MN_IWM_S7 },
};
#define NMODES ((u32)NEL(fm))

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
	(void)r8(IW(I_Q7L)); (void)r8(IW(I_Q6L)); (void)r8(IW(I_MTROFF)); (void)r8(IW(I_Q6H));
	w8(IW(I_Q7H), 0x57); w8(IW(I_Q7H), 0x17); w8(IW(I_Q7H), 0x57); w8(IW(I_Q7H), 0x57);
	return 0;
}
static u32 to_iwm_sv(u32 unused)
{
	(void)unused;
	w8(SW(W_MODE0), 0x08); w8(SW(W_MODE0), 0x86); w8(SW(W_MODE0), 0x40);
	(void)r8(IW(I_Q7L));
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

/* IWM set: CA0-CA2 = PHASE0-2 state bits, LSTRB = PHASE3, SEL = VIA1 PA5; the sense line is status
 * register bit 7 (Q6 = 1, Q7 = 0) (User's Reference pp. 10-11, 26; Linux swim_select order) */
static void iwm_lines(u32 s)
{
	u8 a = r8(VIA1_ORA);
	(void)r8(IW(I_PH3L)); (void)r8(IW(I_PH0H)); (void)r8(IW(I_PH1H)); (void)r8(IW(I_PH2L));
	w8(VIA1_ORA, (u8)((s & 0x100) ? (a | HEADSEL) : (a & ~HEADSEL)));
	(void)r8(IW(s & 1 ? I_PH0H : I_PH0L)); (void)r8(IW(s & 2 ? I_PH1H : I_PH1L)); (void)r8(IW(s & 4 ? I_PH2H : I_PH2L));
}
static u8 iwm_status(void) { u8 st; (void)r8(IW(I_Q7L)); st = r8(IW(I_Q6H)); (void)r8(IW(I_Q6L)); return st; }
static u32 iwm_sense_sv(u32 s) { iwm_lines(s); spin_us(10); return (iwm_status() & 0x80) == 0; }
static u32 iwm_action_sv(u32 a)
{
	if ((a & 0x107) == 0x007) return 0;                 /* EJECT: never */
	iwm_lines(a); spin_us(1);
	(void)r8(IW(I_PH3H)); spin_us(2);
	(void)r8(IW(I_PH3L)); spin_us(1);
	return 0;
}
/* mode register: written with Q6 = Q7 = 1 and the motor off, read back in status bits 0-4; not
 * writable while the 1 s motor-off timer runs (User's Reference p. 12), hence up to 60 tries 20 ms apart */
static u8 iwm_mode(u8 m)
{
	u32 t;
	u8 st = 0;
	for (t = 0; t < 60; t++) {
		(void)r8(IW(I_MTROFF)); (void)r8(IW(I_Q6H)); w8(IW(I_Q7H), m);
		(void)r8(IW(I_Q7L)); st = r8(IW(I_Q6H));
		if ((st & 0x1F) == (m & 0x1F)) break;
		Delay(1);
	}
	(void)r8(IW(I_Q6L));
	return st;
}

/* one capture at IPL 7: data bytes and one per-byte value each, at most max bytes or ms milliseconds */
struct cap { u8 *b, *ax; u32 n, max, ms, ticks, restart, restarts; u8 head, err, hand, mode; };
static void ism_start(void)
{
	w8(SW(W_MODE0), 0x18); w8(SW(W_MODE1), 0x01); w8(SW(W_MODE0), 0x01);
	(void)r8(SR_(R_ERR));
	w8(SW(W_MODE1), 0x08);
}
static u32 ism_cap_sv(u32 a)
{
	struct cap *c = (struct cap *)a;
	struct clk k;
	u32 lim = c->ms * (VIA_HZ / 1000), it = 0, since = 0;
	int armed = 0;
	sel(c->head ? L_RD1 : L_RD0);
	ism_start();
	c->mode = r8(SR_(R_MODE));
	clk_start(&k);
	while (c->n < c->max) {
		u8 h = r8(SR_(R_HAND));
		if (h & 0x80) {
			c->ax[c->n] = h; c->b[c->n] = r8(SR_(R_MARK)); c->n++;
			if (c->restart) {
				if (h & 1) { armed = 1; since = 0; }
				else if (armed && ++since == c->restart) {
					c->err |= r8(SR_(R_ERR));
					ism_start();
					armed = 0; c->restarts++;
				}
			}
		}
		if ((++it & 15) == 0 && clk_poll(&k) > lim) break;
	}
	c->ticks = clk_poll(&k);
	c->hand = r8(SR_(R_HAND));
	c->err |= r8(SR_(R_ERR));
	w8(SW(W_MODE0), 0x08);
	return 0;
}
/* IWM data register (Q6 = Q7 = 0, motor on): valid when bit 7 is set; in asynchronous mode it is
 * cleared after a valid read (User's Reference p. 11), so a byte counts once until bit 7 reads clear */
static u32 iwm_cap_sv(u32 a)
{
	struct cap *c = (struct cap *)a;
	struct clk k;
	u32 lim = c->ms * (VIA_HZ / 1000), it = 0;
	int held = 0;
	clk_start(&k);
	while (c->n < c->max) {
		u8 d = r8(IW(I_Q6L));
		if (d & 0x80) {
			if (!held) { c->ax[c->n] = r8(VIA1_T2L); c->b[c->n++] = d; held = 1; }
		} else held = 0;
		if ((++it & 127) == 0 && clk_poll(&k) > lim) break;
	}
	c->ticks = clk_poll(&k);
	return 0;
}

static u32 interleave(u16 odd, u16 even)
{
	u32 l = 0;
	int i;
	for (i = 0; i < 16; i++) { l |= (u32)((odd >> (15 - i)) & 1) << (31 - 2 * i); l |= (u32)((even >> (15 - i)) & 1) << (30 - 2 * i); }
	return l;
}
static void put16(u8 *p, u32 v) { p[0] = (u8)(v >> 8); p[1] = (u8)v; }
static void put32(u8 *p, u32 v) { p[0] = (u8)(v >> 24); p[1] = (u8)(v >> 16); p[2] = (u8)(v >> 8); p[3] = (u8)v; }

static void save_cap(u32 m, u32 cyl, u32 hd, const struct cap *c, const u8 *pt)
{
	char path[48];
	u8 h[HDR_SIZE];
	u32 fh, e = 0, i;
	sfmt(path, sizeof path, S_FL_CAPPATH, cyl, hd, m + 1);
	mset(h, 0, sizeof h);
	h[0] = 0x53; h[1] = 0x57; h[2] = 0x43; h[3] = 0x50;     /* file magic, ASCII "SWCP" */
	put16(h + 4, 1); put16(h + 6, HDR_SIZE);
	h[8] = (u8)cyl; h[9] = (u8)hd; h[10] = (u8)(m + 1); h[11] = fm[m].kind; h[12] = fm[m].setup;
	h[13] = c->mode; h[14] = fm[m].ptab; h[15] = fm[m].kind == FK_ISM ? 1 : 2;
	put32(h + 16, c->n); put32(h + 20, HDR_SIZE); put32(h + 24, HDR_SIZE + c->n); put32(h + 28, c->ticks);
	if (pt) for (i = 0; i < 16; i++) h[32 + i] = pt[i];
	h[48] = c->err; h[49] = c->hand; h[50] = (u8)(fl_swim2 ? 2 : 1); h[51] = (u8)(c->restarts > 255 ? 255 : c->restarts);
	ensure_dir();
	fh = dos_open(path, MODE_NEWFILE);
	if (!fh) e = IoErr();
	else {
		if (dos_write(fh, h, HDR_SIZE) != (s32)HDR_SIZE || (c->n && (dos_write(fh, c->b, c->n) != (s32)c->n ||
		    dos_write(fh, c->ax, c->n) != (s32)c->n))) { e = IoErr(); if (!e) e = 1; }
		dos_close(fh);
	}
	if (e) notdone(S_NOT_WRITTEN, S_FMT_S, dos_reason(e), path);
	else P(S_FL_FILE, path, HDR_SIZE + 2 * c->n);
}

/* the first mark sequence ending in $A1 and what follows it: Amiga header (odd/even info long, header
 * checksum = XOR of the 10 info and label MFM longs, data bits only, trackdisk mfm.asm) or IBM ID */
static void first_header(const struct cap *c)
{
	const u8 *b = c->b;
	u32 i, j, k;
	char t[40];
	for (i = 0; i < c->n && !((c->ax[i] & 1) && b[i] == 0xA1); i++) ;
	if (i >= c->n) return;
	for (j = i; j < c->n && (c->ax[j] & 1); j++) ;
	if (j + 8 > c->n) return;
	sfmt(t, sizeof t, S_F_HEX8B, b[j], b[j + 1], b[j + 2], b[j + 3], b[j + 4], b[j + 5], b[j + 6], b[j + 7]);
	P(S_FL_AFTER, j, t);
	if (j + 24 <= c->n && (interleave(be16(b + j), be16(b + j + 2)) >> 24) == 0xFF) {
		u32 l = interleave(be16(b + j), be16(b + j + 2)), s = 0;
		for (k = 0; k < 10; k++) s ^= be16(b + j + 2 * k);
		P(S_FL_AMIGA, l >> 24, (l >> 16) & 0xFF, (l >> 8) & 0xFF, l & 0xFF,
		  T(interleave(be16(b + j + 20), be16(b + j + 22)) == interleave(0, (u16)s) ? S_FL_CORRECT : S_FL_INCORRECT));
	} else if (b[j] == 0xFE && j + 5 <= c->n) P(S_FL_IBMID, b[j + 1], b[j + 2], b[j + 3], b[j + 4]);
}

static void cap_ism(u32 m, u32 cyl, u32 hd, u8 *b, u8 *ax)
{
	const struct fmode *f = &fm[m];
	const u8 *pt = f->ptab == PT_DD16 ? pt_dd16 : f->ptab == PT_DD32 ? pt_dd32 : f->ptab == PT_HD16 ? pt_hd16 : prm0;
	struct cap c;
	u32 i, marks = 0, a1 = 0;
	w8(SW(W_SETUP), f->setup);
	w8(SW(W_MODE0), 0x00);                             /* parameter index 0 (swim_set_parameters) */
	for (i = 0; i < 16; i++) w8(SW(W_PARAM), pt[i]);
	mset(&c, 0, sizeof c);
	c.b = b; c.ax = ax; c.max = CAP_MAX; c.ms = CAP_MS; c.head = (u8)hd; c.restart = f->restart ? SEC_BYTES : 0;
	sv(ism_cap_sv, (u32)&c);
	for (i = 0; i < c.n; i++) if (ax[i] & 1) { marks++; if (b[i] == 0xA1) a1++; }
	P(S_FL_CAPI, m + 1, T(f->name), f->setup, c.n, marks, a1, c.err);
	if (c.restart) P(S_FL_RESTARTS, c.restarts);
	first_header(&c);
	save_cap(m, cyl, hd, &c, pt);
}

static void cap_iwm(u32 m, u32 cyl, u32 hd, u8 *b, u8 *ax)
{
	const struct fmode *f = &fm[m];
	struct cap c;
	u8 st = iwm_mode(f->setup);
	if ((st & 0x1F) != (f->setup & 0x1F)) {
		char r[48];
		sfmt(r, sizeof r, S_FL_R_IWMMODE, st & 0x1F);
		notdone(S_NOT_RUN, S_FL_O_CAP, r, m + 1);
		return;
	}
	(void)r8(IW(I_Q7L)); (void)r8(IW(I_Q6L)); (void)r8(IW(I_MTRON)); (void)r8(IW(I_INTDRV));
	sv(iwm_sense_sv, hd ? L_RD1 : L_RD0);              /* head select through the lines, as in the ISM set */
	spin_us(100);
	mset(&c, 0, sizeof c);
	c.b = b; c.ax = ax; c.max = CAP_MAX; c.ms = CAP_MS;
	sv(iwm_cap_sv, (u32)&c);
	P(S_FL_CAPW, m + 1, T(f->name), f->setup, c.n, c.ticks ? (u32)(((u64)c.n * VIA_HZ) / c.ticks) : 0);
	save_cap(m, cyl, hd, &c, 0);
}

/* the IWM captures in [m0, m1): ISM to IWM (Linux set_swim_mode(0)), drive 1 enabled, motor-on line
 * checked, back to ISM; the drive keeps its motor latch across the switch */
static void iwm_captures(u32 m0, u32 m1, u32 cyl, u32 hd, u8 *b, u8 *ax)
{
	u32 m;
	u8 g[3];
	int on, back;
	if (fl_swim2) { notdone(S_NOT_RUN, S_FL_O_IWM, T(S_FL_R_SWIM2)); return; }
	sv(to_iwm_sv, 0);
	(void)iwm_mode(fm[m0].setup);
	(void)r8(IW(I_Q7L)); (void)r8(IW(I_Q6L)); (void)r8(IW(I_MTRON)); (void)r8(IW(I_INTDRV));
	on = (int)sv(iwm_sense_sv, L_MOTORON);
	P(S_FL_IWMON, T(on ? S_FL_TRUE : S_FL_FALSE));
	if (!on) { sv(iwm_action_sv, A_MOTORON); Delay(25); }
	for (m = m0; m < m1; m++) {
		if (fm[m].kind != FK_IWM) continue;
		cap_iwm(m, cyl, hd, b, ax);
		if (stop()) break;
	}
	(void)r8(IW(I_MTROFF));
	sv(to_ism_sv, 0);
	back = ism_test(g);
	P(S_FL_BACKISM, T(back ? S_FL_TAKEN : S_FL_NOTTAKEN));
	if (!back) {                                        /* motor off through the IWM set; no further moves */
		(void)r8(IW(I_MTRON)); (void)r8(IW(I_INTDRV));
		sv(iwm_action_sv, A_MOTOROFF);
		(void)r8(IW(I_MTROFF));
		fl_break = 2;
		return;
	}
	drive(1);
}

static void captures(u32 m0, u32 m1, u32 cyl, u32 hd, u8 *b, u8 *ax)
{
	u32 m;
	int iwm = 0;
	P(S_FL_TRACK, cyl, hd);
	for (m = m0; m < m1; m++) {
		if (fm[m].kind == FK_IWM) { iwm = 1; continue; }
		cap_ism(m, cyl, hd, b, ax);
		if (stop()) return;
	}
	if (iwm) {
		for (m = m0; fm[m].kind != FK_IWM; m++) ;
		iwm_captures(m, m1, cyl, hd, b, ax);
	}
}

static void step_to(u32 *cur, u32 cyl)
{
	struct clk k;
	if (*cur == cyl) return;
	action(cyl > *cur ? A_SEEKPOS : A_SEEKNEG);
	while (*cur != cyl) {
		action(A_STEP); spin_us(150);
		clk_start(&k); while (rline(L_STEPPING) && clk_poll(&k) < VIA_HZ / 50) ;
		if (cyl > *cur) (*cur)++; else (*cur)--;
	}
	Delay(2);                                          /* head settle (Linux swim_seek msleep(30)) */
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

/* MOTOR: motor on, tacho, SETMFM (300 rpm), recalibration, seek, captures; TRACKS: cylinders 0-79,
 * heads 0-1, one capture each (MODE=, default 1), Ctrl-C ends it */
static void track_reads(u32 d)
{
	u32 t0, steps, cur, cyl = O.cyl > CYLS - 1 ? CYLS - 1 : O.cyl, hd = O.head & 1, m0 = 0, m1 = NMODES;
	u8 *b = 0, *ax = 0;
	struct clk k;
	u64 e0;
	u32 fq;
	fl_break = 0;
	if (O.fmode > NMODES) { notdone(S_NOT_RUN, S_FL_O_DISK, T(S_FL_R_BADMODE)); return; }
	if (O.fmode) { m0 = O.fmode - 1; m1 = O.fmode; }
	else if (O.tracks) m1 = 1;
	drive(d);
	if (!rline(L_DRIVE)) { notdone(S_NOT_RUN, S_FL_O_MOTOR, T(S_FL_R_NODRIVE)); return; }
	if (!rline(L_DISKIN)) { notdone(S_NOT_RUN, S_FL_O_DISK, T(S_FL_R_NODISK)); return; }
	if (O.tracks) P(S_FL_MOVESALL, T(d == 1 ? S_FL_INT : S_FL_EXT), CYLS - 1, m0 + 1);
	else P(S_FL_MOVES, T(d == 1 ? S_FL_INT : S_FL_EXT), cyl, hd);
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
	b = (u8 *)AllocMem(CAP_MAX, MEMF_PUBLIC | MEMF_CLEAR);
	ax = (u8 *)AllocMem(CAP_MAX, MEMF_PUBLIC | MEMF_CLEAR);
	if (!b || !ax) { notdone(S_NOT_RUN, S_FL_O_DISK, T(S_R_NOMEM)); goto fre; }
	cur = 0;
	if (O.tracks) {
		u32 c2, h2;
		for (c2 = 0; c2 < CYLS; c2++) {
			step_to(&cur, c2);
			for (h2 = 0; h2 < 2 && !stop(); h2++) captures(m0, m1, c2, h2, b, ax);
			if (stop()) break;
		}
	} else {
		step_to(&cur, cyl);
		P(S_FL_SEEK, cyl, cyl, T(rline(L_READY) ? S_FL_YES : S_FL_NO));
		captures(m0, m1, cyl, hd, b, ax);
	}
	if (fl_break) notdone(S_NOT_RUN, S_FL_O_REST, T(fl_break == 1 ? S_R_BREAK : S_FL_R_NOISM));
fre:
	if (b) FreeMem((u32)b, CAP_MAX);
	if (ax) FreeMem((u32)ax, CAP_MAX);
off:
	action(A_MOTOROFF);
	w8(SW(W_PHASE), RELAX | PDIR);
}

/* VALIDATE (validate.c): controller, drive 1 lines, and with a disk the motor speed from the TACH line
 * after SETMFM (300 rpm: the line is the index then, once a revolution; 60 pulses a revolution in GCR
 * mode), recalibration, a seek to cylinder 79 and back, one ISM MFM capture of cylinder 0 (DD
 * parameters); everything restored as by set_floppy. Never writes, never ejects. */
int floppy_check(struct flck *r)
{
	u8 g[3], g2[3], via_a, setup0 = 0;
	int ism0, i;
	struct clk k;
	mset(r, 0, sizeof *r);
	via_a = r8(VIA1_ORA);
	ism0 = ism_test(g);
	if (!ism0) { sv(to_ism_sv, 0); if (!ism_test(g2)) return -1; }
	setup0 = r8(SR_(R_SETUP));
	w8(SW(W_MODE0), 0x00);
	for (i = 0; i < 16; i++) prm0[i] = r8(SR_(R_PARAM));
	sv(to_iwm_sv, 0);
	r->swim2 = ism_test(g2);
	if (!r->swim2) sv(to_ism_sv, 0);
	fl_swim2 = r->swim2;
	drive(1);
	r->drive = rline(L_DRIVE); r->disk = r->drive && rline(L_DISKIN); r->hd = r->disk && rline(L_HD);
	if (r->disk) {
		u32 lt, c, cur = 0, steps;
		u8 *b = (u8 *)AllocMem(CAP_MAX, MEMF_PUBLIC | MEMF_CLEAR), *ax = (u8 *)AllocMem(CAP_MAX, MEMF_PUBLIC | MEMF_CLEAR);
		action(A_MOTORON);
		for (i = 0; i < 100 && !rline(L_MOTORON); i++) Delay(1);
		r->motor = rline(L_MOTORON);
		if (r->motor) {
			Delay(20);
			action(A_SETMFM);
			Delay(15);
			lt = (u32)rline(L_TACHO);
			clk_start(&k);
			while (clk_poll(&k) < VIA_HZ) { c = (u32)rline(L_TACHO); if (c != lt) { if (c) r->edges++; lt = c; } }
			action(A_SEEKNEG);
			for (steps = 0; steps < 90 && !rline(L_TRACK0); steps++) {
				action(A_STEP); spin_us(150);
				clk_start(&k); while (rline(L_STEPPING) && clk_poll(&k) < VIA_HZ / 50) ;
				Delay(1);
			}
			r->recal = rline(L_TRACK0); r->steps = steps;
			if (r->recal) { step_to(&cur, CYLS - 1); step_to(&cur, 0); r->seek = rline(L_TRACK0); }
			if (r->seek && b && ax) {
				struct cap cp;
				w8(SW(W_SETUP), 0x28);
				w8(SW(W_MODE0), 0x00);
				for (i = 0; i < 16; i++) w8(SW(W_PARAM), pt_dd16[i]);
				mset(&cp, 0, sizeof cp);
				cp.b = b; cp.ax = ax; cp.max = CAP_MAX; cp.ms = CAP_MS;
				sv(ism_cap_sv, (u32)&cp);
				r->bytes = cp.n;
				for (i = 0; i < (int)cp.n; i++) if (ax[i] & 1) { r->marks++; if (b[i] == 0xA1) r->a1++; }
			}
		}
		action(A_MOTOROFF);
		if (b) FreeMem((u32)b, CAP_MAX);
		if (ax) FreeMem((u32)ax, CAP_MAX);
	}
	drive(0);
	w8(SW(W_MODE0), 0x00);
	for (i = 0; i < 16; i++) w8(SW(W_PARAM), prm0[i]);
	w8(SW(W_SETUP), setup0);
	if (!ism0 && !r->swim2) sv(to_iwm_sv, 0);
	w8(SW(W_PHASE), RELAX | PDIR);
	w8(VIA1_ORA, (u8)((r8(VIA1_ORA) & ~HEADSEL) | (via_a & HEADSEL)));
	return 0;
}

void set_floppy(void)
{
	u8 g[3], g2[3], via_a, setup0 = 0;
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
		w8(SW(W_MODE0), 0x00);                             /* parameter index 0 (swim_set_parameters) */
		for (i = 0; i < 16; i++) prm0[i] = r8(SR_(R_PARAM));
		w8(SW(W_MODE0), 0x00);
		P(S_FL_ISMREGS, setup0, r8(SR_(R_MODE)), r8(SR_(R_HAND)));
		P(S_FL_PRAM);
		for (i = 0; i < 16; i++) P(S_F_HEXB, prm0[i]);
		P(S_NL);
		sv(to_iwm_sv, 0);
		swim2 = ism_test(g2);
		P(S_FL_BACK, T(swim2 ? S_FL_NOTTAKEN : S_FL_TAKEN));
		if (!swim2) sv(to_ism_sv, 0);
		fl_swim2 = swim2;
		P(S_FL_KIND, T(swim2 ? S_FL_K_SWIM2 : S_FL_K_SWIM));
		lines_report(1);
		lines_report(2);
		drive(0);
		if (O.motor) {
			track_reads(1);
			if (fl_break == 2) {
				notdone(S_NOT_RESTORED, S_FL_O_SETUP, T(S_FL_R_NOISM));
				w8(VIA1_ORA, (u8)((r8(VIA1_ORA) & ~HEADSEL) | (via_a & HEADSEL)));
				return;
			}
			drive(0);
			w8(SW(W_MODE0), 0x00);
			for (i = 0; i < 16; i++) w8(SW(W_PARAM), prm0[i]);
		}
		else P(S_FL_NOMOVE);
		w8(SW(W_SETUP), setup0);
		if (!ism0 && !swim2) sv(to_iwm_sv, 0);
		w8(SW(W_PHASE), RELAX | PDIR);
	} else P(S_FL_KIND, T(S_FL_K_IWM));
	w8(VIA1_ORA, (u8)((r8(VIA1_ORA) & ~HEADSEL) | (via_a & HEADSEL)));
	P(S_FL_RESTORE, r8(VIA1_ORA), setup0, T(ism0 || swim2 ? S_FL_ISMS : S_FL_IWMS));
}
