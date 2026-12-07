/* Hardware probe: SPEED set. Costs of the Kickstart extension's chip set emulation and of the Mac
 * drivers, timed on VIA1 timer 2 (783360 Hz) and, for spans past its 83 ms wrap, the extension's
 * tick count (diag.h D_TICKS, 783360 / 200 = 3916.8 Hz). Each value is one line
 * "<item>: <value> <unit>" (tests/run.py test speed compares them with tests/ref/speed.txt;
 * docs/diagnostics.md "Speed set").
 * - Tick: passes of a counting loop at IPL 7 (no interrupt), under Disable() (the VIA1 tick only)
 *   and under Forbid() (every interrupt); the share lost, and per tick.
 * - Trapped writes: loops of custom-register and CIA writes against the same loop writing RAM; BLTAFWM also
 *   through the cells' writable alias $DFE000 (no trap: the mechanism of analysis/gap-plan.md G4).
 * - Renderer: a screen per display mode, 12 frames unchanged, then 24 frames of each of three kinds
 *   (moved down by one line each frame, then back up; a 64 x 64 rectangle drawn each frame; the pointer moved each
 *   frame); from the extension's render counters (diag.h D_RND_CLK, D_RENDERS, D_RND_ROWS) the cost
 *   of an unchanged frame, of a redrawn row above it, and of a full frame (a moved one: what a frame
 *   drawn into a buffer and then shown, as chunky-to-planar games do, costs). Of an unchanged frame also its
 *   parts (D_RND_COPCLK, D_RND_BANDCLK, D_RND_BANDROWS): the copper run and the signatures, and the rolling
 *   band (every 64th line redrawn each frame) with its rows. On the lores screen last: the frames until a change
 *   drawn by the CPU into a bitplane shows on the Mac screen (cpu_shown).
 * Parts by name (TICK WRITES RENDER MACCARD SCSI PAULA WORKBENCH VBR0); none named: all.
 * - Mac.card: graphics.library calls on a screen in the Workbench's display mode (Picasso96 board
 *   functions FillRect, BlitRect, BlitPlanar2Chunky, BlitTemplate, or its CPU paths).
 * - SCSI: CMD_READ and CMD_WRITE (exec/io.h: io_Command +28, io_Length +36, io_Data +40, io_Offset
 *   +44) of 64 KB and of 512 bytes on macscsi.device unit UNIT=; the writes only with WRITE.
 * - Paula: the counting loop while the four channels play by DMA, per Paula level (diag.h
 *   D_PAULA_LEVEL, set for the measurement and put back), against the same loop in silence; the time
 *   lost per output sample (diag.h D_SAMPLES).
 * - Workbench: a window drag, pointer moves without a button and a drawer opening by events written to input.device (IND_WRITEEVENT
 *   11; devices/inputevent.h: ie_Class +4, ie_SubClass +5, ie_Code +6, ie_Qualifier +8, ie_X/ie_Y or
 *   ie_EventAddress +10, ie_TimeStamp +14; IECLASS_RAWMOUSE 2, IECLASS_NEWPOINTERPOS $13 with
 *   IESUBCLASS_PIXEL 1 and struct IEPointerPixel). ICON=x,y: screen position of the volume icon whose
 *   drawer is opened. The value is the busy time (bz_poll) up to the last work before 50 ms without any.
 *   Trapped custom-register writes per second (diag.h D_WFAULTS): on the idle Workbench (the median of REPS half
 *   seconds), and over the drags' windows (all REPS together, each to the end of its quiet span).
 * Last, the sites of the writes the extension trapped since its start (cart.c trap_sites; development builds),
 * which tests/sites.py turns into a site list.
 * Repetition: a value is the median of REPS measurements (the renderer: of three groups of frames; SCSI: of
 * 32 commands or 8 groups of commands), and a measurement starts at a vertical blank (tof). The report text
 * stays in memory until the last measurement is taken (rt.c rep_hold): a write to the report file would have
 * the file system and macscsi.device at work during the measurements after it.
 * - VBR 0: CIA-A PRA and VHPOSR reads with the CPU on the vector table at 0, where the extension
 *   traps reads of those pages (docs/cartridge.md "WHDLoad"); last, as the Amiga vector table stays
 *   page 0 afterwards.
 * Structure offsets (3.1 includes intuition/screens.h, intuition.h, exec/tasks.h): Screen FirstWindow
 * +4, Width +12, Height +14, ViewPort +44, RastPort +84; Window NextWindow +0, LeftEdge +4, TopEdge +6;
 * Task ln_Pri +9. Tags: SA_Dummy and WA_Dummy = TAG_USER + 32 and + 99. */
#include "hwp.h"

u32 lcx(u32 base, s32 lvo, const u32 *r);           /* rt.S: d0-d7, a0-a5 */
enum { XD0, XD1, XD2, XD3, XD4, XD5, XD6, XD7, XA0, XA1, XA2, XA3, XA4, XA5 };
#define GFX(lvo, ...)  lcx(GfxBase, lvo, (u32[14]){ __VA_ARGS__ })
#define INTU(lvo, ...) lcx(IntBase, lvo, (u32[14]){ __VA_ARGS__ })
#define SA_(n) (0x80000020u + (n))
#define WA_(n) (0x80000063u + (n))
#define SA_WIDTH SA_(3)
#define SA_DEPTH SA_(5)
#define SA_TYPE SA_(13)
#define SA_DISPLAYID SA_(18)
#define SA_SHOWTITLE SA_(22)
#define SA_QUIET SA_(24)
#define CUSTOMSCREEN 0x000F

static volatile u32 *tick_p;
static volatile u32 sink;

/* ---- time ---- */
struct tw { u32 tk; u16 t2; };
static void tw_start(struct tw *w) { w->tk = *tick_p; w->t2 = via_t2(); }
static u32 tw_clk(const struct tw *w)                /* VIA clocks since tw_start: timer 2, its wraps from the ticks */
{
	u32 coarse = (*tick_p - w->tk) * 200u, fine = (u16)(w->t2 - via_t2()), k = 0;
	if (coarse > fine) k = (coarse - fine + 32768u) >> 16;
	return (k << 16) + fine;
}
static u32 c2us(u32 clk) { return (u32)(((u64)clk * 1000000u) / VIA_HZ); }
static u32 c2ns(u32 clk, u32 n) { return n ? (u32)(((u64)clk * 1000000000u) / VIA_HZ / n) : 0; }
static void val(int item, u32 v, int unit) { P(S_SP_VAL, T(item), v, T(unit)); }
static void val2(int item, int sub, u32 v, int unit) { P(S_SP_VAL2, T(item), T(sub), v, T(unit)); }
static u32 dx_addr(int id) { const struct dx_ent *e = dx_find(id); return e ? e->addr : 0; }

