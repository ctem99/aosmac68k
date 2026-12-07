/* Hardware probe: CART set (state of the Kickstart extension) and RAMLOG.
 * Sources: the extension's diagnostic table (cart/diag.h, RTGINFO[15]), the handoff page (HWINFO
 * layout: boot/stage2.c header and bootcfg.h; RTGINFO: cart/vecs.c), the custom register cells at
 * $DFF000 (the extension keeps the last written value of every register there: cart/chip.c),
 * the CIA cells (CIA-A $BFE001 + n * $100, CIA-B $BFD000 + n * $100: cart/vecs.c), the MMU tables
 * from URP (MC68040 UM 3.2: root index bits 31-25, pointer index 24-18, page index 17-12 for 4 KB
 * pages; UDT/PDT in bits 1-0: 2 and 3 resident, PDT 1 resident, PDT 2 indirect; page descriptor CM
 * bits 6-5, S bit 7, WP bit 2) and the copper lists at COP1LC/COP2LC (HRM, Copper: MOVE = first word
 * bit 0 clear; WAIT = bit 0 set and second word bit 0 clear; SKIP otherwise; end = WAIT $FFFF,$FFFE). */
#include "hwp.h"

static int is_signed(int id)
{
	return id == D_LEVEL_EST || id == D_PAULA_LAG || id == D_FIRSTP || id == D_LASTP || id == D_DIRECT || id == D_A_KEY || id == D_A_PREC;
}

static void group(int g, int title)
{
	const struct dx_tab *t = (const struct dx_tab *)RTGINFO[DX_SLOT];
	u32 p, i, k;
	head(S_H_DXG, T(title));
	for (p = 0; p < t->nparts && p < 8; p++)
		for (i = 0; i < t->part[p].n; i++) {
			const struct dx_ent *e = &t->part[p].ent[i];
			const char *nm;
			if (e->grp != g || e->id >= D_COUNT || e->id == D_ADB_LOG) continue;
			nm = T(dx_label[e->id]);
			if (e->size == 0) {
				if (e->stride == sizeof(struct dx_ciat)) {
					const struct dx_ciat *c = (const struct dx_ciat *)e->addr;
					P(S_CIAT, nm, T(c->run ? S_RUN : S_STOP), c->last, c->lat);
				} else P(S_DXL_S, nm, e->addr);
				continue;
			}
			for (k = 0; k < e->count; k++) {
				u32 a = e->addr + k * e->stride, v = e->size == 1 ? R8(a) : e->size == 2 ? R16(a) : R32(a);
				if (is_signed(e->id)) v = e->size == 1 ? (u32)(s32)(s8)v : e->size == 2 ? (u32)(s32)(s16)v : v;
				if (e->count == 1) P(S_DXL1, nm, v, v);
				else P(S_DXLN, nm, k, v, v);
			}
		}
}

static void handoff(void)
{
	static const u16 hwn[64] = { [0] = S_HW0, [1] = S_HW1, [3] = S_HW3, [4] = S_HW4, [5] = S_HW5, [6] = S_HW6, [7] = S_HW7, [8] = S_HW8,
		[9] = S_HW9, [10] = S_HW10, [11] = S_HW11, [12] = S_HW12, [13] = S_HW13, [14] = S_HW14, [15] = S_HW15, [16] = S_HW16,
		[17] = S_HW17, [18] = S_HW18, [19] = S_HW19, [20] = S_HW20, [21] = S_HW21, [22] = S_HW22, [23] = S_HW23, [24] = S_HW24,
		[41] = S_HW41, [42] = S_HW42, [43] = S_HW43, [48] = S_HW48, [63] = S_HW63 };
	static const u16 rtn[16] = { S_RT0, S_RT1, S_RT2, S_RT3, S_RT4, S_RT5, S_RT6, S_RT7, S_RT8, S_RT9, S_RT10, 0, 0, 0, 0, S_RT15 };
	u32 i, f, m;
	head(S_H_HW);
	if (HWINFO[0] != HW_MAGIC) P(S_CA_NOHW, HWINFO[0]);
	else for (i = 0; i < 64; i++) P(S_CA_HWL, i, HWINFO[i], hwn[i] ? T(hwn[i]) : T(S_EMPTY));
	head(S_H_RTG);
	for (i = 0; i < 16; i++) P(S_CA_HWL, i, RTGINFO[i], rtn[i] ? T(rtn[i]) : T(S_EMPTY));
	if (HWINFO[0] != HW_MAGIC || HWINFO[1] < 3) return;
	head(S_H_BOOT);
	f = HWINFO[17];
	P(S_BT_CS, T((f & 3) == 0 ? S_BT_CS0 : (f & 3) == 1 ? S_BT_CS1 : (f & 3) == 2 ? S_BT_CS2 : S_BT_CS3));
	P(S_BT_P96, T(f & 0x100 ? S_OFF : S_ON));
	P(S_BT_JOY, T(f & 0x200 ? S_ON : S_OFF), (f >> 12) & 3);
	m = (f >> 16) & 3;
	P(S_BT_SRC, T(m == 0 ? S_BT_SRC0 : m == 1 ? S_BT_SRC1 : m == 2 ? S_BT_SRC2 : S_BT_SRC3));
	P(S_BT_FAST, HWINFO[18]);
	m = HWINFO[41];
	if (m) P(S_BT_DM, m >> 20, (m >> 8) & 0xFFF, m & 0xFF, m, HWINFO[42]);
	else P(S_BT_DMD, HWINFO[42]);
	{
		char l[200];
		u32 n = 0;
		l[0] = 0;
		for (i = 0; i < 11; i++) {
			u32 d = HWINFO[i < 4 ? 44 + i : 56 + i - 4];
			if (!d) break;
			sfmt(l + n, sizeof l - n, S_BT_MODE, d >> 20, (d >> 8) & 0xFFF, d & 0xFF);
			n = slen(l);
		}
		P(S_BT_MODES, l);
	}
	m = HWINFO[48];
	P(S_BT_SER, T((m & 3) == 0 ? S_BT_CON0 : (m & 3) == 1 ? S_BT_CON1 : S_BT_CONX), (m >> 8) & 0xFF);
}

