/* aos31mac68k: custom-chip write trap (DESIGN.md D2, read-only shadow page) and virtual blitter.
 *
 * The custom registers live in RAM cells at $DFF000 (exec and graphics read and write them there).
 * With the 68040 MMU on, the page $DFF000-$DFFFFF is mapped read-only: reads stay plain memory
 * accesses, and every write raises an access error (vector 2, format $7 frame). The handler completes
 * the pending write-backs (M68040 UM 8.4.6: "the exception handler must complete the pending
 * write-backs"; WB1D memory-aligned, WB2D/WB3D register-aligned, Table 8-5) through custom_write(),
 * which gives the registers their hardware meaning:
 *   INTENA/INTREQ/DMACON/ADKCON set/clear (bit 15) -> INTENAR/INTREQR/DMACONR/ADKCONR cells,
 *   BLTSIZE -> run the blit now; BLTSIZV/BLTSIZH (ECS big blits: 15-bit height, 11-bit width, the
 *   BLTSIZH write starts the blit) the same when an ECS or AGA Agnus is presented (chip_ecs), and
 *   BLTCON0L ($05B, the minterm byte graphics' text blits write per plane),
 *   COLORxx -> the 256-entry 24-bit palette (AGA bank/LOCT rule), which the renderer reads.
 * The cartridge writes cells through a writable alias of the same physical page at $DFE000.
 * MOVEM to the page (SSW.CM) is let through once with the page writable and traced (vector 9),
 * then the changed cells are replayed through custom_write().
 *
 * 040 tables (M68040 UM section 3): 4K pages; root at $F40000 (128 x 32 MB) -> pointer tables
 * (128 x 256 KB) -> page tables (64 x 4 KB), built at boot (mmu_enable) for the low 16 MB and every
 * RAM chunk the loader found, identity mapped, cache mode write-through (exec runs with the data cache
 * off and the instruction cache on). Pointer and page tables come from $F41000-$F7EFFF (below the
 * handoff page): 512 bytes per 32 MB touched plus 256 bytes per 256 KB touched, about 146 KB for
 * 136 MB, room for about 980 page tables (~245 MB). Mac I/O ($40000000-$7FFFFFFF) and video
 * ($80000000-$FFFFFFFF) go through DTT0/DTT1, noncachable serialized.
 *
 * Blitter: the immediate-blit model of UAE: WinUAE blitter.cpp blitter_dofast/_desc (copy, shift,
 * masks, one-word-delayed D write, fill tables from build_blitfilltable) and the UAE 0.8 line
 * algorithm (single dot, octants, SIGN from BLTAPT, texture from BLTBDAT/BSH). Register offsets:
 * hardware/custom.i. */
#include "vecs.h"

volatile u16 *cw = (volatile u16 *)0x00DFF000;
/* CIA pages: write-protected like the custom page once the MMU is on; every write by Amiga code goes
 * through cia_write() (vecs.c) with the 8520's write semantics. The cartridge reaches the cells
 * through writable aliases ($DFD000 = CIA-A page $BFE000, $DFC000 = CIA-B page $BFD000). In .data:
 * a ColdReboot (cart_state) starts again from the real addresses, with the MMU off. */
volatile u8 *ciaa_p = (volatile u8 *)0x00BFE001, *ciab_p = (volatile u8 *)0x00BFD000;
static volatile u32 *pte_ciaa, *pte_ciab;
u32 ciafaults_c;
u16 intena = 0x4004, intreq, dmacon, adkcon;     /* INTEN + SOFTINT: what exec enabled before us */
u32 blits_c, wfaults_c, cmfaults_c, bigblits_c;    /* bigblits_c: blits started by BLTSIZH (ECS/AGA) */

/* Chip set presented to the OS: chip_set CS_OCS 0, CS_ECS 1, CS_AGA 2. The build gives the default
 * (make: AGA, -DCHIPSET_AGA; make ocs: OCS); the Early Startup Control's Hardware Options (HWINFO[17], bootcfg.h)
 * replaces it at run time through chip_select() in vecs_init, before graphics.library starts.
 * chip_aga: the AGA register semantics below and in the renderer (Lisa palette banks/LOCT, FMODE,
 * BPU3, BPLCON4, sprite SH0/SH1), so OCS and ECS treat writes to $10C/$1FC and BPU3 as those chip
 * sets do: not at all. chip_ecs: what ECS Agnus/Denise added and AGA kept (BLTCON0L, BLTSIZV/BLTSIZH
 * big blits, DIWHIGH, SHRES), set for ECS and AGA. */
