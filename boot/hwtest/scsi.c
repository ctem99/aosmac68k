/* Hardware test: SCSI through the 53C96 directly (after the Mac ROM was left): the polled command of
 * cart/scsi.c esp_cmd_dir (Linux drivers/scsi/mac_esp.c and esp_scsi.h: registers every 16 bytes at
 * $50F10000, 16.5 MHz clock, conversion factor 4, selection timeout register 126 = 250 ms; PIO through
 * the 16-byte FIFO; select without ATN). Tests: register read-back (configuration 1-3, transfer count,
 * FIFO and its count), the bus scan with INQUIRY, the selection timeout of an absent ID timed on VIA1
 * timer 2, INQUIRY with parity checking on (configuration 1 bit 4; status bit 5 = parity error), the
 * READ(10) rate of the boot disk at 64 KB per command, and a write test of the scratch area (report.h:
 * written, read back, compared; the area belongs to the test). */
#include "hwtest.h"

#define ER(r)    R8(ESP + (r) * 16)
#define EW(r, v) (R8(ESP + (r) * 16) = (u8)(v))
enum { TCLOW = 0, TCMED = 1, FIFO = 2, CMD = 3, STATUS = 4, BUSID = 4, INTR = 5, TIMEO = 5,
       SSTEP = 6, STP = 6, FFLAGS = 7, SOFF = 7, CFG1 = 8, CFACT = 9, CFG2 = 11, CFG3 = 12 };
enum { C_NOP = 0x00, C_FLUSH = 0x01, C_RESET = 0x02, C_TI = 0x10, C_ICCS = 0x11, C_MOK = 0x12, C_SEL = 0x41 };
#define I_DC 0x20
#define PH_DO 0
#define PH_DI 1
#define PH_ST 3
#define PH_MO 6
#define PH_MI 7

static u8 cfg1 = 0x07;
static u32 last_sel_clocks;
static int esp_wait(u8 *st, u8 *ir)
{
	u32 n = 4000000;
	while (n--) {
		u8 s = ER(STATUS);
		if (s & 0x80) { *st = s; (void)ER(SSTEP); *ir = ER(INTR); return 0; }
	}
	return -1;
}
void esp_init(void)
{
	u8 st, ir;
	EW(CMD, C_RESET); EW(CMD, C_NOP);
	EW(CFG1, cfg1); EW(CFACT, 4); EW(STP, 0); EW(SOFF, 0); EW(TIMEO, 126);
	EW(CFG2, 0); EW(CFG3, 0); EW(TCLOW, 0); EW(TCMED, 0);
	EW(CMD, C_FLUSH);
	if (ER(STATUS) & 0x80) esp_wait(&st, &ir);
}

