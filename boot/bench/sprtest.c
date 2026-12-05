/* sprtest: sprite test for the chipset emulation (hardware-banging, run from S:User-Startup with
 * "Run >NIL: sprtest"). After 15 seconds it replaces the display with its own copper lists, one
 * phase after the other, prints "[sprtest] phase N ready" on the cartridge's serial console (RTGINFO[8]
 * puts_, RTGINFO[9] hex at $F7F100, cart/vecs.c) once the phase is on the screen, then the CLXDAT
 * values, and gives the display back at the end. bench/check_sprtest.py has the expected pixels.
 * Display: lores 320 x 256, DIW $2C81-$2CC1, DDF $38-$D0, 4 planes. A sprite at display (x, y) has
 * HSTART $80 + x and VSTART $2C + y: it is shown one lores pixel right of the display window position
 * of its HSTART (HRM "Sprite Hardware", "Horizontal Position": the window starts at sprite pixel 64,
 * the value $40 of SPRxPOS bits 7-0). Shape S (16 pixels): pixels 0-3 colour 1, 4-7 colour 2, 8-11
 * colour 3, 12-15 transparent (DATA $F0F0, DATB $0FF0).
 *   1. Single playfield (plane value 5 in 8-pixel stripes at odd x / 8, else 0), sprite DMA: S at
 *      x 16, 24, 56, 96, 60, 136 (sprites 0-5), attached pair 6/7 at x 176 with the pixel values
 *      0-15; each sprite three times in one DMA list (reuse) at y 20, 100, 180 (20 lines). BPLCON2
 *      $0024 above y 80, $0000 from y 80 (playfield in front), $0010 from y 160 (PF2P 2: sprites
 *      0-3 in front, 4-7 behind). CLXDAT with CLXCON 0, then with CLXCON $1082 (ENSP1, ENBP2,
 *      MVBP2).
 *   2. Manual mode (DMACON SPREN off): the copper writes SPR3POS/CTL/DATB/DATA at y 40 (S at x 100)
 *      and SPR3CTL at y 60; the CPU arms sprite 5 (S at x 200), shown on every line.
 *   3. Dual playfield (BPLCON0 $4600): playfield 1 (planes 1, 3) value (x / 16) & 3, playfield 2
 *      (planes 2, 4) value (x / 32) & 3 on lines with (y / 8) odd, scrolled 4 pixels right
 *      (BPLCON1 $0040). BPLCON2 $0019 (PF1P 1, PF2P 3) above y 128, $004B (PF2PRI, PF2P 1, PF1P 3)
 *      from y 128. S as sprites 0-7 at x 8 + 38 n, y 40 and 170.
 *   4. AGA only (Alice id $23 in VPOSR): phase 1's playfield, FMODE $0004 (32-pixel sprites),
 *      BPLCON4 $008C (even sprites from colour 128, odd sprites and attached pairs from 192), 256
 *      colours (BPLCON3 banks, LOCT). Sprites 0 x 16, 1 x 24, attached pair 2/3 x 80 (pixel values
 *      i & 15), 4 x 140, 5 x 190, 6 x 230, 7 x 270, y 30 and 150 (30 lines); 32-pixel shape S S.
 * Built by "make sprtest" (bench/), position independent, one hunk, no relocations. */
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
/* The library call wrappers are kept out of line: inlined into _start, whose frame GCC addresses
 * through A6 (link a6), the base register in A6 overwrote the frame pointer. */

#define CUST(o) (*(volatile u16 *)(0xDFF000 + (o)))
#define CUSTL(o) (*(volatile u32 *)(0xDFF000 + (o)))
#define RTGINFO ((volatile u32 *)0x00F7F100)
#define BPR 40
#define H 256
#define PLSZ (BPR * H)

