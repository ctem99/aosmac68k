/* Hardware probe: SPEED set. Costs of the Kickstart extension's chip set emulation and of the Mac
 * drivers, timed on VIA1 timer 2 (783360 Hz) and, for spans past its 83 ms wrap, the extension's
 * tick count (diag.h D_TICKS, 783360 / 200 = 3916.8 Hz). Each value is one line
 * "<item>: <value> <unit>" (tests/run.py test speed compares them with tests/ref/speed.txt;
 * docs/diagnostics.md "Speed set").
 * - Tick: passes of a counting loop at IPL 7 (no interrupt), under Disable() (the VIA1 tick only)
 *   and under Forbid() (every interrupt); the share lost, and per tick.
 * - Trapped writes: loops of custom-register and CIA writes against the same loop writing RAM; BLTAFWM also
 *   through the cells' writable alias $DFE000 (no trap: the mechanism of analysis/gap-plan.md G4), that one and its
 *   RAM loop at IPL 7; BLTAFWM and INTREQ also as Line-A sites (analysis/gap-plan.md G5a: the extension's A-line
 *   dispatcher, cart/cart.S aline_hook; the loops' write instructions made sites through diag.h D_FN_ALINE for the
 *   measurement and put back after it), a plain register and one with side effects (custom_write).
 * - Renderer: a screen per display mode, 12 frames unchanged, then 24 frames of each of three kinds
 *   (moved down by one line each frame, then back up; a 64 x 64 rectangle drawn each frame; the pointer moved each
 *   frame); from the extension's render counters (diag.h D_RND_CLK, D_RENDERS, D_RND_ROWS) the cost
 *   of an unchanged frame, of a redrawn row above it, and of a full frame (a moved one: what a frame
 *   drawn into a buffer and then shown, as chunky-to-planar games do, costs). Of an unchanged frame also its
 *   parts (D_RND_COPCLK, D_RND_BANDCLK, D_RND_BANDROWS): the copper run and the signatures, and the rolling
 *   band (every 64th line redrawn each frame; 0 rows when the renderer reads the M bits, analysis/gap-plan.md G3b)
 *   with its rows. On the lores screen last: the frames until a change drawn by the CPU into a bitplane shows on the
 *   Mac screen (cpu_shown); both also with the extension's rolling band cell set (diag.h D_RND_BAND: the A/B of G3b).
 *   A full frame also with the extension's MOVE16 cell set (diag.h D_MOVE16: the A/B of G8, rows copied and filled by
 *   longs instead of MOVE16 lines; Mac.card's fill and copy below likewise).
 *   Then the CPU share the renderer takes with the screen changed each frame, with Display Updates every frame and
 *   every second frame (rnd_share; analysis/gap-plan.md G7).
 *   Also on the lores screen: an unchanged and a full frame with both caches off (exec CacheControl), the cost a
 *   program that turns them off has ([PIT] C6: WHDLoad with NoMMU and a noncachable region); and the M-bit scan of
 *   its five planes (the extension's collector, diag.h D_FN_MOD_PAGES, cart/chip.c chip_mod_pages; analysis/gap-plan.md
 *   G3a), the scan the renderer of G3b makes each frame: with no page written since the last scan, and with one long
 *   written into each page before it (every page found, its M cleared, the pages flushed).
 *   Per mode also the scrolling frames (rnd_scroll): a taller bitmap moved by ScrollVPort a line, then a pixel, each
 *   frame (the extension reuses the drawn rows: cart/vecs.c "Scrolling"), the first also without the reuse (the A/B),
 *   and the rows of a reused frame unlike a full redraw of it. Last a lores screen with a copper gradient (rnd_grad: 192
 *   colours down the frame, which the extension's 8-bit mode shows through its frame CLUT, analysis/gap-plan.md G6):
 *   the unchanged and the moved frames.
 * - Tick: also its cost with both caches off.
 * - Write forms (FORMS): one write of each form into the custom page (BLTCON0-BLTBPTL cells, $DFF040-$DFF04F) and
 *   into page 0 (vectors 252-255, $3F0-$3FF), with every other interrupt held (Disable): the bytes against the
 *   ones expected, and the extension's fault count (diag.h D_WFAULTS, D_LOWFAULTS). Byte, word, long, long at an odd
 *   address, MOVEM.L, and with FORCE also the forms the extension did not complete on a 68040 with write-back
 *   slots before analysis/gap-plan.md P1a ([PIT] X1-X3; cart/chip.c acc_fault_c since): a long across the custom
 *   page's start (from the cells' alias), MOVE16 and TAS. FORCE stays until a real 68040 has run them: a hang there
 *   loses the whole report ("SPEED FORMS FORCE" runs them alone).
 * - Blitter: CPU time per word of a blit (the extension emulates it inside the trapped BLTSIZE write, cart/chip.c
 *   blit_copy): a 32 x 256 word blit against a 32 x 1 one, A to D copy and A, B, C to D cookie-cut.
 * - CPU: at IPL 7 in supervisor mode, loops of 1000 (CPUSHA: 200, the 4 KB write: 32) against the same loop without
 *   the operation: an A-line exception with RTE through a private vector table (the handler steps the PC; the
 *   bare cost of analysis/gap-plan.md G5's dispatcher), PFLUSHA and PFLUSH (An) (DFC 5) each followed by a read of
 *   the flushed page (its table walk), CPUSHA BC with clean caches and after 4 KB written (copyback lines pushed),
 *   a VIA1 register read (IER) and write (DDRA, its own value). M68040 UM: PFLUSH, CPUSH in section 9 and 7.
 * Parts by name (TICK WRITES RENDER MACCARD SCSI PAULA WORKBENCH VBR0 FORMS BLITTER CPU); none named: all, in the order
 * TICK WRITES BLITTER CPU RENDER MACCARD SCSI PAULA WORKBENCH FORMS VBR0.
 * - Mac.card: graphics.library calls on a screen in the Workbench's display mode (Picasso96 board
 *   functions FillRect, BlitRect, BlitPlanar2Chunky, BlitTemplate, or its CPU paths); the fill and the copy also with
 *   the extension's MOVE16 cell set (diag.h D_MOVE16).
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
#define SA_HEIGHT SA_(4)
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
/* both caches off (exec CacheControl, CACRF_EnableI 1, CACRF_EnableD $100); the CACR as found, for cache_on.
 * 1 in *on: they stayed on (CPU Options may hold CacheControl), so nothing is measured */
