/* shrtest: super-hires test for the chipset emulation (hardware-banging; ECS Denise or AGA). It
 * replaces the display with its own copper lists, one phase after the other, prints
 * "[shrtest] phase N ready clxdat XXXX" once the phase is on the screen and gives the display back
 * at the end. bench/check_shrtest.py has the expected pixels and CLXDAT values.
 * Output: the cartridge's serial console (RTGINFO[8] puts_, RTGINFO[9] hex at $F7F100, cart/vecs.c);
 * with the argument SER Paula's serial port at 9600 baud (SERPER 368, SERDAT, SERDATR TBE: HRM
 * "Serial Interface"), for a run on an Amiga or in WinUAE.
 * Display: 256 lines from line $2C; bitmaps 1280 x 256 (160 bytes a line). Phases 1-4: BPLCON0 SHRES
 * with FMODE 0, DDFSTRT $3C, DDFSTOP $D4 (80 words; the first fetched pixel is shown 2.5 colour
 * clocks after DDFSTRT, at horizontal position $7D). The narrow window, DIW $A1-$121, shows bitmap
 * pixels 144-655 (512 super-hires pixels); the wide window, DIW $81-$1BD, pixels 16-1279.
 * Bitmap of phases 1-4 (2 planes): the lores pixel B = x / 4 of line y has the 8-bit code
 * (B + 41 * (y / 8)) & 255, whose bits 1-0, 3-2, 5-4, 7-6 are its four super-hires pixels.
 * Colour register n of phases 1, 2 and 4: the upper two bits of the guns (red, green, blue) are the
 * bit pairs of 2n + 1, the lower two those of 2 * ((7n + 3) & 31): every register's upper and lower
 * half is a colour of its own (HRM Appendix C "SuperHires Mode and Denise Color Registers").
 * Sprite shape S (16 pixels): pixels 0-3 colour 1, 4-7 colour 2, 8-11 colour 3, 12-15 transparent
 * (DATA $F0F0, DATB $0FF0). Sprite positions x are in super-hires pixels from the window's left edge.
 *   1. Narrow window, no sprites.
 *   2. Narrow window, sprite DMA: S as sprite 0 at x 40 and sprite 1 at x 58 (y 20, 100, 180; at
 *      y 225 sprite 0 at x -14 and sprite 1 at x 498, across the window's edges), attached pair 2/3
 *      at x 130 with the pixel values 0-15, S as sprite 4 at x -12, 5 at x 500, 6 at x 152, 7 at
 *      x 264 (y 20, 100, 180; 20 lines each). BPLCON2 $0024 above y 80, $0000 from y 80 (playfield
 *      in front), $0008 from y 160 (PF2P 1: sprites 0-1 in front). CLXDAT with CLXCON 0, then with
 *      CLXCON $1041 (ENSP1, ENBP1, MVBP1).
 *   3. Wide window. ECS Denise: the colour registers hold the pens $159, $E63, $5DB, $FE7 and the
 *      sprite pens -, $F26, $2B1, $9F9 in the super-hires encoding of the HRM table (register
 *      4b + a: upper bits of pen a, lower bits of pen b); AGA: the pens as they are. S as sprite 0
 *      at x 402 (y 60, 30 lines).
 *   4. Narrow window, COLOR00 $FFF, BPLCON0 by display line: y 0-63 $2240; y 64-127 $2640 (DBLPF);
 *      y 128-159 $3240 (3 planes) and y 160-191 $D200 (hires, 5 planes): more planes than bitplane
 *      DMA slots, no bitplane DMA; y 192-255 $1240 (1 plane).
 *   5. AGA only (Lisa id $F8 in LISAID): narrow window, 8 planes, FMODE $0003 (64-bit fetches,
 *      DDFSTRT $38, DDFSTOP $D8, modulo -8; bitmap pixels 128-639), pixel value (x + 3y) & 255,
 *      BPLCON4 $A58C (BPLAM $A5; even sprites from colour 128, odd sprites and attached pairs from
 *      192), 256 colours (BPLCON3 banks, LOCT), BPLCON3 SPRES 3 (35 ns sprite pixels): S as sprite
 *      0 at x 41 and 1 at x 50, attached pair 2/3 at x 131, S as sprite 4 at x 201, 5 at x 210, 6 at
 *      x 300, 7 at x 307 (y 20, 100, 180; BPLCON2 as in phase 2).
 * Built by "make shrtest" (bench/), position independent, one hunk, no relocations. */
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
/* The library call wrappers are kept out of line: inlined into a function whose frame GCC addresses
 * through A6 (link a6), the base register in A6 overwrote the frame pointer. */