static __attribute__((noinline)) void *open_lib(void *exec, const char *name, u32 ver)
{
	register void *a6 __asm__("a6") = exec;
	register const char *a1 __asm__("a1") = name;
	register u32 d0 __asm__("d0") = ver;
	__asm__ volatile("jsr -552(%%a6)" : "+d"(d0), "+a"(a1) : "a"(a6) : "d1", "a0", "memory", "cc");
	return (void *)d0;
}
static __attribute__((noinline)) void close_lib(void *exec, void *lib)
{
	register void *a6 __asm__("a6") = exec;
	register void *a1 __asm__("a1") = lib;
	__asm__ volatile("jsr -414(%%a6)" : "+a"(a1) : "a"(a6) : "d0", "d1", "a0", "memory", "cc");
}
static __attribute__((noinline)) void *alloc_mem(void *exec, u32 size, u32 flags)
{
	register void *a6 __asm__("a6") = exec;
	register u32 d0 __asm__("d0") = size;
	register u32 d1 __asm__("d1") = flags;
	__asm__ volatile("jsr -198(%%a6)" : "+d"(d0), "+d"(d1) : "a"(a6) : "a0", "a1", "memory", "cc");
	return (void *)d0;
}
static __attribute__((noinline)) void free_mem(void *exec, void *p, u32 size)
{
	register void *a6 __asm__("a6") = exec;
	register void *a1 __asm__("a1") = p;
	register u32 d0 __asm__("d0") = size;
	__asm__ volatile("jsr -210(%%a6)" : "+d"(d0), "+a"(a1) : "a"(a6) : "d1", "a0", "memory", "cc");
}
static __attribute__((noinline)) void load_view(void *gfx, void *view)
{
	register void *a6 __asm__("a6") = gfx;
	register void *a1 __asm__("a1") = view;
	__asm__ volatile("jsr -222(%%a6)" : "+a"(a1) : "a"(a6) : "d0", "d1", "a0", "memory", "cc");
}
static __attribute__((noinline)) void wait_tof(void *gfx)
{
	register void *a6 __asm__("a6") = gfx;
	__asm__ volatile("jsr -270(%%a6)" : : "a"(a6) : "d0", "d1", "a0", "a1", "memory", "cc");
}
static __attribute__((noinline)) void dos_delay(void *dos, u32 ticks)
{
	register void *a6 __asm__("a6") = dos;
	register u32 d1 __asm__("d1") = ticks;
	__asm__ volatile("jsr -198(%%a6)" : "+d"(d1) : "a"(a6) : "d0", "a0", "a1", "memory", "cc");
}
static void say(const char *s) { if (RTGINFO[8]) ((void (*)(const char *))RTGINFO[8])(s); }
static void hx(u32 v, int n) { if (RTGINFO[9]) ((void (*)(u32, int))RTGINFO[9])(v, n); }

/* colour register n of phases 1-3 (12 bits): red n & 15, green 3 or 11, blue 15 - (n & 15) */
static u16 col12(int n) { return (u16)((n & 15) << 8 | ((n >> 4) * 8 + 3) << 4 | (15 - (n & 15))); }
/* phase 4: 24-bit colour n */
static u32 col24(u32 n) { return n << 16 | (255 - n) << 8 | ((n * 7) & 255); }

static int pf_value(int ph, int x, int y)
{
	if (ph == 3) {
		int p1 = (x >> 4) & 3, p2 = (y >> 3) & 1 ? (x >> 5) & 3 : 0;
		return (p1 & 1) | (p2 & 1) << 1 | (p1 & 2) << 1 | (p2 & 2) << 2;   /* planes 1 2 3 4 */
	}
	return (x >> 3) & 1 ? 5 : 0;
}
static void draw(u8 *pl, int ph)
{
	int y, xb, b, p;
	for (y = 0; y < H; y++)
		for (xb = 0; xb < BPR; xb++)
			for (p = 0; p < 4; p++) {
				u32 o = 0;
				for (b = 0; b < 8; b++) o |= (u32)((pf_value(ph, xb * 8 + b, y) >> p) & 1) << (7 - b);
				pl[p * PLSZ + y * BPR + xb] = (u8)o;
			}
}

/* one sprite DMA list: n appearances (x, y[i], h lines) with DATA a[], DATB b[] (ww 16-bit words
 * per line: 1 = 16 pixels, 2 = 32), attach bit; returns the end */
static u16 *spr_list(u16 *p, int ww, int x, const int *ys, int n, int h, const u16 *a, const u16 *b, int att)
{
	int i, l, k, hs = 0x80 + x;
	for (i = 0; i < n; i++) {
		int vs = 0x2C + ys[i], ve = vs + h;
		*p++ = (u16)((vs & 0xFF) << 8 | ((hs >> 1) & 0xFF)); for (k = 1; k < ww; k++) *p++ = 0;
		*p++ = (u16)((ve & 0xFF) << 8 | (att ? 0x80 : 0) | ((vs >> 8) & 1) << 2 | ((ve >> 8) & 1) << 1 | (hs & 1));
		for (k = 1; k < ww; k++) *p++ = 0;
		for (l = 0; l < h; l++) { for (k = 0; k < ww; k++) *p++ = a[k]; for (k = 0; k < ww; k++) *p++ = b[k]; }
	}
	for (k = 0; k < 2 * ww; k++) *p++ = 0;
	return p;
}

