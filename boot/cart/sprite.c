/* The eight hardware sprites for the renderer (vecs.c vecs_render): sprite DMA per display line,
 * manual mode, attached pairs, priority against the playfields, collisions.
 *
 * DMA (Agnus; WinUAE custom.cpp generate_sprites, sprstartstop): on the last line of the vertical
 * blank (line 25 PAL) each channel fetches SPRxPOS/SPRxCTL from SPRxPT. On the line VSTART the
 * channel starts fetching SPRxDATA/SPRxDATB, one pair per line, until the line VSTOP, where it
 * fetches the next SPRxPOS/SPRxCTL pair (sprite reuse further down; 0/0 ends the list). VSTART and
 * VSTOP have 9 bits (SPRxCTL bits 2 and 1), ECS 10 bits (bits 6 and 5). Each fetch is one data word
 * per register, 16, 32 or 64 bits wide with AGA FMODE bits 3-2. Fetches need DMACON DMAEN and
 * SPREN; the VSTART/VSTOP comparisons run without them.
 * Registers (Denise; HRM "Sprite Hardware", WinUAE drawing.cpp sprwrite): a write to SPRxCTL
 * disarms the sprite, a write to SPRxDATA arms it; an armed sprite shows SPRxDATA/SPRxDATB on every
 * line at its horizontal position. The DMA writes the same registers, so DMA and manual mode are one
 * model: manual mode is the CPU or the copper writing them (CPU writes: spr_arm, chip.c).
 * Horizontal position: SPRxPOS bits 7-0 and SPRxCTL bit 0 in lores pixels; AGA adds SPRxCTL bit 4
 * (70 ns) and bit 3 (35 ns), ECS Denise bit 4 for sprites 0-3 (WinUAE drawing.cpp sprwrite). The
 * sprite is shown one lores pixel right of the display window position of that value (HRM
 * "Horizontal Position"; the renderer's x0).
 * ECS Denise super-hires: spr_ecs_shres.
 * Colours (HRM "Sprite Hardware"; AGA: BPLCON4 bits 7-4 ESPRM, bits 3-0 OSPRM; WinUAE drawing.cpp
 * denise_sprite_colour): pair k (sprites 2k, 2k+1) uses colours 17-19 + 4k, the even sprite in
 * front of the odd one; an attached pair (SPRxCTL bit 7 of the odd sprite) forms 4-bit pixels,
 * colours 17-31. AGA: the even sprite of a pair from ESPRM x 16, the odd sprite and attached pairs
 * from OSPRM x 16. Lower pairs are in front of higher ones.
 * Priority (BPLCON2; HRM "Interactions Among Playfields and Sprites"): PF1P (bits 2-0) and PF2P
 * (bits 5-3) give the number of sprite pairs in front of playfield 1 and 2 (0-4; 5-7 act as 4
 * here). Single playfield: PF2P applies to every non-zero playfield pixel. Dual playfield: the code
 * of the playfield in front at that pixel (PF2PRI, bit 6) whose pixel is non-zero (WinUAE
 * drawing.cpp dblpf_ms/dblpf_ms1/dblpf_ms2).
 * Collisions (CLXCON $098, CLXCON2 $10E, CLXDAT $00E; HRM "Collision Detection", WinUAE drawing.cpp
 * expand_colmask, denise_collide_sprites): even sprites always take part, odd sprites when ENSPx
 * (CLXCON bits 15-12) is set; a playfield matches when every plane enabled in ENBPx has the MVBPx
 * value (no plane enabled: always). CLXDAT bits 9-14 sprite groups with each other, bits 1-4 odd
 * planes and bits 5-8 even planes with groups 0-3 (single playfield: the odd planes count only where
 * the even planes match as well), bit 0 even with odd planes. CLXDAT reads clear it on an Amiga; the
 * cell is plain memory here, so each rendered frame writes the collisions it found (bit 15 reads 1).
 * Not modelled: changes within a line (copper writes take effect from the line they are on), the
 * AGA SSCAN2 line doubling, BRDSPRT (sprites in the border). */
#include "vecs.h"