#ifdef CHIPSET_AGA
int chip_set = 2, chip_aga = 1, chip_ecs = 1;
#else
int chip_set = 0, chip_aga = 0, chip_ecs = 0;
#endif
void chip_select(int set)
{
	chip_set = set;
	chip_aga = set == 2;
	chip_ecs = set >= 1;
}

/* Palette: 256 x 24-bit RGB. COLORxx ($180 + 2n) under AGA writes entry BANK * 32 + n (BPLCON3 bits
 * 15-13); with LOCT (bit 9) clear the 12-bit value gives the high nibbles and is copied to the low
 * nibbles, with LOCT set it gives the low nibbles only; nothing is written while BPLCON2 RDRAM (bit 8)
 * is set (WinUAE custom.cpp COLOR_WRITE; AGA guide BPLCON3). OCS: 32 entries, 4 bits per gun.
 * Returns 1 when the entry changed. */
u32 aga_pal[256], pal_gen;
int aga_setcol(u32 *pal, u32 n, u16 v, u16 con3, u16 con2)
{
	u32 hi = ((u32)(v & 0xF00) << 12) | ((u32)(v & 0x0F0) << 8) | ((u32)(v & 0x00F) << 4), c;
	if (!chip_aga) c = hi | (hi >> 4);
	else {
		if (con2 & 0x0100) return 0;
		n += ((con3 >> 13) & 7) * 32;
		c = (con3 & 0x0200) ? (pal[n] & 0xF0F0F0) | (hi >> 4) : hi | (hi >> 4);
	}
	if (pal[n] == c) return 0;
	pal[n] = c;
	return 1;
}

#define MMU_ROOT  0x00F40000
#define MMU_AREA  0x00F41000          /* pointer and page tables ... */
#define MMU_AREA_END 0x00F7F000       /* ... up to the handoff page (HWINFO, RTGINFO) */
#define MMU_RAM_LIM 0x40000000        /* DTT0/DTT1 from here up */
static volatile u32 *pte_custom;     /* page descriptor of $DFF000 */
extern void mmu_on(u32 root, u32 tt0, u32 tt1);
extern void acc_fault(void), trace_hook(void);
extern u32 acc_orig, trace_orig;

static u16 setclr(u16 old, u16 v) { return (v & 0x8000) ? (u16)(old | (v & 0x7fff)) : (u16)(old & ~v); }
static u16 sr_raise(void) { u16 s; __asm__ volatile("move.w %%sr,%0\n\tori.w #0x0700,%%sr" : "=d"(s) :: "memory"); return s; }
static void sr_restore(u16 s) { __asm__ volatile("move.w %0,%%sr" :: "d"(s) : "memory"); }

/* ---------------- dirty ranges for the renderer (chip addresses written by the blitter) ---- */
#define MAXDR 32
volatile u32 dr_lo[MAXDR], dr_hi[MAXDR];
volatile int dr_n;
static void dirty_add(u32 lo, u32 hi)
{
	u16 s = sr_raise();
	if (lo > hi) { u32 t = lo; lo = hi; hi = t; }
	if (dr_n < MAXDR) { dr_lo[dr_n] = lo; dr_hi[dr_n] = hi; dr_n++; }
	else {
		if (lo < dr_lo[MAXDR - 1]) dr_lo[MAXDR - 1] = lo;
		if (hi > dr_hi[MAXDR - 1]) dr_hi[MAXDR - 1] = hi;
	}
	sr_restore(s);
}

/* ---------------- blitter ---------------- */
#define CHIP(a) ((a) & 0x001FFFFE)
#define RD16(a) (*(volatile u16 *)CHIP(a))
#define WR16(a, v) (*(volatile u16 *)CHIP(a) = (u16)(v))

static u8 filltab[256][4][2];

static u16 minterm(u16 a, u16 b, u16 c, u8 mt)
{
	u16 r = 0;
	if (mt & 0x80) r |= a & b & c;
	if (mt & 0x40) r |= a & b & ~c;
	if (mt & 0x20) r |= a & ~b & c;
	if (mt & 0x10) r |= a & ~b & ~c;
	if (mt & 0x08) r |= ~a & b & c;
	if (mt & 0x04) r |= ~a & b & ~c;
	if (mt & 0x02) r |= ~a & ~b & c;
	if (mt & 0x01) r |= ~a & ~b & ~c;
	return r;
}

