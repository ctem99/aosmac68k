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
#define M16_DEFINE
#include "../move16.h"

extern void cb_SetSwitch(void), cb_SetColorArray(void), cb_SetGC(void), cb_SetPanning(void), cb_CalcBPR(void),
	cb_CalcMem(void), cb_GetCompat(void), cb_ResolvePC(void), cb_GetPC(void), cb_nop(void), cb_zero(void),
	cb_AllocCardMem(void);
extern void *acm_orig;                   /* card.S: rtg.library's AllocCardMem under cb_AllocCardMem */
extern void cb_FillRect(void), cb_InvertRect(void), cb_BlitRect(void), cb_BlitTemplate(void), cb_BlitPattern(void),
	cb_BlitPlanar2Chunky(void), cb_BlitPlanar2Direct(void);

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
extern void exec_cacheclear(void);       /* card.S: CacheClearU */
extern void cb_MaskCopy8(void), cb_MaskCopyD(void);   /* card.S: mask_copy8, mask_copyd; every register kept */
static void patch_mask_copy(struct BoardInfo *bi);
static void patch_ps(u8 *h0, u8 *h1);
extern void abm_wrap(void);              /* card.S: AllocBitMap wrapper for the V40 picture.datatype */
extern u32 abm_orig;
static void *gfx;
static void copy32(volatile u32 *d, const volatile u32 *s, u32 bytes)
{
	u32 n = bytes >> 2;
	if (m16_copy((u32)d, (u32)s, bytes)) return;           /* by MOVE16 lines when the two meet (../move16.h) */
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
	if (d == 24 || d == 32) d = 16;          /* test build (make FAKE16=1): R5G5B5 on the 32-bit frame buffer (picture garbled) */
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
	bi->blit[BLIT_InvertRect] = cb_InvertRect;
	bi->blit[BLIT_BlitRect] = cb_BlitRect;
	bi->blit[BLIT_BlitTemplate] = cb_BlitTemplate;
	bi->blit[BLIT_BlitPattern] = cb_BlitPattern;
	bi->blit[BLIT_BlitPlanar2Chunky] = cb_BlitPlanar2Chunky;
	bi->blit[BLIT_BlitPlanar2Direct] = cb_BlitPlanar2Direct;
	patch_mask_copy(bi);                 /* the soft sprite's masked copy and its move */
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

/* ---- drawing: FillRect, InvertRect, BlitRect, BlitTemplate, BlitPattern, BlitPlanar2Chunky and
 * BlitPlanar2Direct (boardinfo.h; docs/p96.md "Drawing"). The board has no blitter, so these are CPU
 * routines like rtg.library's own. rtg.library 40.3945 calls the BoardInfo entries for every bitmap it
 * keeps a BitMapExtra for, on the board or in system RAM, with the bitmap's RGBFTYPE in d7 (its fill
 * dispatcher: hunk 4 + $7C14; RGBFB_CLUT at + $8242, a pen through the colour table otherwise). Its own
 * routines move one long per three instructions, take 17 instructions for a row of two pixels and test
 * template and pattern bits one by one (TB profiles of HWProbe SPEED MACCARD and WORKBENCH). card.S hands
 * over the caller's registers d0-d7/a0-a6 as struct regs. Handled: fills, inversions, copies and planar
 * blits in the three formats the card offers, templates and patterns at 8 bits. The cases left out
 * (another format, a plane mask other than $FF, a planar minterm other than copy, the draw modes with
 * JAM2 and COMPLEMENT together) return -1, and card.S passes the call unchanged to the *Default entry
 * rtg.library put into the BoardInfo. */
struct regs { u32 d[8]; void *a[7]; };
struct RenderInfo { u8 *Memory; s16 BytesPerRow; s16 pad; u32 RGBFormat; };          /* boardinfo.h */
struct PlanarBM { u16 BytesPerRow, Rows; u8 Flags, Depth; u16 pad; u8 *Planes[8]; };   /* graphics/gfx.h */
struct Template { u8 *Memory; s16 BytesPerRow; u8 XOffset, DrawMode; u32 FgPen, BgPen; };   /* boardinfo.h */
struct Pattern { u8 *Memory; u16 XOffset, YOffset; u32 FgPen, BgPen; u8 Size, DrawMode; };  /* boardinfo.h */
struct ColorIndexMapping { u32 ColorMask; u32 Colors[256]; };                               /* boardinfo.h */
#define BLIT_COPY 0x0C           /* planar minterm "destination = source" (B and C channels) */
#define DM_JAM2 1                /* graphics/rastport.h draw modes: JAM1 0, JAM2 1, COMPLEMENT 2, INVERSVID 4 */
#define DM_COMPLEMENT 2
#define DM_INVERSVID 4
typedef int s32;
#define W16(v) ((s32)(s16)(v))
#define INLINE static inline __attribute__((always_inline))

/* bytes per pixel of the formats the card offers (find_card); 0 for every other format */
static u32 px_size(u32 f) { return f == RGBFB_CLUT ? 1 : f == RGBFB_R5G5B5 ? 2 : f == RGBFB_A8R8G8B8 ? 4 : 0; }

/* the bits of a pixel that InvertRect and COMPLEMENT change, as a long of whole pixels (rtg.library
 * 40.3945: the table of longs per RGBFTYPE at hunk 2 + $20E, used by its routines at hunk 1 + $D508
 * and + $DA46) */
static u32 px_inv(u32 f) { return f == RGBFB_CLUT ? 0xFFFFFFFFu : f == RGBFB_R5G5B5 ? 0x7FFF7FFFu : 0x00FFFFFFu; }

/* a pen as a long of whole pixels */
static u32 px_long(u32 pen, u32 size)
{
	if (size == 1) { pen &= 0xFF; pen |= pen << 8; }
	if (size <= 2) { pen &= 0xFFFF; pen |= pen << 16; }
	return pen;
}

/* h rows of n bytes from row on, set to v (xor 0) or changed by v (xor 1); v holds whole pixels. Up to
 * 4 bytes and 8 bytes: one and two accesses per row (window borders and the drag frame are 1 and 2
 * pixels wide). Otherwise a fill by MOVE16 lines (../move16.h m16_fill, rows of 48 bytes or more), else long
 * accesses on an aligned address, 16 in a pass. Pixels off their own boundary go one by one. */
INLINE void rows_op(u8 *row, u32 n, s32 h, s32 bpr, u32 v, const int xor, u32 size)
{
#define PUT(type, p) do { if (xor) *(type *)(p) ^= (type)v; else *(type *)(p) = (type)v; } while (0)
#define PUT4 PUT(u32, l); l++; PUT(u32, l); l++; PUT(u32, l); l++; PUT(u32, l); l++;
	u32 hb, n64, n16, n4, tb, k;
	if (n <= 4) {
		if (n == 1) for (; h; h--, row += bpr) PUT(u8, row);
		else if (n == 2) for (; h; h--, row += bpr) PUT(u16, row);
		else if (n == 4) for (; h; h--, row += bpr) PUT(u32, row);
		else for (; h; h--, row += bpr) { PUT(u16, row); PUT(u8, row + 2); }
		return;
	}
	if (n == 8) {
		for (; h; h--, row += bpr) { PUT(u32, row); PUT(u32, row + 4); }
		return;
	}
	if ((((u32)row & (size - 1)) | ((u32)bpr & 3))) {
		for (; h; h--, row += bpr) {
			u8 *d = row;
			for (k = n / size; k; k--, d += size) { if (size == 1) PUT(u8, d); else if (size == 2) PUT(u16, d); else PUT(u32, d); }
		}
		return;
	}
	if (!xor && m16_fill((u32)row, v, n, (u32)h, (u32)bpr)) return;   /* by MOVE16 lines (../move16.h) */
	hb = (0 - (u32)row) & 3;
	n -= hb; n64 = n >> 6; n16 = (n >> 4) & 3; n4 = (n >> 2) & 3; tb = n & 3;
	for (; h; h--, row += bpr) {
		u8 *d = row;
		u32 *l;
		if (hb) {
			if (hb & 1) { PUT(u8, d); d++; }
			if (hb & 2) { PUT(u16, d); d += 2; }
		}
		l = (u32 *)d;
		for (k = n64; k; k--) { PUT4 PUT4 PUT4 PUT4 }
		for (k = n16; k; k--) { PUT4 }
		for (k = n4; k; k--) { PUT(u32, l); l++; }
		if (tb) {
			d = (u8 *)l;
			if (tb & 2) { PUT(u16, d); d += 2; }
			if (tb & 1) PUT(u8, d);
		}
	}
#undef PUT4
#undef PUT
}

/* n bytes from s to d upwards; the destination aligned for long moves (the 68040 reads a misaligned
 * source long in two bus cycles), eight of them in a pass through the registers (MOVEM). A pass reads
 * its 32 bytes before it writes, so the overlap of a copy within one row is kept. */
#define MOVE4(op) op; op; op; op;
#define MOVEM_REGS "%%d1-%%d7/%%a2"
#define MOVEM_CLOBBER "d1", "d2", "d3", "d4", "d5", "d6", "d7", "a2", "memory"
static void copy_up(u8 *d, const u8 *s, u32 n)
{
	u32 *l, k;
	const u32 *m;
	while (((u32)d & 3) && n) { *d++ = *s++; n--; }
	l = (u32 *)d; m = (const u32 *)s;
	for (k = n >> 5; k; k--)
		__asm__ volatile("movem.l (%1)+," MOVEM_REGS "\n\tmovem.l " MOVEM_REGS ",(%0)\n\tlea 32(%0),%0" : "+a" (l), "+a" (m) : : MOVEM_CLOBBER);
	if (n & 16) { MOVE4(*l++ = *m++) }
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
	for (k = n >> 5; k; k--)
		__asm__ volatile("lea -32(%1),%1\n\tmovem.l (%1)," MOVEM_REGS "\n\tmovem.l " MOVEM_REGS ",-(%0)" : "+a" (l), "+a" (m) : : MOVEM_CLOBBER);
	if (n & 16) { MOVE4(*--l = *--m) }
	for (k = (n >> 2) & 3; k; k--) *--l = *--m;
	d = (u8 *)l; s = (const u8 *)m;
	for (n &= 3; n; n--) *--d = *--s;
}

#ifdef CHECK                             /* the routines below under other names, compared in the test build */
#define fill_rect fill_rect_
#define invert_rect invert_rect_
#define blit_rect blit_rect_
#define blit_template blit_template_
#define blit_pattern blit_pattern_
#define blit_p2c blit_p2c_
#define blit_p2d blit_p2d_
#define mask_copy8 mask_copy8_
#define mask_copyd mask_copyd_
#endif

/* a0 bi, a1 ri, d0.w x, d1.w y, d2.w width, d3.w height, d4 pen (the pixel value), d5.b mask, d7 format */
int fill_rect(struct regs *r)
{
	struct RenderInfo *ri = r->a[1];
	u32 size = px_size(r->d[7]);
	s32 w = W16(r->d[2]), h = W16(r->d[3]), bpr = ri->BytesPerRow;
	if (!size || (r->d[5] & 0xFF) != 0xFF) return -1;
	if (w <= 0 || h <= 0) return 0;
	rows_op(ri->Memory + W16(r->d[1]) * bpr + W16(r->d[0]) * (s32)size, (u32)w * size, h, bpr, px_long(r->d[4], size), 0, size);
	return 0;
}

/* a0 bi, a1 ri, d0.w x, d1.w y, d2.w width, d3.w height, d4.b mask, d7 format. rtg.library's routines
 * for 16 and 32 bits take no mask (hunk 1 + $D508, + $DA46). */
int invert_rect(struct regs *r)
{
	struct RenderInfo *ri = r->a[1];
	u32 size = px_size(r->d[7]);
	s32 w = W16(r->d[2]), h = W16(r->d[3]), bpr = ri->BytesPerRow;
	if (!size || (size == 1 && (r->d[4] & 0xFF) != 0xFF)) return -1;
	if (w <= 0 || h <= 0) return 0;
	rows_op(ri->Memory + W16(r->d[1]) * bpr + W16(r->d[0]) * (s32)size, (u32)w * size, h, bpr, px_inv(r->d[7]), 1, size);
	return 0;
}

/* a0 bi, a1 ri, d0.w srcx, d1.w srcy, d2.w dstx, d3.w dsty, d4.w width, d5.w height, d6.b mask,
 * d7 format: a copy inside one bitmap. Rows go from the bottom when the copy moves down; on the same
 * rows a copy to the right runs from the row ends. Two different rows of the rectangle never overlap
 * in memory, since both lie inside one row's BytesPerRow. rtg.library's BlitRectNoMaskComplete comes
 * here too, for a copy inside one bitmap (hunk 0 + $116C). */
int blit_rect(struct regs *r)
{
	struct RenderInfo *ri = r->a[1];
	u32 size = px_size(r->d[7]);
	s32 sx = W16(r->d[0]), sy = W16(r->d[1]), dx = W16(r->d[2]), dy = W16(r->d[3]);
	s32 w = W16(r->d[4]), h = W16(r->d[5]), bpr = ri->BytesPerRow;
	u32 n = (u32)w * size;
	u8 *s, *d;
	int m16;
	if (!size || (r->d[6] & 0xFF) != 0xFF) return -1;
	if (w <= 0 || h <= 0) return 0;
	s = ri->Memory + sy * bpr + sx * (s32)size;
	d = ri->Memory + dy * bpr + dx * (s32)size;
	/* the rows upward by MOVE16 lines when the two meet (../move16.h): d - s and n are the same for every row */
	m16 = m16_can((u32)d, (u32)s, n);
	if (dy > sy) {
		s += (h - 1) * bpr; d += (h - 1) * bpr;
		for (; h; h--, s -= bpr, d -= bpr) if (m16) m16_lines((u32)d, (u32)s, n); else copy_up(d, s, n);
	} else if (dy == sy && dx > sx) {
		for (; h; h--, s += bpr, d += bpr) copy_down(d + n, s + n, n);
	} else {
		for (; h; h--, s += bpr, d += bpr) if (m16) m16_lines((u32)d, (u32)s, n); else copy_up(d, s, n);
	}
	return 0;
}

/* One row of a template or pattern blit onto 8 bits: w pixels from d on, their bits from the bytes
 * s[k & wrap] (bit 7 first), off bits into the first byte; inv ($FF) turns the bits round (INVERSVID).
 * A set bit gives the pixel fg (JAM1, JAM2) or inverts it (COMPLEMENT); a clear bit gives bg (JAM2).
 * Eight bits at a time, through two masks of four pixels each. The byte after the last one with a
 * used bit is not read. */
INLINE void tp_row(u8 *d, const u8 *s, u32 wrap, u32 off, s32 w, u32 mode, u32 inv, u32 fg, u32 bg)
{
	static const u32 nib[16] = { 0x00000000, 0x000000FF, 0x0000FF00, 0x0000FFFF, 0x00FF0000, 0x00FF00FF, 0x00FFFF00, 0x00FFFFFF,
	                             0xFF000000, 0xFF0000FF, 0xFF00FF00, 0xFF00FFFF, 0xFFFF0000, 0xFFFF00FF, 0xFFFFFF00, 0xFFFFFFFF };
	u32 k, i;
	for (k = 0; w > 0; k++, w -= 8, d += 8) {
		u32 c = s[k & wrap];
		if (off) { c <<= off; if (w > (s32)(8 - off)) c |= s[(k + 1) & wrap] >> (8 - off); }
		c = (c ^ inv) & 0xFF;
		if (w >= 8) {
			u32 m0 = nib[c >> 4], m1 = nib[c & 15], *q = (u32 *)d;
			if (mode == DM_JAM2) { q[0] = (fg & m0) | (bg & ~m0); q[1] = (fg & m1) | (bg & ~m1); }
			else if (!c) ;
			else if (mode == DM_COMPLEMENT) { q[0] ^= m0; q[1] ^= m1; }
			else { q[0] = (q[0] & ~m0) | (fg & m0); q[1] = (q[1] & ~m1) | (fg & m1); }
		} else
			for (i = 0; i < (u32)w; i++, c <<= 1) {
				if (c & 0x80) { if (mode == DM_COMPLEMENT) d[i] ^= 0xFF; else d[i] = (u8)fg; }
				else if (mode == DM_JAM2) d[i] = (u8)bg;
			}
	}
}

/* a0 bi, a1 ri, a2 Template, d0.w x, d1.w y, d2.w width, d3.w height, d4.b mask, d7 format: one bit
 * per pixel, the first at bit XOffset (0..15, bit 7 of a byte first) of each row of BytesPerRow bytes
 * (rtg.library's routine: hunk 1 + $DDB8, draw mode table at + $DE1A indexed by the low three bits).
 * 8 bits only: at 16 and 32 bits rtg.library's bit loop takes fewer instructions for a pixel than a
 * routine of this kind (HWProbe SPEED text, 837 against 1549 us). */
int blit_template(struct regs *r)
{
	struct RenderInfo *ri = r->a[1];
	struct Template *t = r->a[2];
	u32 mode = t->DrawMode & 3, inv = t->DrawMode & DM_INVERSVID ? 0xFF : 0, off = t->XOffset & 7;
	s32 w = W16(r->d[2]), h = W16(r->d[3]), bpr = ri->BytesPerRow, sbpr = t->BytesPerRow;
	const u8 *s = t->Memory + (t->XOffset >> 3);
	u32 fg, bg;
	u8 *d;
	if (r->d[7] != RGBFB_CLUT || mode == 3 || (r->d[4] & 0xFF) != 0xFF) return -1;
	if (w <= 0 || h <= 0) return 0;
	fg = px_long(t->FgPen, 1); bg = px_long(t->BgPen, 1);
	d = ri->Memory + W16(r->d[1]) * bpr + W16(r->d[0]);
	for (; h; h--, d += bpr, s += sbpr) tp_row(d, s, ~0u, off, w, mode, inv, fg, bg);
	return 0;
}

/* a0 bi, a1 ri, a2 Pattern, d0.w x, d1.w y, d2.w width, d3.w height, d4.b mask, d7 format: rows of 16
 * bits, 1 << Size of them, repeated over the rectangle from row YOffset and bit XOffset on
 * (rtg.library's routine: hunk 1 + $D1C4, which turns each row left by XOffset). 8 bits only, as
 * blit_template. */
int blit_pattern(struct regs *r)
{
	struct RenderInfo *ri = r->a[1];
	struct Pattern *p = r->a[2];
	u32 mode = p->DrawMode & 3, inv = p->DrawMode & DM_INVERSVID ? 0xFF : 0;
	u32 last = (1u << p->Size) - 1, y = p->YOffset & last, rot = p->XOffset & 15;
	s32 w = W16(r->d[2]), h = W16(r->d[3]), bpr = ri->BytesPerRow;
	u32 fg, bg;
	u8 *d;
	if (r->d[7] != RGBFB_CLUT || mode == 3 || p->DrawMode > 7 || p->Size > 15 || (r->d[4] & 0xFF) != 0xFF) return -1;
	if (w <= 0 || h <= 0) return 0;
	fg = px_long(p->FgPen, 1); bg = px_long(p->BgPen, 1);
	d = ri->Memory + W16(r->d[1]) * bpr + W16(r->d[0]);
	for (; h; h--, d += bpr, y = (y + 1) & last) {
		u32 v = ((const u16 *)p->Memory)[y];
		u8 pw[2];
		v = v << rot | v >> (16 - rot);
		pw[0] = (u8)(v >> 8); pw[1] = (u8)v;
		tp_row(d, pw, 1, 0, w, mode, inv, fg, bg);
	}
	return 0;
}

/* expand[p][b]: the plane byte b (bit 7 = leftmost pixel) as eight pixel bytes with bit p set or clear,
 * as two longs; 16 KB, allocated at the first planar blit */
static u32 (*expand)[256][2];

struct plane { const u8 *src; const u32 (*tab)[2]; };

INLINE int expand_init(void)
{
	u32 p, b, i, (*t)[256][2];
	if (expand) return 1;
	exec_forbid();                       /* no other task draws with half a table */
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
	return expand != 0;
}

/* the planes of a planar blit from (sx, sy) on: plane i gives bit i of the pixel; a plane pointer 0
 * gives 0 and $FFFFFFFF gives 1 (P96_Driver_Development, BlitPlanar2Chunky), planes from the bitmap's
 * depth on give 0. Returns the number of planes with data; *ones: the bits of the all-ones planes in
 * the four pixels of a long. */
INLINE u32 planes(const struct PlanarBM *bm, s32 sx, s32 sy, struct plane *pl, u32 *ones)
{
	u32 depth = bm->Depth > 8 ? 8 : bm->Depth, p, np = 0;
	*ones = 0;
	for (p = 0; p < depth; p++) {
		u32 a = (u32)bm->Planes[p];
		if (a == 0xFFFFFFFFu) *ones |= 0x01010101u << p;
		else if (a) { pl[np].src = (const u8 *)a + sy * (s32)bm->BytesPerRow + (sx >> 3); pl[np++].tab = expand[p]; }
	}
	return np;
}

/* eight pixel values (a: the first four, b: the others) from byte j of np planes, ORed onto the bits
 * of the all-ones planes; off: the bit of the first pixel in its plane byte (each plane byte is then
 * taken from two, read as a word: the 68040 reads it misaligned) */
#define P2C_EIGHT(pl, np, ones, off, j, a, b) do { \
	u32 k_, c_ = 0; \
	a = ones; b = ones; \
	for (k_ = 0; k_ < np; k_++) { \
		if (off) { \
			c_ = (u32)(*(const u16 *)(pl[k_].src + j) >> (8 - off)) & 0xFF; \
			a |= pl[k_].tab[c_][0]; \
			b |= pl[k_].tab[c_][1]; \
		} else                           /* c_ keeps bits 8-31 clear */ \
			__asm__("move.b (%3,%4.l),%2\n\tor.l (%5,%2.l*8),%0\n\tor.l 4(%5,%2.l*8),%1" \
			        : "+d" (a), "+d" (b), "+d" (c_) : "a" (pl[k_].src), "d" (j), "a" (pl[k_].tab)); \
	} } while (0)