/* passes of an ALU loop in clk VIA clocks (timer 2 polled each pass) */
static u32 spin(u32 clk)
{
	struct clk c;
	u32 n = 0, x = 1, y = 3, i;
	clk_start(&c);
	while (clk_poll(&c) < clk) { for (i = 0; i < 64; i++) { x += y; y ^= x >> 3; } n++; }
	sink = x + y;
	return n;
}
static u32 spin_sv(u32 clk) { return spin(clk); }

/* ---- repetitions ---- */
#define REPS 5                                       /* measurements of a value; their median is the value */
static u32 median(u32 *v, u32 n)                     /* v is sorted in place; n even: the mean of the middle two */
{
	u32 i, j, t;
	if (!n) return 0;
	for (i = 1; i < n; i++) { t = v[i]; for (j = i; j && v[j - 1] > t; j--) v[j] = v[j - 1]; v[j] = t; }
	return (n & 1) ? v[n / 2] : v[n / 2 - 1] + (v[n / 2] - v[n / 2 - 1]) / 2;
}
/* graphics.library WaitTOF (-270): a measurement starts at the vertical blank, so that the frame's interrupt
 * work (the VERTB servers and the tasks they wake, every 312 lines: vecs.c) falls at the same place in each */
static void tof(void) { if (GfxBase) GFX(-270); }

/* ---- tick ---- */
#define SPAN 39168u                                  /* 50 ms */
/* a frame: 312 lines of 50 VIA clocks (vecs.c: lines = t2_acc / 50, a frame at vpos_c >= 312). A window of whole
 * frames holds the same number of vertical blanks wherever it starts. Three frames (59.7 ms) stay below the
 * tick's catch-up limit of 60000 clocks (vecs.c). */
#define FRAME 15600u
static void sp_tick(void)
{
	u32 cost[REPS], tpm[REPS], ipm[REPS], k;
	u16 keep = sv_set;
	head(S_SP_H_TICK);
	for (k = 0; k < REPS; k++) {
		u32 n7, nd, nf, t0, ticks;
		tof();
		Forbid();
		sv_set = 0x2700; n7 = sv(spin_sv, 3 * FRAME); sv_set = keep;
		Disable(); t0 = *tick_p; nd = spin(3 * FRAME); ticks = *tick_p - t0; Enable();
		nf = spin(3 * FRAME);
		Permit();
		if (!n7 || !ticks) { notdone(S_NOT_MEASURED, S_SPI_TICK, T(S_R_NODIAG)); return; }
		if (nd > n7) nd = n7;
		if (nf > n7) nf = n7;
		cost[k] = c2ns((u32)(((u64)3 * FRAME * (n7 - nd)) / n7), ticks);
		tpm[k] = (u32)(((u64)1000 * (n7 - nd)) / n7);
		ipm[k] = (u32)(((u64)1000 * (n7 - nf)) / n7);
	}
	val(S_SPI_TICK, median(cost, REPS), S_SPU_NS_TICK);
	val(S_SPI_TICKPM, median(tpm, REPS), S_SPU_PM);
	val(S_SPI_INTPM, median(ipm, REPS), S_SPU_PM);
}

/* ---- trapped writes ---- */
static void wloop(u32 n, int kind, u32 v, u32 v2)
{
	static volatile u32 cell[2];
	switch (kind) {
	case 0: while (n--) { __asm__ volatile("move.w %0,(%1)" :: "d"(v), "a"(cell) : "memory"); v ^= 1; } break;
	case 1: while (n--) __asm__ volatile("move.w #0x4000,0xDFF09A\n\tmove.w #0xC000,0xDFF09A" ::: "memory"); break;
	case 2: while (n--) { __asm__ volatile("move.w %0,0xDFF044" :: "d"(v) : "memory"); v ^= 1; } break;
	case 3: while (n--) { __asm__ volatile("move.l %0,0xDFF044" :: "d"(v) : "memory"); v ^= 1; } break;
	case 4:
		while (n--) {
			register u32 r1 __asm__("d1") = v, r2 __asm__("d2") = v2;
			__asm__ volatile("movem.l %%d1-%%d2,(%0)" :: "a"(0xDFF044), "d"(r1), "d"(r2) : "memory");
			v ^= 1;
		}
		break;
	case 5: while (n--) __asm__ volatile("move.b %0,0xBFE301" :: "d"(v) : "memory"); break;
	/* the same register through the cells' writable alias (cart/chip.c): a plain register has no effect beyond
	 * its cell, so this is the whole write, without a trap (analysis/gap-plan.md G4's mechanism) */
	case 6: while (n--) { __asm__ volatile("move.w %0,0xDFE044" :: "d"(v) : "memory"); v ^= 1; } break;
	}
}
static void sp_writes(void)
{
	static const u16 item[7] = { 0, S_SPI_W_INTENA, S_SPI_W_WORD, S_SPI_W_LONG, S_SPI_W_MOVEM, S_SPI_W_CIA, S_SPI_W_ALIAS };
	static const u8 per[7] = { 1, 2, 1, 1, 1, 1, 1 };
	u32 afwm = R32(0xDFF044), cpt = R32(0xDFF048), ddrb = R8(0xBFE301), t[7][REPS], k, r, n = 1000;
	struct tw w;
	head(S_SP_H_TRAP);
	for (r = 0; r < REPS; r++) {
		tof();
		Forbid();
		for (k = 0; k < 7; k++) {
			u32 v = k == 5 ? ddrb : k == 2 || k == 6 ? afwm >> 16 : afwm;
			tw_start(&w);
			wloop(n, (int)k, v, cpt);
			t[k][r] = tw_clk(&w);
		}
		R32(0xDFF044) = afwm; R32(0xDFF048) = cpt;
		Permit();
		for (k = 1; k < 7; k++) t[k][r] = t[k][r] > t[0][r] ? t[k][r] - t[0][r] : 0;      /* above the RAM loop of the same pass */
	}
	for (k = 1; k < 7; k++) val(item[k], c2ns(median(t[k], REPS), n * per[k]), S_SPU_NS_W);
}