static void build_filltab(void)
{
	u32 d, m, i;
	for (d = 0; d < 256; d++)
		for (i = 0; i < 4; i++) {
			int fc = (int)(i & 1);
			u32 data = d;
			for (m = 1; m != 0x100; m <<= 1) {
				u32 t = data;
				if (fc) { if (i & 2) data |= m; else data ^= m; }
				if (t & m) fc = !fc;
			}
			filltab[d][i][0] = (u8)data;
			filltab[d][i][1] = (u8)fc;
		}
}

static void blit_copy(u16 con0, u16 con1, int h, int w)
{
	u32 apt = CRL(0x050), bpt = CRL(0x04C), cpt = CRL(0x048), dpt = CRL(0x054), dstp = 0;
	s16 amod = (s16)CR(0x064), bmod = (s16)CR(0x062), cmod = (s16)CR(0x060), dmod = (s16)CR(0x066);
	u16 afwm = CR(0x044), alwm = CR(0x046), adat = CR(0x074), bdat = CR(0x072), cdat = CR(0x070);
	int ash = con0 >> 12, bsh = con1 >> 12, desc = con1 & 2, fill = con1 & 0x18, ife = (con1 & 0x08) ? 2 : 0;
	int usea = con0 & 0x800, useb = con0 & 0x400, usec = con0 & 0x200, used = con0 & 0x100;
	int inc = desc ? -2 : 2, x, y, dodst = 0, zero = 1;
	u8 mt = (u8)con0;
	u16 aold = 0, bold = 0, ddat = 0;
	u16 bhold = desc ? (u16)(bdat << bsh) : (u16)(bdat >> bsh);
	for (y = 0; y < h; y++) {
		int fc = (con1 >> 2) & 1;
		for (x = 0; x < w; x++) {
			u16 a, ah, d;
			if (usea) { a = RD16(apt); apt += inc; } else a = adat;
			if (x == 0) a &= afwm;
			if (x == w - 1) a &= alwm;
			ah = desc ? (u16)((((u32)a << 16) | aold) >> (16 - ash)) : (u16)((((u32)aold << 16) | a) >> ash);
			aold = a;
			if (useb) {
				u16 b = RD16(bpt); bpt += inc;
				bhold = desc ? (u16)((((u32)b << 16) | bold) >> (16 - bsh)) : (u16)((((u32)bold << 16) | b) >> bsh);
				bold = b;
			}
			if (usec) { cdat = RD16(cpt); cpt += inc; }
			if (dodst) WR16(dstp, ddat);
			d = minterm(ah, bhold, cdat, mt);
			if (fill) {
				int fc1 = filltab[d & 255][ife + fc][1];
				u16 lo = filltab[d & 255][ife + fc][0], hi = filltab[d >> 8][ife + fc1][0];
				fc = filltab[d >> 8][ife + fc1][1];
				d = (u16)(lo | (hi << 8));
			}
			if (d) zero = 0;
			ddat = d;
			if (used) { dodst = 1; dstp = dpt; dpt += inc; }
		}
		if (usea) apt += desc ? -amod : amod;
		if (useb) bpt += desc ? -bmod : bmod;
		if (usec) cpt += desc ? -cmod : cmod;
		if (used) dpt += desc ? -dmod : dmod;
	}
	if (dodst) WR16(dstp, ddat);
	if (used) dirty_add(CHIP(CRL(0x054)), CHIP(dstp) + 2);
	CWL(0x050, apt); CWL(0x04C, bpt); CWL(0x048, cpt); CWL(0x054, dpt);
	dmacon = zero ? (u16)(dmacon | 0x2000) : (u16)(dmacon & ~0x2000);
}

