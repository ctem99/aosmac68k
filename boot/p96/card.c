/* Mac.card: Picasso96 board driver for the Mac framebuffer of the aosmac68k port.
 * A dumb frame buffer with one fixed mode: the resolution and depth the Mac video runs in (set by the
 * boot loader through the Mac's video driver, Display Mode in Hardware Options; qemu -kernel: -g):
 * 8 bits CLUT (RGBFB_CLUT), 16 bits x1555 big endian (RGBFB_R5G5B5, ModeInfo depth 15, HICOLOR) or
 * 32 bits xRGB (RGBFB_A8R8G8B8, depth 32, TRUEALPHA), as uaegfx (WinUAE picasso96.cpp FillBoardInfo)
 * files its modes. The Mac's video driver is gone after the takeover, so the board has no other mode. The cartridge exports the framebuffer in RTGINFO (cart/vecs.c); the card
 * tells it through RTGINFO[RI_ACTIVE] when the RTG screen owns the framebuffer.
 *
 * Modes: the card puts its own LibResolution into bi->ResolutionsList in InitCard (the way
 * uaegfx.card does) and sets BIF_INTERNALMODESONLY, so rtg.library (2.0 and 3.x) neither loads a
 * Devs:Picasso96Settings file nor adds the Picasso96Mode edit mode for this board. Board memory is the
 * video RAM from the framebuffer base on; SetPanning moves the DAFB's video base to the bitmap in front,
 * so every screen on the board is shown where it lies (dafb_base).
 * CLUT (8 bits only; the direct modes keep the linear ramp the Mac driver loaded): DAFB (Quadra 700/800/900/950): write 0 to $F9800200 to reset the index, then R,G,B bytes
 * per entry to $F9800213 (Linux drivers/video/fbdev/macfb.c dafb_setpalette; qemu hw/display/macfb.c).
 * Board memory is the Mac framebuffer itself, and the cartridge's chipset renderer draws into it
 * while a chipset screen is in front: SetSwitch(off) saves the RTG screen's board memory to a buffer
 * (allocated in InitCard) and SetSwitch(on) puts it back when the same bitmap returns. What P96 draws
 * into that bitmap while it is hidden is lost (it lands under the chipset picture). rtg.library's
 * soft sprite, drawn into board memory while switched off, is handled in set_switch.
 * Single instance, never expunged: static data is fine here. */
#include "card.h"

extern void cb_SetSwitch(void), cb_SetColorArray(void), cb_SetGC(void), cb_SetPanning(void), cb_CalcBPR(void),
	cb_CalcMem(void), cb_GetCompat(void), cb_ResolvePC(void), cb_GetPC(void), cb_nop(void), cb_zero(void),
	cb_AllocCardMem(void);
extern void *acm_orig;                   /* card.S: rtg.library's AllocCardMem under cb_AllocCardMem */
extern void cb_FillRect(void), cb_BlitRect(void), cb_BlitPlanar2Chunky(void);

#define DAFB_RESET (*(volatile u32 *)0xF9800200)
#define DAFB_LUT   (*(volatile u8 *)0xF9800213)
#define DAFB_BASEHI (*(volatile u32 *)0xF9800000)
#define DAFB_BASELO (*(volatile u32 *)0xF9800004)
#define DAFB_VRAM  0xF9000000u
#define DISPLAY_ID 0x50001000u

static struct ModeInfo mode;
static struct LibResolution res;
static int found, saved, clut, shadow;
static u32 bpp, save_size;
u32 card_formats;                        /* RGBFF_ mask of the one format: GetCompatibleFormats (card.S) */
static u32 *save;                        /* copy of board memory while switched off */
static void *saved_bm;                   /* bi->VisibleBitMap when it was saved */
static u32 pan;                          /* first displayed byte of the bitmap in front (SetPanning) */

extern void *exec_alloc(u32 size);      /* card.S: AllocMem(size, MEMF_PUBLIC), Forbid, Permit */
extern void exec_forbid(void), exec_permit(void);
extern u32 exec_setfunc(void *lib, int offset, void *func);   /* card.S: SetFunction */
extern void *exec_openlib(const char *name, u32 version);
extern void abm_wrap(void);              /* card.S: AllocBitMap wrapper for the V40 picture.datatype */
extern u32 abm_orig;
static void *gfx;
static void copy32(volatile u32 *d, const volatile u32 *s, u32 bytes)
{
	u32 n = bytes >> 2;
	while (n--) *d++ = *s++;
}

#ifdef RELEASE
/* no log text in the binary */
#define dbg(s) ((void)(s))
#define dbgx(v) ((void)(v))
#define abm_install(from) abm_install_(0)
#else
static void dbg(const char *s) { if (RTGINFO[RI_PUTS]) ((void (*)(const char *))RTGINFO[RI_PUTS])(s); }
static void dbgx(u32 v) { if (RTGINFO[RI_HEX]) ((void (*)(u32, int))RTGINFO[RI_HEX])(v, 8); }
#endif