/* ---- input events ---- */
static u32 in_io[12], in_port;
static u8 iev[24];
static u32 ppix[2];                                  /* struct IEPointerPixel: screen, x << 16 | y */
static int in_open(void)
{
	in_port = CreateMsgPort();
	if (!in_port) return 0;
	mset(in_io, 0, 48);
	((u8 *)in_io)[8] = 5; *(u32 *)((u8 *)in_io + 14) = in_port; *(u16 *)((u8 *)in_io + 18) = 48;
	if (OpenDevice(T(S_DEV_INPUT), 0, (u32)in_io, 0)) { DeleteMsgPort(in_port); in_port = 0; return 0; }
	return 1;
}
static void in_close(void) { if (in_port) { CloseDevice((u32)in_io); DeleteMsgPort(in_port); in_port = 0; } }
static void in_fill(u32 *io, u8 *ev, u8 cls, u8 sub, u16 code, u16 qual, u32 xy)
{
	mset(ev, 0, 22);
	ev[4] = cls; ev[5] = sub; *(u16 *)(ev + 6) = code; *(u16 *)(ev + 8) = qual; *(u32 *)(ev + 10) = xy;
	if (TimerBase) lc(TimerBase, -66, (u32[9]){ [RA0] = (u32)(ev + 14) });      /* GetSysTime */
	*(u16 *)((u8 *)io + 28) = 11; *(u32 *)((u8 *)io + 36) = 22; *(u32 *)((u8 *)io + 40) = (u32)ev;
}
static void in_send(u8 cls, u8 sub, u16 code, u16 qual, u32 xy)
{
	in_fill(in_io, iev, cls, sub, code, qual, xy);
	DoIO((u32)in_io);
}
/* A double click as four button events queued at once (SendIO), each in a request of its own: the caller is not
 * held until input.device answers, which it does only after Intuition has let its handler through. */
static u32 dc_io[4][12];
static u8 dc_ev[4][24];
static void dclick_send(void)
{
	u32 j;
	for (j = 0; j < 4; j++) {
		int down = !(j & 1);
		mcpy(dc_io[j], in_io, 48);
		in_fill(dc_io[j], dc_ev[j], 2, 0, down ? 0x68 : 0xE8, (u16)(0x8000 | (down ? 0x4000 : 0)), 0);
		SendIO((u32)dc_io[j]);
	}
}
static void dclick_wait(void) { u32 j; for (j = 0; j < 4; j++) WaitIO((u32)dc_io[j]); }
static void ptr_at(u32 scr, int x, int y) { ppix[0] = scr; ppix[1] = ((u32)(u16)x << 16) | (u16)y; in_send(0x13, 1, 0xFF, 0, (u32)ppix); }
static void ptr_rel(int dx, int dy, int btn) { in_send(2, 0, 0xFF, (u16)(0x8000 | (btn ? 0x4000 : 0)), ((u32)(u16)dx << 16) | (u16)dy); }
static void button(int down) { in_send(2, 0, down ? 0x68 : 0xE8, (u16)(0x8000 | (down ? 0x4000 : 0)), 0); }

/* ---- renderer ---- */
struct rc { u32 clk, n, rows, cop, bclk, brows; };
static u32 a_clk, a_rend, a_rows, a_cop, a_bclk, a_brows;
static void rc_get(struct rc *c)
{
	c->clk = R32(a_clk); c->n = R32(a_rend); c->rows = R32(a_rows);
	c->cop = a_cop ? R32(a_cop) : 0; c->bclk = a_bclk ? R32(a_bclk) : 0; c->brows = a_brows ? R32(a_brows) : 0;
}
/* sum of a Mac row's longs */
static u32 fb_sum(u32 a, u32 n) { u32 s = 0; for (n >>= 2; n--; a += 4) s += R32(a); return s; }
/* A change drawn by the CPU, no blitter: 64 lines of plane 0 written at once (8 bytes each, in the middle of the
 * line) on a screen of colour 0, with colours 0 and 1 apart; the frames until every Mac row under those lines
 * shows it (RTGINFO[1] framebuffer, [2] bytes per row, [4] height). The rolling band of the renderer draws every
 * 64th line each frame (cart/vecs.c), so 64 frames; a change the renderer sees at once, 1. The rows of a line
 * from the display's bitplane lines (diag.h D_FIRSTP, D_LASTP: the screen from its first line), two rows less
 * at each end of the 64 lines. 0 = not seen within 160 frames. */