/* the rows of a planar blit onto 8 bits; m: the plane mask in all four bytes */
INLINE void p2c_rows(struct plane *pl, u32 np, u32 ones, u32 m, u32 off, s32 sbpr, u8 *drow, s32 bpr, s32 w, s32 h)
{
	for (; h; h--, drow += bpr) {
		u8 *d = drow;
		s32 x, i;
		u32 j, k;
		for (x = 0, j = 0; x < w; x += 8, j++) {
			u32 a, b;
			P2C_EIGHT(pl, np, ones, off, j, a, b);
			if (w - x >= 8) {
				if (m != 0xFFFFFFFFu) { a = (a & m) | (((u32 *)d)[0] & ~m); b = (b & m) | (((u32 *)d)[1] & ~m); }
				((u32 *)d)[0] = a; ((u32 *)d)[1] = b; d += 8;
			} else
				for (i = 0; i < w - x; i++, a = a << 8 | b >> 24, b <<= 8, d++) *d = (u8)(((a >> 24) & m) | (*d & ~m));
		}
		for (k = 0; k < np; k++) pl[k].src += sbpr;
	}
}

/* the rows of a planar blit onto 16 or 32 bits: each pixel value through the colour table */
INLINE void p2d_rows(struct plane *pl, u32 np, u32 ones, u32 off, s32 sbpr, u8 *drow, s32 bpr, s32 w, s32 h,
	const u32 *col, const u32 size)
{
	for (; h; h--, drow += bpr) {
		u8 *d = drow;
		s32 x, i, n;
		u32 j, k;
		for (x = 0, j = 0; x < w; x += 8, j++, d += 8 * size) {
			u32 a, b;
			P2C_EIGHT(pl, np, ones, off, j, a, b);
			n = w - x;
			if (n >= 8) {
#define EIGHT(type) do { type *q = (type *)d; \
	q[0] = (type)col[a >> 24]; q[1] = (type)col[(a >> 16) & 0xFF]; q[2] = (type)col[(a >> 8) & 0xFF]; q[3] = (type)col[a & 0xFF]; \
	q[4] = (type)col[b >> 24]; q[5] = (type)col[(b >> 16) & 0xFF]; q[6] = (type)col[(b >> 8) & 0xFF]; q[7] = (type)col[b & 0xFF]; } while (0)
				if (size == 2) EIGHT(u16); else EIGHT(u32);
#undef EIGHT
			} else
				for (i = 0; i < n; i++, a = a << 8 | b >> 24, b <<= 8) {
					if (size == 2) ((u16 *)d)[i] = (u16)col[a >> 24]; else ((u32 *)d)[i] = col[a >> 24];
				}
		}
		for (k = 0; k < np; k++) pl[k].src += sbpr;
	}
}