static void custom_cells(void)
{
	u32 o, i;
	head(S_H_CUST);
	for (o = 0; o < 0x200; o += 16) {
		P(S_CU_ROW, o);
		for (i = 0; i < 16; i += 2) P(S_CU_W, R16(0xDFF000 + o + i));
		P(S_NL);
	}
	P(S_NL);
	for (o = 0; o < 0x200; o += 2) if (R16(0xDFF000 + o) && cust_name[o >> 1] != S_EMPTY) P(S_CU_NAMED, T(cust_name[o >> 1]), R16(0xDFF000 + o));
}

static void bits(int lab, u32 v, int first)
{
	char l[200];
	u32 n = 0, b;
	l[0] = 0;
	for (b = 0; b < 15; b++) if (v & (1u << b)) { sfmt(l + n, sizeof l - n, S_SP_S, T(first + (int)b)); n = slen(l); }
	P(S_IN_LINE, T(lab), v, l);
}

static void copper(int which, u32 a)
{
	u32 i, max = which == 1 ? 600 : 300;
	head(S_H_COP, (u32)which, a);
	if (!a) { P(S_CP_NONE, (u32)which); return; }
	for (i = 0; i < max; i++, a += 4) {
		u32 w1 = safe_rd(a, 2), w2;
		if (safe_fault) { notdone(S_NOT_READ, S_F_ADDR, T(S_R_FAULT), a); return; }
		w2 = safe_rd(a + 2, 2);
		if (w1 == 0xFFFF && w2 == 0xFFFE) { P(S_CP_END, a); return; }
		if (!(w1 & 1)) {
			char r[8];
			const char *nm = T(cust_name[(w1 & 0x1FE) >> 1]);
			if (!nm[0]) { sfmt(r, sizeof r, S_CP_REG, w1 & 0x1FE); nm = r; }
			P(S_CP_MOVE, a, w2, nm);
		} else P(w2 & 1 ? S_CP_SKIP : S_CP_WAIT, a, w1 >> 8, w1 & 0xFE, w2 | 1);
		if (brk()) return;
	}
	P(S_CP_MORE, max);
}

static void cia_cells(void)
{
	u32 c, r;
	head(S_H_CIAREG);
	for (c = 0; c < 2; c++) {
		char l[80];
		u32 n = 0, base = c ? 0xBFD000 : 0xBFE001;
		l[0] = 0;
		for (r = 0; r < 16; r++) { sfmt(l + n, sizeof l - n, S_F_HEXB, R8(base + r * 0x100)); n = slen(l); }
		P(S_CI_LINE, T(c ? S_CIAB : S_CIAA), l);
	}
}