static u16 *cop_head(u16 *c, u8 *pl, u16 con0, u16 con1, u16 con2, u16 fmode, u16 con4, u16 **sp)
{
	int i;
	*c++ = 0x100; *c++ = con0;
	*c++ = 0x102; *c++ = con1;
	*c++ = 0x104; *c++ = con2;
	*c++ = 0x106; *c++ = 0x0C00;
	*c++ = 0x10C; *c++ = con4;
	*c++ = 0x1FC; *c++ = fmode;
	*c++ = 0x08E; *c++ = 0x2C81;
	*c++ = 0x090; *c++ = 0x2CC1;
	*c++ = 0x092; *c++ = 0x0038;
	*c++ = 0x094; *c++ = 0x00D0;
	*c++ = 0x108; *c++ = 0;
	*c++ = 0x10A; *c++ = 0;
	for (i = 0; i < 4; i++) {
		u32 a = (u32)(pl + i * PLSZ);
		*c++ = (u16)(0x0E0 + 4 * i); *c++ = (u16)(a >> 16);
		*c++ = (u16)(0x0E2 + 4 * i); *c++ = (u16)a;
	}
	for (i = 0; i < 8; i++) {
		u32 a = (u32)sp[i];
		*c++ = (u16)(0x120 + 4 * i); *c++ = (u16)(a >> 16);
		*c++ = (u16)(0x122 + 4 * i); *c++ = (u16)a;
	}
	return c;
}
static u16 *cop_col12(u16 *c)
{
	int n;
	for (n = 0; n < 32; n++) { *c++ = (u16)(0x180 + 2 * n); *c++ = col12(n); }
	return c;
}
static u16 *cop_wait(u16 *c, int line) { *c++ = (u16)((line & 0xFF) << 8 | 0x07); *c++ = 0xFFFE; return c; }
static u16 *cop_end(u16 *c) { *c++ = 0xFFFF; *c++ = 0xFFFE; return c; }

static void show(void *gfx, void *dos, u16 *cop, int ph)
{
	CUSTL(0x080) = (u32)cop; CUST(0x088) = 0;
	dos_delay(dos, 40);
	say("[sprtest] phase "); hx((u32)ph, 1); say(" ready clxdat "); hx(CUST(0x00E), 4); say("\n");
	(void)gfx;
}