int find_card(struct BoardInfo *bi)
{
	volatile u32 *ri = RTGINFO;
	u32 d = ri[RI_DEPTH], end = ri[RI_FB] + ri[RI_ROW] * ri[RI_H];
#ifdef FAKE16
	if (d == 32) d = 16;                     /* test build: R5G5B5 on the 32-bit frame buffer (picture garbled) */
#endif
	if (found || ri[RI_MAGIC] != RTG_MAGIC || !ri[RI_FB] || (d != 8 && d != 16 && d != 24 && d != 32)) return 0;
	found = 1;
	bpp = d == 8 ? 1 : d == 16 ? 2 : 4;
	clut = d == 8;
	card_formats = 1u << (d == 8 ? RGBFB_CLUT : d == 16 ? RGBFB_R5G5B5 : RGBFB_A8R8G8B8);
	bi->RegisterBase = (u8 *)0xF9800000;
	bi->MemoryBase = (u8 *)ri[RI_FB];
	/* board memory = the screen plus the video RAM after it: up to the end the loader read from the
	 * video sResource (MinorLength), else up to the next 512 KB step (DAFB VRAM is 512 KB, 1 MB or 2 MB
	 * from $F9000000). rtg.library 2.0 asks AllocCardMem for BytesPerRow * Height + 1 bytes for the
	 * visible bitmap, so exactly one screen of board memory leaves Workbench black */
	bi->MemorySize = (ri[RI_VRAMEND] > end ? ri[RI_VRAMEND] : (end + 0x7FFFF) & ~0x7FFFFu) - ri[RI_FB];
	/* Picasso96 memory chosen on Memory Options: the board memory is in system RAM (the video RAM's
	 * size plus the RAM chosen; boot/memmap.h MM_P96_WIN), and the video RAM shows the bitmap in
	 * front by copy (set_panning, the cartridge's rtg_shadow). The chipset renderer does not draw
	 * into board memory then, so SetSwitch keeps no save buffer. */
	if (ri[RI_P96MEM] && ri[RI_P96SIZE]) {
		shadow = 1;
		bi->MemoryBase = (u8 *)ri[RI_P96MEM];
		bi->MemorySize = ri[RI_P96SIZE];
	}
	bi->MemorySpaceBase = bi->MemoryBase;
	bi->MemorySpaceSize = bi->MemorySize;
	dbg("[Mac.card] FindCard: fb "); dbgx(ri[RI_FB]); dbg(shadow ? " board memory in RAM " : " size "); dbgx(bi->MemorySize); dbg("\n");
	return -1;
}

static void put_dec(char **p, u32 v)
{
	char t[6]; int n = 0;
	do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v);
	while (n) *(*p)++ = t[--n];
}

/* Apple's video timings (Apple Display Video Timing; Linux drivers/video/fbdev/macmodes.c):
 * pixel clock, horizontal active/front porch/sync/back porch, vertical the same. 640x480 is the
 * 13" RGB / 12" mode the Quadra 800's DAFB runs: 30.24 MHz, 864 x 525, 35.0 kHz, 66.67 Hz. */
static const struct { u16 w, h, hfp, hs, hbp, vfp, vs, vbp; u32 pclk; } mac_modes[] = {
	{  512, 384, 16,  32,  80, 1, 3, 19,  15667200 },   /* 12" monochrome/RGB, 60.15 Hz */
	{  640, 480, 64,  64,  96, 3, 3, 39,  30240000 },   /* 13"/14" RGB, 66.67 Hz */
	{  640, 870, 32,  80,  80, 3, 3, 42,  57283200 },   /* 15" portrait, 75.08 Hz */
	{  800, 600, 40, 128,  88, 1, 4, 23,  40000000 },   /* SVGA (VESA), 60.32 Hz */
	{  832, 624, 32,  64, 224, 1, 3, 39,  57283200 },   /* 16" RGB, 74.55 Hz */
	{ 1024, 768, 32,  96, 176, 3, 3, 30,  80000000 },   /* 19" RGB, 74.93 Hz */
	{ 1152, 870, 32, 128, 144, 3, 3, 39, 100000000 },   /* 21" RGB, 75.06 Hz */
};
u32 card_pclk = 30240000;                /* card.S ResolvePixelClock / GetPixelClock */
static void mac_timing(struct ModeInfo *m, u32 w, u32 h)
{
	u32 i, ht, vt, hfp, hs, vfp, vs, pclk;
	for (i = 0; i < sizeof mac_modes / sizeof mac_modes[0]; i++)
		if (mac_modes[i].w == w && mac_modes[i].h == h) break;
	if (i < sizeof mac_modes / sizeof mac_modes[0]) {
		hfp = mac_modes[i].hfp; hs = mac_modes[i].hs; vfp = mac_modes[i].vfp; vs = mac_modes[i].vs;
		ht = w + hfp + hs + mac_modes[i].hbp; vt = h + vfp + vs + mac_modes[i].vbp; pclk = mac_modes[i].pclk;
	} else {                             /* another size (qemu -g): the 640x480 proportions, 66.67 Hz */
		ht = (w * 27 / 20 + 7) & ~7u; vt = h * 35 / 32;
		hfp = (ht - w) * 2 / 7; hs = (ht - w) * 2 / 7; vfp = 3; vs = 3;
		pclk = ht * vt / 3 * 200;
	}
	m->HorTotal = (u16)ht; m->HorBlankSize = (u16)(ht - w); m->HorSyncStart = (u16)hfp; m->HorSyncSize = (u16)hs;
	m->VerTotal = (u16)vt; m->VerBlankSize = (u16)(vt - h); m->VerSyncStart = (u16)vfp; m->VerSyncSize = (u16)vs;
	m->PixelClock = pclk;
}