/* a0 bi, a1 planar BitMap, a2 ri, d0.w srcx, d1.w srcy, d2.w dstx, d3.w dsty, d4.w width, d5.w height,
 * d6.b minterm, d7.b mask: the copy minterm onto an 8-bit bitmap; pixel bits outside the plane mask keep
 * their value (Workbench icons come with mask 3, for example) */
int blit_p2c(struct regs *r)
{
	struct PlanarBM *bm = r->a[1];
	struct RenderInfo *ri = r->a[2];
	struct plane pl[8];
	u32 np, ones, off = (u32)r->d[0] & 7;
	u32 m = (r->d[7] & 0xFF) * 0x01010101u;
	s32 w = W16(r->d[4]), h = W16(r->d[5]);
	s32 bpr = ri->BytesPerRow, sbpr = bm->BytesPerRow;
	u8 *drow;
	if ((r->d[6] & 0xFF) != BLIT_COPY || ri->RGBFormat != RGBFB_CLUT) return -1;
	if (w <= 0 || h <= 0) return 0;
	if (!expand_init()) return -1;
	np = planes(bm, W16(r->d[0]), W16(r->d[1]), pl, &ones);
	drow = ri->Memory + W16(r->d[3]) * bpr + W16(r->d[2]);
	if (off) p2c_rows(pl, np, ones, m, off, sbpr, drow, bpr, w, h);
	else p2c_rows(pl, np, ones, m, 0, sbpr, drow, bpr, w, h);
	return 0;
}