#define VBL_END 25                    /* last line of the PAL vertical blank: sprite POS/CTL fetch */
#define MAXW 2048

struct spr {
	u32 pt;                       /* SPRxPT, advanced by the DMA */
	u16 pos, ctl;
	s16 vstart, vstop;
	u8 dma, fetch, armed, wb;     /* data lines running; POS/CTL fetch due; armed; bytes per data word */
	u8 a[8], b[8];                /* SPRxDATA, SPRxDATB (the first wb bytes) */
};
static struct spr S[8];
static int fwb;                       /* bytes per DMA data word of this frame (FMODE bits 3-2) */
u8 spr_arm;                           /* chip.c: sprites armed by CPU writes (bit n = sprite n) */
u16 spr_clx;                          /* collisions found in the frame being rendered */
static u16 sv[MAXW + 64];             /* per playfield pixel: 2 bits per sprite (sprite n at bits 2n) */
static u16 coltab[256];               /* sprite bits -> CLXDAT sprite/sprite bits 9-14 */
static u8 grptab[256];                /* sprite bits -> groups 0-3 as CLXDAT bits 1-4 */

static void ctlpos(struct spr *s)
{
	s->vstart = (s16)((s->pos >> 8) | ((s->ctl & 4) << 6));
	s->vstop = (s16)((s->ctl >> 8) | ((s->ctl & 2) << 7));
	if (chip_ecs) {
		if (s->ctl & 0x40) s->vstart |= 0x200;
		if (s->ctl & 0x20) s->vstop |= 0x200;
	}
}

/* spr_dma: before line dma_next (with DMA as at dma_on) no sprite starts, stops or fetches, and
 * dma_m (the armed sprites) holds. spr_frame and spr_move start it over. */
static int dma_next, dma_m, dma_on;

/* frame start: the registers as the CPU left them (r = the custom cells), FMODE sprite width */
void spr_frame(const u16 *r, int wb)
{
	int n, i;
	dma_next = 0;
	if (!coltab[0x03 | 0x0C]) {
		for (i = 0; i < 256; i++) {
			int g0 = i & 3, g1 = i & 0x0C, g2 = i & 0x30, g3 = i & 0xC0;
			u16 v = 0;
			if (g0 && g1) v |= 0x0200;
			if (g0 && g2) v |= 0x0400;
			if (g0 && g3) v |= 0x0800;
			if (g1 && g2) v |= 0x1000;
			if (g1 && g3) v |= 0x2000;
			if (g2 && g3) v |= 0x4000;
			coltab[i] = v;
			grptab[i] = (u8)((g0 ? 2 : 0) | (g1 ? 4 : 0) | (g2 ? 8 : 0) | (g3 ? 16 : 0));
		}
	}
	fwb = wb;
	spr_clx = 0;
	for (n = 0; n < 8; n++) {
		struct spr *s = &S[n];
		u16 da = r[(0x144 >> 1) + 4 * n], db = r[(0x146 >> 1) + 4 * n];
		s->pt = (((u32)r[(0x120 >> 1) + 2 * n] << 16) | r[(0x122 >> 1) + 2 * n]) & chip_mask;
		s->pos = r[(0x140 >> 1) + 4 * n]; s->ctl = r[(0x142 >> 1) + 4 * n];
		ctlpos(s);
		s->dma = 0; s->fetch = 0; s->armed = (u8)((spr_arm >> n) & 1); s->wb = 2;
		for (i = 0; i < 8; i++) s->a[i] = s->b[i] = 0;
		s->a[0] = (u8)(da >> 8); s->a[1] = (u8)da; s->b[0] = (u8)(db >> 8); s->b[1] = (u8)db;
	}
}