static u32 cacr_now(void) { u32 r[16]; sv(cpu_regs, (u32)r); return r[0]; }
static u32 cache_off(int *on)
{
	u32 c0 = CacheControl(0, 0);
	CacheControl(0, 0x101);
	*on = (cacr_now() & 0x80008000u) != 0;          /* CACR DE bit 31, IE bit 15 (M68040 UM 7.2) */
	return c0;
}
static void cache_on(u32 c0) { CacheControl(c0, 0xFFFFFFFF); }
static int tick_run(u32 *cost, u32 *tpm, u32 *ipm)
{
	u32 n7, nd, nf, t0, ticks;
	u16 keep = sv_set;
	tof();
	Forbid();
	sv_set = 0x2700; n7 = sv(spin_sv, 3 * FRAME); sv_set = keep;
	Disable(); t0 = *tick_p; nd = spin(3 * FRAME); ticks = *tick_p - t0; Enable();
	nf = spin(3 * FRAME);
	Permit();
	if (!n7 || !ticks) return 0;
	if (nd > n7) nd = n7;
	if (nf > n7) nf = n7;
	*cost = c2ns((u32)(((u64)3 * FRAME * (n7 - nd)) / n7), ticks);
	*tpm = (u32)(((u64)1000 * (n7 - nd)) / n7);
	*ipm = (u32)(((u64)1000 * (n7 - nf)) / n7);
	return 1;
}
static void sp_tick(void)
{
	u32 cost[REPS], tpm[REPS], ipm[REPS], k, c0;
	int on;
	head(S_SP_H_TICK);
	for (k = 0; k < REPS; k++)
		if (!tick_run(&cost[k], &tpm[k], &ipm[k])) { notdone(S_NOT_MEASURED, S_SPI_TICK, T(S_R_NODIAG)); return; }
	val(S_SPI_TICK, median(cost, REPS), S_SPU_NS_TICK);
	val(S_SPI_TICKPM, median(tpm, REPS), S_SPU_PM);
	val(S_SPI_INTPM, median(ipm, REPS), S_SPU_PM);
	c0 = cache_off(&on);
	for (k = 0; k < REPS && !on; k++) if (!tick_run(&cost[k], &tpm[k], &ipm[k])) break;
	cache_on(c0);
	if (on) notdone(S_NOT_MEASURED, S_SPI_TICK_NC, T(S_SP_R_CACHEON));
	else if (k == REPS) val(S_SPI_TICK_NC, median(cost, REPS), S_SPU_NS_TICK);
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
/* Line-A sites (analysis/gap-plan.md G5a): "move.w d1,$44(a0)" (BLTAFWM, a plain register) and "move.w #$4000,$9C(a0)"
 * (INTREQ through custom_write: bit 14, which no interrupt uses, cleared) with a0 = $DFF000, in loops of n writes; the
 * extension makes the two writes sites (diag.h D_FN_ALINE, supervisor mode) for the measurement and puts them back
 * after it. Each on a 16-byte boundary: an A-line word may not be the last word of a page (cart/vbr.c aline_site). */
extern char al_site_w[], al_site_i[];
void al_loop_w(u32 n, u32 v), al_loop_i(u32 n);
__asm__(".text\n\t.globl al_loop_w, al_loop_i, al_site_w, al_site_i\n"
"al_loop_w:\tmove.l 4(%sp),%d0\n\tmove.l 8(%sp),%d1\n\tlea 0xDFF000,%a0\n\t.balignw 16,0x4E71\n"
"al_site_w:\tmove.w %d1,0x44(%a0)\n\teori.w #1,%d1\n\tsubq.l #1,%d0\n\tbne.s al_site_w\n\trts\n"
"al_loop_i:\tmove.l 4(%sp),%d0\n\tlea 0xDFF000,%a0\n\t.balignw 16,0x4E71\n"
"al_site_i:\tmove.w #0x4000,0x9C(%a0)\n\tsubq.l #1,%d0\n\tbne.s al_site_i\n\trts\n");
static u32 al_fn;
static u32 al_reg(u32 on)
{
	u32 (*f)(u32, u32) = (u32 (*)(u32, u32))al_fn;
	return f((u32)al_site_w, on) + f((u32)al_site_i, on);
}
/* the RAM loop and the alias loop again at IPL 7 (sv), neither of them trapped: a window of 1000 alias writes (about
 * 100 us in qemu) holds a tick, an Amiga interrupt's work or none, by where it falls, and the alias value is the
 * small difference of two such windows (measured in qemu: 0, 14 or 164 ns per write by the phase of the set) */
static u32 wal_t[2], wal_v;
static u32 wal_run(u32 n)
{
	struct clk c;
	u32 k;
	for (k = 0; k < 2; k++) { clk_start(&c); wloop(n, k ? 6 : 0, wal_v, 0); wal_t[k] = clk_poll(&c); }
	return 0;
}
/* the extension's "flush all" cell (diag.h D_FLUSH_ALL, cart/chip.c atc_flush_n): set, every descriptor change of the
 * trap paths flushes with PFLUSHA again instead of PFLUSH (An) of its page; the trapped writes and the VBR 0 reads are
 * measured once more that way (analysis/gap-plan.md G2: the Quadra compares both in one start) */
static int flush_all(u32 on)
{
	u32 a = dx_addr(D_FLUSH_ALL);
	if (!a) return 0;
	R32(a) = on ? R32(a) | 1 : R32(a) & ~1u;    /* bit 1: 24-bit user tables, the extension's own */
	return 1;
}
static void sp_writes(void)
{
	static const u16 item[9] = { 0, S_SPI_W_INTENA, S_SPI_W_WORD, S_SPI_W_LONG, S_SPI_W_MOVEM, S_SPI_W_CIA, S_SPI_W_ALIAS,
	                             S_SPI_W_ALINE, S_SPI_W_ALINE_IR };
	static const u8 per[7] = { 1, 2, 1, 1, 1, 1, 1 };
	u32 afwm = R32(0xDFF044), cpt = R32(0xDFF048), ddrb = R8(0xBFE301), t[9][REPS], k, r, n = 1000, fa, al;
	u16 keep = sv_set;
	struct tw w;
	head(S_SP_H_TRAP);
	al_fn = dx_addr(D_FN_ALINE);
	al = al_fn && sv(al_reg, 1) == 2;
	for (fa = 0; fa < 2; fa++) {
	if (fa && !flush_all(1)) break;
	for (r = 0; r < REPS; r++) {
		tof();
		Forbid();
		for (k = 0; k < 6; k++) {
			u32 v = k == 5 ? ddrb : k == 2 ? afwm >> 16 : afwm;
			tw_start(&w);
			wloop(n, (int)k, v, cpt);
			t[k][r] = tw_clk(&w);
		}
		wal_v = afwm >> 16;
		sv_set = 0x2700; sv(wal_run, n); sv_set = keep;
		t[6][r] = wal_t[1] > wal_t[0] ? wal_t[1] - wal_t[0] : 0;
		if (al && !fa) {
			tw_start(&w); al_loop_w(n, afwm >> 16); t[7][r] = tw_clk(&w);
			tw_start(&w); al_loop_i(n); t[8][r] = tw_clk(&w);
			for (k = 7; k < 9; k++) t[k][r] = t[k][r] > t[0][r] ? t[k][r] - t[0][r] : 0;
		}
		R32(0xDFF044) = afwm; R32(0xDFF048) = cpt;
		Permit();
		for (k = 1; k < 6; k++) t[k][r] = t[k][r] > t[0][r] ? t[k][r] - t[0][r] : 0;      /* above the RAM loop of the same pass */
	}
	if (fa) { (void)flush_all(0); for (k = 1; k < 6; k++) val2(item[k], S_SPK_FLALL, c2ns(median(t[k], REPS), n * per[k]), S_SPU_NS_W); }
	else {
		for (k = 1; k < 7; k++) val(item[k], c2ns(median(t[k], REPS), n * per[k]), S_SPU_NS_W);
		for (k = 7; k < 9; k++)
			if (al) val(item[k], c2ns(median(t[k], REPS), n), S_SPU_NS_W);
			else notdone(S_NOT_MEASURED, item[k], T(al_fn ? S_SP_R_NOSITE : S_R_NODIAG));
	}
	}
	if (al_fn) (void)sv(al_reg, 0);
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
 * 64th line each frame (cart/vecs.c), so 64 frames; the M bits of the written pages (G3b) show it at once, 1. The rows of a line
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
/* the M-bit scan (cart/chip.c chip_mod_pages) over the planes of a screen's bitmap, at IPL 7 in supervisor mode (sv):
 * MS_N scans with no page written since the last one, then MS_N with a long of each page written back before each
 * scan (in the time: the writes and, after the flush, their table searches); VIA clocks per scan, the median of REPS */
#define MS_N 16
static u32 ms_fn, ms_np, ms_lo[8], ms_hi[8], ms_t[2];
static u32 ms_run(u32 n)
{
	struct clk c;
	u32 k, j, p, a;
	u32 (*fn)(u32, u32, u32 *) = (u32 (*)(u32, u32, u32 *))ms_fn;
	for (p = 0; p < ms_np; p++) (void)fn(ms_lo[p], ms_hi[p], 0);         /* the M bits of the drawing before */
	for (k = 0; k < 2; k++) {
		clk_start(&c);
		for (j = 0; j < n; j++) {
			if (k) for (p = 0; p < ms_np; p++) for (a = ms_lo[p]; a < ms_hi[p]; a = (a + 0x1000) & ~0xFFFu) R32(a) = R32(a);
			for (p = 0; p < ms_np; p++) (void)fn(ms_lo[p], ms_hi[p], 0);
		}
		ms_t[k] = clk_poll(&c);
	}
	return 0;
}
static void rnd_mscan(u32 rp, int nm)
{
	u32 bm = R32(rp + 4), bpr, rows, p, g, v[2][REPS];
	u16 keep = sv_set;
	ms_fn = dx_addr(D_FN_MOD_PAGES);
	if (!ms_fn || !bm) { notdone(S_NOT_MEASURED, S_FMT_S, T(S_R_NODIAG), T(S_SPK_MSCAN)); return; }
	bpr = R16(bm); rows = R16(bm + 2); ms_np = R8(bm + 5);
	if (ms_np > 8) ms_np = 8;
	for (p = 0; p < ms_np; p++) { ms_lo[p] = R32(bm + 8 + 4 * p); ms_hi[p] = ms_lo[p] + bpr * rows; }
	for (g = 0; g < REPS; g++) {
		sv_set = 0x2700; sv(ms_run, MS_N); sv_set = keep;
		v[0][g] = ms_t[0] / MS_N; v[1][g] = ms_t[1] / MS_N;
	}
	P(S_SP_RND, T(nm), T(S_SPK_MSCAN), c2us(median(v[0], REPS)), T(S_SPU_US_R));
	P(S_SP_RND, T(nm), T(S_SPK_MSCANW), c2us(median(v[1], REPS)), T(S_SPU_US_R));
}
/* the extension's rolling band (diag.h D_RND_BAND, cart/vecs.c "Render policy"): set, the renderer redraws every 64th
 * line each frame instead of reading the M bits of the bitplane pages (analysis/gap-plan.md G3b: the Quadra compares
 * both in one start); 0: the cell is not there */
static u32 band_on(u32 on)
{
	u32 a = dx_addr(D_RND_BAND);
	if (a) R32(a) = on;
	return a;
}
/* an unchanged frame with the rolling band, as in sp_render: three groups of four frames, the median group */
static void rnd_band(int nm)
{
	u32 g, i, gv[3], ng = 0;
	struct rc a, b;
	if (!band_on(1)) { notdone(S_NOT_MEASURED, S_FMT_S, T(S_R_NODIAG), T(S_SPK_STILL_BAND)); return; }
	for (i = 0; i < 2; i++) GFX(-270);
	for (g = 0; g < 3; g++) {
		rc_get(&a);
		for (i = 0; i < 4; i++) GFX(-270);
		rc_get(&b);
		if (b.n != a.n) gv[ng++] = (b.clk - a.clk) / (b.n - a.n);
	}
	band_on(0);
	if (ng) P(S_SP_RND, T(nm), T(S_SPK_STILL_BAND), c2us(median(gv, ng)), T(S_SPU_US_R));
}
/* the extension's MOVE16 switch (diag.h D_MOVE16, boot/move16.h; analysis/gap-plan.md G8): set, the renderer's row
 * copies and fills, rtg_shadow and Mac.card move longs instead of MOVE16 lines (the Quadra compares both in one start);
 * 0: the cell is not there */
static u32 m16_off(u32 off)
{
	u32 a = dx_addr(D_MOVE16);
	if (a) R32(a) = off;
	return a;
}
/* a full frame with MOVE16 off, as rnd_kinds' moved frames: three groups of eight frames (MoveScreen a line down
 * each frame, then up), the median group */
static void rnd_m16(u32 scr, int nm)
{
	u32 g, i, gv[3], ng = 0;
	struct rc a, b;
	if (!m16_off(1)) { notdone(S_NOT_MEASURED, S_FMT_S, T(S_R_NODIAG), T(S_SPK_FULL_NOM16)); return; }
	for (g = 0; g < 3; g++) {
		rc_get(&a);
		for (i = 0; i < 8; i++) { INTU(-162, [XA0] = scr, [XD0] = 0, [XD1] = i < 4 ? 1 : (u32)-1); GFX(-270); }
		rc_get(&b);
		if (b.n != a.n) gv[ng++] = (b.clk - a.clk) / (b.n - a.n);
	}
	m16_off(0);
	if (ng) P(S_SP_RND, T(nm), T(S_SPK_FULL_NOM16), c2us(median(gv, ng)), T(S_SPU_US_R));
}
/* The renderer's share of the CPU with the display changed each frame, with Display Updates every frame and every
 * second frame (analysis/gap-plan.md G7: the extension's render divisor, diag.h D_RENDER_DIV, set for the measurement
 * and put back): the counting loop of the tick part under Disable() (the VIA1 tick only, which holds the renderer)
 * over 6 frames, writing the frame number (diag.h D_FRAMES) into the first long of SH_LINES lines in the middle of
 * plane 0 at each new frame (their signatures change from one render to the next with either divisor; a whole frame
 * redrawn takes the renderer longer than a frame in qemu, which would leave no time to share), against the same loop at IPL 7 (no interrupt and no new frame: nothing written) over 3 frames,
 * doubled; the share lost, per mille, the median of REPS windows; the rows and renders of the windows beside it.
 * BitMap (graphics/gfx.h): BytesPerRow +0, Rows +2, Planes +8; RastPort BitMap +4. */
#define SH_LINES 32
static u32 sh_fr, sh_bm;
static u32 spin_chg(u32 clk)
{
	struct clk c;
	u32 n = 0, x = 1, y = 3, i, f = R32(sh_fr), o, bpr = R16(sh_bm), rows = R16(sh_bm + 2), pl = R32(sh_bm + 8) + (rows - SH_LINES) / 2 * bpr;
	clk_start(&c);
	while (clk_poll(&c) < clk) {
		for (i = 0; i < 64; i++) { x += y; y ^= x >> 3; }
		n++;
		if (R32(sh_fr) != f) {
			f = R32(sh_fr);
			for (o = 0; o < SH_LINES * bpr; o += bpr) R32(pl + o) = f;
		}
	}
	sink = x + y;
	return n;
}
static void rnd_share(u32 rp, int nm)
{
	static const u16 key[2] = { S_SPK_SHARE1, S_SPK_SHARE2 };
	u32 a_div = dx_addr(D_RENDER_DIV), keep, div, k, n7, n, v[REPS];
	u16 ks = sv_set;
	struct rc a, b;
	sh_fr = dx_addr(D_FRAMES); sh_bm = R32(rp + 4);
	if (!a_div || !sh_fr || !sh_bm || R16(sh_bm + 2) < SH_LINES) { notdone(S_NOT_MEASURED, S_FMT_S, T(S_R_NODIAG), T(S_SPK_SHARE1)); return; }
	keep = R32(a_div);
	for (div = 1; div <= 2; div++) {
		R32(a_div) = div;
		rc_get(&a);
		for (k = 0; k < REPS; k++) {
			tof();
			Forbid();
			sv_set = 0x2700; n7 = 2 * sv(spin_chg, 3 * FRAME); sv_set = ks;
			Permit();
			tof();                                   /* the frames the IPL 7 run held back drawn before the window */
			Forbid();
			Disable(); n = spin_chg(6 * FRAME); Enable();
			Permit();
			v[k] = n < n7 ? (u32)(((u64)1000 * (n7 - n)) / n7) : 0;
		}
		rc_get(&b);
		P(S_SP_RND, T(nm), T(key[div - 1]), median(v, REPS), T(S_SPU_PM));
		P(S_SP_RNDROWS, T(nm), T(key[div - 1]), b.rows - a.rows, b.n - a.n);
	}
	R32(a_div) = keep;
}
/* the unchanged and the full (moved) frame with both caches off, as in sp_render: three groups, the median group */
static void rnd_nocache(u32 scr, int nm)
{
	u32 c0, g, i, gv[3], fv[3], ng = 0, nf = 0;
	struct rc a, b;
	int on;
	c0 = cache_off(&on);
	if (on) { cache_on(c0); notdone(S_NOT_MEASURED, S_FMT_S, T(S_SP_R_CACHEON), T(S_SPK_STILL_NC)); return; }
	for (i = 0; i < 2; i++) GFX(-270);
	for (g = 0; g < 3; g++) {
		rc_get(&a);
		for (i = 0; i < 4; i++) GFX(-270);
		rc_get(&b);
		if (b.n != a.n) gv[ng++] = (b.clk - a.clk) / (b.n - a.n);
	}
	for (g = 0; g < 3; g++) {
		rc_get(&a);
		for (i = 0; i < 8; i++) {
			INTU(-162, [XA0] = scr, [XD0] = 0, [XD1] = g * 8 + i < 12 ? 1 : (u32)-1);     /* MoveScreen */
			GFX(-270);
		}
		rc_get(&b);
		if (b.n != a.n) fv[nf++] = (b.clk - a.clk) / (b.n - a.n);
	}
	cache_on(c0);
	if (ng) P(S_SP_RND, T(nm), T(S_SPK_STILL_NC), c2us(median(gv, ng)), T(S_SPU_US_R));
	if (nf) P(S_SP_RND, T(nm), T(S_SPK_FULL_NC), c2us(median(fv, nf)), T(S_SPU_US_R));
}
/* Scrolling frames (cart/vecs.c "Scrolling": a frame whose only change is the plane pointers or BPLCON1 reuses the
 * drawn rows): a screen of the mode with a bitmap 64 pixels wider and 32 lines taller than the display (w x h; the wider one
 * gets a display window whose right edge lies past $1FF, open to the line's end: cart/vecs.c vecs_render), filled
 * with blocks whose colour changes from block to block in both directions; its ViewPort's RasInfo (Screen +44,
 * ViewPort +36; RasInfo RxOffset +8, RyOffset +10, graphics/view.h) set and ScrollVPort (-588) called each frame: 24
 * frames down a line each and back up, then 24 sideways a pixel each and back, then the first again with bit 1 of
 * the rolling band cell set (diag.h D_RND_BAND: no reuse, each frame a full redraw on the M bits; the A/B); the
 * renderer's time per frame (not per render: a costly frame takes fewer renders), the median of three groups of
 * eight, and of the first two the renders the extension reused (diag.h D_RND_SCROLL), the rows it moved
 * (D_RND_SCRROWS) and the rows drawn. Then the offset (4, 2), then (5, 2) and (5, 3) a frame each (reused: sideways,
 * then down) against a full redraw of (5, 3) (bit 0 of the cell set, the rolling band, which turns the reuse off; the
 * offset moved to (5, 4) and back): the Mac screen's rows whose sums differ, 0 when the reused rows are right. */
#define SC_ROWS 1024
static u32 sc_sum[SC_ROWS];
static void rnd_scroll(u32 id, u32 depth, u32 w, u32 h, int nm)
{
	u32 tags[17] = { SA_DISPLAYID, id, SA_DEPTH, depth, SA_WIDTH, w + 64, SA_HEIGHT, h + 32, SA_QUIET, 1, SA_SHOWTITLE, 0, SA_TYPE, CUSTOMSCREEN, 0, 0, 0 };
	u32 scr, rp, vp, ri, np = 1u << depth, bx, by, i, j, k, g, n, sw, sh, a_sc = dx_addr(D_RND_SCROLL), s0;
	u32 fb = RTGINFO[1], fbrow = RTGINFO[2], fbh = RTGINFO[4], gv[3], ng, reused = 0, rend = 0, moved = 0, drawn = 0, a_mv = dx_addr(D_RND_SCRROWS), m0 = 0;
	struct rc a, b;
	scr = INTU(-612, [XA0] = 0, [XA1] = (u32)tags);
	if (!scr) { notdone(S_NOT_OPENED, S_FMT_S, T(S_SP_R_NOSCREEN), T(S_SPK_SCROLL)); return; }
	rp = scr + 84; vp = scr + 44; ri = R32(vp + 36);
	sw = (w + 64) / 32; sh = (h + 32) / 16;
	for (by = 0; by < 16; by++)
		for (bx = 0; bx < 32; bx++) {
			GFX(-342, [XA1] = rp, [XD0] = (bx * 5 + by * 3 + 1) & (np - 1));
			GFX(-306, [XA1] = rp, [XD0] = bx * sw, [XD1] = by * sh, [XD2] = bx * sw + sw - 1, [XD3] = by * sh + sh - 1);
		}
	for (i = 0; i < 4; i++) GFX(-270);
	for (k = 0; k < 3; k++) {
		ng = 0;
		if (k == 2 && !band_on(2)) break;                          /* A/B: the same frames without the reuse */
		s0 = a_sc ? R32(a_sc) : 0; m0 = a_mv ? R32(a_mv) : 0;
		for (g = 0; g < 3; g++) {
			rc_get(&a);
			for (i = g * 8; i < g * 8 + 8; i++) {
				R16(ri + (k == 1 ? 8 : 10)) = (u16)(i < 12 ? i + 1 : 23 - i);
				GFX(-588, [XA0] = vp);                                                  /* ScrollVPort */
				GFX(-270);
			}
			rc_get(&b);
			n = b.n - a.n;
			if (n) gv[ng++] = (b.clk - a.clk) / 8;          /* per frame: a frame takes one render or more */
			if (k < 2) { rend += n; drawn += b.rows - a.rows; }
		}
		if (k == 2) band_on(0);
		else { if (a_sc) reused += R32(a_sc) - s0; if (a_mv) moved += R32(a_mv) - m0; }
		if (ng) P(S_SP_RND, T(nm), T(k == 2 ? S_SPK_SCROLLNO : k ? S_SPK_SCROLLX : S_SPK_SCROLL), c2us(median(gv, ng)), T(S_SPU_US_F));
	}
	P(S_SP_RNDREUSE, T(nm), T(S_SPK_SCROLL), reused, rend, moved, drawn);
	if (fb && fbrow && fbh && fbh <= SC_ROWS && band_on(0)) {
		/* (4, 2), then (5, 2) and (5, 3) a frame each: reused frames, sideways and down */
		R16(ri + 8) = 4; R16(ri + 10) = 2; GFX(-588, [XA0] = vp);
		for (i = 0; i < 3; i++) GFX(-270);
		R16(ri + 8) = 5; GFX(-588, [XA0] = vp); GFX(-270);
		R16(ri + 10) = 3; GFX(-588, [XA0] = vp);
		for (i = 0; i < 3; i++) GFX(-270);
		for (j = 0; j < fbh; j++) sc_sum[j] = fb_sum(fb + j * fbrow, fbrow);
		band_on(1);
		R16(ri + 10) = 4; GFX(-588, [XA0] = vp); GFX(-270);
		R16(ri + 10) = 3; GFX(-588, [XA0] = vp);
		for (i = 0; i < 3; i++) GFX(-270);
		for (j = 0, n = 0; j < fbh; j++) if (fb_sum(fb + j * fbrow, fbrow) != sc_sum[j]) n++;
		band_on(0);
		P(S_SP_RND, T(nm), T(S_SPK_SCROLLOFF), n, T(S_SPU_ROWS));
	}
	R16(ri + 8) = 0; R16(ri + 10) = 0; GFX(-588, [XA0] = vp);
	INTU(-66, [XA0] = scr);                                                                 /* CloseScreen */
}

/* the frames of each kind (kind[], the first nk) on screen scr: an unchanged frame and its parts, the row and the full
 * frame from the moved ones, the rows and renders of each */
static const u16 kind[4] = { S_SPK_STILL, S_SPK_MOVED, S_SPK_DRAWN, S_SPK_POINTER };
static void rnd_kinds(u32 scr, u32 rp, u32 w, u32 np, u16 nm, u32 nk)
{
	u32 k, i;
	u32 unch = 0, row = 0, have_row = 0, fullf = 0, fv[3], nf = 0, cv[3], bv[3], brv[3];
	for (k = 0; k < nk; k++) {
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
		if (!n) { notdone(S_NOT_MEASURED, S_FMT_S, T(S_SP_R_NORENDER), T(nm)); break; }
		if (!k) {
			unch = median(gv, ng); P(S_SP_RND, T(nm), T(kind[k]), c2us(unch), T(S_SPU_US_R));
			if (a_cop && a_bclk && a_brows) {
				P(S_SP_RND, T(nm), T(S_SPK_COPPER), c2us(median(cv, ng)), T(S_SPU_US_R));
				P(S_SP_RND, T(nm), T(S_SPK_BAND), c2us(median(bv, ng)), T(S_SPU_US_R));
				P(S_SP_RND, T(nm), T(S_SPK_BANDROWS), median(brv, ng), T(S_SPU_ROWS_R));
			}
		}
		else if (k == 1 && ng) { row = median(gv, ng); have_row = 1; }
		if (k == 1 && nf) fullf = median(fv, nf);
		P(S_SP_RNDROWS, T(nm), T(kind[k]), rows, n);
	}
	if (have_row) P(S_SP_RND, T(nm), T(S_SPK_ROW), row, T(S_SPU_NS_ROW));
	if (fullf) P(S_SP_RND, T(nm), T(S_SPK_FULL), c2us(fullf), T(S_SPU_US_R));
}
/* the screen of a mode filled with 64 bars of colours (i * 7 + 1) & (np - 1) */
static u32 rnd_open(u32 id, u32 depth, u16 nm)
{
	u32 tags[13] = { SA_DISPLAYID, id, SA_DEPTH, depth, SA_QUIET, 1, SA_SHOWTITLE, 0, SA_TYPE, CUSTOMSCREEN, 0, 0, 0 };
	u32 scr, rp, w, h, np = 1u << depth, sw, i;
	if (GFX(-798, [XD0] = id)) { notdone(S_NOT_MEASURED, S_FMT_S, T(S_SP_R_NOMODE), T(nm)); return 0; }   /* ModeNotAvailable */
	scr = INTU(-612, [XA0] = 0, [XA1] = (u32)tags);
	if (!scr) { notdone(S_NOT_OPENED, S_FMT_S, T(S_SP_R_NOSCREEN), T(nm)); return 0; }
	rp = scr + 84; w = R16(scr + 12); h = R16(scr + 14);
	sw = w / 64; if (!sw) sw = 1;
	for (i = 0; i < 64; i++) {
		GFX(-342, [XA1] = rp, [XD0] = (i * 7 + 1) & (np - 1));
		GFX(-306, [XA1] = rp, [XD0] = i * sw, [XD1] = 0, [XD2] = i * sw + sw - 1, [XD3] = h - 1);
	}
	for (i = 0; i < 10; i++) GFX(-270);
	return scr;
}
/* The lores screen with a copper gradient (the extension's frame CLUT in the 8-bit mode, analysis/gap-plan.md G6): a
 * user copper list (graphics/copper.h struct UCopList, 12 bytes, MEMF_PUBLIC | MEMF_CLEAR as CINIT asks;
 * UCopperListInit -594, CWait -378, CMove -372, CBump -366, CEND = CWAIT(10000, 255); ViewPort UCopIns +20, graphics/
 * view.h) that sets colour 0 every second line to one of 128 colours and colour 1 every fourth line to one of 64,
 * shown by RethinkDisplay (intuition -390); CloseScreen frees it (FreeVPortCopLists). The unchanged and the moved
 * frames (rnd_kinds). */
static void rnd_grad(void)
{
	u32 scr = rnd_open(0, 5, S_SPM_GRAD), ucl, rp, w, h, i;
	if (!scr) return;
	rp = scr + 84; w = R16(scr + 12); h = R16(scr + 14);
	ucl = AllocMem(12, MEMF_PUBLIC | MEMF_CLEAR);
	if (ucl) {
		GFX(-594, [XA0] = ucl, [XD0] = h / 2 + h / 2 + h / 4 + 1);
		for (i = 0; i < h; i += 2) {
			u32 j = i / 2;
			GFX(-378, [XA1] = ucl, [XD0] = i, [XD1] = 0); GFX(-366, [XA1] = ucl);
			GFX(-372, [XA1] = ucl, [XD0] = 0xDFF180, [XD1] = (j >> 3) << 8 | (15 - (j >> 3)) << 4 | ((j & 7) + 4)); GFX(-366, [XA1] = ucl);
			if (!(i & 3)) { j = i / 4; GFX(-372, [XA1] = ucl, [XD0] = 0xDFF182, [XD1] = (15 - (j >> 2)) << 8 | ((j & 3) * 4 + 1) << 4 | 9); GFX(-366, [XA1] = ucl); }
		}
		GFX(-378, [XA1] = ucl, [XD0] = 10000, [XD1] = 255); GFX(-366, [XA1] = ucl);
		Forbid(); R32(scr + 44 + 20) = ucl; Permit();
		INTU(-390);                                                                     /* RethinkDisplay */
		for (i = 0; i < 10; i++) GFX(-270);
		rnd_kinds(scr, rp, w, 32, S_SPM_GRAD, 2);
	}
	INTU(-66, [XA0] = scr);
}

static void sp_render(void)
{
	static const u32 id[8] = { 0x00000000, 0x00008000, 0x00008004, 0x00008020, 0x00000000, 0x00000800, 0x00008800, 0x00000080 };
	static const u8 depth[8] = { 5, 4, 4, 2, 8, 6, 8, 6 };
	static const u16 name[8] = { S_SPM_LORES, S_SPM_HIRES, S_SPM_LACE, S_SPM_SHRES, S_SPM_AGA8, S_SPM_HAM6, S_SPM_HAM8, S_SPM_EHB };
	u32 m;
	head(S_SP_H_RND);
	a_clk = dx_addr(D_RND_CLK); a_rend = dx_addr(D_RENDERS); a_rows = dx_addr(D_RND_ROWS);
	a_cop = dx_addr(D_RND_COPCLK); a_bclk = dx_addr(D_RND_BANDCLK); a_brows = dx_addr(D_RND_BANDROWS);
	if (!a_clk || !a_rend || !a_rows || !GfxBase || !IntBase) { notdone(S_NOT_MEASURED, S_SP_H_RND, T(S_R_NODIAG)); return; }
	for (m = 0; m < 8 && !brk(); m++) {
		u32 scr = rnd_open(id[m], depth[m], name[m]), rp, w, h;
		if (!scr) continue;
		rp = scr + 84; w = R16(scr + 12); h = R16(scr + 14);
		rnd_kinds(scr, rp, w, 1u << depth[m], name[m], 4);
		rnd_scroll(id[m], depth[m], w, h, name[m]);
		if (!m) {
			u32 f;
			rnd_nocache(scr, name[m]);                /* before cpu_shown clears the screen */
			rnd_band(name[m]);
			rnd_m16(scr, name[m]);
			rnd_mscan(rp, name[m]);
			f = cpu_shown(scr, rp, h);
			if (f) P(S_SP_RND, T(name[m]), T(S_SPK_CPU), f, T(S_SPU_FRAMES));
			else notdone(S_NOT_MEASURED, S_FMT_S, T(S_R_TIMEOUT), T(S_SPK_CPU));
			if (band_on(1)) {
				f = cpu_shown(scr, rp, h);
				band_on(0);
				if (f) P(S_SP_RND, T(name[m]), T(S_SPK_CPU_BAND), f, T(S_SPU_FRAMES));
				else notdone(S_NOT_MEASURED, S_FMT_S, T(S_R_TIMEOUT), T(S_SPK_CPU_BAND));
			}
			rnd_share(rp, name[m]);
		}
		INTU(-66, [XA0] = scr);
	}
	if (!brk()) rnd_grad();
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
	if (m16_off(1)) {                               /* the same with MOVE16 off (D_MOVE16, Mac.card reads it each call) */
		val(S_SPI_R_FILL_NOM16, rtg_ops(op_fill, 1, 1) / 1000, S_SPU_US_OP);
		val(S_SPI_R_COPY_NOM16, rtg_ops(op_copy, 1, 1) / 1000, S_SPU_US_OP);
		m16_off(0);
	}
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
	u32 n = 1000, r, cia[REPS], cus[REPS], fa;
	head(S_SP_H_VBR0);
	for (fa = 0; fa < 2; fa++) {
	if (fa && !flush_all(1)) break;
	for (r = 0; r < REPS; r++) {
		tof();
		Forbid();
		sv_set = 0x2700; sv(vbr0_run, n); sv_set = keep;
		Permit();
		cia[r] = vres[1] > vres[0] ? vres[1] - vres[0] : 0;
		cus[r] = vres[2] > vres[0] ? vres[2] - vres[0] : 0;
	}
	if (fa) {
		(void)flush_all(0);
		val2(S_SPI_V_CIA, S_SPK_FLALL, c2ns(median(cia, REPS), n), S_SPU_NS_R);
		val2(S_SPI_V_CUS, S_SPK_FLALL, c2ns(median(cus, REPS), n), S_SPU_NS_R);
	} else {
		val(S_SPI_V_CIA, c2ns(median(cia, REPS), n), S_SPU_NS_R);
		val(S_SPI_V_CUS, c2ns(median(cus, REPS), n), S_SPU_NS_R);
	}
	}
}

/* ---- write forms ---- */
#define F_N 8
/* MOVE16's source line: 16-byte aligned at run time (a hunk is loaded on an 8-byte boundary) */
static u8 m16buf[32];
#define M16SRC ((u8 *)(((u32)m16buf + 15) & ~15u))
/* MOVE16 and TAS on purpose (net/chkops.py --allow fm_do in the Makefile) */
static void __attribute__((noinline, noclone)) fm_do(int f, u32 a, u32 v1, u32 v2)
{
	switch (f) {
	case 0: __asm__ volatile("move.b %0,(%1)" :: "d"(v1), "a"(a) : "memory"); break;
	case 1: __asm__ volatile("move.w %0,(%1)" :: "d"(v1), "a"(a) : "memory"); break;
	case 2: case 3: case 4: __asm__ volatile("move.l %0,(%1)" :: "d"(v1), "a"(a) : "memory"); break;
	case 5: {
		register u32 r1 __asm__("d1") = v1, r2 __asm__("d2") = v2;
		__asm__ volatile("movem.l %%d1-%%d2,(%0)" :: "a"(a), "d"(r1), "d"(r2) : "memory");
		break;
	}
	case 6: {
		u32 s = (u32)M16SRC;
		__asm__ volatile("move16 (%0)+,(%1)+" : "+a"(s), "+a"(a) :: "memory");
		break;
	}
	case 7: __asm__ volatile("tas (%0)" :: "a"(a) : "memory", "cc"); break;
	}
}
/* One write of form f into target t (0 the custom page, 1 page 0): the 16 bytes from r0 before and after against the
 * bytes expected; r0 in the custom page is read as the cells, written back through their alias (plain registers:
 * the cell is the whole state, cart/chip.c); page 0 is written back with plain writes (trapped). */
static void fm_cell(int t, int f)
{
	static const u16 fname[F_N] = { S_SPF_F0, S_SPF_F1, S_SPF_F2, S_SPF_F3, S_SPF_F4, S_SPF_F5, S_SPF_F6, S_SPF_F7 };
	static const u8 aoff[F_N] = { 5, 4, 4, 5, 0, 4, 0, 4 };      /* the write's address: r0 + aoff (f 4: r0 + 2) */
	u32 r0, rn, a, i, w0, l0, d, v1 = 0xA1B2C3D4u, v2 = 0x5A6B7C8Du;
	u8 old[16], exp[16], got[16];
	int nb = f == 0 ? 1 : f == 1 ? 2 : f == 5 ? 8 : f == 6 ? 16 : f == 7 ? 1 : 4;
	if (t && f == 4) return;                                 /* nothing below page 0 */
	if (f >= 4 && !O.force) { notdone(S_NOT_RUN, S_SPF_OBJ, T(S_SPF_R_FORCE), T(fname[f]), T(t ? S_SPF_LOW : S_SPF_CUS)); return; }
	/* across: cells $FFC-$FFF (the alias page) and BLTDDAT $000, not VPOSR, which the tick moves */
	r0 = t ? 0x3F0 : f == 4 ? 0xDFEFFC : 0xDFF040;
	rn = f == 4 ? 6 : 16;
	a = f == 4 ? r0 + 2 : r0 + aoff[f];
	for (i = 0; i < 16; i++) M16SRC[i] = (u8)(0x11 * (i + 1));
	Forbid(); Disable();
	for (i = 0; i < rn; i++) old[i] = exp[i] = R8(r0 + i);
	if (f == 6) for (i = 0; i < 16; i++) exp[a - r0 + i] = M16SRC[i];
	else if (f == 7) exp[a - r0] |= 0x80;
	else for (i = 0; i < (u32)nb; i++) exp[a - r0 + i] = (u8)((i < 4 ? v1 >> (8 * (3 - (i & 3))) : v2 >> (8 * (3 - (i & 3)))));
	if (f == 7) { R8(a) = 0x12; exp[a - r0] = 0x92; }          /* TAS: bit 7 clear before it (trapped, not counted) */
	w0 = dx_get(D_WFAULTS, 0); l0 = dx_get(D_LOWFAULTS, 0);
	fm_do(f, a, f == 0 ? v1 >> 24 : f == 1 ? v1 >> 16 : v1, v2);
	d = dx_get(D_WFAULTS, 0) - w0 + dx_get(D_LOWFAULTS, 0) - l0;
	for (i = 0; i < rn; i++) got[i] = R8(r0 + i);
	if (t) for (i = 0; i < rn; i += 4) R32(r0 + i) = be32(old + i);
	else for (i = 0; i < rn; i += 2) R16(0xDFE000 + ((r0 + i) & 0xFFF)) = be16(old + i);
	Enable(); Permit();
	for (i = 0; i < rn && got[i] == exp[i]; i++) ;
	if (i == rn) P(S_SPF_OK, T(fname[f]), T(t ? S_SPF_LOW : S_SPF_CUS), d, plural(d, S_SPU_FAULT, S_SPU_FAULTS));
	else P(S_SPF_BAD, T(fname[f]), T(t ? S_SPF_LOW : S_SPF_CUS), r0 + i, got[i], exp[i], d, plural(d, S_SPU_FAULT, S_SPU_FAULTS));
}
static void sp_forms(void)
{
	int t, f;
	head(S_SP_H_FORMS);
	if (!dx_find(D_WFAULTS) || !dx_find(D_LOWFAULTS)) { notdone(S_NOT_MEASURED, S_SP_H_FORMS, T(S_R_NODIAG)); return; }
	for (t = 0; t < 2; t++) for (f = 0; f < F_N; f++) fm_cell(t, f);
}

/* ---- blitter ---- */
#define BW 32
#define BH 256
static void sp_blit(void)
{
	static const u16 item[2] = { S_SPI_B_COPY, S_SPI_B_COOKIE };
	static const u16 con0[2] = { 0x09F0, 0x0FCA };          /* USEA|USED, D = A; USEA-D, D = AB + !AC */
	u32 sz = BW * 2 * BH, buf, k, r, j, i, t[2][REPS], c[2];
	struct tw w;
	head(S_SP_H_BLIT);
	if (!GfxBase) { notdone(S_NOT_MEASURED, S_SP_H_BLIT, T(S_R_NODIAG)); return; }
	buf = AllocMem(3 * sz, MEMF_CHIP | MEMF_CLEAR);
	if (!buf) { notdone(S_NOT_MEASURED, S_SP_H_BLIT, T(S_R_NOMEM)); return; }
	for (i = 0; i < sz; i += 4) { R32(buf + i) = 0x12345678u ^ i; R32(buf + sz + i) = 0x0FF00FF0u; }
	for (r = 0; r < REPS; r++) {
		tof();
		Forbid();
		lc(GfxBase, -456, (u32[9]){ 0 });                    /* OwnBlitter */
		lc(GfxBase, -228, (u32[9]){ 0 });                    /* WaitBlit */
		for (k = 0; k < 2; k++) {
			for (j = 0; j < 2; j++) {
				R16(0xDFF040) = con0[k]; R16(0xDFF042) = 0; R32(0xDFF044) = 0xFFFFFFFFu;
				R32(0xDFF050) = buf; R32(0xDFF04C) = buf + sz; R32(0xDFF048) = buf + 2 * sz; R32(0xDFF054) = buf + 2 * sz;
				R32(0xDFF060) = 0; R32(0xDFF064) = 0;            /* C, B, A, D modulos */
				tw_start(&w);
				R16(0xDFF058) = (u16)((j ? BH : 1) << 6 | BW);   /* BLTSIZE: the blit runs inside its trap */
				c[j] = tw_clk(&w);
				lc(GfxBase, -228, (u32[9]){ 0 });
			}
			t[k][r] = c[1] > c[0] ? c[1] - c[0] : 0;
		}
		lc(GfxBase, -462, (u32[9]){ 0 });                    /* DisownBlitter */
		Permit();
	}
	for (k = 0; k < 2; k++) val(item[k], c2ns(median(t[k], REPS), BW * BH - BW), S_SPU_NS_WORD);
	FreeMem(buf, 3 * sz);
}

/* ---- CPU, MMU, VIA ---- */
extern void aline_h(void);
__asm__(".text\n\t.globl aline_h\naline_h:\n\taddq.l #2,2(%sp)\n\trte\n");
static u32 al_tab[256];
static u32 fl_cell;
static u8 wbuf[4096] __attribute__((aligned(16)));
#define C_OPS 10
static const u16 c_n[C_OPS] = { 1000, 1000, 1000, 1000, 200, 32, 32, 1000, 1000, 1000 };
static u32 cres;
/* one loop at IPL 7 (sv): 0 a read; 1 PFLUSHA, a read; 2 PFLUSH (An), a read; 3 NOP; 4 NOP, CPUSHA BC; 5 4 KB
 * written, NOP, CPUSHA BC; 6 4 KB written, NOP; 7 NOP, VIA1 IER read; 8 NOP, VIA1 DDRA write; 9 NOP, A-line */
static u32 cpu_run(u32 k)
{
	struct clk c;
	u32 n = c_n[k], x, vbr = 0, dfc = 0;
	volatile u32 *p = &fl_cell;
	u8 ddra = R8(VIA1 + 0x600);
	if (k == 2) { __asm__ volatile("movec %%dfc,%0" : "=d"(dfc)); x = 5; __asm__ volatile("movec %0,%%dfc" :: "d"(x)); }
	if (k == 9) {
		__asm__ volatile("movec %%vbr,%0" : "=d"(vbr));
		for (x = 0; x < 256; x++) al_tab[x] = R32(vbr + 4 * x);
		al_tab[10] = (u32)aline_h;
		__asm__ volatile("movec %0,%%vbr" :: "d"((u32)al_tab) : "memory");
	}
	clk_start(&c);
	switch (k) {
	case 0: __asm__ volatile("1:\tmove.l (%1),%%d1\n\tsubq.l #1,%0\n\tbne.s 1b" : "+d"(n) : "a"(p) : "d1", "memory"); break;
	case 1: __asm__ volatile("1:\tpflusha\n\tmove.l (%1),%%d1\n\tsubq.l #1,%0\n\tbne.s 1b" : "+d"(n) : "a"(p) : "d1", "memory"); break;
	case 2: __asm__ volatile("1:\tpflush (%1)\n\tmove.l (%1),%%d1\n\tsubq.l #1,%0\n\tbne.s 1b" : "+d"(n) : "a"(p) : "d1", "memory"); break;
	case 3: __asm__ volatile("1:\tnop\n\tsubq.l #1,%0\n\tbne.s 1b" : "+d"(n) :: "memory"); break;
	case 4: __asm__ volatile("1:\tnop\n\tcpusha %%bc\n\tsubq.l #1,%0\n\tbne.s 1b" : "+d"(n) :: "memory"); break;
	case 5: case 6: {
		u32 b = (u32)wbuf, push = k == 5;
		__asm__ volatile("1:\tmove.l %1,%%a0\n\tmove.w #1023,%%d1\n2:\tmove.l %%d1,(%%a0)+\n\tdbf %%d1,2b\n\tnop\n\ttst.l %2\n\tbeq.s 3f\n\tcpusha %%bc\n"
		                 "3:\tsubq.l #1,%0\n\tbne.s 1b" : "+d"(n) : "d"(b), "d"(push) : "d1", "a0", "memory");
		break;
	}
	case 7: __asm__ volatile("1:\tnop\n\tmove.b 0x50F01C00,%%d1\n\tsubq.l #1,%0\n\tbne.s 1b" : "+d"(n) :: "d1", "memory"); break;
	case 8: __asm__ volatile("1:\tnop\n\tmove.b %1,0x50F00600\n\tsubq.l #1,%0\n\tbne.s 1b" : "+d"(n) : "d"(ddra) : "memory"); break;
	case 9: __asm__ volatile("1:\tnop\n\t.short 0xA000\n\tsubq.l #1,%0\n\tbne.s 1b" : "+d"(n) :: "memory"); break;
	}
	cres = clk_poll(&c);
	if (k == 2) __asm__ volatile("movec %0,%%dfc" :: "d"(dfc));
	if (k == 9) __asm__ volatile("movec %0,%%vbr" :: "d"(vbr) : "memory");
	return 0;
}
static void sp_cpu(void)
{
	/* item, the loop, the loop it is set against */
	static const u16 item[7] = { S_SPI_C_ALINE, S_SPI_C_PFA, S_SPI_C_PFN, S_SPI_C_PUSH, S_SPI_C_PUSHD, S_SPI_C_VIAR, S_SPI_C_VIAW };
	static const u16 unit[7] = { S_SPU_NS_EXC, S_SPU_NS_FL, S_SPU_NS_FL, S_SPU_NS_PUSH, S_SPU_NS_PUSH, S_SPU_NS_R, S_SPU_NS_W };
	static const u8 op[7] = { 9, 1, 2, 4, 5, 7, 8 }, base[7] = { 3, 0, 0, 3, 6, 3, 3 };
	u32 per[C_OPS][REPS], v[REPS], k, r;
	u16 keep = sv_set;
	head(S_SP_H_CPU);
	for (r = 0; r < REPS; r++)
		for (k = 0; k < C_OPS; k++) {
			tof();
			Forbid();
			sv_set = 0x2700; sv(cpu_run, k); sv_set = keep;
			Permit();
			per[k][r] = c2ns(cres, c_n[k]);                 /* ns per pass */
		}
	for (k = 0; k < 7; k++) {
		for (r = 0; r < REPS; r++) v[r] = per[op[k]][r] > per[base[k]][r] ? per[op[k]][r] - per[base[k]][r] : 0;
		val(item[k], median(v, REPS), unit[k]);
	}
}

static void mark(int id) { if (RTGINFO[8]) ((void (*)(const char *))RTGINFO[8])(T(id)); }
static int part(int bit, int id)    /* the part is to be run (no part named: all); its name on the console */
{
	char b[64];
	if (O.speed_parts && !(O.speed_parts & (1u << bit))) return 0;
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
	/* bits: main.c's order of the part names */
	if (part(0, S_SP_H_TICK)) sp_tick();
	if (part(1, S_SP_H_TRAP)) sp_writes();
	if (part(9, S_SP_H_BLIT)) sp_blit();
	if (part(10, S_SP_H_CPU)) sp_cpu();
	if (part(2, S_SP_H_RND)) sp_render();
	if (part(3, S_SP_H_RTG)) sp_rtg();
	if (part(4, S_SP_H_SCSI)) sp_scsi();
	if (part(5, S_SP_H_PAULA)) sp_paula();
	if (part(6, S_SP_H_WB)) sp_wb();
	if (part(8, S_SP_H_FORMS)) sp_forms();          /* after the timed parts: with FORCE, forms a 68040 may not survive */
	if (part(7, S_SP_H_VBR0)) sp_vbr0();
	in_close();
	trap_sites();                                    /* the sites of the writes trapped since the start (cart.c) */
	mark(S_SP_CON_DONE);
}