/* a0 bi, a1 planar BitMap, a2 ri, a3 ColorIndexMapping, d0.w srcx, d1.w srcy, d2.w dstx, d3.w dsty,
 * d4.w width, d5.w height, d6.b minterm, d7.b mask: the copy minterm with every plane onto a 16-bit
 * or 32-bit bitmap */
int blit_p2d(struct regs *r)
{
	struct PlanarBM *bm = r->a[1];
	struct RenderInfo *ri = r->a[2];
	const u32 *col = ((struct ColorIndexMapping *)r->a[3])->Colors;
	struct plane pl[8];
	u32 np, ones, off = (u32)r->d[0] & 7, size = px_size(ri->RGBFormat);
	s32 w = W16(r->d[4]), h = W16(r->d[5]);
	s32 bpr = ri->BytesPerRow, sbpr = bm->BytesPerRow;
	u8 *drow;
	if ((r->d[6] & 0xFF) != BLIT_COPY || (r->d[7] & 0xFF) != 0xFF || size < 2) return -1;
	if (w <= 0 || h <= 0) return 0;
	if (!expand_init()) return -1;
	np = planes(bm, W16(r->d[0]), W16(r->d[1]), pl, &ones);
	drow = ri->Memory + W16(r->d[3]) * bpr + W16(r->d[2]) * (s32)size;
	if (size == 2) p2d_rows(pl, np, ones, off, sbpr, drow, bpr, w, h, col, 2);
	else p2d_rows(pl, np, ones, off, sbpr, drow, bpr, w, h, col, 4);
	return 0;
}

/* ---- pointer: rtg.library 40.3945 draws its soft sprite through a masked copy, one mask bit per pixel
 * and pass: hunk 1 + $ED1A at 8 bits (absolute calls from hunk 4 + $3792, + $93DC, + $BB04 and three
 * more), + $EEA8 for the other formats (a conversion per source and destination format through the
 * table at hunk 1 + $145FC, an operation per destination format through the one at + $EFB2); about
 * 1.9 K and 2 K instructions for a 16 x 16 pointer (docs/p96.md "Pointer"). No BoardInfo entry leads
 * there, so InitCard writes a JMP to card.S cb_MaskCopy8 and cb_MaskCopyD over the first six bytes of
 * each when the code is the expected one: hunk 0 found by two *Default entries (FillRect at + $10DC,
 * BlitRectNoMaskComplete at + $116C), hunk 1 by the segment list (the BPTR before hunk 0's first byte),
 * an FNV-1a hash over the routine (its relocated LEA operand at + $EEC6 as 0, and that operand checked).
 * Both start with MOVEM.L and SUBQ.W #1,D5, six bytes: a trampoline of those and a JMP back runs
 * rtg.library's routine for the cases left to it (mc_tramp, card.S). */
typedef u16 __attribute__((aligned(1), may_alias)) u16a;
typedef u32 __attribute__((aligned(1), may_alias)) u32a;
void *mc_tramp[2];                       /* card.S: rtg.library's routine, 8 bits and other formats */

/* four pixels from s to d where the bits of k say (bit 3: the first pixel); writes only, as the original */
INLINE void mc_nib(u8 *d, const u8 *s, u32 k)
{
	switch (k) {
	case 1: d[3] = s[3]; break;
	case 2: d[2] = s[2]; break;
	case 3: *(u16a *)(d + 2) = *(const u16a *)(s + 2); break;
	case 4: d[1] = s[1]; break;
	case 5: d[1] = s[1]; d[3] = s[3]; break;
	case 6: *(u16a *)(d + 1) = *(const u16a *)(s + 1); break;
	case 7: d[1] = s[1]; *(u16a *)(d + 2) = *(const u16a *)(s + 2); break;
	case 8: d[0] = s[0]; break;
	case 9: d[0] = s[0]; d[3] = s[3]; break;
	case 10: d[0] = s[0]; d[2] = s[2]; break;
	case 11: d[0] = s[0]; *(u16a *)(d + 2) = *(const u16a *)(s + 2); break;
	case 12: *(u16a *)d = *(const u16a *)s; break;
	case 13: *(u16a *)d = *(const u16a *)s; d[3] = s[3]; break;
	case 14: *(u16a *)d = *(const u16a *)s; d[2] = s[2]; break;
	case 15: *(u32a *)d = *(const u32a *)s; break;
	}
}

/* the mask bits of up to 8 pixels of w left from m on, the first at bit 7 - off (off 0..7), as bits 7..0;
 * the mask bytes read are those the original reads */
INLINE u32 mc_bits(const u8 *m, u32 off, s32 w)
{
	u32 b = (u8)((u32)m[0] << off);
	if (off && off + (u32)(w < 8 ? w : 8) > 8) b |= m[1] >> (8 - off);
	return w < 8 ? b & (0xFF00u >> w) : b;
}