struct mrange { u32 start, end, phys, attr; };
static void mmu(void)
{
	u32 r[16], urp, tc, ri, pi, gi, np, pg, shown = 0, nres = 0, nwp = 0, nal = 0, nr = 0;
	struct mrange cur = { 0, 0, 0, 0xFFFFFFFF };
	sv(cpu_regs, (u32)r);
	urp = r[6]; tc = r[1];
	head(S_H_MMU, urp, tc);
	if (!(tc & 0x8000)) { notdone(S_NOT_READ, S_MM_O, T(S_MM_R_OFF)); return; }
	pg = tc & 0x4000 ? 8192 : 4096;
	np = tc & 0x4000 ? 32 : 64;
	for (ri = 0; ri < 128; ri++) {
		u32 rd = safe_rd(TAB_LOG(urp) + ri * 4, 4);
		if (safe_fault) { notdone(S_NOT_READ, S_MM_O, T(S_R_FAULT)); return; }
		if (!(rd & 2)) continue;
		for (pi = 0; pi < 128; pi++) {
			u32 pd = safe_rd(TAB_LOG(rd & 0xFFFFFE00) + pi * 4, 4);
			if (!(pd & 2)) continue;
			for (gi = 0; gi < np; gi++) {
				u32 la = (ri << 25) | (pi << 18) | (gi * pg), d = safe_rd(TAB_LOG(pd & (pg == 4096 ? 0xFFFFFF00 : 0xFFFFFF80)) + gi * 4, 4), attr, ind = 0;
				if ((d & 3) == 2) { d = safe_rd(TAB_LOG(d & 0xFFFFFFFC), 4); ind = 1; }
				if (!(d & 1)) continue;
				attr = ((d >> 5) & 3) | (((d | rd | pd) & 4) ? 4 : 0) | (d & 0x80 ? 8 : 0) | (ind ? 16 : 0) | ((d & ~(pg - 1)) != la ? 32 : 0);
				nres++; if (attr & 4) nwp++; if (attr & 32) nal++;
				if (attr == cur.attr && la == cur.end && (d & ~(pg - 1)) == cur.phys + (la - cur.start)) { cur.end = la + pg; continue; }
				if (cur.attr != 0xFFFFFFFF) {
					nr++;
					if (shown++ < 200) P(S_MM_RANGE, cur.start, cur.end - 1, cur.phys, T(((cur.attr & 3) == 0) ? S_CM_WT : (cur.attr & 3) == 1 ? S_CM_CB : (cur.attr & 3) == 2 ? S_CM_NCS : S_CM_NC),
					                     T(cur.attr & 4 ? S_WP : S_RW), cur.attr & 32 ? T(S_MM_ALIAS) : T(S_EMPTY), cur.attr & 16 ? T(S_MM_IND) : cur.attr & 8 ? T(S_MM_SUPER) : T(S_EMPTY));
				}
				cur.start = la; cur.end = la + pg; cur.phys = d & ~(pg - 1); cur.attr = attr;
			}
			if (brk()) return;
		}
	}
	if (cur.attr != 0xFFFFFFFF) {
		nr++;
		if (shown++ < 200) P(S_MM_RANGE, cur.start, cur.end - 1, cur.phys, T(((cur.attr & 3) == 0) ? S_CM_WT : (cur.attr & 3) == 1 ? S_CM_CB : (cur.attr & 3) == 2 ? S_CM_NCS : S_CM_NC),
		                     T(cur.attr & 4 ? S_WP : S_RW), cur.attr & 32 ? T(S_MM_ALIAS) : T(S_EMPTY), cur.attr & 16 ? T(S_MM_IND) : cur.attr & 8 ? T(S_MM_SUPER) : T(S_EMPTY));
	}
	if (shown > 200) P(S_MM_MANY, 200u);
	P(S_MM_SUM, nres, nr, nwp, nal);
}

static void memranges(void)
{
	u32 i, n = dx_get(D_CK_N, 0);
	head(S_H_MEMR);
	for (i = 0; i < n && i < 8; i++) {
		u32 s = dx_get(D_CK, (int)(2 * i)), l = dx_get(D_CK, (int)(2 * i + 1));
		P(S_ME_CK, i, s, s + l - 1, l >> 10);
	}
	n = dx_get(D_RES_N, 0);
	for (i = 0; i < n && i < 24; i++) P(S_ME_RES, i, dx_get(D_RES_LO, (int)i), dx_get(D_RES_HI, (int)i) - 1);
}

void set_bootlog(void)
{
	u32 buf = dx_get(D_BLOG_BUF, 0), pos = dx_get(D_BLOG_POS, 0), size = dx_get(D_BLOG_SIZE, 0), n, s, e;
	u8 *t;
	if (!dx_ok() || !buf || !size) { notdone(S_NOT_WRITTEN, S_BL_O, T(S_R_NODIAG)); return; }
	n = pos < size ? pos : size;
	t = (u8 *)AllocMem(n + 1, MEMF_PUBLIC);
	if (!t) { notdone(S_NOT_WRITTEN, S_BL_O, T(S_R_NOMEM)); return; }
	if (pos <= size) mcpy(t, (u8 *)buf, pos);
	else { s = pos & (size - 1); mcpy(t, (u8 *)buf + s, size - s); mcpy(t + (size - s), (u8 *)buf, s); }
	ensure_dir();
	e = save_file(T(S_BL_PATH), t, n);
	FreeMem((u32)t, n + 1);
	if (e) notdone(S_NOT_WRITTEN, S_BL_O, dos_reason(e));
	else P(S_BL_RES, pos, n, T(S_BL_PATH));
}

