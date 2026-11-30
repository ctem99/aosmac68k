/* Hardware probe: monitor commands (memory, named registers, CPU state).
 * Every memory access goes through safe_rd/safe_wr (rt.S): an access fault ends that access with
 * "Not read". Registers whose read changes chip state are listed but not read: VIA SR and T1C-L/T2C-L
 * (clear interrupt flags; the VIA1 SR carries ADB), 53C96 FIFO and interrupt registers (Linux
 * drivers/scsi/esp_scsi.h: reading ESP_INTRPT clears the interrupt), sound chip $804 (status, cleared
 * by reading: cart/devices/audio.c), SWIM data/mark/error/parameter registers (Linux drivers/block/swim.c). */
#include "hwp.h"

static u32 scc_base(void)
{
	if (HWINFO[0] == HW_MAGIC && HWINFO[8]) return HWINFO[8];
	if (dx_ok() && dx_get(D_SCC_BASE, 0)) return dx_get(D_SCC_BASE, 0);
	return SCC_DEF;
}

static void rd_list(int sz, u32 a, u32 n)
{
	u32 i, v;
	for (i = 0; i < n; i++, a += (u32)sz) {
		v = safe_rd(a, (u32)sz);
		if (safe_fault) { notdone(S_NOT_READ, S_F_ADDR, T(S_R_FAULT), a); return; }
		P(sz == 1 ? S_F_ADDRVAL2 : sz == 2 ? S_F_ADDRVAL4 : S_F_ADDRVAL8, a, v);
		if (brk()) return;
	}
}

static void dump(u32 a, u32 len)
{
	u32 i, j;
	u8 b[16];
	int ok[16];
	for (i = 0; i < len; i += 16) {
		for (j = 0; j < 16; j++) { b[j] = (u8)safe_rd(a + i + j, 1); ok[j] = !safe_fault; }
		P(S_F_DUMPADDR, a + i);
		for (j = 0; j < 16; j++) { if (i + j >= len) P(S_F_SP3); else if (ok[j]) P(S_F_HEXB, b[j]); else P(S_F_FAULTB); }
		P(S_F_BAR);
		for (j = 0; j < 16 && i + j < len; j++) { char c = ok[j] && b[j] >= 32 && b[j] < 127 ? (char)b[j] : '.'; Ptn(&c, 1); }
		P(S_NL);
		for (j = 0; j < 16; j++) if (i + j < len && !ok[j]) { notdone(S_NOT_READ, S_F_ADDR, T(S_R_FAULT), a + i + j); break; }
		if (brk()) return;
	}
}

/* register list entry: offset, name, skip reason (0 = read) */
struct rg { u16 off, name, skip; };
static void show_regs(u32 base, const struct rg *r, u32 n, u32 size)
{
	u32 i, v;
	for (i = 0; i < n; i++) {
		if (r[i].skip) { P(S_F_REGSKIP, T(r[i].name), r[i].off, T(r[i].skip)); continue; }
		v = safe_rd(base + r[i].off, size);
		if (safe_fault) { P(S_F_REGSKIP, T(r[i].name), r[i].off, T(S_R_FAULT)); continue; }
		P(size == 4 ? S_F_REGW : S_F_REGL, T(r[i].name), r[i].off, v);
	}
}

