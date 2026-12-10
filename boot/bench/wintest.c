/* wintest: a frame of two display windows, as Gloom shows its title: a 5-line hires bar whose window
 * DIWHIGH ends at line $23 (DIWSTRT $1E81, DIWSTOP $23C1, DIWHIGH $2000), then from line $24 a lores
 * view with DIWSTRT $2A81 / DIWSTOP $22C1 (lines $2A-$121; writing DIWSTRT/DIWSTOP drops DIWHIGH's
 * high bits, AGA "DIWHIGH"). The bar is colour 1 = red ($F00), the view colour 1 = green ($0F0), one
 * plane of ones each. The renderer (vecs.c vecs_render) scales the frame by the span of its lines with
 * bitplanes, so the view fills the middle of the Mac screen (tests/run.py test windows). Past line 255
 * the copper's WAIT rule (vecs.c copper_run): WAIT $FF07, then WAIT $FE,$DF, which the copper passes
 * at once (V7-V0 $FF is past $FE), and colour 1 blue ($00F) from line $FF; then WAIT $FF,$DF and WAIT
 * $10,$07, which waits for line $110, and colour 1 magenta ($F0F) from there. It takes the
 * display over 10 s after its start ("[wintest] shown" on the debug console, RTGINFO[8], each such line
 * written before the list it names is set: the renderer's "[vecs] frame" line, which the new list brings
 * at its next frame, would otherwise fall into it), keeps it
 * 10 s, then shows a second frame for 10 s ("[wintest] wrapped"): a display window whose stop lies
 * below its start (DIWSTRT $2C81, DIWSTOP $2C21, then DIWHIGH $0100, which clears stop H8 and keeps
 * stop V8: stop $021, start $081, lines $2C-$12B; DIWHIGH $0000 would clear stop V8 as well and leave
 * no line), as a screen wider than its display gets (its stop past $1FF). The stop is not met after
 * the start, so the window stays open to the line's end (Minimig Denise.v, WinUAE drawing.cpp
 * calchdiw): a lores view of one plane of ones, colour 1 yellow ($FF0) across the screen. Then a third
 * frame for 10 s ("[wintest] wrapped sprites"): DIWSTRT $2CC1, DIWSTOP $2CA1, DIWHIGH $0100 (start $0C1,
 * stop $0A1), the same fetch from $81: on the lines after the window's first it is open from the fetch's
 * start to $A0 and from $C1 to the line's end, closed (colour 0) between; sprite DMA on (DMACON $8220),
 * sprite 0 at H $B0 (inside the closed part) and sprite 1 at H $E0 (in the open part), each 16 pixels of
 * colour 1 (register 17, red $F00) on lines $40-$4F. Sprites are clipped to the display window (HRM
 * "Sprite Hardware", "Horizontal Position"; vecs.c vecs_render, sprite.c spr_pixels): sprite 0 is not
 * shown, sprite 1 is. Then two frames
 * of 6 s each with a copper gradient (the renderer's frame CLUT in the 8-bit mode, analysis/gap-plan.md
 * G6; vecs.c xm_build): a lores view of lines $2C-$12B, one plane, its left half ones and its right half
 * zeros; "[wintest] gradient": colour 0 set every second line to one of 128 colours (grad0) and colour 1
 * every fourth line to one of 64 (grad1), 192 colours that a 2-colour screen's free CLUT entries hold:
 * shown exactly; "[wintest] gradient, too many": both set every line to one of 256 each (over0, over1),
 * more than the CLUT holds: shown through the RGB332 CLUT. Then it gives the display back ("[wintest]
 * done"). Built by "make wintest" (bench/), one hunk. */
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;

#define CUST(o) (*(volatile u16 *)(0xDFF000 + (o)))
#define CUSTL(o) (*(volatile u32 *)(0xDFF000 + (o)))
#define RTGINFO ((volatile u32 *)0x00F7F100)
static void say(const char *s) { if (RTGINFO[8]) ((void (*)(const char *))RTGINFO[8])(s); }