/* one row of the plain copy at 8 bits: eight pixels a pass */
static void mc_row(u8 *d, const u8 *s, const u8 *m, u32 off, s32 w)
{
	u32 b;
	for (; w > 0; w -= 8, d += 8, s += 8, m++) {
		if (!(b = mc_bits(m, off, w))) continue;
		if (b == 0xFF) { ((u32a *)d)[0] = ((const u32a *)s)[0]; ((u32a *)d)[1] = ((const u32a *)s)[1]; continue; }
		mc_nib(d, s, b >> 4);
		if (w > 4) mc_nib(d + 4, s + 4, b & 15);
	}
}

/* one row at 8 bits with the source inverted (inv $FF) or a plane mask pm other than $FF, pixel by pixel */
static void mc_row_px(u8 *d, const u8 *s, const u8 *m, u32 off, s32 w, u32 inv, u32 pm)
{
	u32 bit = 0x80u >> off, v;
	for (; w > 0; w--, d++, s++) {
		if (*m & bit) { v = (u32)*s ^ inv; *d = (u8)(pm == 0xFF ? v : (v & pm) | (*d & ~pm)); }
		if (!(bit >>= 1)) { bit = 0x80; m++; }
	}
}

/* one row of the plain copy of 2-byte or 4-byte pixels: eight a pass */
INLINE void mc_row_n(u8 *d, const u8 *s, const u8 *m, u32 off, s32 w, u32 p)
{
	u32 b, i;
	for (; w > 0; w -= 8, d += 8 * p, s += 8 * p, m++) {
		if (!(b = mc_bits(m, off, w))) continue;
		if (p == 4) for (i = 0; b; i++, b = (b << 1) & 0xFF) { if (b & 0x80) ((u32 *)d)[i] = ((const u32 *)s)[i]; }
		else for (i = 0; b; i++, b = (b << 1) & 0xFF) { if (b & 0x80) ((u16 *)d)[i] = ((const u16 *)s)[i]; }
	}
}

/* a0 source RenderInfo, a1 destination RenderInfo, a2 mask plane, d0.w source x, d1.w source y (also
 * those of the mask), d2 destination x, d3.w destination y, d4.w width, d5.w height, d6.b minterm (bits
 * 7..6 clear: the source inverted), d6 bits 15..8 plane mask, d7.w the mask's BytesPerRow; 8 bits (no
 * RGBFormat read). A set mask bit (bit 15 of a mask word first) gives the pixel. The addresses as the
 * original forms them (its source x goes into the low word of d2, so d2's upper word comes into the
 * source address). */
int mask_copy8(struct regs *r)
{
	struct RenderInfo *si = r->a[0], *di = r->a[1];
	u32 sx = (u16)r->d[0], sy = (u16)r->d[1], pm = (r->d[6] >> 8) & 0xFF, inv = r->d[6] & 0xC0 ? 0 : 0xFF;
	u32 sbpr = (u16)si->BytesPerRow, dbpr = (u16)di->BytesPerRow, mbpr = (u16)r->d[7];
	s32 w = W16(r->d[4]), h = W16(r->d[5]);
	const u8 *s, *m;
	u8 *d;
	if (h <= 0 || w <= 0) return 0;
	s = si->Memory + ((r->d[2] & 0xFFFF0000u) | sx) + sy * sbpr;
	d = di->Memory + (u16)r->d[3] * dbpr + r->d[2];
	m = (const u8 *)r->a[2] + sy * mbpr + 2 * (sx >> 4) + ((sx & 15) >> 3);
	sx &= 7;
	for (; h > 0; h--, s += sbpr, d += dbpr, m += mbpr)
		if (!inv && pm == 0xFF) mc_row(d, s, m, sx, w);
		else mc_row_px(d, s, m, sx, w, inv, pm);
	return 0;
}

/* registers as mask_copy8; the formats from the RenderInfos (+ 8), the plane mask not used. Handled: the
 * plain copy with source and destination in the same format of the card's (R5G5B5, A8R8G8B8), where
 * rtg.library's conversion is a plain read (hunk 1 + $14E4C, + $14B1A); everything else -1. */
int mask_copyd(struct regs *r)
{
	struct RenderInfo *si = r->a[0], *di = r->a[1];
	u32 sx = (u16)r->d[0], sy = (u16)r->d[1], mbpr = (u16)r->d[7], f = di->RGBFormat;
	u32 p = f == RGBFB_A8R8G8B8 ? 4 : f == RGBFB_R5G5B5 ? 2 : 0;
	u32 sbpr = (u16)si->BytesPerRow, dbpr = (u16)di->BytesPerRow;
	s32 w = W16(r->d[4]), h = W16(r->d[5]);
	const u8 *s, *m;
	u8 *d;
	if (!p || si->RGBFormat != f || !(r->d[6] & 0xC0)) return -1;
	if (h <= 0 || w <= 0) return 0;
	s = si->Memory + sx * p + sy * sbpr;
	d = di->Memory + (u16)r->d[3] * dbpr + (u16)r->d[2] * p;
	m = (const u8 *)r->a[2] + sy * mbpr + 2 * (sx >> 4) + ((sx & 15) >> 3);
	sx &= 7;
	for (; h > 0; h--, s += sbpr, d += dbpr, m += mbpr)
		if (p == 4) mc_row_n(d, s, m, sx, w, 4);
		else mc_row_n(d, s, m, sx, w, 2);
	return 0;
}

static u32 fnv(const u8 *p, u32 n, u32 zero)   /* FNV-1a over n bytes, the 4 bytes from zero on as 0 (zero >= n: none) */
{
	u32 h = 0x811C9DC5u, i;
	for (i = 0; i < n; i++) h = (h ^ (i - zero < 4 ? 0 : p[i])) * 0x01000193u;
	return h;
}

static void patch_mask_copy(struct BoardInfo *bi)
{
	static const struct { u32 entry, from, len, zero, hash; void (*stub)(void); } t[2] = {
		{ 0xED1A, 0xED1A, 300, 0x10000, 0x893BDF9Cu, cb_MaskCopy8 },
		{ 0xEEA8, 0xEE48, 554, 0xEEC6 - 0xEE48, 0xBAF22B40u, cb_MaskCopyD } };
	static int done;
	u8 *h0 = (u8 *)bi->blit[BLIT_BlitRectNoMaskComplete + 1] - 0x116C, *h1, *f, *q;
	u32 k, i;
	if (done) return;
	done = 1;
	if ((u8 *)bi->blit[BLIT_FillRect + 1] - 0x10DC != h0 || ((u32)h0 & 3)) {
		dbg("[Mac.card] Not patched: rtg.library masked copy (other *Default entries)\n"); return;
	}
	h1 = (u8 *)((*(u32 *)(h0 - 4) << 2) + 4);
	for (k = 0; k < 2; k++) {
		f = h1 + t[k].entry;
		if (fnv(h1 + t[k].from, t[k].len, t[k].zero) != t[k].hash
		    || (k && *(u32 *)(h1 + 0xEEC6) != (u32)(h1 + 0x145FC))) {
			dbg("[Mac.card] Not patched: rtg.library masked copy at "); dbgx((u32)f); dbg(" (other code)\n"); continue;
		}
		if (!(q = exec_alloc(12))) continue;
		for (i = 0; i < 6; i++) q[i] = f[i];          /* MOVEM.L, SUBQ.W #1,D5 */
		*(u16 *)(q + 6) = 0x4EF9; *(u32 *)(q + 8) = (u32)(f + 6);   /* JMP (xxx).L */
		mc_tramp[k] = q;
		exec_forbid();
		*(u16 *)f = 0x4EF9;
		*(u32 *)(f + 2) = (u32)t[k].stub;
		exec_cacheclear();
		exec_permit();
		dbg("[Mac.card] rtg.library masked copy at "); dbgx((u32)f); dbg(" patched\n");
	}
	patch_ps(h0, h1);
}

