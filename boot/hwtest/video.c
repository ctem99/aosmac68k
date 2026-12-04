/* Hardware test: video. The main screen's video sResource and its modes (Slots.a sGetTypeSRsrc $0C,
 * sFindStruct $06, sReadStruct $07, sReadLong $02; ROMDefs.a MinorBaseOS 10, MinorLength 11, mode lists
 * $80.., mVidParams 1; Video.a VPBlock: vpBaseOffset 0, vpRowBytes 4, vpBounds 6, vpPixelSize 32), the
 * driver's cscGetMode (Status 2), cscSetMode (Control 2: VDPageInfo csMode, csBaseAddr +8) and
 * cscSetEntries (Control 3: VDSetEntryRecord, ColorSpec value + RGB words), as stage2.c does. The DAFB
 * monitor sense register at $F980001C (bits 0-2; 7 = no monitor; qemu hw/display/macfb.c
 * DAFB_MODE_SENSE). Test patterns per depth of the current sResource: colour bars, a grid, a grey ramp,
 * each shown for a second and read back. */
#include "hwtest.h"

int own_clut;
static u8 spb[64], vpb[64], cpb[64], vrec[16];
static u8 cspec[256 * 8];
#define SPL(o) (*(u32 *)(spb + (o)))
#define SPW(o) (*(u16 *)(spb + (o)))
struct vmode { u8 mode; u32 w, h, d, row, off; };
static struct vmode vm[8];
static int vm_n, cur_mode = -1;
static u8 v_slot, v_id;
static u32 vram_minor, vram_len;
u32 vram_base, vram_size;

static long vcall(int ctl, s16 code)
{
	u32 i;
	for (i = 0; i < 64; i++) cpb[i] = 0;
	*(s16 *)(cpb + 24) = (s16)C->refnum;
	*(s16 *)(cpb + 26) = code;
	*(u32 *)(cpb + 28) = (u32)vrec;
	return ctl ? mac_control(cpb) : mac_status(cpb);
}

static int scan(void)
{
	u32 utab = R32(0x11C), dceh, dce, rs, m;
	int i;
	vm_n = 0;
	if (rom_gone || !C->refnum || !utab) return -1;
	dceh = R32(utab + 4 * (u32)(~(s32)C->refnum));
	dce = dceh ? R32(dceh) : 0;
	if (!dce) return -1;
	v_slot = R8(dce + 40); v_id = R8(dce + 41);
	mset(vrec, 0, sizeof vrec);
	cur_mode = vcall(0, 2) ? -1 : (int)*(u16 *)vrec;
	for (i = 0; i < 56; i++) spb[i] = 0;
	spb[0x31] = v_slot; spb[0x32] = v_id;
	SPW(0x28) = 3; SPW(0x2A) = 1; spb[0x30] = 3; SPL(0x18) = 7;   /* catDisplay, typVideo; fall|foneslot|fnext */
	spb[0x32] = (u8)(v_id - 1);
	if ((s16)mac_slot(0x0C, spb) || spb[0x31] != v_slot || spb[0x32] != v_id) return -1;
	rs = SPL(4);
	spb[0x32] = 10; vram_minor = (s16)mac_slot(0x02, spb) ? 0 : SPL(0);
	SPL(4) = rs; spb[0x32] = 11; vram_len = (s16)mac_slot(0x02, spb) ? 0 : SPL(0);
	vram_size = vram_len;
	for (m = 0x80; m < 0x88 && vm_n < 8; m++) {
		struct vmode *v = &vm[vm_n];
		const u8 *p = vpb + 4;
		SPL(4) = rs; spb[0x32] = (u8)m;
		if ((s16)mac_slot(0x06, spb)) break;
		spb[0x32] = 1;
		if ((s16)mac_slot(0x06, spb)) continue;
		SPL(0) = (u32)vpb; SPL(8) = 46;
		if ((s16)mac_slot(0x07, spb)) continue;
		v->mode = (u8)m; v->off = *(const u32 *)p; v->row = *(const u16 *)(p + 4) & 0x3FFF;
		v->h = (u32)(*(const s16 *)(p + 10) - *(const s16 *)(p + 6));
		v->w = (u32)(*(const s16 *)(p + 12) - *(const s16 *)(p + 8));
		v->d = *(const u16 *)(p + 32);
		if ((int)m == cur_mode) vram_base = C->fb_phys - v->off;      /* the frame buffer is vpBaseOffset into the video RAM */
		vm_n++;
	}
	return 0;
}