#define LAT_N 128
static u32 cpu_shown(u32 scr, u32 rp, u32 h)
{
	static u32 base[LAT_N];
	u32 bm = R32(rp + 4), bpr = R16(bm), pl = R32(bm + 8), fb = RTGINFO[1], fbrow = RTGINFO[2], fbh = RTGINFO[4];
	s32 fp = (s32)dx_get(D_FIRSTP, 0), lp = (s32)dx_get(D_LASTP, 0);
	u32 l0, r0, r1, i, f, n;
	if (!bm || !pl || !fb || !fbrow || !fbh || fp < 0 || lp < fp || h < 64) return 0;
	GFX(-288, [XA0] = scr + 44, [XD0] = 0, [XD1] = 0, [XD2] = 0, [XD3] = 0);           /* SetRGB4 */
	GFX(-288, [XA0] = scr + 44, [XD0] = 1, [XD1] = 15, [XD2] = 15, [XD3] = 15);
	GFX(-234, [XA1] = rp, [XD0] = 0);                                                   /* SetRast */
	for (i = 0; i < 4; i++) GFX(-270);
	l0 = (h - 64) / 2;
	r0 = l0 * fbh / (u32)(lp - fp + 1) + 2; r1 = (l0 + 64) * fbh / (u32)(lp - fp + 1) - 2;
	if (r1 <= r0 || r1 - r0 > LAT_N || r1 > fbh) return 0;
	for (i = r0; i < r1; i++) base[i - r0] = fb_sum(fb + i * fbrow, fbrow);
	for (i = 0; i < 64; i++) {
		volatile u32 *q = (volatile u32 *)(pl + (l0 + i) * bpr + (bpr / 2 - 4));
		q[0] = 0xFFFFFFFFu; q[1] = 0xFFFFFFFFu;
	}
	for (f = 1; f <= 160; f++) {
		GFX(-270);
		for (i = r0, n = 0; i < r1; i++) if (fb_sum(fb + i * fbrow, fbrow) != base[i - r0]) n++;
		if (n == r1 - r0) return f;
	}
	return 0;
}
static void sp_render(void)
{
	static const u32 id[8] = { 0x00000000, 0x00008000, 0x00008004, 0x00008020, 0x00000000, 0x00000800, 0x00008800, 0x00000080 };
	static const u8 depth[8] = { 5, 4, 4, 2, 8, 6, 8, 6 };
	static const u16 name[8] = { S_SPM_LORES, S_SPM_HIRES, S_SPM_LACE, S_SPM_SHRES, S_SPM_AGA8, S_SPM_HAM6, S_SPM_HAM8, S_SPM_EHB };
	static const u16 kind[4] = { S_SPK_STILL, S_SPK_MOVED, S_SPK_DRAWN, S_SPK_POINTER };
	u32 m, k, i;
	head(S_SP_H_RND);
	a_clk = dx_addr(D_RND_CLK); a_rend = dx_addr(D_RENDERS); a_rows = dx_addr(D_RND_ROWS);
	a_cop = dx_addr(D_RND_COPCLK); a_bclk = dx_addr(D_RND_BANDCLK); a_brows = dx_addr(D_RND_BANDROWS);
	if (!a_clk || !a_rend || !a_rows || !GfxBase || !IntBase) { notdone(S_NOT_MEASURED, S_SP_H_RND, T(S_R_NODIAG)); return; }
	for (m = 0; m < 8 && !brk(); m++) {
		u32 tags[13] = { SA_DISPLAYID, id[m], SA_DEPTH, depth[m], SA_QUIET, 1, SA_SHOWTITLE, 0, SA_TYPE, CUSTOMSCREEN, 0, 0, 0 };
		u32 scr, rp, w, h, np = 1u << depth[m], sw;
		if (GFX(-798, [XD0] = id[m])) { notdone(S_NOT_MEASURED, S_FMT_S, T(S_SP_R_NOMODE), T(name[m])); continue; }   /* ModeNotAvailable */
		scr = INTU(-612, [XA0] = 0, [XA1] = (u32)tags);
		if (!scr) { notdone(S_NOT_OPENED, S_FMT_S, T(S_SP_R_NOSCREEN), T(name[m])); continue; }
		rp = scr + 84; w = R16(scr + 12); h = R16(scr + 14);
		sw = w / 64; if (!sw) sw = 1;
		for (i = 0; i < 64; i++) {
			GFX(-342, [XA1] = rp, [XD0] = (i * 7 + 1) & (np - 1));
			GFX(-306, [XA1] = rp, [XD0] = i * sw, [XD1] = 0, [XD2] = i * sw + sw - 1, [XD3] = h - 1);
		}
		for (i = 0; i < 10; i++) GFX(-270);
		{
		u32 unch = 0, row = 0, have_row = 0, fullf = 0, fv[3], nf = 0, cv[3], bv[3], brv[3];
		for (k = 0; k < 4; k++) {
			/* the unchanged and the moved frames in three groups each, the median group as the value: a
			 * frame that takes other work (a nested interrupt's, a full redraw) stays in one group */
			u32 groups = k < 2 ? 3 : 1, per = (k ? 24u : 12u) / groups, g, gv[3], ng = 0, n = 0, rows = 0;
			for (g = 0; g < groups; g++) {
				struct rc a, b;
				u32 gn, gclk;
				rc_get(&a);
				for (i = g * per; i < (g + 1) * per; i++) {
					if (k == 1) INTU(-162, [XA0] = scr, [XD0] = 0, [XD1] = i < 12 ? 1 : (u32)-1);    /* MoveScreen: a new position each frame */
					if (k == 2) {
						u32 x = (i * 16) % (w - 64);
						GFX(-342, [XA1] = rp, [XD0] = i & (np - 1));
						GFX(-306, [XA1] = rp, [XD0] = x, [XD1] = 40, [XD2] = x + 63, [XD3] = 103);
					}
					if (k == 3 && in_port) ptr_rel((i & 1) ? -8 : 8, (i & 2) ? 4 : -4, 0);
					GFX(-270);
				}
				rc_get(&b);
				gn = b.n - a.n; gclk = b.clk - a.clk;
				n += gn; rows += b.rows - a.rows;
				/* the unchanged frame's parts: the copper run and the signatures, the rolling band (its time
				 * and its rows; rounded) */
				if (!k && gn) { cv[ng] = (b.cop - a.cop) / gn; bv[ng] = (b.bclk - a.bclk) / gn; brv[ng] = (b.brows - a.brows + gn / 2) / gn; }
				if (!k && gn) gv[ng++] = gclk / gn;
				/* the cost per row, above an unchanged frame's, from the moved frames: each move redraws
				 * the whole screen once. Drawn and pointer frames add the blitter's dirty ranges and the
				 * sprite lines, whose share varies with where a frame falls against the drawing. */
				if (k == 1 && b.rows != a.rows) gv[ng++] = c2ns(gclk > gn * unch ? gclk - gn * unch : 0, b.rows - a.rows);
				/* a moved frame is a full redraw, what a program that draws each frame into a buffer
				 * it then shows (chunky-to-planar games) costs the renderer per frame */
				if (k == 1 && gn) fv[nf++] = gclk / gn;
			}
			if (!n) { notdone(S_NOT_MEASURED, S_FMT_S, T(S_SP_R_NORENDER), T(name[m])); break; }
			if (!k) {
				unch = median(gv, ng); P(S_SP_RND, T(name[m]), T(kind[k]), c2us(unch), T(S_SPU_US_R));
				if (a_cop && a_bclk && a_brows) {
					P(S_SP_RND, T(name[m]), T(S_SPK_COPPER), c2us(median(cv, ng)), T(S_SPU_US_R));
					P(S_SP_RND, T(name[m]), T(S_SPK_BAND), c2us(median(bv, ng)), T(S_SPU_US_R));
					P(S_SP_RND, T(name[m]), T(S_SPK_BANDROWS), median(brv, ng), T(S_SPU_ROWS_R));
				}
			}
			else if (k == 1 && ng) { row = median(gv, ng); have_row = 1; }
			if (k == 1 && nf) fullf = median(fv, nf);
			P(S_SP_RNDROWS, T(name[m]), T(kind[k]), rows, n);
		}
		if (have_row) P(S_SP_RND, T(name[m]), T(S_SPK_ROW), row, T(S_SPU_NS_ROW));
		if (fullf) P(S_SP_RND, T(name[m]), T(S_SPK_FULL), c2us(fullf), T(S_SPU_US_R));
		if (!m) {
			u32 f = cpu_shown(scr, rp, h);
			if (f) P(S_SP_RND, T(name[m]), T(S_SPK_CPU), f, T(S_SPU_FRAMES));
			else notdone(S_NOT_MEASURED, S_FMT_S, T(S_R_TIMEOUT), T(S_SPK_CPU));
		}
		}
		INTU(-66, [XA0] = scr);
	}
}

