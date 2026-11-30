/* agatest: AGA register test for the chipset emulation (hardware-banging, run from a CLI or
 * S:User-Startup with "Run >NIL: agatest"). After 20 seconds it replaces the display with its own copper list in four phases, then gives the display back:
 *   1. lores 320x256, 8 planes (BPLCON0 BPU3), FMODE 3 (64-bit fetch, modulo -8 for DDF $38-$D0),
 *      a 16 x 16 grid of all 256 colours loaded through BPLCON3 banks 0-7 with LOCT (high nibbles,
 *      then low nibbles), BPLCON4 BPLAM = $0F from display line 128 (index XOR 15), and a 64-pixel
 *      wide sprite 0 (FMODE bits 3-2 = 3) in colours $E1-$E3 (BPLCON4 ESPRM = $E);
 *   2. the same in HAM8 (BPLCON0 bit 11): red ramp, green ramp, palette colours 0-63;
 *   3. lores, 6 planes, FMODE 0: Extra Half-Brite (colours 0-31, then 32-63 = half);
 *   4. the same in HAM6: red ramp, green ramp, palette colours 0-15;
 *   5. phase 1 scrolled 20 pixels right by BPLCON1 ($0404: PF1H bits 7-6 and 5-2) with the fetch
 *      one 64-pixel unit earlier (DDFSTRT $18, DDFSTOP $B8, plane pointers - 8 bytes, modulo -8).
 * The palette is colour i = R i, G 255-i, B i with its nibbles swapped (every byte needs both
 * nibbles). Display coordinates: DIW $2C81-$2CC1 (320 x 256). Built by "make agatest" (bench/). */
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;

#define CUST(o) (*(volatile u16 *)(0xDFF000 + (o)))
#define CUSTL(o) (*(volatile u32 *)(0xDFF000 + (o)))
#define W 320
#define H 256
#define BPR 40
#define PLSZ (BPR * H)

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

static u32 pal24(u32 i) { return i << 16 | (255 - i) << 8 | ((i << 4 | i >> 4) & 255); }

/* pixel value of phase ph at (x, y) */
static u32 pixel(int ph, int x, int y)
{
	int band = y < 85 ? 2 : y < 170 ? 3 : 0;
	switch (ph) {
	case 1: return (u32)((y >> 4) * 16 + x / 20);
	case 2: return (u32)((x / 5) << 2 | band);
	case 3: return (u32)((y < 128 ? 0 : 32) + x / 10);
	default: return (u32)(band << 4 | x / 20);
	}
}
static void draw(u8 *pl, int ph, int np)
{
	int y, xb, b, p;
	for (y = 0; y < H; y++)
		for (xb = 0; xb < BPR; xb++) {
			u32 v[8];
			for (b = 0; b < 8; b++) v[b] = pixel(ph, xb * 8 + b, y);
			for (p = 0; p < np; p++) {
				u32 o = 0;
				for (b = 0; b < 8; b++) o |= ((v[b] >> p) & 1) << (7 - b);
				pl[p * PLSZ + y * BPR + xb] = (u8)o;
			}
		}
}

/* copper list of one phase */
static u16 *coplist(u16 *c, u8 *pl, int np, u16 con0, u16 con4, u16 fmode, u16 mod, u8 *spr, u8 *blank,
                    u16 ddfstrt, u16 ddfstop, u16 con1, int ptoff)
{
	int i, b, n;
	*c++ = 0x100; *c++ = con0;
	*c++ = 0x102; *c++ = con1;
	*c++ = 0x104; *c++ = 0x0024;
	*c++ = 0x10C; *c++ = con4;
	*c++ = 0x1FC; *c++ = fmode;
	*c++ = 0x08E; *c++ = 0x2C81;
	*c++ = 0x090; *c++ = 0x2CC1;
	*c++ = 0x092; *c++ = ddfstrt;
	*c++ = 0x094; *c++ = ddfstop;
	*c++ = 0x108; *c++ = mod;
	*c++ = 0x10A; *c++ = mod;
	for (i = 0; i < np; i++) {
		u32 a = (u32)(pl + i * PLSZ + ptoff);
		*c++ = (u16)(0x0E0 + 4 * i); *c++ = (u16)(a >> 16);
		*c++ = (u16)(0x0E2 + 4 * i); *c++ = (u16)a;
	}
	for (i = 0; i < 8; i++) {
		u32 a = (u32)(i ? blank : spr);
		*c++ = (u16)(0x120 + 4 * i); *c++ = (u16)(a >> 16);
		*c++ = (u16)(0x122 + 4 * i); *c++ = (u16)a;
	}
	for (b = 0; b < 8; b++) {
		*c++ = 0x106; *c++ = (u16)(b << 13 | 0x0C00);                  /* bank b, LOCT 0: high nibbles */
		for (n = 0; n < 32; n++) {
			u32 v = pal24((u32)(b * 32 + n));
			*c++ = (u16)(0x180 + 2 * n); *c++ = (u16)(((v >> 12) & 0xF00) | ((v >> 8) & 0x0F0) | ((v >> 4) & 0x00F));
		}
		*c++ = 0x106; *c++ = (u16)(b << 13 | 0x0E00);                  /* LOCT 1: low nibbles */
		for (n = 0; n < 32; n++) {
			u32 v = pal24((u32)(b * 32 + n));
			*c++ = (u16)(0x180 + 2 * n); *c++ = (u16)(((v >> 8) & 0xF00) | ((v >> 4) & 0x0F0) | (v & 0x00F));
		}
	}
	*c++ = 0x106; *c++ = 0x0C00;
	if (con0 == 0x0211) {                                                   /* phase 1: BPLAM $0F from line 128 */
		*c++ = 0xAC07; *c++ = 0xFFFE;
		*c++ = 0x10C; *c++ = (u16)(0x0F00 | con4);
	}
	*c++ = 0xFFFF; *c++ = 0xFFFE;
	return c;
}