/* one command; 0 and the status byte, or -1 no target, -2 timeout, -3 phase error; *act bytes moved */
static u8 par_seen;
int esp_cmd(int id, const u8 *cdb, int clen, u8 *buf, u32 len, u32 *act, u8 *status, int write)
{
	static int ready;
	u8 st, ir;
	u32 done = 0;
	int i, guard = 0;
	struct clk k;
	if (!ready) { esp_init(); ready = 1; }
	*status = 0xFF;
	EW(CMD, C_FLUSH);
	EW(BUSID, id & 7); EW(TIMEO, 126); EW(STP, 0); EW(SOFF, 0);
	for (i = 0; i < clen; i++) EW(FIFO, cdb[i]);
	clk_start(&k);
	EW(CMD, C_SEL);
	{
		u32 n = 40000000;
		while (!(ER(STATUS) & 0x80) && --n) if ((n & 63) == 0) clk_poll(&k);
		if (!n) goto timeout;
		last_sel_clocks = clk_poll(&k);
		st = ER(STATUS); (void)ER(SSTEP); ir = ER(INTR);
	}
	if (st & 0x20) par_seen = 1;
	if (ir & I_DC) { *act = 0; return -1; }
	for (;;) {
		u8 ph = st & 7;
		if (st & 0x20) par_seen = 1;
		if (++guard > 2000000) goto timeout;
		if (ir & I_DC) break;
		if (ph == PH_DI) {
			u32 n;
			EW(CMD, C_TI);
			if (esp_wait(&st, &ir)) goto timeout;
			n = ER(FFLAGS) & 0x1f;
			while (n--) { u8 b = ER(FIFO); if (done < len && !write) buf[done] = b; done++; }
			continue;
		}
		if (ph == PH_DO) {
			u32 n = 0, left;
			EW(CMD, C_FLUSH);
			while (n < 16 && done + n < len) { EW(FIFO, write ? buf[done + n] : 0); n++; }
			if (!n) EW(FIFO, 0);
			EW(CMD, C_TI);
			if (esp_wait(&st, &ir)) goto timeout;
			left = ER(FFLAGS) & 0x1f;
			done += n > left ? n - left : 0;
			continue;
		}
		if (ph == PH_ST) {
			u32 n = ER(FFLAGS) & 0x1f;
			while (n--) { u8 b = ER(FIFO); if (done < len && !write) buf[done] = b; done++; }
			EW(CMD, C_ICCS);
			if (esp_wait(&st, &ir)) goto timeout;
			n = ER(FFLAGS) & 0x1f;
			if (n >= 1) *status = ER(FIFO);
			if (n >= 2) (void)ER(FIFO);
			EW(CMD, C_MOK);
			if (esp_wait(&st, &ir)) goto timeout;
			break;
		}
		if (ph == PH_MI) {
			EW(CMD, C_TI);
			if (esp_wait(&st, &ir)) goto timeout;
			(void)ER(FIFO);
			EW(CMD, C_MOK);
			if (esp_wait(&st, &ir)) goto timeout;
			continue;
		}
		if (ph == PH_MO) {
			EW(CMD, C_FLUSH); EW(FIFO, 0x08); EW(CMD, C_TI);
			if (esp_wait(&st, &ir)) goto timeout;
			continue;
		}
		esp_init();
		*act = done > len ? len : done;
		return -3;
	}
	*act = done > len ? len : done;
	return 0;
timeout:
	esp_init();
	*act = done > len ? len : done;
	return -2;
}

static u8 big[65536];
static u8 big2[65536];