#define CUST(o) (*(volatile u16 *)(0xDFF000 + (o)))
#define CUSTL(o) (*(volatile u32 *)(0xDFF000 + (o)))
#define RTGINFO ((volatile u32 *)0x00F7F100)
#define BPR 160
#define H 256
#define PLSZ (BPR * H)

/* AmigaDOS enters at the hunk's first instruction with the argument line in A0 and its length in D0 */
__asm__(".section .text.entry\n\t.globl _start\n_start:\n\tmove.l %a0,-(%sp)\n\tbsr run\n\taddq.l #4,%sp\n\trts\n\t.text\n");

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
static int ser;                                       /* output on Paula's serial port */
static void ser_put(char c) { while (!(CUST(0x018) & 0x2000)) ; CUST(0x030) = (u16)(0x100 | (u8)c); }
static void say(const char *s)
{
	if (!ser) { if (RTGINFO[8]) ((void (*)(const char *))RTGINFO[8])(s); return; }
	for (; *s; s++) { if (*s == '\n') ser_put('\r'); ser_put(*s); }
}
static void hx(u32 v, int n)
{
	if (!ser) { if (RTGINFO[9]) ((void (*)(u32, int))RTGINFO[9])(v, n); return; }
	while (n--) { u32 d = (v >> (4 * n)) & 15; ser_put((char)(d < 10 ? '0' + d : 'a' + d - 10)); }
}

/* colour register n of phases 1, 2 and 4 (12 bits) */
static u16 col_a(int n)
{
	u32 up = (u32)(2 * n + 1) & 63, lo = 2 * ((u32)(7 * n + 3) & 31);
	return (u16)((((up >> 4) & 3) << 2 | ((lo >> 4) & 3)) << 8 | (((up >> 2) & 3) << 2 | ((lo >> 2) & 3)) << 4 | ((up & 3) << 2 | (lo & 3)));
}
/* phase 5: 24-bit colour n */
static u32 col24(u32 n) { return n << 16 | (255 - n) << 8 | ((n * 7) & 255); }