static void blit_line(u16 con0, u16 con1, int len)
{
	u32 cpt = CRL(0x048);
	s32 apt = (s32)CRL(0x050);
	s16 amod = (s16)CR(0x064), bmod = (s16)CR(0x062), cmod = (s16)CR(0x060);
	u16 adat = CR(0x074), bdat = CR(0x072), afwm = CR(0x044), cdat = CR(0x070);
	int ash = con0 >> 12, bsh = con1 >> 12, sign = (con1 & 0x40) != 0, sing = con1 & 2, onedot = 0, i;
	int usec = con0 & 0x200;
	u8 mt = (u8)con0;
	u32 lo = cpt, hi = cpt;
	for (i = 0; i < len; i++) {
		u16 a = (u16)((adat & afwm) >> ash), b = ((bdat >> bsh) & 1) ? 0xffff : 0, d;
		if (usec) cdat = RD16(cpt);
		if (sing && onedot) a = 0;
		onedot = 1;
		d = minterm(a, b, cdat, mt);
		if (usec) WR16(cpt, d);      /* D goes where C was read ("C must be enabled or nothing is drawn") */
		if (cpt < lo) lo = cpt;
		if (cpt > hi) hi = cpt;
		/* step (UAE 0.8 blitter_line): SUD 0x10, SUL 0x08, AUL 0x04 */
#define INCX() do { if (++ash == 16) { ash = 0; cpt += 2; } } while (0)
#define DECX() do { if (ash-- == 0) { ash = 15; cpt -= 2; } } while (0)
#define INCY() do { cpt += cmod; onedot = 0; } while (0)
#define DECY() do { cpt -= cmod; onedot = 0; } while (0)
		if (!sign) {
			apt += amod;
			if (con1 & 0x10) { if (con1 & 0x08) DECY(); else INCY(); }
			else { if (con1 & 0x08) DECX(); else INCX(); }
		} else {
			apt += bmod;
		}
		if (con1 & 0x10) { if (con1 & 0x04) DECX(); else INCX(); }
		else { if (con1 & 0x04) DECY(); else INCY(); }
		sign = (s16)apt < 0;
		bsh = (bsh - 1) & 15;
	}
	if (usec) dirty_add(CHIP(lo), CHIP(hi) + 2);
	CWL(0x048, cpt); CWL(0x054, cpt); CWL(0x050, (u32)apt);
	CW(0x040) = (u16)((con0 & 0x0fff) | (ash << 12));
	CW(0x042) = (u16)((con1 & 0x0fbf) | (sign ? 0x40 : 0) | ((u32)bsh << 12));
}

static void blit_start(int h, int w)
{
	u16 con0 = CR(0x040), con1 = CR(0x042);
	if (con1 & 1) blit_line(con0, con1, h);
	else blit_copy(con0, con1, h, w);
	blits_c++;
	CW(0x002) = (u16)(dmacon & ~0x4000);          /* DMACONR: BBUSY clear, BZERO as computed */
	intreq |= 0x0040;                              /* BLIT done */
	CW(0x01E) = intreq;
}


/* ---------------- silent Paula: audio DMA timing only ----------------
 * Amiga HRM, "Audio Hardware": with AUDxEN+DMAEN set the channel latches AUDxLC/AUDxLEN and raises its
 * interrupt (INTREQ bit 7+x, level 4) as soon as the buffer starts, then again each time it restarts
 * after AUDxLEN words (2 samples per word, AUDxPER colour clocks per sample, 3546895 Hz PAL). Players
 * and audio.device wait for those interrupts, so they are generated on the wall clock (VIA T2 clocks,
 * 783360 Hz: 1 colour clock = 0.2209 VIA clocks, x2 samples = 113/256). No sound is produced yet.
 * With the DMA off, a write to AUDxDAT plays one word by hand: interrupt after 2 x AUDxPER. */
static u8 aud_on, aud_manual;
static u32 aud_rem[4];
static u32 aud_dur(int ch)
{
	u32 len = CR(0x0A4 + ch * 16), per = CR(0x0A6 + ch * 16);
	unsigned long long d;
	if (!len) len = 65536;
	if (per < 124) per = 124;
	d = ((unsigned long long)len * per * 113) >> 8;
	if (d < 64) d = 64;
	if (d > 0x7fffffff) d = 0x7fffffff;
	return (u32)d;
}
static void aud_dmacon(u16 old, u16 now)
{
	int ch;
	for (ch = 0; ch < 4; ch++) {
		int was = (old & 0x200) && (old & (1 << ch)), is = (now & 0x200) && (now & (1 << ch));
		if (is && !was) { aud_on |= (u8)(1 << ch); aud_manual &= (u8)~(1 << ch); aud_rem[ch] = 0; }
		if (!is && was) aud_on &= (u8)~(1 << ch);
	}
}
u32 aud_irqs_c;
void audio_tick(u32 d)
{
	int ch;
	for (ch = 0; ch < 4; ch++) {
		u8 m = (u8)(1 << ch);
		if (!((aud_on | aud_manual) & m)) continue;
		if (aud_rem[ch] <= d) {
			intreq |= (u16)(0x80 << ch);
			aud_irqs_c++;
			if (aud_on & m) {
				u32 dur = aud_dur(ch), over = d - aud_rem[ch];
				aud_rem[ch] = over < dur ? dur - over : dur;
			} else {
				aud_manual &= (u8)~m;
			}
		} else {
			aud_rem[ch] -= d;
		}
	}
}