/* a copper MOVE to $120-$17E (SPRxPT, SPRxPOS, SPRxCTL, SPRxDATA, SPRxDATB) */
void spr_move(u16 reg, u16 v)
{
	struct spr *s;
	dma_next = 0;
	if (reg < 0x140) {
		s = &S[(reg - 0x120) >> 2];
		if (reg & 2) s->pt = (s->pt & 0xFFFF0000) | (v & 0xFFFE);
		else s->pt = (((u32)v << 16) | (s->pt & 0xFFFF)) & chip_mask;
		return;
	}
	s = &S[(reg - 0x140) >> 3];
	switch (reg & 6) {
	case 0: s->pos = v; ctlpos(s); break;
	case 2: s->ctl = v; ctlpos(s); s->armed = 0; break;
	case 4: s->a[0] = (u8)(v >> 8); s->a[1] = (u8)v; s->wb = 2; s->armed = 1; break;
	default: s->b[0] = (u8)(v >> 8); s->b[1] = (u8)v; s->wb = 2; break;
	}
}

/* sprite DMA of line y; on = DMACON DMAEN and SPREN. Returns the armed sprites (bit n). */
int spr_dma(int y, int on)
{
	int n, i, m = 0, nx = 0x7FFF;
	if (y < dma_next && on == dma_on) return dma_m;
	for (n = 0; n < 8; n++) {
		struct spr *s = &S[n];
		if (y >= VBL_END) {
			if (y == s->vstart) s->dma = 1;
			if (y == s->vstop || y == VBL_END) { s->dma = 0; s->fetch = 1; }
			if (on) {
				const volatile u8 *p = (const volatile u8 *)s->pt;
				if (s->dma) {
					for (i = 0; i < fwb; i++) { s->a[i] = p[i]; s->b[i] = p[fwb + i]; }
					s->wb = (u8)fwb; s->armed = 1;
					s->pt = (s->pt + 2 * (u32)fwb) & chip_mask;
				} else if (s->fetch) {
					s->pos = *(const volatile u16 *)p; s->ctl = *(const volatile u16 *)(p + fwb);
					ctlpos(s); s->armed = 0; s->fetch = 0;
					s->pt = (s->pt + 2 * (u32)fwb) & chip_mask;
				}
			}
		}
		if (s->armed) m |= 1 << n;
		/* the next line where this sprite's state can change */
		if (y < VBL_END) nx = VBL_END;
		else if (on && (s->dma || s->fetch)) nx = y + 1;
		else {
			if (s->vstart > y && s->vstart < nx) nx = s->vstart;
			if (s->vstop > y && s->vstop < nx) nx = s->vstop;
		}
	}
	dma_next = nx; dma_m = m; dma_on = on;
	return m;
}

static u32 sig_add(u32 h, u32 v) { return (h ^ v) * 16777619u; }

/* signature of what the armed sprites (mask m) show on this line, for the renderer's redraw choice */
u32 spr_sig(int m)
{
	u32 h = 2166136261u;
	int n, i;
	for (n = 0; n < 8; n++) {
		struct spr *s = &S[n];
		if (!((m >> n) & 1)) continue;
		h = sig_add(h, ((u32)n << 28) ^ ((u32)s->pos << 8) ^ (s->ctl & 0xFF) ^ ((u32)s->wb << 24));
		for (i = 0; i < s->wb; i += 2) h = sig_add(h, ((u32)s->a[i] << 24) | ((u32)s->a[i + 1] << 16) | ((u32)s->b[i] << 8) | s->b[i + 1]);
	}
	return h;
}

/* The sprite pixels of one line. L: the line's playfield pixels as fetched (plane n = bit n - 1),
 * XORed with bplam (AGA BPLCON4 BPLAM; 0 for dual playfield), or 0: no plane enabled for
 * collisions and not drawn (every playfield pixel counts as 0); w pixels from L[0]; [g0, g1) = the
 * display window's closed part within them (vecs.c vecs_render: a window whose stop lies at or below
 * its start), where no sprite pixel is shown or collides, as outside [0, w) (HRM "Sprite Hardware",
 * "Horizontal Position": a sprite outside the display window is clipped; WinUAE drawing.cpp
 * do_hstop_ecs/do_hstrt_ecs sprites_hidden, collisions of shown sprite pixels only); x0 = sprite
 * horizontal coordinate of L[0] in 35 ns units (DIW start x 4 + pixels cut at the left); res =
 * playfield resolution (0 lores, 1 hires, 2 super-hires); pw = sprite pixel width in 35 ns units
 * (BPLCON3 SPRES); con2..clx2 = BPLCON2, BPLCON3, BPLCON4, CLXCON, CLXCON2 of the line; dpf = dual
 * playfield; col = collisions to be computed. Writes the visible sprite pixels to px[] (position)
 * and pc[] (colour register), returns their number (at most max). */