#define SPRSZ (16 + 32 * 16 + 16)
__attribute__((section(".text.entry"))) int _start(void)
{
	void *exec = *(void **)4, *gfx, *dos, *oldview;
	u8 *mem, *pl, *spr, *blank;
	u16 *cop;
	u32 size = 8 * PLSZ + SPRSZ + 32 + 8192, i;
	gfx = open_lib(exec, "graphics.library", 39);
	dos = open_lib(exec, "dos.library", 36);
	if (!gfx || !dos) return 20;
	mem = alloc_mem(exec, size, 0x10002);                                   /* MEMF_CHIP | MEMF_CLEAR */
	if (!mem) return 20;
	pl = mem; spr = pl + 8 * PLSZ; blank = spr + SPRSZ; cop = (u16 *)(blank + 32);
	/* sprite 0, 64 pixels wide: POS/CTL each in the first word of a 64-bit unit; lines 64-95 of the
	 * display, x 100 (lores, DIW start $81); per line DATA then DATB, 8 bytes each */
	*(u16 *)spr = 0x6C72; *(u16 *)(spr + 8) = 0x8C01;
	for (i = 0; i < 32; i++) {
		u16 *a = (u16 *)(spr + 16 + i * 16), *b = a + 4;
		a[0] = 0xFFFF; a[1] = 0x0000; a[2] = 0xFFFF; a[3] = 0xFFFF;
		b[0] = 0x0000; b[1] = 0xFFFF; b[2] = 0xFFFF; b[3] = 0x0000;
	}
	dos_delay(dos, 20 * 50);
	oldview = *(void **)((u8 *)gfx + 34);                                   /* gb_ActiView */
	draw(pl, 1, 8);
	coplist(cop, pl, 8, 0x0211, 0x00E1, 0x000F, (u16)-8, spr, blank, 0x38, 0xD0, 0, 0);
	load_view(gfx, 0);
	wait_tof(gfx); wait_tof(gfx);
	CUSTL(0x080) = (u32)cop; CUST(0x088) = 0;
	dos_delay(dos, 400);
	draw(pl, 2, 8);
	coplist(cop, pl, 8, 0x0A11, 0x00E1, 0x000F, (u16)-8, spr, blank, 0x38, 0xD0, 0, 0);
	CUSTL(0x080) = (u32)cop; CUST(0x088) = 0;
	dos_delay(dos, 300);
	draw(pl, 3, 6);
	coplist(cop, pl, 6, 0x6201, 0x0011, 0x0000, 0, blank, blank, 0x38, 0xD0, 0, 0);
	CUSTL(0x080) = (u32)cop; CUST(0x088) = 0;
	dos_delay(dos, 300);
	draw(pl, 4, 6);
	coplist(cop, pl, 6, 0x6A01, 0x0011, 0x0000, 0, blank, blank, 0x38, 0xD0, 0, 0);
	CUSTL(0x080) = (u32)cop; CUST(0x088) = 0;
	dos_delay(dos, 300);
	draw(pl, 1, 8);
	coplist(cop, pl, 8, 0x0211, 0x00E1, 0x000F, (u16)-8, spr, blank, 0x18, 0xB8, 0x0404, -8);
	CUSTL(0x080) = (u32)cop; CUST(0x088) = 0;
	dos_delay(dos, 300);
	/* give the display back */
	CUSTL(0x080) = *(u32 *)((u8 *)gfx + 38); CUST(0x088) = 0;              /* gb_copinit */
	load_view(gfx, oldview);
	wait_tof(gfx); wait_tof(gfx);
	free_mem(exec, mem, size);
	close_lib(exec, dos);
	close_lib(exec, gfx);
	return 0;
}