void t_scsi(void)
{
	char m[64], nm[40];
	u32 id, act, n = 0, absent = 8, i;
	u8 st;
	o_head(T_H_SCSI);
	{       /* registers: configuration 1-3 and the transfer counter written and read back; FIFO count */
		u32 bad = 0;
		u8 v;
		EW(CFG2, 0x08); if ((v = ER(CFG2)) != 0x08) bad++;
		EW(CFG3, 0x04); if ((v = ER(CFG3)) != 0x04) bad++;
		EW(CFG1, 0x17); if ((v = ER(CFG1)) != 0x17) bad++;
		EW(CMD, C_FLUSH);
		for (i = 0; i < 5; i++) EW(FIFO, (u8)(0x30 + i));
		if ((ER(FFLAGS) & 0x1F) != 5) bad++;
		for (i = 0; i < 5; i++) if (ER(FIFO) != (u8)(0x30 + i)) bad++;
		esp_init();
		sfmt(m, sizeof m, T_V_BADREG, bad);
		o_item(bad ? ST_FAIL : ST_PASS, T_I_ESPREG, bad ? m : T_V_ASWRITTEN, T_E_ASWRITTEN);
	}
	for (id = 0; id < 7; id++) {
		u8 cdb[6] = { 0x12, 0, 0, 0, 36, 0 }, inq[37];
		int r;
		mset(inq, 0, sizeof inq);
		r = esp_cmd((int)id, cdb, 6, inq, 36, &act, &st, 0);
		if (r == -1) { if (absent == 8) absent = id; continue; }
		if (r || st) { o_line(T_L_SCSIERR, id, r, st); continue; }
		for (i = 8; i < 36; i++) if (inq[i] < 32 || inq[i] > 126) inq[i] = '.';
		inq[36] = 0;
		o_line(T_L_SCSIDEV, id, inq[0] & 0x1F, (const char *)inq + 8);
		n++;
	}
	sfmt(m, sizeof m, n == 1 ? T_V_DEV1 : T_V_DEVN, n);
	o_item(n ? ST_PASS : ST_FAIL, T_I_SCSISCAN, m, T_E_SCSISCAN);
	if (absent < 8) {
		u8 cdb[6] = { 0x00, 0, 0, 0, 0, 0 };
		u32 ms;
		esp_cmd((int)absent, cdb, 6, 0, 0, &act, &st, 0);
		ms = last_sel_clocks * 10u / (VIA_HZ / 100u);
		sfmt(nm, sizeof nm, T_I_SELTO, absent);
		sfmt(m, sizeof m, T_V_MS, ms);
		o_item(ms >= 200 && ms <= 300 ? ST_PASS : ST_FAIL, nm, m, T_E_SELTO);
	} else o_item(ST_CHECK, T_I_SELTO0, T_V_NOFREEID, T_E_SELTO);
	{       /* parity: INQUIRY of the boot disk with parity checking on */
		u8 cdb[6] = { 0x12, 0, 0, 0, 36, 0 }, inq[36];
		int r;
		cfg1 = 0x17; esp_init(); par_seen = 0;
		r = esp_cmd((int)C->scsi_id, cdb, 6, inq, 36, &act, &st, 0);
		cfg1 = 0x07; esp_init();
		sfmt(m, sizeof m, T_V_PARITY, r, st, par_seen ? T_V_PARERR : T_V_PARNONE);
		o_item(!r && !st && !par_seen ? ST_PASS : ST_FAIL, T_I_PARITY, m, T_E_PARITY);
	}
	{       /* read rate: 16 commands of 64 KB from block 0 of the boot disk */
		struct clk k;
		u32 blocks = 0, t;
		int r = 0;
		clk_start(&k);
		for (i = 0; i < 16 && !r; i++) {
			u8 cdb[10] = { 0x28, 0, 0, 0, 0, 0, 0, 0, 128, 0 };
			cdb[4] = (u8)((i * 128) >> 8); cdb[5] = (u8)(i * 128);
			r = esp_cmd((int)C->scsi_id, cdb, 10, big, sizeof big, &act, &st, 0);
			if (!r && !st) blocks += act / 512;
			clk_poll(&k);
		}
		t = clk_poll(&k);
		sfmt(m, sizeof m, T_V_KBS, t ? (u32)(((u64)blocks * 512u * VIA_HZ / 1024u) / t) : 0);
		o_item(!r && blocks == 16 * 128 ? ST_PASS : ST_FAIL, T_I_SCSIREAD, m, T_E_SCSIREAD);
	}
	{       /* write test of the scratch area: 64 KB written, read back, compared, timed */
		u32 lba = rpt_tab[0] == RPT_MAGIC ? rpt_tab[6] : 0, t, bad = 0;
		struct clk k;
		if (!lba || rpt_tab[7] < 128) { o_item(ST_CHECK, T_I_SCSIWRITE, T_V_NOSCRATCH, T_E_SCSIWRITE); return; }
		for (i = 0; i < sizeof big; i++) big[i] = (u8)(i * 13 + (i >> 9));
		clk_start(&k);
		t = blk_io(1, lba, 128, big) ? 0 : clk_poll(&k);
		mset(big2, 0, sizeof big2);
		if (!t || blk_io(0, lba, 128, big2)) { o_item(ST_FAIL, T_I_SCSIWRITE, T_V_NOTWRITTEN, T_E_SCSIWRITE); return; }
		for (i = 0; i < sizeof big; i++) if (big[i] != big2[i]) bad++;
		sfmt(m, sizeof m, T_V_WRATE, (u32)(((u64)65536u * VIA_HZ / 1024u) / t), bad);
		o_item(bad ? ST_FAIL : ST_PASS, T_I_SCSIWRITE, m, T_E_SCSIWRITE);
	}
}