/* ---------------- register semantics ---------------- */
void custom_write(u32 off, u16 v)
{
	u16 s;
	switch (off) {
	case 0x096:
		s = sr_raise();
		{ u16 old = dmacon; dmacon = (u16)((setclr(dmacon, v) & 0x07ff) | (dmacon & 0x2000)); aud_dmacon(old, dmacon); }
		CW(0x002) = dmacon; CW(0x096) = v; sr_restore(s);
		break;
	case 0x0AA: case 0x0BA: case 0x0CA: case 0x0DA: {          /* AUDxDAT by hand (DMA off) */
		int ch = (int)((off - 0x0AA) >> 4);
		CW(off) = v;
		if (!(aud_on & (1 << ch))) {
			u32 per = CR(0x0A6 + ch * 16); if (per < 124) per = 124;
			s = sr_raise(); aud_manual |= (u8)(1 << ch); aud_rem[ch] = (per * 113) >> 8; sr_restore(s);
		}
		break; }
	case 0x09A:
		s = sr_raise(); intena = (u16)(setclr(intena, v) & 0x7fff); CW(0x01C) = intena; CW(0x09A) = v; sr_restore(s);
		break;
	case 0x09C:
		s = sr_raise(); intreq = (u16)(setclr(intreq, v) & 0x7fff); CW(0x01E) = intreq; CW(0x09C) = v; sr_restore(s);
		break;
	case 0x09E:
		s = sr_raise(); adkcon = (u16)(setclr(adkcon, v) & 0x7fff); CW(0x010) = adkcon; CW(0x09E) = v; sr_restore(s);
		break;
	case 0x058:
		CW(0x058) = v;
		blit_start((v >> 6) ? v >> 6 : 1024, (v & 63) ? v & 63 : 64);
		break;
	case 0x05A:                                              /* BLTCON0L (ECS; byte at $05B): BLTCON0's minterm byte */
		CW(0x05A) = v;
		if (chip_ecs) CW(0x040) = (u16)((CR(0x040) & 0xFF00) | (v & 0x00FF));
		break;
	case 0x05E:                                              /* BLTSIZH: start with BLTSIZV's height (ECS Agnus) */
		CW(0x05E) = v;
		if (chip_ecs) bigblits_c++;
		if (chip_ecs) blit_start((CR(0x05C) & 0x7FFF) ? CR(0x05C) & 0x7FFF : 32768, (v & 0x7FF) ? v & 0x7FF : 2048);
		break;
	default:
		if (off >= 0x180 && off < 0x1C0 && aga_setcol(aga_pal, (off - 0x180) >> 1, v, CR(0x106), CR(0x104))) pal_gen++;
		if (off < 0x200) CW(off) = v;
	}
}

/* ---------------- access fault (vector 2) ---------------- */
#define F16(o) (*(volatile u16 *)(frame + (o)))
#define F32(o) (*(volatile u32 *)(frame + (o)))

static u32 wb1_align(u32 a, u32 d, u32 size)     /* M68040 UM Table 8-5: WB1D is memory aligned */
{
	u32 al = a & 3;
	if (size == 1) return (d >> (24 - 8 * al)) & 0xff;
	if (size == 2) return al == 0 ? d >> 16 : al == 1 ? (d >> 8) & 0xffff : al == 2 ? d & 0xffff : ((d & 0xff) << 8) | (d >> 24);
	return al == 0 ? d : al == 1 ? (d << 8) | (d >> 24) : al == 2 ? (d << 16) | (d >> 16) : (d << 24) | (d >> 8);
}

/* the bytes [a, a + n) written to a CIA page (b: 0 = CIA-A $BFE000, 1 = CIA-B $BFD000) are in the
 * cells now: each register among them (CIA-A odd, CIA-B even addresses, every $100) to cia_write */
static void cia_wrote(int b, u32 a, u32 n)
{
	u32 x;
	for (x = a; x < a + n; x++)
		if ((x & 0xFF) == (b ? 0x00u : 0x01u)) cia_write(b, (x >> 8) & 15, (b ? ciab_p : ciaa_p)[x & 0xF00]);
}
static int cia_page(u32 a) { a &= 0xFFFFF000; return a == 0x00BFE000 ? 1 : a == 0x00BFD000 ? 2 : 0; }