void video_info(int items)
{
	char m[64], x[48];
	u32 v, i, depths = 0;
	sfmt(m, sizeof m, T_V_MODE, C->fbw, C->fbh, C->fbdepth, C->fb_phys);
	o_item(C->fb ? ST_PASS : ST_FAIL, T_I_VMODE, m, T_E_VMODE);
	if (peek(DAFB + 0x1C, 4, &v)) o_item(ST_FAIL, T_I_SENSE, T_V_NOTREAD, T_E_SENSE);
	else { sfmt(m, sizeof m, T_V_SENSE, v & 7); o_item((v & 7) != 7 ? ST_PASS : ST_FAIL, T_I_SENSE, m, T_E_SENSE); }
	if (scan()) { o_item(ST_FAIL, T_I_VMODES, T_V_NOTREAD, T_E_VMODES); return; }
	for (i = 0; i < (u32)vm_n; i++) {
		int fits = !vram_len || vm[i].off + vm[i].row * vm[i].h <= vram_len;
		o_line(T_L_VMODE, v_slot, v_id, vm[i].mode, vm[i].w, vm[i].h, vm[i].d, (vm[i].off + vm[i].row * vm[i].h) >> 10, vram_len >> 10,
		       fits ? T_FITS : T_NOFIT, (int)vm[i].mode == cur_mode ? T_CURRENT : "");
		if (fits) depths |= vm[i].d;
	}
	sfmt(m, sizeof m, T_V_DEPTHS, (depths & 8) ? T_D8 : "", (depths & 16) ? T_D16 : "", (depths & 32) ? T_D32 : "");
	sfmt(x, sizeof x, T_E_DEPTHS);
	o_item((depths & 8) ? ST_PASS : ST_FAIL, T_I_VMODES, m, x);
	sfmt(m, sizeof m, T_V_VRAM, vram_base, vram_len >> 10);
	o_item(vram_len && C->fb_phys >= vram_base && C->fb_phys < vram_base + vram_len ? ST_PASS : ST_CHECK, T_I_VRAM, m, T_E_VRAM);
	(void)items;
}

/* CLUT: 0-7 the bar colours (white, yellow, cyan, green, magenta, red, blue, black), then a grey ramp */
static const u8 bars[8][3] = { { 255, 255, 255 }, { 255, 255, 0 }, { 0, 255, 255 }, { 0, 255, 0 }, { 255, 0, 255 }, { 255, 0, 0 }, { 0, 0, 255 }, { 0, 0, 0 } };
static long set_clut(u32 depth, int text)
{
	u32 n = 1u << depth, i;
	static const u8 txt[8][3] = { { 0, 0, 0 }, { 255, 255, 255 }, { 255, 0, 0 }, { 0, 220, 0 }, { 255, 255, 0 }, { 0, 0, 255 }, { 0, 255, 255 }, { 128, 128, 128 } };
	for (i = 0; i < n; i++) {
		u32 r, g, b;
		if (i < 8 && n >= 16) { const u8 *c = text ? txt[i] : bars[i]; r = c[0]; g = c[1]; b = c[2]; }
		else if (n < 16) { u32 k = text ? (i ? 255 : 0) : i * 255 / (n - 1); r = g = b = k; if (text && n == 4) { const u8 *c = txt[i]; r = c[0]; g = c[1]; b = c[2]; } }
		else r = g = b = (i - 8) * 255 / (n - 9);
		*(u16 *)(cspec + i * 8) = (u16)i;
		*(u16 *)(cspec + i * 8 + 2) = (u16)(r * 257); *(u16 *)(cspec + i * 8 + 4) = (u16)(g * 257); *(u16 *)(cspec + i * 8 + 6) = (u16)(b * 257);
	}
	mset(vrec, 0, sizeof vrec);
	*(u32 *)vrec = (u32)cspec; *(s16 *)(vrec + 4) = 0; *(s16 *)(vrec + 6) = (s16)(n - 1);
	return vcall(1, 3);
}

