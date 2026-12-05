/* Hardware probe: SPEED set. Costs of the Kickstart extension's chip set emulation and of the Mac
 * drivers, timed on VIA1 timer 2 (783360 Hz) and, for spans past its 83 ms wrap, the extension's
 * tick count (diag.h D_TICKS, 783360 / 200 = 3916.8 Hz). Each value is one line
 * "<item>: <value> <unit>" (tests/run.py test speed compares them with tests/ref/speed.txt;
 * docs/diagnostics.md "Speed set").
 * - Tick: passes of a counting loop at IPL 7 (no interrupt), under Disable() (the VIA1 tick only)
 *   and under Forbid() (every interrupt); the share lost, and per tick.
 * - Trapped writes: loops of custom-register and CIA writes against the same loop writing RAM.
 * - Renderer: a screen per display mode, 12 frames unchanged, then 24 frames of each of three kinds
 *   (moved down by one line each frame, then back up; a 64 x 64 rectangle drawn each frame; the pointer moved each
 *   frame); from the extension's render counters (diag.h D_RND_CLK, D_RENDERS, D_RND_ROWS) the cost
 *   of an unchanged frame, and of a redrawn row above it.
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
 *   drawer is opened. The time runs until the Workbench and input.device tasks wait for 50 ms.
 * - VBR 0: CIA-A PRA and VHPOSR reads with the CPU on the vector table at 0, where the extension
 *   traps reads of those pages (docs/cartridge.md "WHDLoad"); last, as the Amiga vector table stays
 *   page 0 afterwards.
 * Structure offsets (3.1 includes intuition/screens.h, intuition.h, exec/tasks.h): Screen FirstWindow
 * +4, Width +12, Height +14, ViewPort +44, RastPort +84; Window NextWindow +0, LeftEdge +4, TopEdge +6;
 * Task tc_State +15 (TS_WAIT 4). Tags: SA_Dummy and WA_Dummy = TAG_USER + 32 and + 99. */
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