static void do_wb(u32 a, u32 d, u32 size, int slot1, int custom_only, int skip_custom)
{
	int custom = (a & 0xFFFFF000) == 0x00DFF000, cia = cia_page(a);
	if (size == 3) return;                       /* line (MOVE16): not expected here */
	if (slot1) d = wb1_align(a, d, size);
	if (cia) {
		u32 al = (cia == 1 ? 0x00DFD000 : 0x00DFC000) + (a & 0xFFF), n = size == 0 ? 4 : size == 1 ? 1 : 2;
		if (skip_custom) return;
		if (size == 0) *(volatile u32 *)al = d;
		else if (size == 2) *(volatile u16 *)al = (u16)d;
		else *(volatile u8 *)al = (u8)d;
		cia_wrote(cia - 1, a, n);
		return;
	}
	if (custom) {
		u32 off = a & 0xfff;
		if (skip_custom) return;
		if (size == 0) { custom_write(off & ~1u, (u16)(d >> 16)); custom_write((off & ~1u) + 2, (u16)d); }
		else if (size == 2) custom_write(off & ~1u, (u16)d);
		else { u16 w = CR(off & ~1u); w = (off & 1) ? (u16)((w & 0xff00) | (d & 0xff)) : (u16)((w & 0x00ff) | ((d & 0xff) << 8)); custom_write(off & ~1u, w); }
	} else {
		if (custom_only) return;
		if (size == 0) *(volatile u32 *)a = d;
		else if (size == 2) *(volatile u16 *)a = (u16)d;
		else *(volatile u8 *)a = (u8)d;
	}
}

static int complete_wbs(u32 frame, int skip_custom)
{
	static const u8 so[3] = { 0x12, 0x10, 0x0E }, ao[3] = { 0x28, 0x20, 0x18 }, dofs[3] = { 0x2C, 0x24, 0x1C };
	int s, n = 0;
	for (s = 0; s < 3; s++) {                    /* WB1 (bus controller, oldest), WB2, WB3 */
		u16 st = F16(so[s]);
		if (!(st & 0x80)) continue;
		do_wb(F32(ao[s]), F32(dofs[s]), (st >> 5) & 3, s == 0, 0, skip_custom);
		F16(so[s]) = (u16)(st & ~0x80);
		n++;
	}
	return n;
}

static u16 snap[256];
static int tracing;
static u16 trace_ipl;
u32 trfaults_c;
/* Cells whose write matters even when it leaves the same value: they get a value no program writes
 * (*sent) before the traced instruction; a different value afterwards is a write to replay. The
 * set/clear registers use 0; the colour registers are in the list because the same 12-bit value
 * means something else with another BPLCON3 bank/LOCT, and because the copper's colour moves change
 * the palette behind the cell's back. */
static u16 sent5a;
static int strobe(u32 off, u16 *sent)
{
	switch (off) {
	case 0x05A: *sent = sent5a; return 1;   /* BLTCON0L: BLTCON0's own low byte, so "unchanged" has no effect either way */
	case 0x058: *sent = 0x5A5A; return 1;
	case 0x05E: *sent = 0xF5A5; return 1;
	case 0x096: case 0x09A: case 0x09C: case 0x09E: *sent = 0; return 1;
	}
	if (off >= 0x180 && off < 0x1C0) { *sent = 0xF5A5; return 1; }
	return 0;
}