static u32 px_bar(u32 x, u32 w, u32 d)
{
	u32 k = x * 8 / w;
	if (d >= 16) return o_rgb(bars[k][0], bars[k][1], bars[k][2]);
	if (d >= 4) return k;
	return d == 2 ? (k & 3) : (k & 1);
}
static u32 px_grey(u32 x, u32 w, u32 d)
{
	u32 g = x * 255 / (w - 1);
	if (d >= 16) return o_rgb(g, g, g);
	if (d == 8) return 8 + x * 247 / (w - 1);
	if (d == 4) return 8 + x * 7 / (w - 1);
	return x * ((1u << d) - 1) / (w - 1);
}
static u32 px_grid(u32 x, u32 y, u32 d)
{
	int on = (x % 32) == 0 || (y % 32) == 0;
	if (d >= 16) return on ? o_rgb(255, 255, 255) : 0;
	if (d >= 4) return on ? 0 : 7;
	return on ? (1u << d) - 1 : 0;
}
static void put(u32 fb, u32 row, u32 d, u32 x, u32 y, u32 v)
{
	u32 a = fb + y * row, sh;
	if (d == 32) R32(a + 4 * x) = v;
	else if (d == 16) R16(a + 2 * x) = (u16)v;
	else if (d == 8) R8(a + x) = (u8)v;
	else { a += (x * d) >> 3; sh = 8 - d - ((x * d) & 7); R8(a) = (u8)((R8(a) & ~(((1u << d) - 1) << sh)) | (v << sh)); }
}
static u32 get(u32 fb, u32 row, u32 d, u32 x, u32 y)
{
	u32 a = fb + y * row;
	if (d == 32) return R32(a + 4 * x) & 0xFFFFFF;
	if (d == 16) return R16(a + 2 * x) & 0x7FFF;
	if (d == 8) return R8(a + x);
	a += (x * d) >> 3;
	return (R8(a) >> (8 - d - ((x * d) & 7))) & ((1u << d) - 1);
}

void t_video(void)
{
	u32 i, fb, x, y, p, bad;
	char nm[48], m[48];
	if (rom_gone || scan() || cur_mode < 0) { o_item(ST_FAIL, T_I_PATTERNS, T_V_NOTREAD, T_E_PATTERNS); own_clut = (int)C->clut; return; }
	mac_hidecursor();
	for (i = 0; i < (u32)vm_n; i++) {
		struct vmode *v = &vm[i];
		if (vram_len && v->off + v->row * v->h > vram_len) continue;
		mset(vrec, 0, sizeof vrec);
		*(u16 *)vrec = v->mode;
		if (vcall(1, 2)) { sfmt(nm, sizeof nm, T_I_PATTERN, v->d); o_item(ST_FAIL, nm, T_V_NOTSET, T_E_PATTERNS); continue; }
		fb = *(u32 *)(vrec + 8);
		scr_depth = v->d;                                  /* o_rgb of out.c follows the depth */
		if (v->d <= 8) set_clut(v->d, 0);
		bad = 0;
		for (p = 0; p < 3; p++) {
			u32 t0;
			for (y = 0; y < v->h; y++)
				for (x = 0; x < v->w; x++)
					put(fb, v->row, v->d, x, y, p == 0 ? px_bar(x, v->w, v->d) : p == 1 ? px_grid(x, y, v->d) : px_grey(x, v->w, v->d));
			for (y = 0; y < v->h; y += 7)
				for (x = 0; x < v->w; x += 13)
					if (get(fb, v->row, v->d, x, y) != (p == 0 ? px_bar(x, v->w, v->d) : p == 1 ? px_grid(x, y, v->d) : px_grey(x, v->w, v->d))) bad++;
			t0 = ticks();
			while (ticks() - t0 < 60) ;
		}
		sfmt(nm, sizeof nm, T_I_PATTERN, v->d);
		sfmt(m, sizeof m, T_V_PATTERN, v->w, v->h, v->d, bad);
		o_item(bad ? ST_FAIL : ST_PASS, nm, m, T_E_PATTERNS);
	}
	mset(vrec, 0, sizeof vrec);
	*(u16 *)vrec = (u16)cur_mode;
	vcall(1, 2);
	scr_depth = C->fbdepth;
	own_clut = (int)C->clut;
	if (C->fbdepth <= 8 && !set_clut(C->fbdepth, 1)) own_clut = 3;
}