int init_card(struct BoardInfo *bi)
{
	volatile u32 *ri = RTGINFO;
	u32 w = ri[RI_W], h = ri[RI_H];
	char *p;
	int i;

	bi->BoardName = "Mac";
	bi->BoardType = BT_Reserved;
	bi->PaletteChipType = 0;
	bi->GraphicsControllerType = 0;
	bi->BitsPerCannon = 8;
	bi->RGBFormats = (u16)card_formats;
	bi->SoftSpriteFlags = (u16)card_formats;   /* no hardware sprite: rtg.library draws the pointer */
	for (i = 0; i < MAXMODES; i++) {
		bi->MaxHorValue[i] = 0x4000; bi->MaxVerValue[i] = 0x4000;
		bi->MaxHorResolution[i] = (u16)w; bi->MaxVerResolution[i] = (u16)h;
		bi->PixelClockCount[i] = 1;
	}
	/* the "switch" is the cartridge renderer: rtg.library calls SetSwitch when an RTG or a chipset
	 * screen comes to front */
	bi->Flags = (bi->Flags & ~(BIF_HARDWARESPRITE | BIF_VBLANKINTERRUPT | BIF_BLITTER | BIF_VGASCREENSPLIT | BIF_CACHEMODECHANGE))
		| BIF_INDISPLAYCHAIN | BIF_GRANTDIRECTACCESS | BIF_NOMEMORYMODEMIX | BIF_INTERNALMODESONLY;

	bi->SetSwitch = cb_SetSwitch;
	bi->SetColorArray = cb_SetColorArray;
	bi->SetDAC = cb_nop;
	bi->SetGC = cb_SetGC;
	bi->SetPanning = cb_SetPanning;
	bi->CalculateBytesPerRow = cb_CalcBPR;
	bi->CalculateMemory = cb_CalcMem;
	bi->GetCompatibleFormats = cb_GetCompat;
	bi->SetDisplay = cb_nop;
	bi->ResolvePixelClock = cb_ResolvePC;
	bi->GetPixelClock = cb_GetPC;
	bi->SetClock = cb_nop;
	bi->SetMemoryMode = cb_nop;
	bi->SetWriteMask = cb_nop;
	bi->SetClearMask = cb_nop;
	bi->SetReadPlane = cb_nop;
	bi->WaitVerticalSync = cb_nop;
	bi->SetInterrupt = cb_zero;
	bi->WaitBlitter = cb_nop;
	bi->GetVSyncState = cb_zero;
	bi->SetDPMSLevel = cb_nop;
	bi->ResetChip = cb_nop;
	/* drawing: rtg.library has put its CPU routines into both entries of each pair before InitCard */
	bi->blit[BLIT_FillRect] = cb_FillRect;
	bi->blit[BLIT_BlitRect] = cb_BlitRect;
	bi->blit[BLIT_BlitPlanar2Chunky] = cb_BlitPlanar2Chunky;
	/* video RAM alone: board memory chunks on 32-byte steps for the DAFB video base (card.S) */
	if (!shadow && bi->AllocCardMem && !acm_orig) { acm_orig = bi->AllocCardMem; bi->AllocCardMem = cb_AllocCardMem; }

	/* the one mode: the Mac (boot ROM / qemu) programs the timing; the card describes it, since
	 * rtg.library derives the refresh the display database and ScreenMode show from it
	 * (PixelClock / (HorTotal x VerTotal)): with total = visible size, 640x480 at 30.24 MHz said
	 * "99Hz". mac_timing() gives the Apple timing of the resolution the Mac runs. */
	mode.Active = 1;
	mode.Width = (u16)w; mode.Height = (u16)h; mode.Depth = (u8)(bpp == 1 ? 8 : bpp == 2 ? 15 : 32);
	mac_timing(&mode, w, h);
	mode.Numerator = 98; mode.Denominator = 14;
	card_pclk = mode.PixelClock;

	res.P96ID[0] = 'P'; res.P96ID[1] = '9'; res.P96ID[2] = '6'; res.P96ID[3] = '-'; res.P96ID[4] = '0'; res.P96ID[5] = ':';
	p = res.Name; *p++ = 'M'; *p++ = 'a'; *p++ = 'c'; *p++ = ':';
	put_dec(&p, w); *p++ = 'x'; put_dec(&p, h); *p = 0;
	res.Node.name = res.Name;
	res.DisplayID = DISPLAY_ID;
	res.Width = (u16)w; res.Height = (u16)h;
	res.Flags = P96F_PUBLIC;
	res.Modes[bpp == 1 ? CHUNKY : bpp == 2 ? HICOLOR : TRUEALPHA] = &mode;
	res.BoardInfo = bi;
	{       /* AddTail(&bi->ResolutionsList, &res) */
		struct MinList *l = &bi->ResolutionsList;
		struct Node *n = &res.Node, *last = (struct Node *)l->tailpred;
		n->succ = (void *)&l->tail; n->pred = last;
		last->succ = n; l->tailpred = n;
	}
	/* the chipset renderer draws only the visible rows: the save buffer holds those */
	save_size = ri[RI_ROW] * h;
	if (save_size > bi->MemorySize) save_size = bi->MemorySize;
	save = shadow ? 0 : exec_alloc(save_size);
	gfx = exec_openlib("graphics.library", 39);   /* never closed: the card stays loaded */
	dbg("[Mac.card] InitCard: "); dbg(res.Name); dbg(" depth "); dbgx(mode.Depth); dbg(" formats "); dbgx(card_formats); dbg(" flags "); dbgx(bi->Flags);
	dbg(save ? " save buffer " : " no save buffer "); dbgx((u32)save); dbg("\n");
	return -1;
}