static int cia_tr;                  /* tracing a write to a CIA page: 1 CIA-A, 2 CIA-B */
static u32 cia_tr_a, cia_tr_n;
int acc_fault_c(u32 frame)
{
	u16 fv = F16(6), ssw = F16(0x0C);
	u32 fa = F32(0x14), i;
	int cia;
	if ((fv >> 12) != 7) return 0;
	if (!(ssw & 0x0400) || (ssw & 0x0100)) return 0;     /* only ATC faults on writes */
	cia = cia_page(fa);
	if (cia && pte_ciaa) {
		/* a CIA register write: complete the queued write-backs (real 68040), or let the restarted
		 * instruction write the page once, traced at IPL 7 (qemu), and give the register its
		 * meaning in trace_c. SSW SIZE: 0 long, 1 byte, 2 word. */
		ciafaults_c++;
		if (!(ssw & 0x1000) && complete_wbs(frame, 0)) return 1;
		if (ssw & 0x1000) complete_wbs(frame, 1);
		cia_tr = cia; cia_tr_a = fa; cia_tr_n = ((ssw >> 5) & 3) == 0 ? 4 : ((ssw >> 5) & 3) == 2 ? 2 : 1;
		*(cia == 1 ? pte_ciaa : pte_ciab) &= ~4u;
		__asm__ volatile("pflusha" ::: "memory");
		trace_ipl = (u16)(F16(0) & 0x0700);
		F16(0) |= 0x8700;
		tracing = 1;
		return 1;
	}
	if ((fa & 0xFFFFF000) != 0x00DFF000) return 0;
	wfaults_c++;
	if (!(ssw & 0x1000)) {
		if (complete_wbs(frame, 0)) return 1;
		/* No write-back pending: the write will be retried by RTE (qemu's 68040 restarts the
		 * instruction instead of queueing the write). Same treatment as MOVEM below. */
		trfaults_c++;
	} else {
		/* MOVEM to the custom page: RTE restarts it from its effective address */
		cmfaults_c++;
		complete_wbs(frame, 1);
	}
	/* Let the restarted instruction write the cells directly, traced, with interrupts masked;
	 * trace_c() then replays what changed through custom_write(). */
	sent5a = CR(0x040) & 0x00FF;
	for (i = 0; i < 256; i++) { u16 sent; snap[i] = CR(i * 2); if (strobe(i * 2, &sent)) CW(i * 2) = sent; }
	*pte_custom &= ~4u;
	__asm__ volatile("pflusha" ::: "memory");
	trace_ipl = (u16)(F16(0) & 0x0700);
	F16(0) |= 0x8700;                            /* T1 + IPL 7 for the one instruction */
	tracing = 1;
	return 1;
}

int trace_c(u32 frame)
{
	u32 i;
	if (!tracing) return 0;
	tracing = 0;
	F16(0) = (u16)((F16(0) & 0x38ff) | trace_ipl);
	if (cia_tr) {
		int b = cia_tr - 1;
		cia_tr = 0;
		*(b ? pte_ciab : pte_ciaa) |= 4u;
		__asm__ volatile("pflusha" ::: "memory");
		cia_wrote(b, cia_tr_a, cia_tr_n);
		return 1;
	}
	*pte_custom |= 4u;
	__asm__ volatile("pflusha" ::: "memory");
	for (i = 0; i < 256; i++) {
		u16 v = CR(i * 2), off = (u16)(i * 2), sent;
		if (strobe(off, &sent)) {
			CW(off) = snap[i];
			if (v != sent) custom_write(off, v);
		} else if (v != snap[i]) {
			custom_write(off, v);
		}
	}
	return 1;
}

/* ---------------- MMU ---------------- */
void chip_init(void)
{
	build_filltab();
}

static u32 mmu_ptr_next, mmu_pt_next;

/* page descriptor slot for logical a; pointer and page tables taken on demand (zeroed = invalid).
 * 0 when the page-table room is used up. */
static volatile u32 *mmu_pte(u32 a)
{
	volatile u32 *root = (volatile u32 *)MMU_ROOT, *ptr, *pt;
	u32 ri = a >> 25, pi = (a >> 18) & 127, i;
	if (!root[ri]) {
		ptr = (volatile u32 *)mmu_ptr_next; mmu_ptr_next += 512;    /* counted in advance: always room */
		for (i = 0; i < 128; i++) ptr[i] = 0;
		root[ri] = (u32)ptr | 2;
	}
	ptr = (volatile u32 *)(root[ri] & ~0x1FFu);
	if (!ptr[pi]) {
		if (mmu_pt_next + 256 > MMU_AREA_END) return 0;
		pt = (volatile u32 *)mmu_pt_next; mmu_pt_next += 256;
		for (i = 0; i < 64; i++) pt[i] = 0;
		ptr[pi] = (u32)pt | 2;
	}
	pt = (volatile u32 *)(ptr[pi] & ~0xFFu);
	return pt + ((a >> 12) & 63);
}

/* identity-map [lo, hi) (page aligned): resident, write-through (CM 00); returns the end reached */
static u32 mmu_map(u32 lo, u32 hi)
{
	u32 a;
	for (a = lo; a < hi; a += 0x1000) {
		volatile u32 *d = mmu_pte(a);
		if (!d) return a;
		*d = a | 1;
	}
	return hi;
}