/* ---- Mac.card ---- */
static const char txt[] = "The quick brown fox jumps over the lazy dog 0123456789 ABCDEFGHIJ";
static u32 rp, op_w, op_h, op_bm;
static void op_fill(u32 i) { GFX(-342, [XA1] = rp, [XD0] = i & 255); GFX(-306, [XA1] = rp, [XD0] = 0, [XD1] = 0, [XD2] = 255, [XD3] = 255); }
static void op_copy(u32 i) { GFX(-552, [XA0] = rp, [XD0] = 0, [XD1] = 0, [XA1] = rp, [XD2] = 256 + (i & 1) * 8, [XD3] = 8, [XD4] = 256, [XD5] = 256, [XD6] = 0xC0); }
static void op_scroll(u32 i) { (void)i; GFX(-396, [XA1] = rp, [XD0] = 0, [XD1] = 8, [XD2] = 0, [XD3] = 0, [XD4] = op_w - 1, [XD5] = op_h - 1); }
static void op_planar(u32 i) { GFX(-606, [XA0] = op_bm, [XD0] = 0, [XD1] = 0, [XA1] = rp, [XD2] = (i & 1) * 16, [XD3] = 0, [XD4] = 256, [XD5] = 256, [XD6] = 0xC0); }
static void op_text(u32 i) { GFX(-240, [XA1] = rp, [XD0] = 8, [XD1] = 20 + (i & 15) * 10); GFX(-60, [XA1] = rp, [XA0] = (u32)txt, [XD0] = 64); }
static void op_pixel(u32 i) { GFX(-324, [XA1] = rp, [XD0] = i & 511, [XD1] = 300 + ((i >> 9) & 7)); }
/* ns per operation: the median of REPS windows of the given number of frames, each window from half a frame after
 * a vertical blank, so that it holds the interrupt work of that many frames (a window that starts at the vertical
 * blank has one at each end). The window ends with the first group of batch operations past its length; the clock
 * is read once a group (read after each pixel, it added 16 % to the pixel value under qemu). */
static u32 rtg_ops(void (*op)(u32), u32 frames, u32 batch)
{
	u32 g, i = 0, k, n, c, v[REPS];
	struct tw t;
	for (g = 0; g < REPS; g++) {
		tof(); tw_start(&t);
		while (tw_clk(&t) < FRAME / 2) ;
		tw_start(&t);
		for (n = 0, c = 0; c < frames * FRAME; n += batch, c = tw_clk(&t)) for (k = 0; k < batch; k++) op(i++);
		v[g] = c2ns(c, n);
	}
	return median(v, REPS);
}
static void sp_rtg(void)
{
	u32 wb, mid, scr, i;
	head(S_SP_H_RTG);
	if (RTGINFO[0] != 0x52544749u)                 /* RTG_MAGIC (p96/card.h) */ { notdone(S_NOT_MEASURED, S_SP_H_RTG, T(S_SP_R_NORTG)); return; }
	wb = INTU(-510, [XA0] = 0);
	if (!wb) { notdone(S_NOT_MEASURED, S_SP_H_RTG, T(S_SP_R_NOSCREEN)); return; }
	mid = GFX(-792, [XA0] = wb + 44);
	INTU(-516, [XA0] = 0, [XA1] = wb);
	{
		u32 tags[11] = { SA_DISPLAYID, mid, SA_DEPTH, 8, SA_QUIET, 1, SA_SHOWTITLE, 0, 0, 0, 0 };
		scr = INTU(-612, [XA0] = 0, [XA1] = (u32)tags);
	}
	if (!scr) { notdone(S_NOT_OPENED, S_SP_H_RTG, T(S_SP_R_NOSCREEN)); return; }
	rp = scr + 84; op_w = R16(scr + 12); op_h = R16(scr + 14);
	for (i = 0; i < 10; i++) GFX(-270);
	/* each operation over whole frames (rtg_ops) */
	val(S_SPI_R_FILL, rtg_ops(op_fill, 1, 1) / 1000, S_SPU_US_OP);
	val(S_SPI_R_COPY, rtg_ops(op_copy, 1, 1) / 1000, S_SPU_US_OP);
	val(S_SPI_R_SCROLL, rtg_ops(op_scroll, 2, 1) / 1000, S_SPU_US_OP);
	op_bm = GFX(-918, [XD0] = 256, [XD1] = 256, [XD2] = 8, [XD3] = 1, [XA0] = 0);      /* AllocBitMap, BMF_CLEAR */
	if (op_bm) {
		val(S_SPI_R_PLANAR, rtg_ops(op_planar, 6, 1) / 1000, S_SPU_US_OP);
		GFX(-228);                                   /* WaitBlit */
		GFX(-924, [XA0] = op_bm);
	}
	GFX(-342, [XA1] = rp, [XD0] = 1);
	val(S_SPI_R_TEXT, rtg_ops(op_text, 1, 1) / 1000, S_SPU_US_OP);
	val(S_SPI_R_PIXEL, rtg_ops(op_pixel, 1, 64), S_SPU_NS_OP);
	INTU(-66, [XA0] = scr);
}