/* entries 0..n-1 from an RGB byte table; the DAFB index only restarts from 0 */
static void dafb_load(const u8 *rgb, u32 n)
{
	u32 i;
	DAFB_RESET = 0;
	for (i = 0; i < n * 3; i++) DAFB_LUT = rgb[i];
}

/* the palette the cartridge's chipset renderer expects (cart/vecs.c pix()): clut_mode 1 = RGB332 set
 * by the boot loader, else the Mac standard 8-bit CLUT (6x6x6 cube from white, ramps, black) */
static void renderer_clut(void)
{
	static const u8 ramp[10] = { 0xEE, 0xDD, 0xBB, 0xAA, 0x88, 0x77, 0x55, 0x44, 0x22, 0x11 };
	u32 i, m = RTGINFO[RI_CLUTMODE];
	DAFB_RESET = 0;
	for (i = 0; i < 256; i++) {
		u8 r = 0, g = 0, b = 0;
		if (m == 1) { r = (u8)((i >> 5) * 255 / 7); g = (u8)(((i >> 2) & 7) * 255 / 7); b = (u8)((i & 3) * 85); }
		else if (i < 215) { r = (u8)((5 - i / 36) * 51); g = (u8)((5 - (i / 6) % 6) * 51); b = (u8)((5 - i % 6) * 51); }
		else if (i < 225) r = ramp[i - 215];
		else if (i < 235) g = ramp[i - 225];
		else if (i < 245) b = ramp[i - 235];
		else if (i < 255) r = g = b = ramp[i - 245];
		DAFB_LUT = r; DAFB_LUT = g; DAFB_LUT = b;
	}
}

/* Put card.S abm_wrap on top of rtg.library's AllocBitMap patch, once that patch is in (the LVO no
 * longer jumps into Kickstart). Called from task-context callbacks: rtg.library 3.1 (42.713) and 2.0
 * (40.3945) have both patched by the first board bitmap (CalculateBytesPerRow), which comes before
 * any program can pass an RTG friend; 2.0 calls SetSwitch(on) only later. Under Forbid nobody calls
 * the wrapper before abm_orig is set. */
#ifdef RELEASE
static void abm_install_(const char *from)
#else
static void abm_install(const char *from)
#endif
{
	volatile u16 *lvo = (volatile u16 *)((u8 *)gfx - 918);
	u32 cur;
	if (abm_orig || !gfx) return;
	exec_forbid();
	cur = ((u32)lvo[1] << 16) | lvo[2];
	if (!abm_orig && lvo[0] == 0x4EF9 && (cur < 0x00F80000 || cur > 0x00FFFFFF)) {
		abm_orig = cur;
		abm_orig = exec_setfunc(gfx, -918, (void *)abm_wrap);
		dbg("[Mac.card] AllocBitMap wrapper for the V40 picture.datatype (at "); dbg(from);
		dbg("), previous "); dbgx(abm_orig); dbg("\n");
	}
	exec_permit();
}

/* DAFB video base (Apple HardwarePrivateEqu.a DAFB_VidBaseHi/Lo, DepVideoEqu.a DAFBSetVidBaseAddr;
 * MAME dafb.cpp m_base): the byte offset of the first displayed pixel from the start of the video RAM,
 * bits 20:9 in VidBaseHi and bits 8:5 in VidBaseLo. The offset counts bytes at every depth, so a
 * step of the register is 32 bytes: 32 pixels at 8 bits, 16 at 16 bits, 8 at 32 bits. The display
 * starts at the step at or below addr. */
static void dafb_base(u32 addr)
{
	u32 off = (addr - DAFB_VRAM) & 0x1FFFE0u;
	DAFB_BASEHI = off >> 9;
	DAFB_BASELO = (off >> 5) & 15;
}

/* the bitmap in front (SetPanning): its first displayed byte. Board memory in system RAM: that byte and
 * the bytes of one screen for the cartridge's copy into the video RAM. Video RAM alone: the DAFB shows
 * the bitmap where it lies while the RTG display is switched in; the chipset renderer draws at the
 * frame buffer base (set_switch). */
void set_panning(struct BoardInfo *bi, u8 *mem, u32 xoff, u32 yoff)
{
	pan = (u32)mem + yoff * RTGINFO[RI_ROW] + xoff * bpp;
	if (shadow) {
		RTGINFO[RI_SHOWNSIZE] = RTGINFO[RI_ROW] * RTGINFO[RI_H];
		RTGINFO[RI_SHOWN] = pan;
		return;
	}
	if (bi->MoniSwitch) dafb_base(pan);
	dbg("[Mac.card] SetPanning "); dbgx(pan); dbg("\n");
}