/* ---- pointer move: rtg.library 40.3945's MoveSprite patch (hunk 4 + $3C38) moves the soft sprite in steps,
 * each a routine of hunk 4: the old background put back (+ $3446, called at + $4038), the new rectangle
 * computed (+ $37E4), the new background saved (+ $334C) and the pointer drawn (+ $35EC). Between the
 * first and the last step the frame buffer holds no pointer, and a frame the DAFB scans then shows none
 * (docs/p96.md "Pointer"). InitCard writes a JMP to card.S cb_PsMove over + $401C (BTST #5,$2C(A2), six
 * bytes: the start of the steps) when the routine is the expected one (FNV-1a hash over + $3C38..+ $4127
 * with its 16 relocated longwords as 0, each of those checked against its target). ps_move runs the steps
 * so that the frame buffer holds a pointer at every moment:
 * - old and new rectangle overlapping: the screen area of both goes into a buffer in RAM, the old
 *   background from the save buffer and the new one into it are copied there (the copies + $3446 and
 *   + $334C make for a bitmap in the card's format with BIF_HASSPRITEBUFFER clear: MouseSaveBuffer with
 *   128 bytes a row, + $3362), + $35EC draws the pointer into it (the bitmap's RenderInfo pointed at the
 *   buffer, under Forbid), and the area goes back to the screen row by row: each pixel goes from the old
 *   picture to the new one in one write;
 * - apart: the new background is saved into a second save buffer, the pointer drawn, the old background
 *   put back, and the second buffer copied into rtg.library's.
 * Frame of the MoveSprite patch (A7 at + $401C): + $36 and + $38 old MouseX and MouseY, + $64 the old
 * MouseRect, + $6C the bounds given to + $37E4; A2 the BitMapExtra, A5 the BoardInfo. + $37E4 limits the
 * rectangle to 32 x 48 pixels, so two overlapping ones fit 64 x 96. */
#define PS_W 64
#define PS_H 96
#define PS_SAVE (128 * 48)
_Static_assert(__builtin_offsetof(struct BoardInfo, Flags) == 0xBA, "BoardInfo Flags");
_Static_assert(__builtin_offsetof(struct BoardInfo, MouseX) == 0x566, "BoardInfo MouseX");
_Static_assert(__builtin_offsetof(struct BoardInfo, MouseRect) == 0x576, "BoardInfo MouseRect");
_Static_assert(__builtin_offsetof(struct BoardInfo, MouseSaveBuffer) == 0x586, "BoardInfo MouseSaveBuffer");
struct prect { s16 x0, y0, x1, y1; };
extern u32 call_regs(void *fn, struct regs *r);   /* card.S: fn with the registers of r, its d0 */
extern void cb_PsMove(void);
void *ps_back;                           /* card.S: hunk 4 + $4106, the end of the soft sprite steps */
static void *ps_hide, *ps_rect, *ps_save, *ps_show;
static u8 *ps_buf, *ps_sbuf;

/* card.S: h rows of n bytes (n up to 259), the first row's destination brought to a longword boundary
 * by up to 3 bytes, the rest of each row as longwords and up to 3 bytes */
extern void ps_copy(u8 *d, s32 dbpr, const u8 *s, s32 sbpr, u32 n, s32 h);

static u32 ps_call(void *fn, struct regs *c, void *a0, void *a1, void *a2, s32 d0, s32 d1)
{
	c->a[0] = a0; c->a[1] = a1; c->a[2] = a2; c->d[0] = (u32)d0; c->d[1] = (u32)d1;
	return call_regs(fn, c);
}

/* r: the registers at + $401C (card.S cb_PsMove), the frame above them */
void ps_move(struct regs *r)
{
	struct BoardInfo *bi = r->a[5];
	u8 *bmx = r->a[2], *fr = (u8 *)(r + 1);
	volatile u16 *fl = (volatile u16 *)(bmx + 0x2C);          /* BitMapExtra flags */
	struct RenderInfo *ri = (struct RenderInfo *)(bmx + 0x1C);
	struct prect *o = (struct prect *)(fr + 0x64), *n = (struct prect *)bi->MouseRect;
	s32 ox = *(s16 *)(fr + 0x36), oy = *(s16 *)(fr + 0x38), mx, my, pb = (s32)px_size(ri->RGBFormat);
	s32 ux0, uy0, uw, uh, rows, k, sbpr;
	struct regs *c = r;                  /* the calls' registers: + $4106 sets A0 and A6 and takes the others from its stack */
	u8 *save0, *scr, *buf, *vb, *mem;
	s16 bpr;

	if (!(*fl & BMEF_SPRITESAVED) || !pb || pb > (s32)bpp || !ps_buf || (bi->Flags & BIF_HASSPRITEBUFFER)) {
		/* rtg.library's order, as + $401C..+ $40A0 */
		if (*fl & BMEF_SPRITESAVED) { ps_call(ps_hide, c, bi, bmx, o, ox, oy); *fl &= 0x9FFF; }
		if (!(u16)ps_call(ps_rect, c, bmx, fr + 0x6C, bmx, 0, 0)) return;
		if (ri->RGBFormat || (*(u8 **)(bmx + 0x10))[5] > 2) *fl |= 0x4000;
		ps_call(ps_save, c, bi, bmx, n, bi->MouseX, bi->MouseY);
		ps_call(ps_show, c, bi, bmx, bmx, 0, 0);
		*fl |= BMEF_SPRITESAVED;
		return;
	}
	exec_forbid();
	if (!(u16)ps_call(ps_rect, c, bmx, fr + 0x6C, bmx, 0, 0)) {   /* new position off the bitmap */
		ps_call(ps_hide, c, bi, bmx, o, ox, oy);
		*fl &= 0x9FFF;
		exec_permit();
		return;
	}
	mx = bi->MouseX; my = bi->MouseY;
	ux0 = o->x0 < n->x0 ? o->x0 : n->x0; uy0 = o->y0 < n->y0 ? o->y0 : n->y0;
	uw = (o->x1 > n->x1 ? o->x1 : n->x1) - ux0 + 1; uh = (o->y1 > n->y1 ? o->y1 : n->y1) - uy0 + 1;
	rows = n->y1 - my + 1;
	if (o->x0 <= n->x1 && n->x0 <= o->x1 && o->y0 <= n->y1 && n->y0 <= o->y1 && uw <= PS_W && uh <= PS_H) {
		/* the buffer gets the screen area of both rectangles; the old background goes from the save
		 * buffer into it and the new one from it into the save buffer (the copies of + $3446 and
		 * + $334C: pixel (x, y) of a rectangle at (y - MouseY) * 128 + (x - MouseX) * pb there), + $35EC
		 * draws the pointer into it, and the area goes back to the screen row by row */
		bpr = ri->BytesPerRow;
		sbpr = PS_W * pb;
		save0 = bi->MouseSaveBuffer;
		scr = ri->Memory + uy0 * bpr + ux0 * pb;
		buf = ps_buf + ((u32)scr & 3);
		vb = buf - uy0 * sbpr - ux0 * pb;
		ps_copy(buf, sbpr, scr, bpr, (u32)(uw * pb), uh);
		ps_copy(vb + o->y0 * sbpr + o->x0 * pb, sbpr, save0 + (o->y0 - oy) * 128 + (o->x0 - ox) * pb, 128,
			(u32)((o->x1 - o->x0 + 1) * pb), o->y1 - o->y0 + 1);
		ps_copy(save0 + (n->y0 - my) * 128 + (n->x0 - mx) * pb, 128, vb + n->y0 * sbpr + n->x0 * pb, sbpr,
			(u32)((n->x1 - n->x0 + 1) * pb), n->y1 - n->y0 + 1);
		mem = ri->Memory;
		ri->Memory = vb;
		ri->BytesPerRow = (s16)sbpr;
		ps_call(ps_show, c, bi, bmx, bmx, 0, 0);
		ri->Memory = mem;
		ri->BytesPerRow = bpr;
		ps_copy(scr, bpr, buf, sbpr, (u32)(uw * pb), uh);
	} else if (rows > 0 && rows * 128 <= PS_SAVE) {
		/* the save buffer: pixel (x, y) of the rectangle at (y - MouseY) * 128 + (x - MouseX) * pb */
		save0 = bi->MouseSaveBuffer;
		bi->MouseSaveBuffer = ps_sbuf;
		ps_call(ps_save, c, bi, bmx, n, mx, my);
		ps_call(ps_show, c, bi, bmx, bmx, 0, 0);
		bi->MouseSaveBuffer = save0;
		ps_call(ps_hide, c, bi, bmx, o, ox, oy);
		k = (n->y0 - my) * 128 + (n->x0 - mx) * pb;
		ps_copy(save0 + k, 128, ps_sbuf + k, 128, (u32)((n->x1 - n->x0 + 1) * pb), n->y1 - n->y0 + 1);
	} else {
		ps_call(ps_hide, c, bi, bmx, o, ox, oy);
		ps_call(ps_save, c, bi, bmx, n, mx, my);
		ps_call(ps_show, c, bi, bmx, bmx, 0, 0);
	}
	*fl |= 0x4000 | BMEF_SPRITESAVED;
	exec_permit();
}