static int pf_value(int ph, int x, int y)
{
	if (ph == 5) return (x + 3 * y) & 255;
	return ((((x >> 2) + 41 * (y >> 3)) & 255) >> (2 * (x & 3))) & 3;
}
static void draw(u8 *pl, int ph, int np)
{
	int y, xb, b, p;
	for (y = 0; y < H; y++)
		for (xb = 0; xb < BPR; xb++) {
			u8 o[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
			for (b = 0; b < 8; b++) {
				int v = pf_value(ph, xb * 8 + b, y);
				for (p = 0; p < np; p++) o[p] |= (u8)(((v >> p) & 1) << (7 - b));
			}
			for (p = 0; p < np; p++) pl[p * PLSZ + y * BPR + xb] = o[p];
		}
}

/* one sprite DMA list: n appearances, each h lines of DATA a, DATB b from display line ys[i], xs[i]
 * super-hires pixels (35 ns) right of the left edge of a display window that starts at hs. A sprite
 * with the horizontal position H is shown one lores pixel right of the display window position H
 * (HRM "Sprite Hardware", "Horizontal Position": the window from DIWSTRT $81 starts at sprite pixel
 * 64, the value $40 of SPRxPOS bits 7-0, position $80). SPRxPOS bits 7-0 and SPRxCTL bit 0: 140 ns
 * units; SPRxCTL bit 4: 70 ns, bit 3: 35 ns (HRM Appendix C "SuperHires 70ns Sprite Positioning";
 * bit 3: AGA). Returns the end. */
static u16 *spr_list(u16 *p, int hs, const short *xs, const short *ys, int n, int h, u16 a, u16 b, int att)
{
	int i, l;
	for (i = 0; i < n; i++) {
		int hp = (hs - 1) * 4 + xs[i], vs = 0x2C + ys[i], ve = vs + h;
		*p++ = (u16)((vs & 0xFF) << 8 | ((hp >> 3) & 0xFF));
		*p++ = (u16)((ve & 0xFF) << 8 | (att ? 0x80 : 0) | ((hp >> 1) & 1) << 4 | (hp & 1) << 3 | ((vs >> 8) & 1) << 2 | ((ve >> 8) & 1) << 1 | ((hp >> 2) & 1));
		for (l = 0; l < h; l++) { *p++ = a; *p++ = b; }
	}
	*p++ = 0; *p++ = 0;
	return p;
}

struct head { u16 con0, con2, con3, con4, fmode, diwstrt, diwstop, ddfstrt, ddfstop, mod; int np; };
static u16 *cop_head(u16 *c, u8 *pl, const struct head *h, u16 **sp)
{
	int i;
	*c++ = 0x1FC; *c++ = h->fmode;
	*c++ = 0x100; *c++ = h->con0;
	*c++ = 0x102; *c++ = 0;
	*c++ = 0x104; *c++ = h->con2;
	*c++ = 0x106; *c++ = h->con3;
	*c++ = 0x10C; *c++ = h->con4;
	*c++ = 0x08E; *c++ = h->diwstrt;
	*c++ = 0x090; *c++ = h->diwstop;
	*c++ = 0x092; *c++ = h->ddfstrt;
	*c++ = 0x094; *c++ = h->ddfstop;
	*c++ = 0x108; *c++ = h->mod;
	*c++ = 0x10A; *c++ = h->mod;
	for (i = 0; i < h->np; i++) {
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
static u16 *cop_wait(u16 *c, int line) { *c++ = (u16)((line & 0xFF) << 8 | 0x07); *c++ = 0xFFFE; return c; }
static u16 *cop_move(u16 *c, u16 reg, u16 v) { *c++ = reg; *c++ = v; return c; }
static u16 *cop_end(u16 *c) { *c++ = 0xFFFF; *c++ = 0xFFFE; return c; }

/* CLXDAT after n frames of the display as it is (a read clears it: HRM "Collision Detection") */
static u16 clxdat(void *gfx, void *dos, u32 ticks)
{
	wait_tof(gfx); wait_tof(gfx);
	(void)CUST(0x00E);
	dos_delay(dos, ticks);
	return CUST(0x00E);
}
static void show(void *gfx, void *dos, u16 *cop, int ph)
{
	u16 v;
	CUSTL(0x080) = (u32)cop; CUST(0x088) = 0;
	v = clxdat(gfx, dos, 40);
	say("[shrtest] phase "); hx((u32)ph, 1); say(" ready clxdat "); hx(v, 4); say("\n");
}

#define SPRSZ 8192
#define COPSZ 16384
#define MEMSZ (8 * PLSZ + 64 + SPRSZ + COPSZ)
int run(const char *args)
{
	void *exec = *(void **)4, *gfx, *dos, *oldview;
	static const struct head narrow = { 0x2240, 0x0024, 0x0C00, 0x0011, 0, 0x2CA1, 0x2C21, 0x003C, 0x00D4, 0, 2 };
	static const struct head wide = { 0x2240, 0x0024, 0x0C00, 0x0011, 0, 0x2C81, 0x2CBD, 0x003C, 0x00D4, 0, 2 };
	static const struct head aga8 = { 0x0250, 0x0024, 0x0CC0, 0xA58C, 0x0003, 0x2CA1, 0x2C21, 0x0038, 0x00D8, 0xFFF8, 8 };
	static const short y3[3] = { 20, 100, 180 }, y4[4] = { 20, 100, 180, 225 };
	static const short x2[8][4] = { { 40, 40, 40, -14 }, { 58, 58, 58, 498 }, { 130, 130, 130 }, { 130, 130, 130 },
	                                { -12, -12, -12 }, { 500, 500, 500 }, { 152, 152, 152 }, { 264, 264, 264 } };
	static const short x5[8][3] = { { 41, 41, 41 }, { 50, 50, 50 }, { 131, 131, 131 }, { 131, 131, 131 },
	                                { 201, 201, 201 }, { 210, 210, 210 }, { 300, 300, 300 }, { 307, 307, 307 } };
	static const short xw[1] = { 402 }, yw[1] = { 60 };
	static const u16 pen[4] = { 0x159, 0xE63, 0x5DB, 0xFE7 }, spen[4] = { 0x000, 0xF26, 0x2B1, 0x9F9 };
	u8 *mem, *pl;
	u16 *cop, *c, *sp[8], *q, id;
	int i, n, b, aga;
	ser = args && (args[0] == 'S' || args[0] == 's');
	gfx = open_lib(exec, "graphics.library", 37);
	dos = open_lib(exec, "dos.library", 36);
	if (!gfx || !dos) return 20;
	mem = alloc_mem(exec, MEMSZ, 0x10002);                                  /* MEMF_CHIP | MEMF_CLEAR */
	if (!mem) return 20;
	pl = mem; q = (u16 *)(pl + 8 * PLSZ + 64); cop = (u16 *)(pl + 8 * PLSZ + 64 + SPRSZ);
	if (ser) CUST(0x032) = 368;
	dos_delay(dos, ser ? 100 : 15 * 50);
	id = CUST(0x07C) & 0xFF;                                                /* DENISEID / LISAID */
	aga = id == 0xF8;
	if (!aga && id != 0xFC) {
		say("[shrtest] skipped (no ECS Denise, no AGA)\n");
		free_mem(exec, mem, MEMSZ); close_lib(exec, dos); close_lib(exec, gfx);
		return 5;
	}
	say(aga ? "[shrtest] start aga\n" : "[shrtest] start ecs\n");
	oldview = *(void **)((u8 *)gfx + 34);                                   /* gb_ActiView */
	load_view(gfx, 0);
	wait_tof(gfx); wait_tof(gfx);
	CUST(0x098) = 0;
	CUST(0x096) = 0x83A0;                                                   /* DMAEN, BPLEN, COPEN, SPREN */
	draw(pl, 1, 2);
	q[0] = q[1] = 0;                                                        /* 0/0: no sprite */

	/* phase 1 */
	for (i = 0; i < 8; i++) sp[i] = q;
	c = cop_head(cop, pl, &narrow, sp);
	for (n = 0; n < 32; n++) c = cop_move(c, (u16)(0x180 + 2 * n), col_a(n));
	cop_end(c);
	show(gfx, dos, cop, 1);
	dos_delay(dos, 150);

	/* phase 2: sprites */
	c = q + 2;
	sp[0] = c; c = spr_list(c, 0xA1, x2[0], y4, 4, 20, 0xF0F0, 0x0FF0, 0);
	sp[1] = c; c = spr_list(c, 0xA1, x2[1], y4, 4, 20, 0xF0F0, 0x0FF0, 0);
	sp[2] = c; c = spr_list(c, 0xA1, x2[2], y3, 3, 20, 0x5555, 0x3333, 0);
	sp[3] = c; c = spr_list(c, 0xA1, x2[3], y3, 3, 20, 0x0F0F, 0x00FF, 1);
	for (i = 4; i < 8; i++) { sp[i] = c; c = spr_list(c, 0xA1, x2[i], y3, 3, 20, 0xF0F0, 0x0FF0, 0); }
	c = cop_head(cop, pl, &narrow, sp);
	for (n = 0; n < 32; n++) c = cop_move(c, (u16)(0x180 + 2 * n), col_a(n));
	c = cop_wait(c, 0x2C + 80); c = cop_move(c, 0x104, 0x0000);
	c = cop_wait(c, 0x2C + 160); c = cop_move(c, 0x104, 0x0008);
	cop_end(c);
	show(gfx, dos, cop, 2);
	CUST(0x098) = 0x1041;
	say("[shrtest] phase 2 clxcon 1041 clxdat "); hx(clxdat(gfx, dos, 10), 4); say("\n");
	CUST(0x098) = 0;
	dos_delay(dos, 150);

	/* phase 3: wide window, the pens in the super-hires encoding on ECS Denise */
	c = q + 2;
	sp[0] = c; c = spr_list(c, 0x81, xw, yw, 1, 30, 0xF0F0, 0x0FF0, 0);
	for (i = 1; i < 8; i++) sp[i] = q;
	c = cop_head(cop, pl, &wide, sp);
	for (n = 0; n < 32; n++) {
		u16 v = col_a(n);
		if (aga) { if ((n & 15) < 4) v = n < 16 ? pen[n] : spen[n & 3]; }
		else {
			const u16 *t = n < 16 ? pen : spen;
			v = (u16)((t[n & 3] & 0xCCC) | ((t[(n >> 2) & 3] & 0xCCC) >> 2));
		}
		c = cop_move(c, (u16)(0x180 + 2 * n), v);
	}
	cop_end(c);
	show(gfx, dos, cop, 3);
	dos_delay(dos, 150);

	/* phase 4: BPLCON0 by display line */
	for (i = 0; i < 8; i++) sp[i] = q;
	c = cop_head(cop, pl, &narrow, sp);
	c = cop_move(c, 0x180, 0x0FFF);
	for (n = 1; n < 32; n++) c = cop_move(c, (u16)(0x180 + 2 * n), col_a(n));
	c = cop_wait(c, 0x2C + 64); c = cop_move(c, 0x100, 0x2640);
	c = cop_wait(c, 0x2C + 128); c = cop_move(c, 0x100, 0x3240);
	c = cop_wait(c, 0x2C + 160); c = cop_move(c, 0x100, 0xD200);
	c = cop_wait(c, 0x2C + 192); c = cop_move(c, 0x100, 0x1240);
	cop_end(c);
	show(gfx, dos, cop, 4);
	dos_delay(dos, 150);

	/* phase 5: AGA, 8 planes, 35 ns sprites */
	if (aga) {
		draw(pl, 5, 8);
		c = q + 2;
		for (i = 0; i < 8; i++) {
			sp[i] = c;
			if (i == 2) c = spr_list(c, 0xA1, x5[i], y3, 3, 20, 0x5555, 0x3333, 0);
			else if (i == 3) c = spr_list(c, 0xA1, x5[i], y3, 3, 20, 0x0F0F, 0x00FF, 1);
			else c = spr_list(c, 0xA1, x5[i], y3, 3, 20, 0xF0F0, 0x0FF0, 0);
		}
		c = cop_head(cop, pl, &aga8, sp);
		for (b = 0; b < 8; b++) {
			c = cop_move(c, 0x106, (u16)(b << 13 | 0x0CC0));               /* bank b, LOCT 0: high nibbles */
			for (n = 0; n < 32; n++) {
				u32 v = col24((u32)(b * 32 + n));
				c = cop_move(c, (u16)(0x180 + 2 * n), (u16)(((v >> 12) & 0xF00) | ((v >> 8) & 0x0F0) | ((v >> 4) & 0x00F)));
			}
			c = cop_move(c, 0x106, (u16)(b << 13 | 0x0EC0));               /* LOCT 1: low nibbles */
			for (n = 0; n < 32; n++) {
				u32 v = col24((u32)(b * 32 + n));
				c = cop_move(c, (u16)(0x180 + 2 * n), (u16)(((v >> 8) & 0xF00) | ((v >> 4) & 0x0F0) | (v & 0x00F)));
			}
		}
		c = cop_move(c, 0x106, 0x0CC0);
		c = cop_wait(c, 0x2C + 80); c = cop_move(c, 0x104, 0x0000);
		c = cop_wait(c, 0x2C + 160); c = cop_move(c, 0x104, 0x0008);
		cop_end(c);
		show(gfx, dos, cop, 5);
		dos_delay(dos, 150);
	} else say("[shrtest] phase 5 skipped (no AGA)\n");

	/* give the display back */
	CUSTL(0x080) = *(u32 *)((u8 *)gfx + 38); CUST(0x088) = 0;              /* gb_copinit */
	load_view(gfx, oldview);
	wait_tof(gfx); wait_tof(gfx);
	say("[shrtest] done\n");
	free_mem(exec, mem, MEMSZ);
	close_lib(exec, dos);
	close_lib(exec, gfx);
	return 0;
}