/* ---- SCSI ---- */
static void sp_scsi(void)
{
	u32 io[12], buf, i, n, v[32];
	s32 e;
	struct tw t;
	head(S_SP_H_SCSI);
	if (!O.has_unit) { notdone(S_NOT_MEASURED, S_SP_H_SCSI, T(S_SP_R_NOUNIT)); return; }
	buf = AllocMem(65536, MEMF_PUBLIC);
	if (!buf) { notdone(S_NOT_MEASURED, S_SP_H_SCSI, T(S_R_NOMEM)); return; }
	if (!scsi_open(O.unit, (u32)io, &e)) { notdone(S_NOT_OPENED, S_SP_H_SCSI, ioerr_text(e)); FreeMem(buf, 65536); return; }
	for (n = 0; n < 2; n++) {                       /* reads, then writes of what was read */
		if (n && !O.write) break;
		/* 32 commands timed one by one, the median command as the value: a command that a frame's interrupt
		 * work falls into is one of the 32 */
		e = 0; tof();
		for (i = 0; i < 32 && !e; i++) {
			*(u16 *)((u8 *)io + 28) = (u16)(n ? 3 : 2); *(u32 *)((u8 *)io + 36) = 65536;
			*(u32 *)((u8 *)io + 40) = buf; *(u32 *)((u8 *)io + 44) = i * 65536;
			tw_start(&t);
			e = DoIO((u32)io);
			v[i] = tw_clk(&t);
		}
		if (e) notdone(n ? S_NOT_WRITTEN : S_NOT_READ, n ? S_SPI_S_WR : S_SPI_S_RD, ioerr_text(e));
		else val(n ? S_SPI_S_WR : S_SPI_S_RD, (u32)(((u64)64 * VIA_HZ) / (median(v, 32) | 1)), S_SPU_KBS);
	}
	/* 512-byte reads in 8 groups of 32 commands (a command takes about 56 VIA clocks, too few to time alone),
	 * the median group as the value */
	e = 0; tof();
	for (n = 0; n < 8 && !e; n++) {
		tw_start(&t);
		for (i = n * 32; i < (n + 1) * 32 && !e; i++) {
			*(u16 *)((u8 *)io + 28) = 2; *(u32 *)((u8 *)io + 36) = 512;
			*(u32 *)((u8 *)io + 40) = buf; *(u32 *)((u8 *)io + 44) = i * 512;
			e = DoIO((u32)io);
		}
		v[n] = tw_clk(&t);
	}
	if (e) notdone(S_NOT_READ, S_SPI_S_SMALL, ioerr_text(e));
	else val(S_SPI_S_SMALL, (u32)(((u64)32 * VIA_HZ) / (median(v, 8) | 1)), S_SPU_CPS);
	CloseDevice((u32)io);
	FreeMem(buf, 65536);
}

/* ---- Paula ---- */
static void sp_paula(void)
{
	static const u16 lname[4] = { S_SPL_DIS, S_SPL_MIN, S_SPL_STD, S_SPL_MAX };
	u32 lv = dx_addr(D_PAULA_LEVEL), sm = dx_addr(D_SAMPLES), smp, i, c, idle, n, s0;
	u8 keep;
	head(S_SP_H_PAULA);
	if (!lv || !sm) { notdone(S_NOT_MEASURED, S_SP_H_PAULA, T(S_R_NODIAG)); return; }
	smp = AllocMem(1024, MEMF_CHIP);
	if (!smp) { notdone(S_NOT_MEASURED, S_SP_H_PAULA, T(S_R_NOMEM)); return; }
	for (i = 0; i < 1024; i++) ((u8 *)smp)[i] = (u8)((i & 63) < 32 ? (i & 31) * 6 : 192 - (i & 31) * 6) - 96;
	keep = R8(lv);
	Forbid();
	for (c = 0; c < 4; c++) {
		u32 a = 0xDFF0A0 + 16 * c;
		R32(a) = smp; R16(a + 4) = 512; R16(a + 6) = 254; R16(a + 8) = 64;
	}
	for (i = 0; i < 4; i++) {
		u32 v[REPS], k;
		R8(lv) = (u8)i;
		for (k = 0; k < REPS; k++) {
			/* the loop's count without sound just before each window with it: other interrupt work
			 * (a redraw, the Mac.card shadow copy) changes over the set */
			tof();
			idle = spin(20 * FRAME);
			R16(0xDFF096) = 0x820F;
			spin(SPAN / 2);
			s0 = R32(sm);
			n = spin(20 * FRAME);
			s0 = R32(sm) - s0;
			R16(0xDFF096) = 0x000F;
			spin(SPAN / 4);
			/* the CPU time the loop lost, per output sample the mixer made meanwhile (the sound
			 * chip takes samples at its own pace, which the time base need not share) */
			v[k] = idle > n && s0 ? c2ns((u32)(((u64)20 * FRAME * (idle - n)) / idle), s0) : 0;
		}
		val2(S_SPI_PAULA, lname[i], median(v, REPS), S_SPU_NS_SMP);
	}
	for (c = 0; c < 4; c++) R16(0xDFF0A8 + 16 * c) = 0;
	R8(lv) = keep;
	Permit();
	FreeMem(smp, 1024);
}

/* ---- Workbench ---- */
static u32 wb_task;
/* Busy time: this task polls the clock at a priority below the Workbench's, so it runs only while no task above
 * it is ready. A step of GAP clocks or more between two polls is time that an interrupt's work or another task
 * took (the VIA1 tick alone takes about 15 clocks, "Tick cost"); shorter steps are idle time. A step of WORK
 * clocks (1 ms) or more belongs to the operation measured; the vertical blank's servers and the tasks they wake
 * on an idle Workbench stay below it. The operation ends at the last such step before a span without one; its
 * busy time is the time up to there less the idle time.
 * Idle time is left out because Intuition waits for the vertical blank inside the operations: SetWindowPointerA
 * (Kickstart 40.063 intuition.library LVO -816, ROM $FCF90E) calls graphics.library WaitTOF at $FE120A before
 * it frees the previous pointer, which Workbench reaches once per drawer opening. The wait lasts up to one frame
 * (312 lines, 20 ms) by where in the frame the operation started. */
#define GAP 60u
#define WORK 783u
struct bz { struct tw w; u32 last, idle, end, busy; };
static void bz_start(struct bz *b) { tw_start(&b->w); b->last = b->idle = b->end = b->busy = 0; }
static u32 bz_poll(struct bz *b)                     /* VIA clocks since bz_start */
{
	u32 now = tw_clk(&b->w), d = now - b->last;
	b->last = now;
	if (d < GAP) b->idle += d;
	else if (d >= WORK) { b->end = now; b->busy = now - b->idle; }
	return now;
}
/* the extension's count of trapped custom-register writes (diag.h D_WFAULTS), and n of them per second */
static volatile u32 *wf_p;
static u32 per_s(u32 n, u32 clk) { return clk ? (u32)(((u64)n * VIA_HZ + clk / 2) / clk) : 0; }
/* polls until span clocks have passed without a step of WORK clocks; the busy time up to the last one (1 when
 * there was none); 0 after max clocks */