/* trapped custom-register writes by register and site (diag.h struct dx_traps, D_TRAPS; development builds of
 * the extension): the registers written, then the sites, most writes first, with the words at the PC as they are
 * now (safe_rd: 0 where nothing answers); tests/sites.py turns the site lines into a site list
 * (analysis/gap-plan.md G1) */
static const char *cr_name(u32 off) { const char *s = T(cust_name[(off >> 1) & 255]); return *s ? s : T(S_TS_NONAME); }
void trap_sites(void)
{
	static const u16 sz[4] = { S_TF_LONG, S_TF_BYTE, S_TF_WORD, S_TF_LINE };
	const struct dx_ent *e = dx_find(D_TRAPS);
	const struct dx_traps *t;
	u8 ord[DX_SITES];
	u32 i, j, sum = 0;
	head(S_H_TRAPS);
	if (!e) { notdone(S_NOT_READ, S_H_TRAPS, T(S_R_NODIAG)); return; }
	t = (const struct dx_traps *)e->addr;
	for (i = 0; i < 256; i++) sum += t->reg[i];
	P(S_TS_SUM, sum);
	for (i = 0; i < 256; i++) if (t->reg[i]) P(S_TS_REG, cr_name(i * 2), i * 2, t->reg[i]);
	for (i = 0; i < DX_SITES; i++) {                 /* most writes first */
		u8 k = (u8)i;
		for (j = i; j && t->site[ord[j - 1]].n < t->site[k].n; j--) ord[j] = ord[j - 1];
		ord[j] = k;
	}
	P(S_TS_SITES, DX_SITE_SMP, t->lost);
	for (i = 0; i < DX_SITES; i++) {
		const struct dx_site *s = &t->site[ord[i]];
		char f[40];
		u16 w[5];
		u32 n;
		if (!s->n) continue;
		scpy(f, T(sz[s->form & 3]), sizeof f);
		n = slen(f);
		if (s->form & 4) { scpy(f + n, T(S_TF_MOVEM), sizeof f - n); n = slen(f); }
		if (s->form & 8) scpy(f + n, T(S_TF_WB), sizeof f - n);
		for (j = 0; j < 5; j++) { w[j] = (u16)safe_rd((s->pc & ~1u) + 2 * j, 2); if (safe_fault) w[j] = 0; }
		P(S_TS_SITE, s->pc, s->n, f, cr_name(s->reg), s->reg, w[0], w[1], w[2], w[3], w[4]);
	}
}

void set_cart(void)
{
	const struct dx_tab *t = (const struct dx_tab *)RTGINFO[DX_SLOT];
	u32 i, n = 0;
	head(S_H_CART);
	handoff();
	if (!dx_ok()) notdone(S_NOT_READ, S_CA_O, T(S_R_NODIAG));
	else {
		for (i = 0; i < t->nparts; i++) n += t->part[i].n;
		P(S_CA_DX, (u32)t, t->version, t->nparts, n);
		head(S_H_INT);
		bits(S_CR_INTENA, dx_get(D_INTENA, 0), S_IB0);
		bits(S_CR_INTREQ, dx_get(D_INTREQ, 0), S_IB0);
		bits(S_CR_DMACON, dx_get(D_DMACON, 0), S_DB0);
		P(S_IN_LINE, T(S_CR_ADKCON), dx_get(D_ADKCON, 0), T(S_EMPTY));
	}
	custom_cells();
	copper(1, ((u32)R16(0xDFF080) << 16) | R16(0xDFF082));
	copper(2, ((u32)R16(0xDFF084) << 16) | R16(0xDFF086));
	cia_cells();
	if (dx_ok()) {
		static const u16 g[12] = { DG_CHIP, S_G_CHIP, DG_RENDER, S_G_RENDER, DG_SYS, S_G_SYS, DG_CIA, S_G_CIA, DG_PAULA, S_G_PAULA, DG_AUDIO, S_G_AUDIO };
		static const u16 g2[10] = { DG_SERIAL, S_G_SERIAL, DG_ADB, S_G_ADB, DG_JOY, S_G_JOY, DG_LOG, S_G_LOG, DG_SCSI, S_G_SCSI };
		for (i = 0; i < 12; i += 2) group(g[i], g[i + 1]);
		for (i = 0; i < 10; i += 2) group(g2[i], g2[i + 1]);
		trap_sites();
		memranges();
	}
	mmu();
	if (!O.all) set_bootlog();
}