u32 set_switch(struct BoardInfo *bi, int state)
{
	u32 old = bi->MoniSwitch;
	state = state ? 1 : 0;
	if ((u32)state == old) return old;
	bi->MoniSwitch = (u16)state;
	/* task context: the renderer runs in the VIA tick and never interleaves with this */
	exec_forbid();                             /* no task (rtg.library's pointer) draws during the copy */
	abm_install("SetSwitch");
	if (state) {
		int back = saved && bi->VisibleBitMap == saved_bm;
		RTGINFO[RI_ACTIVE] = 1;            /* renderer out first, then our picture and colours */
		if (back) {
			copy32((volatile u32 *)bi->MemoryBase, save, save_size);
			/* rtg.library hides its soft sprite before SetSwitch(off), so the saved picture is clean,
			 * but shows it again afterwards into board memory that is the chipset picture by then:
			 * the bitmap's BitMapExtra says BMEF_SPRITESAVED with a save buffer full of chipset
			 * pixels (seen: flags $6001 at SetSwitch(on)). After SetSwitch(on) rtg.library hides
			 * (restores that buffer: a pointer-sized patch of the chipset screen) and shows the
			 * sprite again. With the clean picture back, nothing is saved under a sprite: the flag
			 * goes, the hide restores nothing and the show saves the restored picture.
			 * BitMapExtra.Flags at +44 (boardinfo.h: MinNode, HashChain, Match, BitMap, BoardInfo,
			 * MemChunk, RenderInfo (12), Width, Height). */
			if (bi->BitMapExtra) *(volatile u16 *)((u8 *)bi->BitMapExtra + 44) &= (u16)~BMEF_SPRITESAVED;
		}
		saved = 0;
		if (!shadow && pan) dafb_base(pan);
		if (clut) dafb_load(&bi->CLUT[0][0], 256);
		dbg(back ? "[Mac.card] SetSwitch on, restored bm " : "[Mac.card] SetSwitch on, bm ");
	} else {
		if (save) { copy32(save, (volatile u32 *)bi->MemoryBase, save_size); saved = 1; saved_bm = bi->VisibleBitMap; }
		if (clut) renderer_clut();
		if (!shadow) dafb_base(RTGINFO[RI_FB]);   /* the chipset picture at the frame buffer base */
		RTGINFO[RI_ACTIVE] = 0;            /* renderer redraws everything on its next frame */
		dbg(save ? "[Mac.card] SetSwitch off, saved bm " : "[Mac.card] SetSwitch off (no save buffer), bm ");
	}
	dbgx((u32)bi->VisibleBitMap); dbg("\n");
	exec_permit();
	return old;
}

void set_color_array(struct BoardInfo *bi, u32 start, u32 count)
{
	u32 end = start + count;
	if (!clut || !bi->MoniSwitch) return;      /* loaded from bi->CLUT at the next SetSwitch(on) */
	if (end > 256) end = 256;
	dafb_load(&bi->CLUT[0][0], end);
}

/* Displayable bitmaps must have the Mac's row pitch; anything in the board's format not wider than
 * the screen gets it. Bytes per pixel per RGBFTYPE (libraries/Picasso96.h): CLUT 1, R8G8B8/B8G8R8 3,
 * the 32-bit formats 6..9 4, the 16-bit formats 4, 5, 10..13 and the YUV formats 2. */
u32 calc_bpr(u32 width, u32 format)
{
	u32 b = format == RGBFB_CLUT ? 1 : format == 2 || format == 3 ? 3 : format >= 6 && format <= 9 ? 4 : format ? 2 : 1;
	abm_install("CalculateBytesPerRow");
	if (b == bpp && width <= RTGINFO[RI_W]) return RTGINFO[RI_ROW];
	return (width * b + 15) & ~15u;
}

/* ---- drawing: FillRect, BlitRect and BlitPlanar2Chunky (boardinfo.h; docs/p96.md "Drawing"). The board
 * has no blitter, so these are CPU routines like rtg.library's own, which move one long per three
 * instructions and build each chunky pixel bit by bit from the planes (TB profile of HWProbe SPEED
 * MACCARD). Fills and copies go by unrolled long moves, planar to chunky by a table per plane that turns
 * one plane byte into eight pixel bits. card.S hands over the caller's registers d0-d7/a0-a6 as struct
 * regs. The cases left out (formats other than 8-bit CLUT, a plane mask other than $FF in a fill or
 * copy, a minterm other than copy) return -1, and card.S passes the call unchanged to the *Default entry
 * rtg.library put into the BoardInfo. */
struct regs { u32 d[8]; void *a[7]; };
struct RenderInfo { u8 *Memory; s16 BytesPerRow; s16 pad; u32 RGBFormat; };          /* boardinfo.h */
struct PlanarBM { u16 BytesPerRow, Rows; u8 Flags, Depth; u16 pad; u8 *Planes[8]; };   /* graphics/gfx.h */
#define BLIT_COPY 0x0C           /* BlitPlanar2Chunky minterm "destination = source" (B and C channels) */
typedef int s32;
#define W16(v) ((s32)(s16)(v))

/* n bytes of the pen v (in all four bytes), long writes in between */
static void fill_row(u8 *d, u32 n, u32 v)
{
	u32 *l, k;
	while (((u32)d & 3) && n) { *d++ = (u8)v; n--; }
	l = (u32 *)d;
	for (k = n >> 4; k; k--) { l[0] = v; l[1] = v; l[2] = v; l[3] = v; l += 4; }
	for (k = (n >> 2) & 3; k; k--) *l++ = v;
	d = (u8 *)l;
	for (n &= 3; n; n--) *d++ = (u8)v;
}

/* n bytes from s to d upwards; the destination aligned for long moves (the 68040 reads a misaligned
 * source long in two bus cycles) */