int spr_pixels(int m, const u8 *L, int w, int g0, int g1, int x0, int res, int pw, u16 con2, u16 con4, u16 clx, u16 clx2,
               int dpf, u8 bplam, int col, u16 *px, u8 *pc, int max)
{
	int n, k, xmin = MAXW, xmax = -1, unit = 4 >> res, cnt = 0;
	int p1 = con2 & 7, p2 = (con2 >> 3) & 7, pf2pri = (con2 & 0x40) != 0;
	u8 colmask = (u8)(0x55 | ((clx & 0x8000) ? 0x80 : 0) | ((clx & 0x4000) ? 0x20 : 0) | ((clx & 0x2000) ? 0x08 : 0) | ((clx & 0x1000) ? 0x02 : 0));
	u8 en = (u8)((clx >> 6) & 63), mv = (u8)(clx & 63), att[4];
	u16 eb = 16, ob = 16;
	if (chip_aga) { en |= (u8)(clx2 & 0xC0); mv |= (u8)((clx2 & 3) << 6); eb = (u16)((con4 >> 4) & 15) << 4; ob = (u16)(con4 & 15) << 4; }
	mv &= en;
	if (p1 > 4) p1 = 4;
	if (p2 > 4) p2 = 4;
	for (k = 0; k < 4; k++) att[k] = (S[2 * k + 1].ctl & 0x80) != 0;
	for (n = 0; n < 8; n++) {
		struct spr *s = &S[n];
		int x35, a, b, bits, lo, hi;
		if (!((m >> n) & 1)) continue;
		x35 = ((((s->pos & 0xFF) << 1) | (s->ctl & 1)) << 2);
		if (chip_aga) x35 |= (s->ctl >> 3) & 3;
		else if (chip_ecs && n <= 3 && (s->ctl & 0x10)) x35 |= 2;
		a = x35 - x0;
		bits = s->wb * 8;
		for (b = 0; b < bits; b++, a += pw) {
			u32 v = ((s->a[b >> 3] >> (7 - (b & 7))) & 1) | (((s->b[b >> 3] >> (7 - (b & 7))) & 1) << 1);
			if (!v || a + pw <= 0) continue;
			lo = a < 0 ? 0 : a / unit; hi = (a + pw - 1) / unit;
			if (hi >= w) hi = w - 1;
			if (lo > hi) continue;
			if (lo < xmin) xmin = lo;
			if (hi > xmax) xmax = hi;
			for (; lo <= hi; lo++) sv[lo] |= (u16)(v << (2 * n));
		}
	}
	for (k = xmin; k <= xmax; k++) {
		u16 v = sv[k];
		u8 c, ap, code;
		int pr, pv, cl;
		if (!v) continue;
		sv[k] = 0;
		if (k >= g0 && k < g1) continue;                 /* the window's closed part */
		ap = L ? (u8)(L[k] ^ bplam) : 0;
		if (col) {
			c = 0;
			for (n = 0; n < 8; n++) if ((v >> (2 * n)) & 3) c |= (u8)(1 << n);
			c &= colmask;
			spr_clx |= coltab[c];
			if (c) {
				int ev = (ap & en & 0xAA) == (mv & 0xAA), od = (ap & en & 0x55) == (mv & 0x55);
				if (dpf) { if (ev) spr_clx |= (u16)(grptab[c] << 4); if (od) spr_clx |= grptab[c]; }
				else if (ev) { spr_clx |= (u16)(grptab[c] << 4); if (od) spr_clx |= grptab[c]; }
			}
		}
		/* the front-most pair with a pixel, and the priority code of the playfield shown here */
		for (pr = 0; pr < 4 && !((v >> (4 * pr)) & 15); pr++) ;
		if (!dpf) code = ap ? (u8)p2 : 4;
		else {
			int f1 = (ap & 0x55) != 0, f2 = (ap & 0xAA) != 0;
			code = pf2pri ? (u8)(f2 ? p2 : f1 ? p1 : 4) : (u8)(f1 ? p1 : f2 ? p2 : 4);
		}
		if (pr >= code) continue;
		pv = (v >> (4 * pr)) & 15;
		if (att[pr]) cl = pv + ob;
		else if (pv & 3) cl = (pv & 3) + eb + 4 * pr;
		else cl = (pv >> 2) + ob + 4 * pr;
		if (cnt < max) { px[cnt] = (u16)k; pc[cnt] = (u8)cl; cnt++; }
	}
	return cnt;
}