static const struct rg via_r[] = {
	{ 0x0000, S_V_ORB, 0 }, { 0x1E00, S_V_ORA, 0 }, { 0x0400, S_V_DDRB, 0 }, { 0x0600, S_V_DDRA, 0 },
	{ 0x0800, S_V_T1CL, S_R_SIDEFX }, { 0x0A00, S_V_T1CH, 0 }, { 0x0C00, S_V_T1LL, 0 }, { 0x0E00, S_V_T1LH, 0 },
	{ 0x1000, S_V_T2CL, S_R_SIDEFX }, { 0x1200, S_V_T2CH, 0 }, { 0x1400, S_V_SR, S_R_SIDEFX }, { 0x1600, S_V_ACR, 0 },
	{ 0x1800, S_V_PCR, 0 }, { 0x1A00, S_V_IFR, 0 }, { 0x1C00, S_V_IER, 0 },
};
static const struct rg asc_r[] = {
	{ 0x800, S_A_VER, 0 }, { 0x801, S_A_MODE, 0 }, { 0x802, S_A_CTRL, 0 }, { 0x803, S_A_FIFOM, 0 },
	{ 0x804, S_A_STAT, S_R_ACK }, { 0x805, S_A_WAVE, 0 }, { 0x806, S_A_VOL, 0 }, { 0x807, S_A_CLK, 0 },
	{ 0x80A, S_A_PLAYA, 0 }, { 0x80F, S_A_TEST, 0 },
	{ 0xF00, S_A_F00, 0 }, { 0xF02, S_A_F02, 0 }, { 0xF08, S_A_F08, 0 }, { 0xF09, S_A_F09, 0 },
	{ 0xF20, S_A_F20, 0 }, { 0xF22, S_A_F22, 0 }, { 0xF28, S_A_F28, 0 }, { 0xF29, S_A_F29, 0 },
};
static const struct rg esp_r[] = {
	{ 0x00, S_E_TCLO, 0 }, { 0x10, S_E_TCMID, 0 }, { 0x20, S_E_FIFO, S_R_FIFO }, { 0x30, S_E_CMD, 0 },
	{ 0x40, S_E_STAT, 0 }, { 0x50, S_E_INTR, S_R_ACK }, { 0x60, S_E_SSTEP, 0 }, { 0x70, S_E_FFLAGS, 0 },
	{ 0x80, S_E_CFG1, 0 }, { 0xB0, S_E_CFG2, 0 }, { 0xC0, S_E_CFG3, 0 }, { 0xE0, S_E_TCHI, 0 },
};
static const struct rg dafb_r[] = {
	{ 0x000, S_D_VADDR1, 0 }, { 0x004, S_D_VADDR2, 0 }, { 0x008, S_D_CTRL1, 0 }, { 0x00C, S_D_CTRL2, 0 },
	{ 0x01C, S_D_SENSE, 0 }, { 0x104, S_D_IMASK, 0 }, { 0x108, S_D_ISTAT, 0 },
};

/* SCC read registers through the WR0 pointer (Zilog Z85C30 manual, section 5.1.2), at IPL 7 so the
 * debug console and serial.device (cart/devices/serial.c) do not move the pointer in between */
static u8 scc_rr[2][8];
static u32 scc_read_sv(u32 base)
{
	static const u8 rn[8] = { 0, 1, 2, 3, 10, 12, 13, 15 };
	int c, i;
	for (c = 0; c < 2; c++) {
		volatile u8 *ctl = (volatile u8 *)(base + (c ? 0 : 2));
		for (i = 0; i < 8; i++) { if (rn[i]) *ctl = rn[i]; scc_rr[c][i] = *ctl; }
	}
	return 0;
}
void scc_regs(void)
{
	static const u16 nm[8] = { S_Z_RR0, S_Z_RR1, S_Z_RR2, S_Z_RR3, S_Z_RR10, S_Z_RR12, S_Z_RR13, S_Z_RR15 };
	static const u8 rn[8] = { 0, 1, 2, 3, 10, 12, 13, 15 };
	u32 base = scc_base(), tc;
	int c, i;
	sv(scc_read_sv, base);
	for (c = 0; c < 2; c++) {
		head(c ? S_H_SCCB : S_H_SCCA, base + (c ? 0 : 2));
		for (i = 0; i < 8; i++) { if (c && rn[i] == 3) continue; P(S_F_REGL, T(nm[i]), rn[i], scc_rr[c][i]); }
		tc = scc_rr[c][5] | ((u32)scc_rr[c][6] << 8);
		P(S_Z_BAUD, 3686400u / (32u * (tc + 2)));
	}
}

/* SWIM: phase, setup, status, handshake only; reading $1C00 and $1800 last leaves an IWM-mode chip
 * with Q7 and Q6 low (read mode), as Linux swim.c set_swim_mode() does before the mode switch */
static void swim_regs(void)
{
	static const struct rg r[] = { { 0x1800, S_W_PHASE, 0 }, { 0x1A00, S_W_SETUP, 0 }, { 0x1C00, S_W_STATUS, 0 }, { 0x1E00, S_W_HAND, 0 } };
	show_regs(SWIM, r, NEL(r), 1);
	(void)safe_rd(SWIM + 0x1C00, 1); (void)safe_rd(SWIM + 0x1800, 1);
}

void set_regs(const char *w)
{
	int all = sieq(w, T(K_ALL)), any = 0;
	if (all || sieq(w, T(K_VIA1))) { head(S_H_VIA1, VIA1); show_regs(VIA1, via_r, NEL(via_r), 1); any = 1; }
	if (all || sieq(w, T(K_VIA2))) { head(S_H_VIA2, VIA2); show_regs(VIA2, via_r, NEL(via_r), 1); any = 1; }
	if (all || sieq(w, T(K_SCC))) { scc_regs(); any = 1; }
	if (all || sieq(w, T(K_ASC))) { head(S_H_ASC, ASC); show_regs(ASC, asc_r, NEL(asc_r), 1); any = 1; }
	if (all || sieq(w, T(K_SWIM))) { head(S_H_SWIM, SWIM); swim_regs(); any = 1; }
	if (all || sieq(w, T(K_ESP))) { head(S_H_ESP, ESP); show_regs(ESP, esp_r, NEL(esp_r), 1); any = 1; }
	if (all || sieq(w, T(K_DAFB))) { head(S_H_DAFB, DAFB); show_regs(DAFB, dafb_r, NEL(dafb_r), 4); any = 1; }
	if (!any) P(S_BADARG, T(K_REGS), w);
}