static void patch_ps(u8 *h0, u8 *h1)
{
	/* the relocated longwords of hunk 4 + $3C38..+ $4127: place, hunk, target */
	static const u32 rel[16][3] = {
		{ 0x3C46, 0, 0x900 }, { 0x3C9C, 1, 0x16904 }, { 0x3CEE, 0, 0x904 }, { 0x3D58, 0, 0x914 },
		{ 0x3D8C, 0, 0x914 }, { 0x3DA8, 0, 0x914 }, { 0x3DF2, 1, 0x157F4 }, { 0x3E08, 2, 0x12E },
		{ 0x4004, 1, 0x15F5C }, { 0x4012, 1, 0x1606A }, { 0x403A, 4, 0x3446 }, { 0x404E, 4, 0x37E4 },
		{ 0x408A, 4, 0x334C }, { 0x4096, 4, 0x35EC }, { 0x410C, 0, 0x904 }, { 0x411A, 1, 0x16A12 } };
	u8 *h[5], *f;
	u32 k, i, hash = 0x811C9DC5u, ok = 1;
	h[0] = h0; h[1] = h1;
	for (k = 2; k < 5; k++) h[k] = (u8 *)((*(u32 *)(h[k - 1] - 4) << 2) + 4);
	for (k = 0; k < 16; k++)
		if (*(u32 *)(h[4] + rel[k][0]) != (u32)(h[rel[k][1]] + rel[k][2])) ok = 0;
	for (i = 0x3C38, k = 0; i < 0x4128; i++) {     /* FNV-1a as fnv(), the relocated longwords as 0 */
		if (k < 16 && i >= rel[k][0] + 4) k++;
		hash = (hash ^ (k < 16 && i >= rel[k][0] ? 0 : h[4][i])) * 0x01000193u;
	}
	f = h[4] + 0x401C;
	if (!ok || hash != 0x8936BC4Fu) {
		dbg("[Mac.card] Not patched: rtg.library pointer move at "); dbgx((u32)f); dbg(" (other code)\n"); return;
	}
	ps_hide = h[4] + 0x3446; ps_rect = h[4] + 0x37E4; ps_save = h[4] + 0x334C; ps_show = h[4] + 0x35EC;
	ps_back = h[4] + 0x4106;
	if (!(ps_buf = exec_alloc(PS_W * PS_H * bpp + 4)) || !(ps_sbuf = exec_alloc(PS_SAVE))) {
		ps_buf = 0;
		dbg("[Mac.card] Not patched: rtg.library pointer move (no memory)\n"); return;
	}
	exec_forbid();
	*(u16 *)f = 0x4EF9;
	*(u32 *)(f + 2) = (u32)cb_PsMove;
	exec_cacheclear();
	exec_permit();
	dbg("[Mac.card] rtg.library pointer move at "); dbgx((u32)f); dbg(" patched\n");
}

#ifdef CHECK
/* Test build (make CHECK=1, docs/p96.md): every drawing call also runs rtg.library's routine on the same
 * rectangle, and the two results are compared. The serial log gets the differences, call counts (own
 * routine / all), source offsets off a byte boundary, the deepest stack use of either routine and the
 * least free stack a caller came with (below 2 KB).
 * The first planar, template and pattern blits run again with other arguments (planar: from 1..7 source
 * pixels further and, at 8 bits, with plane mask $0F; template and pattern: the eight draw modes, from
 * other bits of the template or pattern); the real call then draws over them. Those extra runs need
 * 4 KB of free stack (IPrefs draws with less than 300 bytes left). */
#undef fill_rect
#undef invert_rect
#undef blit_rect
#undef blit_template
#undef blit_pattern
#undef blit_p2c
#undef blit_p2d
#undef mask_copy8
#undef mask_copyd
#define CHK_SIZE (2u << 20)
enum { OP_FILL, OP_COPY, OP_P2C, OP_INV, OP_TPL, OP_PAT, OP_P2D, OP_MASK, OP_MASKD, OPS };
static u8 *chk0, *chk1;
static u32 chk_n[OPS], chk_own[OPS], chk_bad, chk_off, chk_depth[OPS][2], chk_all, chk_free[OPS];

/* bytes per pixel per RGBFTYPE (libraries/Picasso96.h), for the rectangle that is compared */
static s32 fmt_bytes(u32 f) { return f == RGBFB_CLUT ? 1 : f == 2 || f == 3 ? 3 : f >= 6 && f <= 9 ? 4 : 2; }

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
	if (op == OP_TPL) { struct Template *t = r->a[2]; dbg("mode "); dbgx(t->DrawMode); dbg(" xoff "); dbgx(t->XOffset); }
	if (op == OP_PAT) { struct Pattern *p = r->a[2]; dbg("mode "); dbgx(p->DrawMode); dbg(" off "); dbgx(((u32)p->XOffset << 16) | p->YOffset); dbg(" size "); dbgx(p->Size); }
	dbg("\n");
}

/* the rectangle of w x h pixels at (x, y) of ri after rtg.library's routine dflt and after own */
static int check(int op, int (*own)(struct regs *), void *dflt, struct regs *r, struct RenderInfo *ri, s32 x, s32 y, s32 w, s32 h)
{
	s32 i, bpr = ri->BytesPerRow, fb = op == OP_MASK ? 1 : fmt_bytes(ri->RGBFormat), nb = w * fb, n = nb * h;
	u8 *top = (u8 *)&i - 128, *p, *mem = ri->Memory + y * bpr + x * fb;
	int res;
	u32 fr = (u32)((u8 *)r + sizeof *r - stack_lower());   /* the caller's free stack at the entry (card.S DRAW) */
	if (!chk0) { chk0 = exec_alloc(CHK_SIZE); chk1 = exec_alloc(CHK_SIZE); }
	if (!chk_n[op] || fr < chk_free[op]) {
		chk_free[op] = fr;
		if (fr < 2048) { dbg("[Mac.card] CHECK free stack op "); dbgx((u32)op); dbg(" "); dbgx(fr); dbg("\n"); }
	}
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
	if (!(++chk_all & 63)) {
		static const char *const nm[OPS] = { " fill ", " copy ", " p2c ", " inv ", " tpl ", " pat ", " p2d ", " mask ", " maskd " };
		dbg("[Mac.card] CHECK calls");
		for (i = 0; i < OPS; i++) { dbg(nm[i]); dbgx(chk_own[i]); dbg("/"); dbgx(chk_n[i]); }
		dbg(" off "); dbgx(chk_off); dbg(" diffs "); dbgx(chk_bad); dbg("\n");
	}
	return 0;
}

static void copy_regs(struct regs *v, const struct regs *r)
{
	u32 i;
	for (i = 0; i < 8; i++) v->d[i] = r->d[i];
	for (i = 0; i < 7; i++) v->a[i] = r->a[i];
}

/* free stack for the extra runs of the first calls */
static int room(void *here, u32 *count) { if (*count >= 64 || (u8 *)here - stack_lower() <= 4096) return 0; ++*count; return 1; }