/* CLXDAT bit 0, even with odd bitplanes: every plane enabled in ENBPx at its MVBPx value at one
 * pixel (no plane enabled: every pixel). step: 1, or 4 for ECS Denise super-hires, where the first
 * pixel of each lores pixel counts (WinUAE drawing.cpp denise_ecsshres_pixel). */
void spr_bplcol(const u8 *L, int w, u8 bplam, u16 clx, u16 clx2, int step)
{
	u8 en = (u8)((clx >> 6) & 63), mv = (u8)(clx & 63);
	int k;
	if (spr_clx & 1) return;
	if (chip_aga) { en |= (u8)(clx2 & 0xC0); mv |= (u8)((clx2 & 3) << 6); }
	mv &= en;
	for (k = 0; k < w; k += step) if (((L[k] ^ bplam) & en) == mv) { spr_clx |= 1; return; }
}

/* The sprites of one line of an ECS Denise super-hires display (WinUAE drawing.cpp, mainline of
 * 2026-11-29: denise_render_sprites_ecs_shres, do_shres_pix, denise_sprite_colour_ecsshres,
 * denise_ecsshres_pixel, denise_ecsshres_pixel_sprite; HRM Appendix C "SuperHires Mode and Denise
 * Color Registers", "SuperHires 70ns Sprite Positioning"). Denise works on a lores pixel at a time:
 * its 4 playfield pixels p0-p3 and one sprite value for each half (p0-p1, p2-p3).
 *   Sprites 0-3 have 70 ns pixels and positions (SPRxCTL bit 4). Sprites 4-7 keep lores pixels and
 *   positions and show nothing; in everything else below they take part.
 *   A sprite pixel in the first half, of any sprite and whatever its priority, clears p0 and p1; one
 *   in the second half clears p0-p3.
 *   Shown is the pair in front, 0-1 or 2-3, per playfield pixel: where that pixel (before it is
 *   cleared) is not 0, only pairs below PF2P (BPLCON2 bits 5-3).
 *   Colour: a 2-bit value of each half, the even sprite's, or the odd sprite's where that is 0 (an
 *   attached pair: both ORed, in the first half only), the half's first pixel deciding, or its second
 *   where the first shows no sprite. Register 16 + (second << 2) + first; the first half's pixels show
 *   its upper 2 bits of each gun, the second half's the lower 2 bits (colour indexes 96 + n and
 *   112 + n, vecs.c ecs_shres_pal).
 *   Collisions: the sprites of the first half against p0 (before it is cleared).
 * L: the line's playfield pixels (0-3), cleared here as above, or 0 (not drawn, no plane enabled for
 * collisions: every playfield pixel counts as 0); w pixels (a multiple of 4) from L[0], a lores pixel
 * boundary; g0, g1, x0, con2, clx, col, px, pc, max as spr_pixels (a half of a lores pixel is in the
 * window's closed part [g0, g1) by its first pixel). Returns the number of sprite pixels. */