static void copy_up(u8 *d, const u8 *s, u32 n)
{
	u32 *l, k;
	const u32 *m;
	while (((u32)d & 3) && n) { *d++ = *s++; n--; }
	l = (u32 *)d; m = (const u32 *)s;
	for (k = n >> 4; k; k--) { l[0] = m[0]; l[1] = m[1]; l[2] = m[2]; l[3] = m[3]; l += 4; m += 4; }
	for (k = (n >> 2) & 3; k; k--) *l++ = *m++;
	d = (u8 *)l; s = (const u8 *)m;
	for (n &= 3; n; n--) *d++ = *s++;
}

/* the same downwards from the ends: d and s point behind the last byte */
static void copy_down(u8 *d, const u8 *s, u32 n)
{
	u32 *l, k;
	const u32 *m;
	while (((u32)d & 3) && n) { *--d = *--s; n--; }
	l = (u32 *)d; m = (const u32 *)s;
	for (k = n >> 4; k; k--) { l -= 4; m -= 4; l[3] = m[3]; l[2] = m[2]; l[1] = m[1]; l[0] = m[0]; }
	for (k = (n >> 2) & 3; k; k--) *--l = *--m;
	d = (u8 *)l; s = (const u8 *)m;
	for (n &= 3; n; n--) *--d = *--s;
}

#ifdef CHECK                             /* the routines below under other names, compared in the test build */
#define fill_rect fill_rect_
#define blit_rect blit_rect_
#define blit_p2c blit_p2c_
#endif

/* a0 bi, a1 ri, d0.w x, d1.w y, d2.w width, d3.w height, d4 pen, d5.b mask, d7 format */
int fill_rect(struct regs *r)
{
	struct RenderInfo *ri = r->a[1];
	u32 pen = r->d[4] & 0xFF;
	s32 w = W16(r->d[2]), h = W16(r->d[3]), bpr = ri->BytesPerRow;
	u8 *row;
	if (r->d[7] != RGBFB_CLUT || (r->d[5] & 0xFF) != 0xFF) return -1;
	if (w <= 0 || h <= 0) return 0;
	pen |= pen << 8; pen |= pen << 16;
	row = ri->Memory + W16(r->d[1]) * bpr + W16(r->d[0]);
	for (; h; h--, row += bpr) fill_row(row, (u32)w, pen);
	return 0;
}

/* a0 bi, a1 ri, d0.w srcx, d1.w srcy, d2.w dstx, d3.w dsty, d4.w width, d5.w height, d6.b mask,
 * d7 format: a copy inside one bitmap. Rows go from the bottom when the copy moves down; on the same
 * rows a copy to the right runs from the row ends. Two different rows of the rectangle never overlap
 * in memory, since both lie inside one row's BytesPerRow. */
int blit_rect(struct regs *r)
{
	struct RenderInfo *ri = r->a[1];
	s32 sx = W16(r->d[0]), sy = W16(r->d[1]), dx = W16(r->d[2]), dy = W16(r->d[3]);
	s32 w = W16(r->d[4]), h = W16(r->d[5]), bpr = ri->BytesPerRow;
	u32 n = (u32)w;
	u8 *s, *d;
	if (r->d[7] != RGBFB_CLUT || (r->d[6] & 0xFF) != 0xFF) return -1;
	if (w <= 0 || h <= 0) return 0;
	s = ri->Memory + sy * bpr + sx;
	d = ri->Memory + dy * bpr + dx;
	if (dy > sy) {
		s += (h - 1) * bpr; d += (h - 1) * bpr;
		for (; h; h--, s -= bpr, d -= bpr) copy_up(d, s, n);
	} else if (dy == sy && dx > sx) {
		for (; h; h--, s += bpr, d += bpr) copy_down(d + n, s + n, n);
	} else {
		for (; h; h--, s += bpr, d += bpr) copy_up(d, s, n);
	}
	return 0;
}

/* expand[p][b]: the plane byte b (bit 7 = leftmost pixel) as eight pixel bytes with bit p set or clear,
 * as two longs; 16 KB, allocated at the first planar blit */
static u32 (*expand)[256][2];

struct plane { const u8 *src; const u32 (*tab)[2]; };

/* the rows of a planar blit: pixel values from np planes ORed onto the bits of the all-ones planes;
 * off: the bit of the first pixel in its plane byte (each plane byte is then taken from two) */
static inline __attribute__((always_inline)) void p2c_rows(struct plane *pl, u32 np, u32 ones, u32 m, u32 off,
	s32 sbpr, u8 *drow, s32 bpr, s32 w, s32 h)
{
	for (; h; h--, drow += bpr) {
		u8 *d = drow;
		s32 x, i;
		u32 j, k;
		for (x = 0, j = 0; x < w; x += 8, j++) {
			u32 a = ones, b = ones, c = 0;
			for (k = 0; k < np; k++) {
				if (off) {
					c = (u32)(*(const u16 *)(pl[k].src + j) >> (8 - off)) & 0xFF;
					a |= pl[k].tab[c][0];
					b |= pl[k].tab[c][1];
				} else                           /* c keeps bits 8-31 clear */
					__asm__("move.b (%3,%4.l),%2\n\tor.l (%5,%2.l*8),%0\n\tor.l 4(%5,%2.l*8),%1"
					        : "+d" (a), "+d" (b), "+d" (c) : "a" (pl[k].src), "d" (j), "a" (pl[k].tab));
			}
			if (w - x >= 8) {
				if (m != 0xFFFFFFFFu) { a = (a & m) | (((u32 *)d)[0] & ~m); b = (b & m) | (((u32 *)d)[1] & ~m); }
				((u32 *)d)[0] = a; ((u32 *)d)[1] = b; d += 8;
			} else
				for (i = 0; i < w - x; i++, a = a << 8 | b >> 24, b <<= 8, d++) *d = (u8)(((a >> 24) & m) | (*d & ~m));
		}
		for (k = 0; k < np; k++) pl[k].src += sbpr;
	}
}