static u32 bz_quiet(struct bz *b, u32 span, u32 max)
{
	for (;;) {
		u32 now = bz_poll(b);
		if (now - b->end >= span) return b->busy ? b->busy : 1;
		if (now > max) return 0;
	}
}
static int calm(u32 span, u32 max) { struct bz b; bz_start(&b); return bz_quiet(&b, span, max) != 0; }
static u32 nwins(u32 scr) { u32 k = 0, x; Forbid(); for (x = R32(scr + 4); x; x = R32(x)) k++; Permit(); return k; }
static u32 newest(u32 scr, const u32 *old, u32 nold)
{
	u32 x, i, r = 0;
	Forbid();
	for (x = R32(scr + 4); x && !r; x = R32(x)) { for (i = 0; i < nold && old[i] != x; i++) ; if (i == nold) r = x; }
	Permit();
	return r;
}
static void sp_wb(void)
{
	u32 scr, win, t, old[32], k, me = FindTask(0), pri, v[REPS], tr[REPS], nv, dn = 0, dclk = 0, c0 = 0;
	struct bz b;
	head(S_SP_H_WB);
	wf_p = (volatile u32 *)dx_addr(D_WFAULTS);
	if (!wb_task || !in_port || !IntBase) { notdone(S_NOT_MEASURED, S_SP_H_WB, T(S_SP_R_NOWB)); return; }
	scr = INTU(-510, [XA0] = 0);
	if (!scr) { notdone(S_NOT_MEASURED, S_SP_H_WB, T(S_SP_R_NOSCREEN)); return; }
	pri = (u32)(s32)(s8)R8(me + 9);
	EXEC(-300, [RA1] = me, [RD0] = (u32)-5);           /* SetTaskPri */
	{
		u32 tags[19] = { WA_(1), 320, WA_(2), 240, WA_(3), 200, WA_(4), 100, WA_(0x0B), (u32)T(S_SET_SPEED),
		                 WA_(0x1F), 1, WA_(0x20), 1, WA_(0x16), scr, 0, 0, 0 };
		win = INTU(-606, [XA0] = 0, [XA1] = (u32)tags);
	}
	if (win) {
		/* REPS drags of 32 steps from the same place (MoveWindow -168 puts the window back) */
		u32 x0 = R16(win + 4), y0 = R16(win + 6);
		calm(SPAN, 20 * VIA_HZ);
		if (wf_p) {
			/* trapped writes of the idle Workbench: REPS half seconds (Delay 25) */
			struct tw w;
			for (nv = 0; nv < REPS; nv++) {
				u32 c0;
				tof();
				c0 = *wf_p; tw_start(&w);
				Delay(25);
				tr[nv] = per_s(*wf_p - c0, tw_clk(&w));
			}
			val(S_SPI_TW_IDLE, median(tr, REPS), S_SPU_WRITES);
		}
		for (nv = 0; nv < REPS; nv++) {
			ptr_at(scr, (int)x0 + 60, (int)y0 + 4);
			calm(SPAN, 5 * VIA_HZ);
			tof();
			if (wf_p) c0 = *wf_p;
			bz_start(&b);
			button(1);
			for (k = 0; k < 32; k++) ptr_rel(3, 2, 1);
			button(0);
			while (R16(win + 4) == x0 && bz_poll(&b) < 10 * VIA_HZ) ;
			t = R16(win + 4) != x0 ? bz_quiet(&b, SPAN, 20 * VIA_HZ) : 0;
			if (!t) break;
			v[nv] = t;
			/* the drags' trapped writes over their whole windows (to the end of the quiet span), all REPS
			 * together: a drag on a Mac.card screen takes about one frame, so its own window would hold the
			 * frame's interrupt writes or not by where it falls */
			if (wf_p) { dn += *wf_p - c0; dclk += tw_clk(&b.w); }
			INTU(-168, [XA0] = win, [XD0] = x0 - R16(win + 4), [XD1] = y0 - R16(win + 6));
			bz_start(&b);
			while ((R16(win + 4) != x0 || R16(win + 6) != y0) && bz_poll(&b) < 10 * VIA_HZ) ;
			if (R16(win + 4) != x0 || R16(win + 6) != y0 || !bz_quiet(&b, SPAN, 20 * VIA_HZ)) { nv = 0; break; }
		}
		if (nv < REPS) notdone(S_NOT_MEASURED, S_SPI_WB_DRAG, T(S_R_TIMEOUT));
		else {
			val(S_SPI_WB_DRAG, c2us(median(v, REPS)) / 32, S_SPU_US_STEP);
			if (wf_p) val(S_SPI_TW_DRAG, per_s(dn, dclk), S_SPU_WRITES);
		}
		INTU(-72, [XA0] = win);
	}
	{
		/* the pointer (rtg.library's soft sprite on a board screen): REPS times 64 moves of 3, 2 pixels from a
		 * quarter of the screen's width and height on, over the backdrop, no button */
		for (nv = 0; nv < REPS; nv++) {
			ptr_at(scr, (int)R16(scr + 12) / 4, (int)R16(scr + 14) / 4);
			calm(SPAN, 5 * VIA_HZ);
			tof();
			bz_start(&b);
			for (k = 0; k < 64; k++) ptr_rel(3, 2, 0);
			if (!(t = bz_quiet(&b, SPAN, 20 * VIA_HZ))) break;
			v[nv] = t;
		}
		if (nv < REPS) notdone(S_NOT_MEASURED, S_SPI_WB_PTR, T(S_R_TIMEOUT));
		else val(S_SPI_WB_PTR, c2us(median(v, REPS)) / 64, S_SPU_US_MOVE);
	}
	if (!O.icon_set) notdone(S_NOT_MEASURED, S_SPI_WB_OPEN1, T(S_SP_R_NOICON));
	else {
		/* the first opening alone (the icons' blocks not yet in the file system's buffers), then REPS more */
		for (k = 0, nv = 0; k < 1 + REPS; k++) {
			u32 nold = 0, x, d;
			Forbid(); for (x = R32(scr + 4); x && nold < 32; x = R32(x)) old[nold++] = x; Permit();
			calm(SPAN, 20 * VIA_HZ);
			ptr_at(scr, (int)O.icon_x, (int)O.icon_y);
			calm(SPAN, 5 * VIA_HZ);
			tof();
			bz_start(&b);
			dclick_send();
			while (!(d = newest(scr, old, nold)) && bz_poll(&b) < 20 * VIA_HZ) ;
			t = d ? bz_quiet(&b, SPAN, 60 * VIA_HZ) : 0;
			dclick_wait();
			if (!d || !t) { notdone(S_NOT_MEASURED, k ? S_SPI_WB_OPEN2 : S_SPI_WB_OPEN1, T(S_R_TIMEOUT)); break; }
			if (!k) val(S_SPI_WB_OPEN1, c2us(t), S_SPU_US);
			else v[nv++] = t;
			ptr_at(scr, (int)R16(d + 4) + 6, (int)R16(d + 6) + 4);           /* close gadget, top left */
			button(1); button(0);
			bz_start(&b);
			while (nwins(scr) != nold && bz_poll(&b) < 20 * VIA_HZ) ;
			if (nwins(scr) != nold || !bz_quiet(&b, SPAN, 20 * VIA_HZ)) { notdone(S_NOT_MEASURED, S_SPI_WB_OPEN2, T(S_R_TIMEOUT)); break; }
		}
		if (nv == REPS) val(S_SPI_WB_OPEN2, c2us(median(v, REPS)), S_SPU_US);
	}
	EXEC(-300, [RA1] = me, [RD0] = pri);
	INTU(-516, [XA0] = 0, [XA1] = scr);
}