/* ---- tick ---- */
#define SPAN 39168u                                  /* 50 ms: below the tick's 76 ms catch-up limit (vecs.c) */
static void sp_tick(void)
{
	u32 n7 = 0, nd = 0, nf = 0, t0, ticks = 0, k;
	u16 keep = sv_set;
	head(S_SP_H_TICK);
	Forbid();
	for (k = 0; k < 4; k++) {
		sv_set = 0x2700; n7 += sv(spin_sv, SPAN); sv_set = keep;
		Disable(); t0 = *tick_p; nd += spin(SPAN); ticks += *tick_p - t0; Enable();
		nf += spin(SPAN);
	}
	Permit();
	if (!n7 || !ticks) { notdone(S_NOT_MEASURED, S_SPI_TICK, T(S_R_NODIAG)); return; }
	if (nd > n7) nd = n7;
	if (nf > n7) nf = n7;
	val(S_SPI_TICK, c2ns((u32)(((u64)4 * SPAN * (n7 - nd)) / n7), ticks), S_SPU_NS_TICK);
	val(S_SPI_TICKPM, (u32)(((u64)1000 * (n7 - nd)) / n7), S_SPU_PM);
	val(S_SPI_INTPM, (u32)(((u64)1000 * (n7 - nf)) / n7), S_SPU_PM);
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
	}
}
static void sp_writes(void)
{
	static const u16 item[6] = { 0, S_SPI_W_INTENA, S_SPI_W_WORD, S_SPI_W_LONG, S_SPI_W_MOVEM, S_SPI_W_CIA };
	static const u8 per[6] = { 1, 2, 1, 1, 1, 1 };
	u32 afwm = R32(0xDFF044), cpt = R32(0xDFF048), ddrb = R8(0xBFE301), t[6], k, n = 1000;
	struct tw w;
	head(S_SP_H_TRAP);
	Forbid();
	for (k = 0; k < 6; k++) {
		u32 v = k == 5 ? ddrb : k == 2 ? afwm >> 16 : afwm;
		tw_start(&w);
		wloop(n, (int)k, v, cpt);
		t[k] = tw_clk(&w);
	}
	R32(0xDFF044) = afwm; R32(0xDFF048) = cpt;
	Permit();
	for (k = 1; k < 6; k++) val(item[k], c2ns(t[k] > t[0] ? t[k] - t[0] : 0, n * per[k]), S_SPU_NS_W);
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
static void in_send(u8 cls, u8 sub, u16 code, u16 qual, u32 xy)
{
	mset(iev, 0, 22);
	iev[4] = cls; iev[5] = sub; *(u16 *)(iev + 6) = code; *(u16 *)(iev + 8) = qual; *(u32 *)(iev + 10) = xy;
	if (TimerBase) lc(TimerBase, -66, (u32[9]){ [RA0] = (u32)(iev + 14) });     /* GetSysTime */
	*(u16 *)((u8 *)in_io + 28) = 11; *(u32 *)((u8 *)in_io + 36) = 22; *(u32 *)((u8 *)in_io + 40) = (u32)iev;
	DoIO((u32)in_io);
}
static void ptr_at(u32 scr, int x, int y) { ppix[0] = scr; ppix[1] = ((u32)(u16)x << 16) | (u16)y; in_send(0x13, 1, 0xFF, 0, (u32)ppix); }
static void ptr_rel(int dx, int dy, int btn) { in_send(2, 0, 0xFF, (u16)(0x8000 | (btn ? 0x4000 : 0)), ((u32)(u16)dx << 16) | (u16)dy); }
static void button(int down) { in_send(2, 0, down ? 0x68 : 0xE8, (u16)(0x8000 | (down ? 0x4000 : 0)), 0); }

/* ---- renderer ---- */
struct rc { u32 clk, n, rows; };
static u32 a_clk, a_rend, a_rows;
static void rc_get(struct rc *c) { c->clk = R32(a_clk); c->n = R32(a_rend); c->rows = R32(a_rows); }
static void sp_render(void)
{
	static const u32 id[8] = { 0x00000000, 0x00008000, 0x00008004, 0x00008020, 0x00000000, 0x00000800, 0x00008800, 0x00000080 };
	static const u8 depth[8] = { 5, 4, 4, 2, 8, 6, 8, 6 };
	static const u16 name[8] = { S_SPM_LORES, S_SPM_HIRES, S_SPM_LACE, S_SPM_SHRES, S_SPM_AGA8, S_SPM_HAM6, S_SPM_HAM8, S_SPM_EHB };
	static const u16 kind[4] = { S_SPK_STILL, S_SPK_MOVED, S_SPK_DRAWN, S_SPK_POINTER };
	u32 m, k, i;
	head(S_SP_H_RND);
	a_clk = dx_addr(D_RND_CLK); a_rend = dx_addr(D_RENDERS); a_rows = dx_addr(D_RND_ROWS);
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
		u32 unch = 0, sclk = 0, sn = 0, srows = 0;
		for (k = 0; k < 4; k++) {
			struct rc a, b;
			u32 n;
			rc_get(&a);
			for (i = 0; i < (k ? 24u : 12u); i++) {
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
			n = b.n - a.n;
			if (!n) { notdone(S_NOT_MEASURED, S_FMT_S, T(S_SP_R_NORENDER), T(name[m])); break; }
			if (!k) { unch = (b.clk - a.clk) / n; P(S_SP_RND, T(name[m]), T(kind[k]), c2us(unch), T(S_SPU_US_R)); }
			else if (k == 1) { sclk = b.clk - a.clk; sn = n; srows = b.rows - a.rows; }
			P(S_SP_RNDROWS, T(name[m]), T(kind[k]), b.rows - a.rows, n);
		}
		/* the cost per row, above an unchanged frame's, from the moved frames: each move redraws the
		 * whole screen once. Drawn and pointer frames add the blitter's dirty ranges and the sprite
		 * lines, whose share varies with where a frame falls against the drawing. */
		if (srows) P(S_SP_RND, T(name[m]), T(S_SPK_ROW), c2ns(sclk > sn * unch ? sclk - sn * unch : 0, srows), T(S_SPU_NS_ROW));
		}
		INTU(-66, [XA0] = scr);
	}
}