#define MEMSZ (4 * PLSZ + 8 * 1024 + 4 * 4096)
__attribute__((section(".text.entry"))) int _start(void)
{
	void *exec = *(void **)4, *gfx, *dos, *oldview;
	static const u16 sa[2] = { 0xF0F0, 0xF0F0 }, sb[2] = { 0x0FF0, 0x0FF0 };
	static const u16 a6[1] = { 0x5555 }, b6[1] = { 0x3333 }, a7[1] = { 0x0F0F }, b7[1] = { 0x00FF };
	static const u16 a2w[2] = { 0x5555, 0x5555 }, b2w[2] = { 0x3333, 0x3333 }, a3w[2] = { 0x0F0F, 0x0F0F }, b3w[2] = { 0x00FF, 0x00FF };
	static const int x1[6] = { 16, 24, 56, 96, 60, 136 }, y1[3] = { 20, 100, 180 }, y3[2] = { 40, 170 }, y4[2] = { 30, 150 };
	static const int x4[8] = { 16, 24, 80, 80, 140, 190, 230, 270 };
	u8 *mem, *pl;
	u16 *cop, *c, *sp[8], *q;
	int i, n, b;
	gfx = open_lib(exec, "graphics.library", 39);
	dos = open_lib(exec, "dos.library", 36);
	if (!gfx || !dos) return 20;
	mem = alloc_mem(exec, MEMSZ, 0x10002);                                  /* MEMF_CHIP | MEMF_CLEAR */
	if (!mem) return 20;
	pl = mem; q = (u16 *)(pl + 4 * PLSZ); cop = (u16 *)(pl + 4 * PLSZ + 4 * 4096);
	dos_delay(dos, 15 * 50);
	say("[sprtest] start\n");
	oldview = *(void **)((u8 *)gfx + 34);                                   /* gb_ActiView */
	load_view(gfx, 0);
	wait_tof(gfx); wait_tof(gfx);

	/* phase 1 */
	draw(pl, 1);
	c = q;
	for (i = 0; i < 6; i++) { sp[i] = c; c = spr_list(c, 1, x1[i], y1, 3, 20, sa, sb, 0); }
	sp[6] = c; c = spr_list(c, 1, 176, y1, 3, 20, a6, b6, 0);
	sp[7] = c; c = spr_list(c, 1, 176, y1, 3, 20, a7, b7, 1);
	c = cop_head(cop, pl, 0x4200, 0, 0x0024, 0, 0x0011, sp);
	c = cop_col12(c);
	c = cop_wait(c, 0x2C + 80); *c++ = 0x104; *c++ = 0x0000;
	c = cop_wait(c, 0x2C + 160); *c++ = 0x104; *c++ = 0x0010;
	cop_end(c);
	CUST(0x098) = 0;
	CUST(0x096) = 0x8220;                                                   /* DMAEN, SPREN */
	show(gfx, dos, cop, 1);
	CUST(0x098) = 0x1082;
	dos_delay(dos, 10);
	say("[sprtest] phase 1 clxcon 1082 clxdat "); hx(CUST(0x00E), 4); say("\n");
	CUST(0x098) = 0;
	dos_delay(dos, 150);

	/* phase 2: manual mode */
	for (i = 0; i < 8; i++) sp[i] = q + 2040;                               /* 0/0: no sprite */
	q[2040] = q[2041] = 0;
	c = cop_head(cop, pl, 0x4200, 0, 0x0024, 0, 0x0011, sp);
	c = cop_col12(c);
	c = cop_wait(c, 0x2C + 40);
	*c++ = 0x158; *c++ = (u16)(((0x80 + 100) >> 1) & 0xFF);
	*c++ = 0x15A; *c++ = (u16)((0x80 + 100) & 1);
	*c++ = 0x15E; *c++ = 0x0FF0;
	*c++ = 0x15C; *c++ = 0xF0F0;
	c = cop_wait(c, 0x2C + 60);
	*c++ = 0x15A; *c++ = (u16)((0x80 + 100) & 1);
	cop_end(c);
	CUST(0x096) = 0x0020;                                                   /* SPREN off */
	CUST(0x168) = (u16)(((0x80 + 200) >> 1) & 0xFF);
	CUST(0x16A) = (u16)((0x80 + 200) & 1);
	CUST(0x16E) = 0x0FF0;
	CUST(0x16C) = 0xF0F0;
	show(gfx, dos, cop, 2);
	dos_delay(dos, 150);
	CUST(0x16A) = 0;                                                        /* sprite 5 disarmed */
	CUST(0x096) = 0x8020;

	/* phase 3: dual playfield */
	draw(pl, 3);
	c = q;
	for (i = 0; i < 8; i++) { sp[i] = c; c = spr_list(c, 1, 8 + 38 * i, y3, 2, 20, sa, sb, 0); }
	c = cop_head(cop, pl, 0x4600, 0x0040, 0x0019, 0, 0x0011, sp);
	c = cop_col12(c);
	c = cop_wait(c, 0x2C + 128); *c++ = 0x104; *c++ = 0x004B;
	cop_end(c);
	show(gfx, dos, cop, 3);
	dos_delay(dos, 150);

	/* phase 4: AGA sprite colour banks, 32-pixel sprites */
	if (((CUST(0x004) >> 8) & 0x7F) == 0x23) {
		draw(pl, 1);
		c = q;
		for (i = 0; i < 8; i++) {
			sp[i] = c;
			if (i == 2) c = spr_list(c, 2, x4[i], y4, 2, 30, a2w, b2w, 0);
			else if (i == 3) c = spr_list(c, 2, x4[i], y4, 2, 30, a3w, b3w, 1);
			else c = spr_list(c, 2, x4[i], y4, 2, 30, sa, sb, 0);
		}
		c = cop_head(cop, pl, 0x4200, 0, 0x0024, 0x0004, 0x008C, sp);
		for (b = 0; b < 8; b++) {
			*c++ = 0x106; *c++ = (u16)(b << 13 | 0x0C00);                  /* bank b, LOCT 0: high nibbles */
			for (n = 0; n < 32; n++) {
				u32 v = col24((u32)(b * 32 + n));
				*c++ = (u16)(0x180 + 2 * n); *c++ = (u16)(((v >> 12) & 0xF00) | ((v >> 8) & 0x0F0) | ((v >> 4) & 0x00F));
			}
			*c++ = 0x106; *c++ = (u16)(b << 13 | 0x0E00);                  /* LOCT 1: low nibbles */
			for (n = 0; n < 32; n++) {
				u32 v = col24((u32)(b * 32 + n));
				*c++ = (u16)(0x180 + 2 * n); *c++ = (u16)(((v >> 8) & 0xF00) | ((v >> 4) & 0x0F0) | (v & 0x00F));
			}
		}
		*c++ = 0x106; *c++ = 0x0C00;
		cop_end(c);
		show(gfx, dos, cop, 4);
		dos_delay(dos, 150);
	} else say("[sprtest] phase 4 skipped (no AGA)\n");

	/* give the display back */
	CUSTL(0x080) = *(u32 *)((u8 *)gfx + 38); CUST(0x088) = 0;              /* gb_copinit */
	load_view(gfx, oldview);
	wait_tof(gfx); wait_tof(gfx);
	say("[sprtest] done\n");
	free_mem(exec, mem, MEMSZ);
	close_lib(exec, dos);
	close_lib(exec, gfx);
	return 0;
}