/* tables of 2^shift bytes of address space touched by the low 16 MB and the chunks (sorted) */
static u32 mmu_slots(const u32 *ck, int n, int shift)
{
	u32 cnt = 0, last = 0xFFFFFFFF, lo = 0, hi = 0x01000000, f, l;
	int k = 0;
	for (;;) {
		if (hi > lo) {
			f = lo >> shift; l = (hi - 1) >> shift;
			if (last != 0xFFFFFFFF && f <= last) f = last + 1;
			if (f <= l) { cnt += l - f + 1; last = l; }
		}
		if (k >= n) break;
		lo = ck[2 * k]; hi = ck[2 * k] + ck[2 * k + 1]; k++;
		if (lo < 0x01000000) lo = 0x01000000;
		if (hi > MMU_RAM_LIM) hi = MMU_RAM_LIM;
	}
	return cnt;
}

/* Build the tables for the low 16 MB (custom page write protected, writable alias at $DFE000) and
 * every RAM chunk ck[0..n) (start, size), switch the MMU on. Chunks that do not fit (no page-table
 * room left, or at/above $40000000) are cut; returns the number of chunks left in ck[]. */
int mmu_enable(u32 *ck, int n)
{
	volatile u32 *root = (volatile u32 *)MMU_ROOT;
	u32 i, np, nt, room, top;
	int k, m = n;
	intena = 0x4004; intreq = 0; dmacon = 0; adkcon = 0;
	for (i = 0; i < 32; i++) aga_setcol(aga_pal, i, CR(0x180 + i * 2), 0, 0);    /* colours written before the trap */
	CW(0x01C) = intena; CW(0x01E) = 0; CW(0x002) = 0; CW(0x010) = 0;
	np = mmu_slots(ck, n, 25); nt = mmu_slots(ck, n, 18);
	room = MMU_AREA_END - MMU_AREA;
	for (i = 0; i < 128; i++) root[i] = 0;
	mmu_ptr_next = MMU_AREA;
	mmu_pt_next = MMU_AREA + np * 512;
	mmu_map(0, 0x01000000);                          /* 1 pointer + 64 page tables: always fits */
	pte_custom = mmu_pte(0x00DFF000);
	*pte_custom |= 4;                                /* custom page: write protected */
	*mmu_pte(0x00DFE000) = 0x00DFF000 | 1;           /* writable alias of the custom page */
	pte_ciaa = mmu_pte(0x00BFE000); *pte_ciaa |= 4;  /* CIA pages: write protected (cia_write) */
	pte_ciab = mmu_pte(0x00BFD000); *pte_ciab |= 4;
	*mmu_pte(0x00DFD000) = 0x00BFE000 | 1;           /* their writable aliases */
	*mmu_pte(0x00DFC000) = 0x00BFD000 | 1;
	for (k = 0; k < n; k++) {
		u32 lo = ck[2 * k], hi = ck[2 * k] + ck[2 * k + 1];
		if (lo >= MMU_RAM_LIM) { m = k; break; }
		if (hi > MMU_RAM_LIM) { hi = MMU_RAM_LIM; ck[2 * k + 1] = hi - lo; }
		if (hi <= 0x01000000) continue;
		top = mmu_map(lo < 0x01000000 ? 0x01000000 : lo, hi);
		if (top < hi) {
			ck[2 * k + 1] = top - lo;
			m = top > lo ? k + 1 : k;
			puts_("[mmu] page-table room used up: RAM from $"); hex(top, 8); puts_(" on stays unmapped and unused\n");
			break;
		}
	}
	puts_("[mmu] tables for low 16 MB + "); dec_((u32)n); puts_(" RAM chunk(s): "); dec_(np); puts_(" pointer + ");
	dec_(nt); puts_(" page tables, need "); dec_(np * 512 + nt * 256); puts_(" of "); dec_(room);
	puts_(" bytes, used $"); hex(MMU_AREA, 8); puts_("-$"); hex(mmu_pt_next - 1, 8); puts_("\n");
	acc_orig = *(volatile u32 *)0x08;
	trace_orig = *(volatile u32 *)0x24;
	*(volatile u32 *)0x08 = (u32)acc_fault;
	*(volatile u32 *)0x24 = (u32)trace_hook;
	/* DTT0/ITT0: $40000000-$7FFFFFFF (Mac I/O, ROM), DTT1/ITT1: $80000000-$FFFFFFFF (video):
	 * enabled, both modes (S field 10), noncachable serialized (CM 10) */
	mmu_on(MMU_ROOT, 0x403FC040, 0x807FC040);
	cw = (volatile u16 *)0x00DFE000;
	ciaa_p = (volatile u8 *)0x00DFD001; ciab_p = (volatile u8 *)0x00DFC000;
	return m;
}