static void *open_lib(void *exec, const char *name, u32 ver)
{
	register void *a6 __asm__("a6") = exec;
	register const char *a1 __asm__("a1") = name;
	register u32 d0 __asm__("d0") = ver;
	__asm__ volatile("jsr -552(%%a6)" : "+d"(d0), "+a"(a1) : "a"(a6) : "d1", "a0", "memory", "cc");
	return (void *)d0;
}
static void close_lib(void *exec, void *lib)
{
	register void *a6 __asm__("a6") = exec;
	register void *a1 __asm__("a1") = lib;
	__asm__ volatile("jsr -414(%%a6)" : "+a"(a1) : "a"(a6) : "d0", "d1", "a0", "memory", "cc");
}
static void *alloc_mem(void *exec, u32 size, u32 flags)
{
	register void *a6 __asm__("a6") = exec;
	register u32 d0 __asm__("d0") = size;
	register u32 d1 __asm__("d1") = flags;
	__asm__ volatile("jsr -198(%%a6)" : "+d"(d0), "+d"(d1) : "a"(a6) : "a0", "a1", "memory", "cc");
	return (void *)d0;
}
static void free_mem(void *exec, void *p, u32 size)
{
	register void *a6 __asm__("a6") = exec;
	register void *a1 __asm__("a1") = p;
	register u32 d0 __asm__("d0") = size;
	__asm__ volatile("jsr -210(%%a6)" : "+d"(d0), "+a"(a1) : "a"(a6) : "d1", "a0", "memory", "cc");
}
static void load_view(void *gfx, void *view)
{
	register void *a6 __asm__("a6") = gfx;
	register void *a1 __asm__("a1") = view;
	__asm__ volatile("jsr -222(%%a6)" : "+a"(a1) : "a"(a6) : "d0", "d1", "a0", "memory", "cc");
}
static void wait_tof(void *gfx)
{
	register void *a6 __asm__("a6") = gfx;
	__asm__ volatile("jsr -270(%%a6)" : : "a"(a6) : "d0", "d1", "a0", "a1", "memory", "cc");
}
static void dos_delay(void *dos, u32 ticks)
{
	register void *a6 __asm__("a6") = dos;
	register u32 d1 __asm__("d1") = ticks;
	__asm__ volatile("jsr -198(%%a6)" : "+d"(d1) : "a"(a6) : "d0", "a0", "a1", "memory", "cc");
}


#define BAR 400                                   /* 80 bytes x 5 lines, hires */
#define VIEW (40 * 256)                           /* lores 320 x 256 (248 lines in the first frame) */
#define COPG (2 * 256 * 16 + 256)                 /* a gradient list: per line a WAIT and two MOVEs, the setup */
/* the gradients' colours (tests/run.py test windows has the same) */
static u16 grad0(u32 j) { return (u16)((j >> 3) << 8 | (15 - (j >> 3)) << 4 | ((j & 7) + 4)); }
static u16 grad1(u32 j) { return (u16)((15 - (j >> 2)) << 8 | ((j & 3) * 4 + 1) << 4 | 9); }
static u16 over0(u32 j) { return (u16)((j >> 4) << 8 | (j & 15) << 4 | 3); }
static u16 over1(u32 j) { return (u16)((15 - (j >> 4)) << 8 | 5 << 4 | (j & 15)); }
/* a lores view of lines $2C-$12B, one plane at pl; colour 0 and 1 set every d0 and d1 lines from c0(L / d0) and
 * c1(L / d1) for display line L */