static const char *cm_text(u32 cm) { return T(cm == 0 ? S_CM_WT : cm == 1 ? S_CM_CB : cm == 2 ? S_CM_NCS : S_CM_NC); }

/* 68040 UM 4.2 (TTx: base 31-24, mask 23-16, E 15, S 14-13, CM 6-5, W 2), 4.1 TC (E 15, P 14),
 * 7.2 CACR (DE 31, IE 15); exec/execbase.h AttnFlags */
void set_cpu(void)
{
	static const u16 nm[15] = { S_C_CACR, S_C_TC, S_C_ITT0, S_C_ITT1, S_C_DTT0, S_C_DTT1, S_C_URP, S_C_SRP, S_C_VBR,
	                            S_C_MMUSR, S_C_USP, S_C_MSP, S_C_ISP, S_C_SFC, S_C_DFC };
	u32 r[16], i, attn = *(volatile u16 *)(SysBase + 296);
	sv(cpu_regs, (u32)r);
	head(S_H_CPU);
	P(S_C_ATTN, attn, T(attn & 0x80 ? S_C_68060 : attn & 0x08 ? S_C_68040 : S_C_68030), attn & 0x70 ? T(S_C_FPU) : T(S_EMPTY));
	for (i = 0; i < 15; i++) P(S_C_LINE, T(nm[i]), r[i]);
	P(S_C_LINE, T(S_C_SR), (u32)sv_sr);
	P(S_C_SRD, (sv_sr >> 8) & 7, T(sv_sr & 0x2000 ? S_SUPER : S_USER));
	P(S_C_CACRD, T(r[0] & 0x8000 ? S_ON : S_OFF), T(r[0] & 0x80000000 ? S_ON : S_OFF));
	P(S_C_TCD, T(r[1] & 0x8000 ? S_ENABLED : S_DISABLED), r[1] & 0x4000 ? 8u : 4u);
	for (i = 2; i < 6; i++) {
		u32 t = r[i], s = (t >> 13) & 3;
		P(S_C_TTD, T(nm[i]), T(t & 0x8000 ? S_ENABLED : S_DISABLED), t >> 24, (t >> 16) & 0xFF,
		  T(s & 2 ? S_TT_BOTH : s ? S_TT_SUPER : S_TT_USER), cm_text((t >> 5) & 3), T(t & 4 ? S_WP : S_RW));
	}
}

void mon_cmd(int cmd, char **a, int n)
{
	u32 addr = 0, v = 0, cnt = 1, sz;
	if (cmd == K_CPU) { set_cpu(); return; }
	if (cmd == K_REGS) { set_regs(n ? a[0] : T(K_ALL)); return; }
	if (!n || !parse_num(a[0], &addr)) { P(S_BADNUM, T(cmd)); return; }
	sz = (cmd == K_RB || cmd == K_WB) ? 1 : (cmd == K_RW || cmd == K_WW) ? 2 : 4;
	if (cmd == K_DUMP) { if (n > 1 && !parse_num(a[1], &cnt)) { P(S_BADNUM, T(cmd)); return; } if (n < 2) cnt = 256; dump(addr, cnt); return; }
	if (cmd == K_RB || cmd == K_RW || cmd == K_RL) {
		if (n > 1 && !parse_num(a[1], &cnt)) { P(S_BADNUM, T(cmd)); return; }
		rd_list((int)sz, addr, cnt);
		return;
	}
	if (n < 2 || !parse_num(a[1], &v)) { P(S_BADNUM, T(cmd)); return; }
	if (!O.write) { notdone(S_NOT_WRITTEN, S_F_ADDR, T(S_NEEDWRITE), addr); return; }
	if (safe_wr(addr, sz, v)) { notdone(S_NOT_WRITTEN, S_F_ADDR, T(S_R_FAULT), addr); return; }
	cnt = safe_rd(addr, sz);
	if (safe_fault) { notdone(S_NOT_READ, S_F_ADDR, T(S_R_FAULT), addr); return; }
	P(S_F_WROTE, addr, v, cnt);
}