/* ---- Mac.card ---- */
static void sp_rtg(void)
{
	static const char txt[] = "The quick brown fox jumps over the lazy dog 0123456789 ABCDEFGHIJ";
	u32 wb, mid, scr, rp, w, h, bm, i, n;
	struct tw t;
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
	rp = scr + 84; w = R16(scr + 12); h = R16(scr + 14);
	for (i = 0; i < 10; i++) GFX(-270);
	n = 64; tw_start(&t);
	for (i = 0; i < n; i++) { GFX(-342, [XA1] = rp, [XD0] = i & 255); GFX(-306, [XA1] = rp, [XD0] = 0, [XD1] = 0, [XD2] = 255, [XD3] = 255); }
	val(S_SPI_R_FILL, c2us(tw_clk(&t) / n), S_SPU_US_OP);
	tw_start(&t);
	for (i = 0; i < n; i++) GFX(-552, [XA0] = rp, [XD0] = 0, [XD1] = 0, [XA1] = rp, [XD2] = 256 + (i & 1) * 8, [XD3] = 8, [XD4] = 256, [XD5] = 256, [XD6] = 0xC0);
	val(S_SPI_R_COPY, c2us(tw_clk(&t) / n), S_SPU_US_OP);
	n = 16; tw_start(&t);
	for (i = 0; i < n; i++) GFX(-396, [XA1] = rp, [XD0] = 0, [XD1] = 8, [XD2] = 0, [XD3] = 0, [XD4] = w - 1, [XD5] = h - 1);
	val(S_SPI_R_SCROLL, c2us(tw_clk(&t) / n), S_SPU_US_OP);
	bm = GFX(-918, [XD0] = 256, [XD1] = 256, [XD2] = 8, [XD3] = 1, [XA0] = 0);      /* AllocBitMap, BMF_CLEAR */
	if (bm) {
		n = 16; tw_start(&t);
		for (i = 0; i < n; i++) GFX(-606, [XA0] = bm, [XD0] = 0, [XD1] = 0, [XA1] = rp, [XD2] = (i & 1) * 16, [XD3] = 0, [XD4] = 256, [XD5] = 256, [XD6] = 0xC0);
		val(S_SPI_R_PLANAR, c2us(tw_clk(&t) / n), S_SPU_US_OP);
		GFX(-228);                                   /* WaitBlit */
		GFX(-924, [XA0] = bm);
	}
	GFX(-342, [XA1] = rp, [XD0] = 1);
	n = 64; tw_start(&t);
	for (i = 0; i < n; i++) { GFX(-240, [XA1] = rp, [XD0] = 8, [XD1] = 20 + (i & 15) * 10); GFX(-60, [XA1] = rp, [XA0] = (u32)txt, [XD0] = 64); }
	val(S_SPI_R_TEXT, c2us(tw_clk(&t) / n), S_SPU_US_OP);
	n = 4096; tw_start(&t);
	for (i = 0; i < n; i++) GFX(-324, [XA1] = rp, [XD0] = i & 511, [XD1] = 300 + (i >> 9));
	val(S_SPI_R_PIXEL, c2ns(tw_clk(&t), n), S_SPU_NS_OP);
	INTU(-66, [XA0] = scr);
}

