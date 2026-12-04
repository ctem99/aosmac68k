/* Hardware test: output to the screen (8x8 Topaz text, font.c from mkfont.py; every depth of the Mac
 * video driver: 1, 2, 4, 8 bits indexed, 16 bits x1-5-5-5, 32 bits x-8-8-8), to the serial console
 * (both SCC channels, polled; stage 2 set them up at 9600 8N1) and into the report text (Mac text,
 * CR line ends). Item lines: status, name, measured value, expected range (docs/diagnostics.md "Full check").
 * Colours per CLUT: the Mac's default CLUTs (Inside Macintosh: Imaging With QuickDraw, "Color
 * Manager", standard 2/4/8-bit tables: index 0 white, the last black; 8 bits: 6x6x6 cube first,
 * index = 36 * (5 - r) + 6 * (5 - g) + (5 - b)), stage 2's RGB332 table, a grey ramp, or the test's
 * own table (o_palette). */
#include "hwtest.h"
#include <stdarg.h>

extern const unsigned char ht_font[95][8];
void vsfmt(char *b, u32 n, const char *f, va_list ap);

u32 scr_fb, scr_row, scr_w, scr_h, scr_depth;
static int scr_clut, cx, cy, cols, rows;
static char *rep; static u32 rep_n, rep_max;
u32 n_pass, n_fail, n_check;
static u8 scc_dead[2], scc_to[2];

/* ---- serial ---- */
static void sputc1(u32 ctl, u32 dat, int ch, char c)
{
	int n = 20000;
	if (scc_dead[ch]) return;
	while (!(R8(ctl) & 4) && --n) ;
	if (!n) { if (++scc_to[ch] >= 4) scc_dead[ch] = 1; return; }
	scc_to[ch] = 0;
	R8(dat) = (u8)c;
}
static void sputc(char c)
{
	u32 s = C->scc;
	if (!s) return;
	sputc1(s + 2, s + 6, 0, c);
	sputc1(s + 0, s + 4, 1, c);
}