/* ---- VBR 0 ---- */
static u32 vres[3];
static u32 vbr0_run(u32 n)
{
	static volatile u8 rb;
	u32 vbr, i, k;
	u16 v;
	struct clk c;
	__asm__ volatile("movec %%vbr,%0" : "=d"(vbr));
	__asm__ volatile("moveq #0,%%d0\n\tmovec %%d0,%%vbr" ::: "d0", "memory");
	__asm__ volatile("move.w #0x2000,%%sr" ::: "memory");
	for (k = 0; k < 2; k++) { v = R16(0xDFF006); for (i = 0; i < 4000000 && R16(0xDFF006) == v; i++) ; }
	for (k = 0; k < 3; k++) {
		clk_start(&c);
		for (i = 0; i < n; i++) {
			if (k == 0) (void)rb; else if (k == 1) (void)R8(0xBFE001); else (void)R16(0xDFF006);
			if ((i & 31) == 31) clk_poll(&c);
		}
		vres[k] = clk_poll(&c);
	}
	__asm__ volatile("move.w #0x2700,%%sr" ::: "memory");
	__asm__ volatile("movec %0,%%vbr" :: "d"(vbr) : "memory");
	return 0;
}
static void sp_vbr0(void)
{
	u16 keep = sv_set;
	u32 n = 1000, r, cia[REPS], cus[REPS];
	head(S_SP_H_VBR0);
	for (r = 0; r < REPS; r++) {
		tof();
		Forbid();
		sv_set = 0x2700; sv(vbr0_run, n); sv_set = keep;
		Permit();
		cia[r] = vres[1] > vres[0] ? vres[1] - vres[0] : 0;
		cus[r] = vres[2] > vres[0] ? vres[2] - vres[0] : 0;
	}
	val(S_SPI_V_CIA, c2ns(median(cia, REPS), n), S_SPU_NS_R);
	val(S_SPI_V_CUS, c2ns(median(cus, REPS), n), S_SPU_NS_R);
}

static void mark(int id) { if (RTGINFO[8]) ((void (*)(const char *))RTGINFO[8])(T(id)); }
static int part(int id)         /* the part is to be run (no part named: all); its name on the console */
{
	char b[64];
	if (O.speed_parts && !(O.speed_parts & (1u << (id - S_SP_H_TICK)))) return 0;
	sfmt(b, sizeof b, S_SP_CON_PART, T(id));
	if (RTGINFO[8]) ((void (*)(const char *))RTGINFO[8])(b);
	return !brk();
}

void set_speed(void)
{
	u32 k;
	mark(S_SP_CON_START);
	P(S_SP_TITLE);
	tick_p = (volatile u32 *)dx_addr(D_TICKS);
	if (!tick_p) { notdone(S_NOT_RUN, S_SET_SPEED, T(S_R_NODIAG)); mark(S_SP_CON_DONE); return; }
	/* Before the first measurement, so that no other task's disk work falls into one:
	 * - the Workbench up: its start would otherwise run through the measurements;
	 * - the process "Boot log" of a development build ended: it rewrites S:Boot.log every 2 s while the console
	 *   text grows, until 10 s after the Workbench exists (cart/bootlog.c bootlog_proc; at most 180 s);
	 * - the file system's changed blocks written: ACTION_FLUSH (dos/dosextens.h: 27) to the handler of SYS:
	 *   (dos.library DeviceProc -174, DoPkt -240);
	 * - half a second without work of another task (bz_quiet), this task below the Workbench's priority. */
	for (k = 0; k < 60 && !(wb_task = FindTask((u32)T(S_SP_WBTASK))); k++) Delay(50);
	for (k = 0; k < 200 && FindTask((u32)T(S_SP_BLOGTASK)); k++) Delay(50);
	k = DOS(-174, [RD1] = (u32)T(S_SP_SYS));
	if (k) lcx(DOSBase, -240, (u32[14]){ [XD1] = k, [XD2] = 27 });
	{
		u32 me = FindTask(0), pri = (u32)(s32)(s8)R8(me + 9);
		EXEC(-300, [RA1] = me, [RD0] = (u32)-5);       /* SetTaskPri */
		calm(10 * SPAN, 30 * VIA_HZ);
		EXEC(-300, [RA1] = me, [RD0] = pri);
	}
	in_open();
	if (part(S_SP_H_TICK)) sp_tick();
	if (part(S_SP_H_TRAP)) sp_writes();
	if (part(S_SP_H_RND)) sp_render();
	if (part(S_SP_H_RTG)) sp_rtg();
	if (part(S_SP_H_SCSI)) sp_scsi();
	if (part(S_SP_H_PAULA)) sp_paula();
	if (part(S_SP_H_WB)) sp_wb();
	if (part(S_SP_H_VBR0)) sp_vbr0();
	in_close();
	trap_sites();                                    /* the sites of the writes trapped since the start (cart.c) */
	mark(S_SP_CON_DONE);
}