int fill_rect(struct regs *r)
{
	struct BoardInfo *bi = r->a[0];
	return check(OP_FILL, fill_rect_, bi->blit[BLIT_FillRect + 1], r, r->a[1], W16(r->d[0]), W16(r->d[1]), W16(r->d[2]), W16(r->d[3]));
}

int invert_rect(struct regs *r)
{
	struct BoardInfo *bi = r->a[0];
	return check(OP_INV, invert_rect_, bi->blit[BLIT_InvertRect + 1], r, r->a[1], W16(r->d[0]), W16(r->d[1]), W16(r->d[2]), W16(r->d[3]));
}

int blit_rect(struct regs *r)
{
	struct BoardInfo *bi = r->a[0];
	return check(OP_COPY, blit_rect_, bi->blit[BLIT_BlitRect + 1], r, r->a[1], W16(r->d[2]), W16(r->d[3]), W16(r->d[4]), W16(r->d[5]));
}

/* the extra runs, each in a frame of its own: the console draws with little stack left */
static __attribute__((noinline)) void tpl_extra(struct regs *r)
{
	struct BoardInfo *bi = r->a[0];
	struct Template t;
	struct regs v;
	u32 k;
	for (k = 0; k < 8; k++) {
		copy_regs(&v, r);
		t = *(struct Template *)r->a[2];
		v.a[2] = &t;
		t.DrawMode = (u8)k;
		if (k && t.XOffset + k <= 15 && W16(r->d[2]) > (s32)k) {
			t.XOffset = (u8)(t.XOffset + k);
			v.d[2] = (r->d[2] & 0xFFFF0000u) | (u16)(W16(r->d[2]) - (s32)k);
			chk_off++;
		}
		check(OP_TPL, blit_template_, bi->blit[BLIT_BlitTemplate + 1], &v, v.a[1], W16(v.d[0]), W16(v.d[1]), W16(v.d[2]), W16(v.d[3]));
	}
}

int blit_template(struct regs *r)
{
	static u32 extra;
	struct BoardInfo *bi = r->a[0];
	if (room(&bi, &extra)) tpl_extra(r);
	return check(OP_TPL, blit_template_, bi->blit[BLIT_BlitTemplate + 1], r, r->a[1], W16(r->d[0]), W16(r->d[1]), W16(r->d[2]), W16(r->d[3]));
}

static __attribute__((noinline)) void pat_extra(struct regs *r)
{
	struct BoardInfo *bi = r->a[0];
	struct Pattern p;
	struct regs v;
	u32 k;
	for (k = 0; k < 8; k++) {
		copy_regs(&v, r);
		p = *(struct Pattern *)r->a[2];
		v.a[2] = &p;
		p.DrawMode = (u8)k;
		p.XOffset = (u16)(p.XOffset + 3 * k);
		p.YOffset = (u16)(p.YOffset + k);
		check(OP_PAT, blit_pattern_, bi->blit[BLIT_BlitPattern + 1], &v, v.a[1], W16(v.d[0]), W16(v.d[1]), W16(v.d[2]), W16(v.d[3]));
	}
}

int blit_pattern(struct regs *r)
{
	static u32 extra;
	struct BoardInfo *bi = r->a[0];
	if (room(&bi, &extra)) pat_extra(r);
	return check(OP_PAT, blit_pattern_, bi->blit[BLIT_BlitPattern + 1], r, r->a[1], W16(r->d[0]), W16(r->d[1]), W16(r->d[2]), W16(r->d[3]));
}

/* planar blits again: from 1..7 source pixels further; direct 0: once with plane mask $0F */
static __attribute__((noinline)) void planar_extra(struct regs *r, int direct)
{
	struct BoardInfo *bi = r->a[0];
	struct regs v;
	u32 k;
	for (k = direct ? 1 : 0; k < 8; k++) {
		copy_regs(&v, r);
		if (k) {
			v.d[0] = (r->d[0] & 0xFFFF0000u) | (u16)(W16(r->d[0]) + (s32)k);
			v.d[4] = (u16)(W16(r->d[4]) - (s32)k);
			chk_off++;
		} else
			v.d[7] = 0x0F;
		if (direct) check(OP_P2D, blit_p2d_, bi->blit[BLIT_BlitPlanar2Direct + 1], &v, v.a[2], W16(v.d[2]), W16(v.d[3]), W16(v.d[4]), W16(v.d[5]));
		else check(OP_P2C, blit_p2c_, bi->blit[BLIT_BlitPlanar2Chunky + 1], &v, v.a[2], W16(v.d[2]), W16(v.d[3]), W16(v.d[4]), W16(v.d[5]));
	}
}

int blit_p2c(struct regs *r)
{
	static u32 extra;
	struct BoardInfo *bi = r->a[0];
	if (r->d[0] & 7) chk_off++;
	if (W16(r->d[4]) > 8 && room(&bi, &extra)) planar_extra(r, 0);
	return check(OP_P2C, blit_p2c_, bi->blit[BLIT_BlitPlanar2Chunky + 1], r, r->a[2], W16(r->d[2]), W16(r->d[3]), W16(r->d[4]), W16(r->d[5]));
}

int blit_p2d(struct regs *r)
{
	static u32 extra;
	struct BoardInfo *bi = r->a[0];
	if (r->d[0] & 7) chk_off++;
	if (W16(r->d[4]) > 8 && room(&bi, &extra)) planar_extra(r, 1);
	return check(OP_P2D, blit_p2d_, bi->blit[BLIT_BlitPlanar2Direct + 1], r, r->a[2], W16(r->d[2]), W16(r->d[3]), W16(r->d[4]), W16(r->d[5]));
}

/* the masked copies; the first calls run again with the other minterms and plane masks and from other
 * source pixels, and the rectangle is then put back, since the real call draws only where the mask says */
static __attribute__((noinline)) void mask_extra(struct regs *r, int op)
{
	static const u16 m6[3] = { 0xFF30, 0x0FC0, 0x0F30 };
	static const u8 dx[7] = { 1, 3, 5, 7, 8, 9, 15 };
	static u32 count[2];
	static u8 keep[4096];
	struct regs v;
	struct RenderInfo *ri = r->a[1];
	s32 w = W16(r->d[4]), h = W16(r->d[5]), bpr = ri->BytesPerRow, fb = op == OP_MASK ? 1 : fmt_bytes(ri->RGBFormat), k;
	u8 *mem;
	if (w <= 0 || h <= 0 || w * fb * h > 4096 || !room(&v, &count[op == OP_MASKD])) return;
	mem = ri->Memory + W16(r->d[3]) * bpr + W16(r->d[2]) * fb;
	rect_io(keep, mem, bpr, w * fb, h, 1);
	for (k = 0; k < 10; k++) {
		copy_regs(&v, r);
		if (k < 3) v.d[6] = (v.d[6] & 0xFFFF0000u) | m6[k];
		else { v.d[0] = (v.d[0] & 0xFFFF0000u) | (u16)(r->d[0] + dx[k - 3]); if ((u16)v.d[0] & 7) chk_off++; }
		check(op, op == OP_MASK ? mask_copy8_ : mask_copyd_, mc_tramp[op == OP_MASKD], &v, ri, W16(v.d[2]), W16(v.d[3]), w, h);
	}
	rect_io(keep, mem, bpr, w * fb, h, 0);
}

int mask_copy8(struct regs *r)
{
	mask_extra(r, OP_MASK);
	return check(OP_MASK, mask_copy8_, mc_tramp[0], r, r->a[1], W16(r->d[2]), W16(r->d[3]), W16(r->d[4]), W16(r->d[5]));
}

int mask_copyd(struct regs *r)
{
	mask_extra(r, OP_MASKD);
	return check(OP_MASKD, mask_copyd_, mc_tramp[1], r, r->a[1], W16(r->d[2]), W16(r->d[3]), W16(r->d[4]), W16(r->d[5]));
}
#endif