/* ---- screen ---- */
static u32 colour(int co)
{
	static const u8 mac8[8] = { 255, 0, 35, 185, 5, 210, 180, 129 };   /* default 8-bit CLUT */
	static const u8 mac4[8] = { 15, 0, 3, 8, 1, 6, 7, 13 };
	static const u8 rgb332[8] = { 0x00, 0xFF, 0xE0, 0x1C, 0xFC, 0x03, 0x1F, 0x92 };
	static const u32 d16[8] = { 0x0000, 0x7FFF, 0x7C00, 0x03E0, 0x7FE0, 0x001F, 0x03FF, 0x4210 };
	static const u32 d32[8] = { 0x000000, 0xFFFFFF, 0xFF0000, 0x00FF00, 0xFFFF00, 0x0000FF, 0x00FFFF, 0x808080 };
	u32 max = scr_depth < 16 ? (1u << scr_depth) - 1 : 0;
	if (scr_depth == 32) return d32[co];
	if (scr_depth == 16) return d16[co];
	switch (scr_clut) {
	case 1: if (scr_depth == 8) return rgb332[co];
		/* fall through: RGB332 is set for 8 bits only */
	case 2: return co == CO_BLACK ? 0 : co == CO_GREY ? max / 2 : max;
	case 3: return scr_depth == 1 ? (co != CO_BLACK) : scr_depth == 2 ? (co < 4 ? (u32)co : 1u) : (u32)co;
	default:
		if (scr_depth == 8) return mac8[co];
		if (scr_depth == 4) return mac4[co];
		if (scr_depth == 2) return co == CO_BLACK ? 3 : co == CO_GREY ? 2 : 0;
		return co == CO_BLACK;
	}
}
u32 o_rgb(u32 r, u32 g, u32 b)
{
	if (scr_depth == 16) return ((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3);
	return (r << 16) | (g << 8) | b;
}
void o_pixel(u32 x, u32 y, int co)
{
	u32 v = colour(co), a, sh;
	if (!scr_fb || x >= scr_w || y >= scr_h) return;
	a = scr_fb + y * scr_row;
	switch (scr_depth) {
	case 32: R32(a + 4 * x) = v; break;
	case 16: R16(a + 2 * x) = (u16)v; break;
	case 8: R8(a + x) = (u8)v; break;
	default:
		a += (x * scr_depth) >> 3;
		sh = 8 - scr_depth - ((x * scr_depth) & 7);
		R8(a) = (u8)((R8(a) & ~(((1u << scr_depth) - 1) << sh)) | (v << sh));
	}
}
static void glyph(int col, int row, char c, int fg)
{
	const u8 *g = ht_font[(c < 32 || c > 126) ? 0 : c - 32];
	u32 x0 = (u32)col * 8, y0 = (u32)row * 8, x, y;
	if (scr_depth == 8 && !((scr_fb + y0 * scr_row + x0) & 3)) {      /* fast path: 8 bits */
		u8 f = (u8)colour(fg), b = (u8)colour(CO_BLACK);
		for (y = 0; y < 8; y++) {
			volatile u8 *p = (volatile u8 *)(scr_fb + (y0 + y) * scr_row + x0);
			for (x = 0; x < 8; x++) p[x] = (g[y] & (0x80 >> x)) ? f : b;
		}
		return;
	}
	for (y = 0; y < 8; y++)
		for (x = 0; x < 8; x++) o_pixel(x0 + x, y0 + y, (g[y] & (0x80 >> x)) ? fg : CO_BLACK);
}
static void clear_rows(u32 y0, u32 y1)
{
	u32 y, x, bytes = (scr_w * scr_depth + 7) / 8, v = colour(CO_BLACK), fill;
	if (scr_depth >= 16) fill = scr_depth == 16 ? (v << 16) | v : v;
	else { u32 i; fill = 0; for (i = 0; i < 32; i += scr_depth) fill = (fill << scr_depth) | v; }
	for (y = y0; y < y1 && y < scr_h; y++)
		for (x = 0; x < bytes; x += 4) R32(scr_fb + y * scr_row + x) = fill;
}
void o_cls(void) { if (scr_fb) clear_rows(0, scr_h); cx = cy = 0; }
static void scroll(void)
{
	u32 y, x, bytes = (scr_w * scr_depth + 7) / 8;
	for (y = 0; y + 8 < (u32)rows * 8; y++)
		for (x = 0; x < bytes; x += 4) R32(scr_fb + y * scr_row + x) = R32(scr_fb + (y + 8) * scr_row + x);
	clear_rows((u32)(rows - 1) * 8, (u32)rows * 8);
}
static void cputc(char c, int fg)
{
	if (!scr_fb) return;
	if (c == '\n') { cx = 0; if (++cy >= rows) { scroll(); cy = rows - 1; } return; }
	if (cx >= cols) return;                          /* clipped at the right edge */
	glyph(cx++, cy, c, fg);
}
void o_screen(u32 fb, u32 row, u32 w, u32 h, u32 depth, int clut)
{
	scr_fb = fb; scr_row = row; scr_w = w; scr_h = h; scr_depth = depth; scr_clut = clut;
	cols = (int)(w / 8); rows = (int)(h / 8);
	cx = cy = 0;
}

/* ---- the three outputs ---- */
static void rputc(char c) { if (rep && rep_n < rep_max) rep[rep_n++] = c == '\n' ? '\r' : c; }
static void emit(const char *s, int fg)
{
	for (; *s; s++) {
		if (*s == '\n') sputc('\r');
		sputc(*s);
		cputc(*s, fg);
		rputc(*s);
	}
}
void o_init(void) { n_pass = n_fail = n_check = 0; }
void o_out(const char *s) { emit(s, CO_WHITE); }
void o_line(const char *f, ...)
{
	char b[256];
	va_list ap;
	va_start(ap, f); vsfmt(b, sizeof b - 1, f, ap); va_end(ap);
	emit(b, CO_WHITE); emit("\n", CO_WHITE);
}
void o_head(const char *title) { emit("\n== ", CO_CYAN); emit(title, CO_CYAN); emit(" ==\n", CO_CYAN); }
void o_item(int st, const char *name, const char *measured, const char *expected)
{
	char b[256];
	static const char sw[3][7] = { T_PASS, T_FAIL, T_CHECK };
	if (st == ST_PASS) n_pass++; else if (st == ST_FAIL) n_fail++; else n_check++;
	emit(sw[st], st == ST_PASS ? CO_GREEN : st == ST_FAIL ? CO_RED : CO_YELLOW);
	sfmt(b, sizeof b, T_ITEMFMT, name, measured, expected);
	emit(b, CO_WHITE);
	emit("\n", CO_WHITE);
}
void o_report(char *buf, u32 size) { rep = buf; rep_n = 0; rep_max = size; }
u32 o_report_len(void) { return rep_n; }