/* ---- SCSI ---- */
static void sp_scsi(void)
{
	u32 io[12], buf, i, n;
	s32 e;
	struct tw t;
	head(S_SP_H_SCSI);
	if (!O.has_unit) { notdone(S_NOT_MEASURED, S_SP_H_SCSI, T(S_SP_R_NOUNIT)); return; }
	buf = AllocMem(65536, MEMF_PUBLIC);
	if (!buf) { notdone(S_NOT_MEASURED, S_SP_H_SCSI, T(S_R_NOMEM)); return; }
	if (!scsi_open(O.unit, (u32)io, &e)) { notdone(S_NOT_OPENED, S_SP_H_SCSI, ioerr_text(e)); FreeMem(buf, 65536); return; }
	for (n = 0; n < 2; n++) {                       /* reads, then writes of what was read */
		if (n && !O.write) break;
		e = 0; tw_start(&t);
		for (i = 0; i < 32 && !e; i++) {
			*(u16 *)((u8 *)io + 28) = (u16)(n ? 3 : 2); *(u32 *)((u8 *)io + 36) = 65536;
			*(u32 *)((u8 *)io + 40) = buf; *(u32 *)((u8 *)io + 44) = i * 65536;
			e = DoIO((u32)io);
		}
		if (e) notdone(n ? S_NOT_WRITTEN : S_NOT_READ, n ? S_SPI_S_WR : S_SPI_S_RD, ioerr_text(e));
		else val(n ? S_SPI_S_WR : S_SPI_S_RD, (u32)(((u64)2048 * VIA_HZ) / (tw_clk(&t) | 1)), S_SPU_KBS);
	}
	e = 0; tw_start(&t);
	for (i = 0; i < 256 && !e; i++) {
		*(u16 *)((u8 *)io + 28) = 2; *(u32 *)((u8 *)io + 36) = 512;
		*(u32 *)((u8 *)io + 40) = buf; *(u32 *)((u8 *)io + 44) = i * 512;
		e = DoIO((u32)io);
	}
	if (e) notdone(S_NOT_READ, S_SPI_S_SMALL, ioerr_text(e));
	else val(S_SPI_S_SMALL, (u32)(((u64)256 * VIA_HZ) / (tw_clk(&t) | 1)), S_SPU_CPS);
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
		u32 v[3], k, t;
		R8(lv) = (u8)i;
		for (k = 0; k < 3; k++) {
			/* the loop's count without sound just before each window with it: other interrupt work
			 * (a redraw, the Mac.card shadow copy) changes over the set */
			idle = spin(8 * SPAN);
			R16(0xDFF096) = 0x820F;
			spin(SPAN / 2);
			s0 = R32(sm);
			n = spin(8 * SPAN);
			s0 = R32(sm) - s0;
			R16(0xDFF096) = 0x000F;
			spin(SPAN / 4);
			/* the CPU time the loop lost, per output sample the mixer made meanwhile (the sound
			 * chip takes samples at its own pace, which the time base need not share) */
			v[k] = idle > n && s0 ? c2ns((u32)(((u64)8 * SPAN * (idle - n)) / idle), s0) : 0;
		}
		/* the median of three */
		if (v[0] > v[1]) { t = v[0]; v[0] = v[1]; v[1] = t; }
		if (v[1] > v[2]) { t = v[1]; v[1] = v[2]; v[2] = t; }
		if (v[0] > v[1]) { t = v[0]; v[0] = v[1]; v[1] = t; }
		val2(S_SPI_PAULA, lname[i], v[1], S_SPU_NS_SMP);
	}
	for (c = 0; c < 4; c++) R16(0xDFF0A8 + 16 * c) = 0;
	R8(lv) = keep;
	Permit();
	FreeMem(smp, 1024);
}

/* ---- Workbench ---- */
static u32 wb_task, in_task;
static int waiting(u32 t) { return !t || R8(t + 15) == 4; }
/* VIA clocks until the Workbench and input.device tasks have waited for 50 ms together (this task at a
 * lower priority runs only while they wait or lie lower); 0 after max clocks */