int spr_ecs_shres(int m, u8 *L, int w, int g0, int g1, int x0, u16 con2, u16 clx, int col, u16 *px, u8 *pc, int max)
{
	int n, k, hmin = MAXW, hmax = -1, nh = w >> 1, cnt = 0, p2 = (con2 >> 3) & 7;
	u8 colmask = (u8)(0x55 | ((clx & 0x8000) ? 0x80 : 0) | ((clx & 0x4000) ? 0x20 : 0) | ((clx & 0x2000) ? 0x08 : 0) | ((clx & 0x1000) ? 0x02 : 0));
	u8 en = (u8)((clx >> 6) & 63), mv = (u8)(clx & 63 & (clx >> 6)), vis = (u8)(p2 >= 2 ? 0xFF : p2 ? 0x0F : 0);
	int att0 = (S[1].ctl & 0x80) != 0, att1 = (S[3].ctl & 0x80) != 0;
	for (n = 0; n < 8; n++) {
		struct spr *s = &S[n];
		int h, b, bits, hw = n < 4 ? 1 : 2;           /* halves of a lores pixel per sprite pixel */
		if (!((m >> n) & 1)) continue;
		h = ((((s->pos & 0xFF) << 1) | (s->ctl & 1)) << 2) - x0;
		h = (h >> 1) + (n < 4 && (s->ctl & 0x10) ? 1 : 0);
		bits = s->wb * 8;
		for (b = 0; b < bits; b++, h += hw) {
			u32 v = ((s->a[b >> 3] >> (7 - (b & 7))) & 1) | (((s->b[b >> 3] >> (7 - (b & 7))) & 1) << 1);
			int lo = h < 0 ? 0 : h, hi = h + hw - 1;
			if (!v) continue;
			if (hi >= nh) hi = nh - 1;
			if (lo > hi) continue;
			if (lo < hmin) hmin = lo;
			if (hi > hmax) hmax = hi;
			for (; lo <= hi; lo++) sv[lo] |= (u16)(v << (2 * n));
		}
	}
	for (k = hmin >> 1; k <= hmax >> 1; k++) {
		u16 s0 = sv[2 * k], s1 = sv[2 * k + 1];
		u8 *p = L ? L + 4 * k : 0, q[4], f[4], h0, h1, a0 = 0, a1 = 0;
		int j;
		if (!(s0 | s1)) continue;
		sv[2 * k] = sv[2 * k + 1] = 0;
		if (4 * k >= g0 && 4 * k < g1) s0 = 0;          /* the window's closed part */
		if (4 * k + 2 >= g0 && 4 * k + 2 < g1) s1 = 0;
		if (!(s0 | s1)) continue;
		for (j = 0; j < 4; j++) {
			u8 v = (u8)(j < 2 ? s0 : s1);
			f[j] = p ? p[j] & 3 : 0;
			if (f[j]) v &= vis;
			if (v & 0x0F) { q[j] = v & 0x0F; if (att0) { if (j < 2) a0 = 1; else a1 = 1; } }
			else { q[j] = v >> 4; if (v && att1) { if (j < 2) a0 = 1; else a1 = 1; } }
		}
		if (col && s0) {
			u8 c = 0;
			for (n = 0; n < 8; n++) if ((s0 >> (2 * n)) & 3) c |= (u8)(1 << n);
			c &= colmask;
			spr_clx |= coltab[c];
			if (c && (f[0] & en & 0xAA) == (mv & 0xAA)) {
				spr_clx |= (u16)(grptab[c] << 4);
				if ((f[0] & en & 0x55) == (mv & 0x55)) spr_clx |= grptab[c];
			}
		}
		if (p) { p[0] = p[1] = 0; if (s1) p[2] = p[3] = 0; }
		h0 = q[0] ? q[0] : q[1]; h1 = q[2] ? q[2] : q[3];
		if (h0 | h1) {
			u8 e1 = h0 & 3, o1 = h0 >> 2, e2 = h1 & 3, o2 = h1 >> 2, i1 = e1 ? e1 : o1, c;
			if (a0 | a1) i1 |= o1;
			c = (u8)(((e2 ? e2 : o2) << 2) + i1);
			for (j = 0; j < 4; j++) if (q[j] && cnt < max) { px[cnt] = (u16)(4 * k + j); pc[cnt] = (u8)((j < 2 ? 96 : 112) + c); cnt++; }
		}
	}
	return cnt;
}