static u16 *grad_list(u16 *c, u8 *pl, u16 (*c0)(u32), u32 d0, u16 (*c1)(u32), u32 d1)
{
	u32 l, v;
	*c++ = 0x096; *c++ = 0x0020;
	*c++ = 0x100; *c++ = 0x1200; *c++ = 0x102; *c++ = 0; *c++ = 0x104; *c++ = 0x0024;
	*c++ = 0x106; *c++ = 0x0C00; *c++ = 0x10C; *c++ = 0x0011; *c++ = 0x1FC; *c++ = 0;
	*c++ = 0x08E; *c++ = 0x2C81; *c++ = 0x090; *c++ = 0x2CC1;                /* DIWHIGH not written: stop $12C */
	*c++ = 0x092; *c++ = 0x0038; *c++ = 0x094; *c++ = 0x00D0; *c++ = 0x108; *c++ = 0; *c++ = 0x10A; *c++ = 0;
	*c++ = 0x0E0; *c++ = (u16)((u32)pl >> 16); *c++ = 0x0E2; *c++ = (u16)(u32)pl;
	for (l = 0; l < 256; l++) {
		v = 0x2C + l;
		if (v == 0x100) { *c++ = 0xFFDF; *c++ = 0xFFFE; }                      /* late on line $FF: the next WAIT */
		*c++ = (u16)((v & 0xFF) << 8 | 0x07); *c++ = 0xFFFE;
		if (!(l % d0)) { *c++ = 0x180; *c++ = c0(l / d0); }
		if (!(l % d1)) { *c++ = 0x182; *c++ = c1(l / d1); }
	}
	*c++ = 0xFFFF; *c++ = 0xFFFE;
	return c;
}
__attribute__((section(".text.entry"))) int _start(void)
{
	void *exec = *(void **)4, *gfx, *dos, *oldview;
	u8 *mem, *bar, *view;
	u16 *cop, *cop2, *cop3, *cop4, *c;
	u8 *gpl;
	u16 *cop5, *spr;
	u32 size = BAR + VIEW + 1024 + VIEW + 2 * COPG, i, j;
	gfx = open_lib(exec, "graphics.library", 39);
	dos = open_lib(exec, "dos.library", 36);
	if (!gfx || !dos) return 20;
	mem = alloc_mem(exec, size, 0x10002);                                   /* MEMF_CHIP | MEMF_CLEAR */
	if (!mem) return 20;
	bar = mem; view = bar + BAR; cop = (u16 *)(view + VIEW);
	for (i = 0; i < BAR + VIEW; i++) mem[i] = 0xFF;
	gpl = view + VIEW + 1024;                                               /* the gradients' plane: left half ones */
	for (i = 0; i < VIEW; i++) gpl[i] = (i % 40) < 20 ? 0xFF : 0x00;
	cop3 = (u16 *)(gpl + VIEW);
	cop4 = grad_list(cop3, gpl, grad0, 2, grad1, 4);
	grad_list(cop4, gpl, over0, 1, over1, 1);
	c = cop;
	*c++ = 0x096; *c++ = 0x0020;                                            /* sprites off */
	*c++ = 0x100; *c++ = 0x9200; *c++ = 0x102; *c++ = 0; *c++ = 0x104; *c++ = 0x0024;
	*c++ = 0x106; *c++ = 0x0C00; *c++ = 0x10C; *c++ = 0x0011; *c++ = 0x1FC; *c++ = 0;
	*c++ = 0x08E; *c++ = 0x1E81; *c++ = 0x090; *c++ = 0x23C1; *c++ = 0x1E4; *c++ = 0x2000;
	*c++ = 0x092; *c++ = 0x003C; *c++ = 0x094; *c++ = 0x00D4; *c++ = 0x108; *c++ = 0; *c++ = 0x10A; *c++ = 0;
	*c++ = 0x0E0; *c++ = (u16)((u32)bar >> 16); *c++ = 0x0E2; *c++ = (u16)(u32)bar;
	*c++ = 0x180; *c++ = 0x0000; *c++ = 0x182; *c++ = 0x0F00;
	*c++ = 0x2401; *c++ = 0xFFFE;
	*c++ = 0x100; *c++ = 0x1200; *c++ = 0x092; *c++ = 0x0038; *c++ = 0x094; *c++ = 0x00D0;
	*c++ = 0x08E; *c++ = 0x2A81; *c++ = 0x090; *c++ = 0x22C1;
	*c++ = 0x0E0; *c++ = (u16)((u32)view >> 16); *c++ = 0x0E2; *c++ = (u16)(u32)view;
	*c++ = 0x182; *c++ = 0x00F0;
	*c++ = 0xFF07; *c++ = 0xFFFE;                                           /* line $FF */
	*c++ = 0xFEDF; *c++ = 0xFFFE;                                           /* passed at once (Turrican 3) */
	*c++ = 0x182; *c++ = 0x000F;
	*c++ = 0xFFDF; *c++ = 0xFFFE;                                           /* late on line $FF: the next WAIT */
	*c++ = 0x1007; *c++ = 0xFFFE;                                           /* counts from line $100: $110 */
	*c++ = 0x182; *c++ = 0x0F0F;
	*c++ = 0xFFFF; *c++ = 0xFFFE;
	cop2 = c;                                                               /* the wrapped window */
	*c++ = 0x096; *c++ = 0x0020;
	*c++ = 0x100; *c++ = 0x1200; *c++ = 0x102; *c++ = 0; *c++ = 0x104; *c++ = 0x0024;
	*c++ = 0x106; *c++ = 0x0C00; *c++ = 0x10C; *c++ = 0x0011; *c++ = 0x1FC; *c++ = 0;
	*c++ = 0x08E; *c++ = 0x2C81; *c++ = 0x090; *c++ = 0x2C21; *c++ = 0x1E4; *c++ = 0x0100;
	*c++ = 0x092; *c++ = 0x0038; *c++ = 0x094; *c++ = 0x00D0; *c++ = 0x108; *c++ = 0; *c++ = 0x10A; *c++ = 0;
	*c++ = 0x0E0; *c++ = (u16)((u32)view >> 16); *c++ = 0x0E2; *c++ = (u16)(u32)view;
	*c++ = 0x180; *c++ = 0x0000; *c++ = 0x182; *c++ = 0x0FF0;
	*c++ = 0xFFFF; *c++ = 0xFFFE;
	/* the wrapped window with sprites: sprite 0 at H $B0, sprite 1 at H $E0, lines $40-$4F (SPRxPOS $40 | H >> 1,
	 * SPRxCTL $50 << 8 | H & 1), 16 pixels of colour 1 each (SPRxDATA $FFFF, SPRxDATB 0); sprites 2-7 empty */
	spr = c + 2 * 64;                                                       /* after the list below */
	for (i = 0; i < 2; i++) {
		u16 *s = spr + i * 36;
		s[0] = (u16)(0x4000 | (i ? 0xE0 : 0xB0) >> 1); s[1] = 0x5000;
		for (j = 0; j < 16; j++) { s[2 + 2 * j] = 0xFFFF; s[3 + 2 * j] = 0; }
		s[34] = 0; s[35] = 0;
	}
	cop5 = c;
	*c++ = 0x096; *c++ = 0x8220;
	*c++ = 0x100; *c++ = 0x1200; *c++ = 0x102; *c++ = 0; *c++ = 0x104; *c++ = 0x0024;
	*c++ = 0x106; *c++ = 0x0C00; *c++ = 0x10C; *c++ = 0x0011; *c++ = 0x1FC; *c++ = 0;
	*c++ = 0x08E; *c++ = 0x2CC1; *c++ = 0x090; *c++ = 0x2CA1; *c++ = 0x1E4; *c++ = 0x0100;
	*c++ = 0x092; *c++ = 0x0038; *c++ = 0x094; *c++ = 0x00D0; *c++ = 0x108; *c++ = 0; *c++ = 0x10A; *c++ = 0;
	*c++ = 0x0E0; *c++ = (u16)((u32)view >> 16); *c++ = 0x0E2; *c++ = (u16)(u32)view;
	for (i = 0; i < 8; i++) {
		u16 *s = spr + (i < 2 ? i * 36 : 34);                               /* 2-7: sprite 0's end words, 0/0 */
		*c++ = (u16)(0x120 + 4 * i); *c++ = (u16)((u32)s >> 16); *c++ = (u16)(0x122 + 4 * i); *c++ = (u16)(u32)s;
	}
	*c++ = 0x180; *c++ = 0x0000; *c++ = 0x182; *c++ = 0x0FF0; *c++ = 0x1A2; *c++ = 0x0F00;
	*c++ = 0xFFFF; *c++ = 0xFFFE;
	if (c > spr || (u8 *)(spr + 72) > gpl) {                                /* the list and the sprites fit */
		free_mem(exec, mem, size); close_lib(exec, dos); close_lib(exec, gfx);
		say("[wintest] no room for the sprites\n");
		return 20;
	}
	dos_delay(dos, 10 * 50);
	oldview = *(void **)((u8 *)gfx + 34);                                   /* gb_ActiView */
	load_view(gfx, 0);
	wait_tof(gfx); wait_tof(gfx);
	say("[wintest] shown\n");                                              /* before the switch: the renderer's line */
	CUSTL(0x080) = (u32)cop; CUST(0x088) = 0;                              /* on the new list comes after it */
	dos_delay(dos, 10 * 50);
	say("[wintest] wrapped\n");
	CUSTL(0x080) = (u32)cop2; CUST(0x088) = 0;
	dos_delay(dos, 10 * 50);
	say("[wintest] wrapped sprites\n");
	CUSTL(0x080) = (u32)cop5; CUST(0x088) = 0;
	dos_delay(dos, 10 * 50);
	say("[wintest] gradient\n");
	CUSTL(0x080) = (u32)cop3; CUST(0x088) = 0;
	dos_delay(dos, 6 * 50);
	say("[wintest] gradient, too many\n");
	CUSTL(0x080) = (u32)cop4; CUST(0x088) = 0;
	dos_delay(dos, 6 * 50);
	CUSTL(0x080) = *(u32 *)((u8 *)gfx + 38); CUST(0x088) = 0;              /* gb_copinit */
	load_view(gfx, oldview);
	wait_tof(gfx); wait_tof(gfx);
	free_mem(exec, mem, size);
	close_lib(exec, dos);
	close_lib(exec, gfx);
	say("[wintest] done\n");
	return 0;
}