static u32 nwins(u32 scr) { u32 k = 0, x; Forbid(); for (x = R32(scr + 4); x; x = R32(x)) k++; Permit(); return k; }
static u32 settle(const struct tw *w, u32 max, u32 scr, u32 nwin)
{
	u32 quiet = 0, since = 0, now;
	for (;;) {
		now = tw_clk(w);
		if (now > max) return 0;
		if (waiting(wb_task) && waiting(in_task) && (!scr || nwins(scr) == nwin)) {
			if (!quiet) { quiet = 1; since = now; }
			else if (now - since >= SPAN) return since ? since : 1;
		} else quiet = 0;
	}
}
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
	u32 scr, win, x0, t, n0, old[32], k, me = FindTask(0), pri;
	struct tw w;
	head(S_SP_H_WB);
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
		n0 = nwins(scr);
		tw_start(&w); settle(&w, 20 * VIA_HZ, scr, n0);
		x0 = R16(win + 4);
		ptr_at(scr, (int)x0 + 60, (int)R16(win + 6) + 4);
		tw_start(&w); settle(&w, 5 * VIA_HZ, scr, n0);
		tw_start(&w);
		button(1);
		for (k = 0; k < 32; k++) ptr_rel(3, 2, 1);
		button(0);
		while (R16(win + 4) == x0 && tw_clk(&w) < 10 * VIA_HZ) ;
		t = settle(&w, 20 * VIA_HZ, scr, n0);
		if (R16(win + 4) == x0 || !t) notdone(S_NOT_MEASURED, S_SPI_WB_DRAG, T(S_R_TIMEOUT));
		else val(S_SPI_WB_DRAG, c2us(t) / 32, S_SPU_US_STEP);
		INTU(-72, [XA0] = win);
	}
	{
		/* the pointer (rtg.library's soft sprite on a board screen): 64 moves of 3, 2 pixels from a
		 * quarter of the screen's width and height on, over the backdrop, no button */
		u32 n1 = nwins(scr);
		ptr_at(scr, (int)R16(scr + 12) / 4, (int)R16(scr + 14) / 4);
		tw_start(&w); settle(&w, 5 * VIA_HZ, scr, n1);
		tw_start(&w);
		for (k = 0; k < 64; k++) ptr_rel(3, 2, 0);
		t = settle(&w, 20 * VIA_HZ, scr, n1);
		if (!t) notdone(S_NOT_MEASURED, S_SPI_WB_PTR, T(S_R_TIMEOUT));
		else val(S_SPI_WB_PTR, c2us(t) / 64, S_SPU_US_MOVE);
	}
	if (!O.icon_set) notdone(S_NOT_MEASURED, S_SPI_WB_OPEN1, T(S_SP_R_NOICON));
	else for (k = 0; k < 2; k++) {
		u32 nold = 0, x, d, shown;
		Forbid(); for (x = R32(scr + 4); x && nold < 32; x = R32(x)) old[nold++] = x; Permit();
		tw_start(&w); settle(&w, 20 * VIA_HZ, scr, nold);
		ptr_at(scr, (int)O.icon_x, (int)O.icon_y);
		tw_start(&w); settle(&w, 5 * VIA_HZ, scr, nold);
		tw_start(&w);
		button(1); button(0); button(1); button(0);
		while (!(d = newest(scr, old, nold)) && tw_clk(&w) < 20 * VIA_HZ) ;
		shown = tw_clk(&w);
		t = d ? settle(&w, 60 * VIA_HZ, scr, nold + 1) : 0;
		if (!d || !t) { notdone(S_NOT_MEASURED, k ? S_SPI_WB_OPEN2 : S_SPI_WB_OPEN1, T(S_R_TIMEOUT)); break; }
		val(k ? S_SPI_WB_SHOWN2 : S_SPI_WB_SHOWN1, c2us(shown) / 1000, S_SPU_MS);
		val(k ? S_SPI_WB_OPEN2 : S_SPI_WB_OPEN1, c2us(t) / 1000, S_SPU_MS);
		ptr_at(scr, (int)R16(d + 4) + 6, (int)R16(d + 6) + 4);           /* close gadget, top left */
		button(1); button(0);
		tw_start(&w);
		if (!settle(&w, 20 * VIA_HZ, scr, nold)) { notdone(S_NOT_MEASURED, S_SPI_WB_OPEN2, T(S_R_TIMEOUT)); break; }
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
	u32 n = 1000;
	head(S_SP_H_VBR0);
	Forbid();
	sv_set = 0x2700; sv(vbr0_run, n); sv_set = keep;
	Permit();
	val(S_SPI_V_CIA, c2ns(vres[1] > vres[0] ? vres[1] - vres[0] : 0, n), S_SPU_NS_R);
	val(S_SPI_V_CUS, c2ns(vres[2] > vres[0] ? vres[2] - vres[0] : 0, n), S_SPU_NS_R);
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
	/* the Workbench up and quiet first: its start would otherwise run through the measurements */
	for (k = 0; k < 60 && !(wb_task = FindTask((u32)T(S_SP_WBTASK))); k++) Delay(50);
	in_task = FindTask((u32)T(S_DEV_INPUT));
	if (wb_task) { struct tw w; tw_start(&w); settle(&w, 30 * VIA_HZ, 0, 0); }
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
	mark(S_SP_CON_DONE);
}