/* a0 bi, a1 planar BitMap, a2 ri, d0.w srcx, d1.w srcy, d2.w dstx, d3.w dsty, d4.w width, d5.w height,
 * d6.b minterm, d7.b mask: the copy minterm onto an 8-bit bitmap; pixel bits outside the plane mask keep
 * their value (Workbench icons come with mask 3, for example). Plane i gives bit i of the pixel; a plane
 * pointer 0 gives 0 and $FFFFFFFF gives 1 (P96_Driver_Development, BlitPlanar2Chunky), planes from the bitmap's
 * depth on give 0. A plane byte off a byte boundary is read as a word (the 68040 reads it misaligned). */
int blit_p2c(struct regs *r)
{
	struct PlanarBM *bm = r->a[1];
	struct RenderInfo *ri = r->a[2];
	struct plane pl[8];
	u32 depth = bm->Depth > 8 ? 8 : bm->Depth, p, np = 0, ones = 0, off = (u32)r->d[0] & 7;
	u32 m = (r->d[7] & 0xFF) * 0x01010101u;
	s32 sx = W16(r->d[0]), sy = W16(r->d[1]), w = W16(r->d[4]), h = W16(r->d[5]);
	s32 bpr = ri->BytesPerRow, sbpr = bm->BytesPerRow;
	u8 *drow;
	if ((r->d[6] & 0xFF) != BLIT_COPY || ri->RGBFormat != RGBFB_CLUT) return -1;
	if (w <= 0 || h <= 0) return 0;
	if (!expand) {                       /* under Forbid: no other task draws with half a table */
		u32 b, i, (*t)[256][2];
		exec_forbid();
		if (!expand && (t = exec_alloc(sizeof *expand * 8))) {
			for (p = 0; p < 8; p++)
				for (b = 0; b < 256; b++) {
					t[p][b][0] = t[p][b][1] = 0;
					for (i = 0; i < 8; i++)
						if (b & (0x80u >> i)) t[p][b][i >> 2] |= 1u << (24 - 8 * (i & 3) + p);
				}
			expand = t;
		}
		exec_permit();
		if (!expand) return -1;
	}
	for (p = 0; p < depth; p++) {
		u32 a = (u32)bm->Planes[p];
		if (a == 0xFFFFFFFFu) ones |= 0x01010101u << p;
		else if (a) { pl[np].src = (const u8 *)a + sy * sbpr + (sx >> 3); pl[np++].tab = expand[p]; }
	}
	drow = ri->Memory + W16(r->d[3]) * bpr + W16(r->d[2]);
	if (off) p2c_rows(pl, np, ones, m, off, sbpr, drow, bpr, w, h);
	else p2c_rows(pl, np, ones, m, 0, sbpr, drow, bpr, w, h);
	return 0;
}

#ifdef CHECK
/* Test build (make CHECK=1, docs/p96.md): every drawing call also runs rtg.library's routine on the same
 * rectangle, and the two results are compared. The serial log gets the differences, call counts (own
 * routine / all), source offsets off a byte boundary, and the deepest stack use of either routine.
 * The first planar blits run once more from 1..7 source pixels further and once with plane mask $0F;
 * the real call then draws over them. Those extra runs need 4 KB of free stack (IPrefs draws with
 * less than 300 bytes left). */
#undef fill_rect
#undef blit_rect
#undef blit_p2c
extern void call_regs(void *fn, struct regs *r);   /* card.S: fn with the registers of r */
#define CHK_SIZE (2u << 20)
static u8 *chk0, *chk1;
static u32 chk_n[3], chk_own[3], chk_bad, chk_off, chk_depth[3][2];

static void rect_io(u8 *buf, u8 *mem, s32 bpr, s32 nb, s32 h, int out)
{
	s32 i, y;
	for (y = 0; y < h; y++, mem += bpr, buf += nb)
		for (i = 0; i < nb; i++) { if (out) buf[i] = mem[i]; else mem[i] = buf[i]; }
}

/* free stack of the running task below p: ExecBase->ThisTask (276), tc_SPLower (58) */
static u8 *stack_lower(void) { return *(u8 **)(*(u8 **)(*(u8 **)4 + 276) + 58); }

/* stack use of a call made below top: up to 1 KB of free stack painted before, the deepest overwritten
 * byte after (interrupts run on the supervisor stack) */
static u8 *paint(u8 *top)
{
	u8 *lower = stack_lower() + 16, *p = top - 1024 > lower ? top - 1024 : lower < top ? lower : top, *q;
	for (q = p; q < top; q++) *q = 0xA5;
	return p;
}

static void painted(u8 *top, u8 *p, int op, int own)
{
	while (p < top && *p == 0xA5) p++;
	if ((u32)(top - p) > chk_depth[op][own]) {
		chk_depth[op][own] = (u32)(top - p);
		dbg(own ? "[Mac.card] CHECK stack own op " : "[Mac.card] CHECK stack rtg op "); dbgx((u32)op);
		dbg(" "); dbgx((u32)(top - p)); dbg("\n");
	}
}

static void log_regs(const char *s, int op, struct regs *r)
{
	int i;
	dbg(s); dbgx((u32)op); dbg(" d0-d7 ");
	for (i = 0; i < 8; i++) { dbgx(r->d[i]); dbg(" "); }
	dbg("\n");
}

static int check(int op, int (*own)(struct regs *), void *dflt, struct regs *r, u8 *mem, s32 bpr, s32 nb, s32 h)
{
	s32 i, n = nb * h;
	u8 *top = (u8 *)&i - 128, *p;
	int res;
	if (!chk0) { chk0 = exec_alloc(CHK_SIZE); chk1 = exec_alloc(CHK_SIZE); }
	chk_n[op]++;
	if (nb <= 0 || h <= 0 || !chk0 || !chk1 || (u32)n > CHK_SIZE) return own(r);
	rect_io(chk0, mem, bpr, nb, h, 1);
	p = paint(top);
	call_regs(dflt, r);
	painted(top, p, op, 0);
	rect_io(chk1, mem, bpr, nb, h, 1);
	rect_io(chk0, mem, bpr, nb, h, 0);
	p = paint(top);
	res = own(r);
	painted(top, p, op, 1);
	if (res < 0) {                       /* rtg.library's picture stays */
		rect_io(chk1, mem, bpr, nb, h, 0);
		if (chk_n[op] - chk_own[op] <= 8) log_regs("[Mac.card] CHECK left to rtg.library: op ", op, r);
		return 0;
	}
	chk_own[op]++;
	rect_io(chk0, mem, bpr, nb, h, 1);
	for (i = 0; i < n && chk0[i] == chk1[i]; i++) ;
	if (i < n && chk_bad++ < 40) {
		dbg("[Mac.card] CHECK diff at "); dbgx((u32)i); dbg(" own "); dbgx(chk0[i]); dbg(" rtg "); dbgx(chk1[i]);
		log_regs(", op ", op, r);
	}
	if (!((chk_n[0] + chk_n[1] + chk_n[2]) & 63)) {
		dbg("[Mac.card] CHECK calls fill "); dbgx(chk_own[0]); dbg("/"); dbgx(chk_n[0]); dbg(" copy "); dbgx(chk_own[1]);
		dbg("/"); dbgx(chk_n[1]); dbg(" p2c "); dbgx(chk_own[2]); dbg("/"); dbgx(chk_n[2]); dbg(" off "); dbgx(chk_off);
		dbg(" diffs "); dbgx(chk_bad); dbg("\n");
	}
	return 0;
}

int fill_rect(struct regs *r)
{
	struct BoardInfo *bi = r->a[0];
	struct RenderInfo *ri = r->a[1];
	s32 bpr = ri->BytesPerRow;
	return check(0, fill_rect_, bi->blit[BLIT_FillRect + 1], r, ri->Memory + W16(r->d[1]) * bpr + W16(r->d[0]),
	             bpr, W16(r->d[2]), W16(r->d[3]));
}

int blit_rect(struct regs *r)
{
	struct BoardInfo *bi = r->a[0];
	struct RenderInfo *ri = r->a[1];
	s32 bpr = ri->BytesPerRow;
	return check(1, blit_rect_, bi->blit[BLIT_BlitRect + 1], r, ri->Memory + W16(r->d[3]) * bpr + W16(r->d[2]),
	             bpr, W16(r->d[4]), W16(r->d[5]));
}

/* the extra runs of a planar blit, in a frame of their own: the console draws with little stack left */
static __attribute__((noinline)) void p2c_extra(struct regs *r)
{
	struct BoardInfo *bi = r->a[0];
	struct RenderInfo *ri = r->a[2];
	struct regs v;
	s32 bpr = ri->BytesPerRow;
	u32 k, i;
	for (k = 0; k < 8; k++) {
		for (i = 0; i < 8; i++) v.d[i] = r->d[i];
		for (i = 0; i < 7; i++) v.a[i] = r->a[i];
		if (k) {
			v.d[0] = (r->d[0] & 0xFFFF0000u) | (u16)(W16(r->d[0]) + (s32)k);
			v.d[4] = (u16)(W16(r->d[4]) - (s32)k);
			chk_off++;
		} else
			v.d[7] = 0x0F;
		check(2, blit_p2c_, bi->blit[BLIT_BlitPlanar2Chunky + 1], &v, ri->Memory + W16(v.d[3]) * bpr + W16(v.d[2]),
		      bpr, W16(v.d[4]), W16(v.d[5]));
	}
}

int blit_p2c(struct regs *r)
{
	static u32 extra;
	struct BoardInfo *bi = r->a[0];
	struct RenderInfo *ri = r->a[2];
	s32 bpr = ri->BytesPerRow;
	if (r->d[0] & 7) chk_off++;
	if (extra < 64 && W16(r->d[4]) > 8 && (u8 *)&bpr - stack_lower() > 4096) { extra++; p2c_extra(r); }
	return check(2, blit_p2c_, bi->blit[BLIT_BlitPlanar2Chunky + 1], r, ri->Memory + W16(r->d[3]) * bpr + W16(r->d[2]),
	             bpr, W16(r->d[4]), W16(r->d[5]));
}
#endif
