/* aosmac68k: custom-chip write trap (DESIGN.md D2, read-only shadow page) and virtual blitter.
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
 *   COLORxx -> the 256-entry 24-bit palette (AGA bank/LOCT rule), which the renderer reads,
 *   SPRxCTL/SPRxDATA -> sprite x disarmed/armed (spr_arm, sprite.c).
 * The cartridge writes cells through a writable alias of the same physical page at $DFE000.
 * MOVEM to the page (SSW.CM) is let through once with the page writable and traced (vector 9),
 * then the changed cells are replayed through custom_write().
 *
 * 040 tables (M68040 UM section 3): the layout of ../memmap.h (chip RAM, fast RAM, the block at
 * $F00000, the register cells, empty pages on the zero page). The loader's boot tables run exec's
 * cold start; mmu_enable builds the full tables at $F57000-$F7EFFF (512 bytes per 32 MB touched,
 * 256 bytes per 256 KB touched: about 140 MB of RAM fit), with the write protection below, RAM in
 * copyback or write-through mode (CPU Caches, cache_mode), and switches to them; mmu_on also
 * switches the caches on as that setting says (CACR DE, IE). Mac I/O
 * ($40000000-$7FFFFFFF) and video ($80000000-$FFFFFFFF) go through DTT0/DTT1, noncachable
 * serialized. Pages with nothing behind them read the zero page and are write protected: a write
 * there is dropped (do_wb), or on qemu let through once onto the scratch page, traced.
 *
 * Blitter: the immediate-blit model of UAE: WinUAE blitter.cpp blitter_dofast/_desc (copy, shift,
 * masks, one-word-delayed D write, fill tables from build_blitfilltable) and the UAE 0.8 line
 * algorithm (single dot, octants, SIGN from BLTAPT, texture from BLTBDAT/BSH). Register offsets:
 * hardware/custom.i. */
#include "vecs.h"
#include "../memmap.h"
#include "../move16.h"
#include "diag.h"
#define MREC ((const struct mm_rec *)MM_REC_ADDR)

volatile u16 *cw = (volatile u16 *)0x00DFF000;
/* CIA pages: write-protected like the custom page once the MMU is on; every write by Amiga code goes
 * through cia_write() (vecs.c) with the 8520's write semantics. The cartridge reaches the cells
 * through writable aliases ($DFD000 = CIA-A page $BFE000, $DFC000 = CIA-B page $BFD000). In .data:
 * a ColdReboot (cart_state) starts again from the real addresses, with the MMU off. */
volatile u8 *ciaa_p = (volatile u8 *)0x00BFE001, *ciab_p = (volatile u8 *)0x00BFD000;
static volatile u32 *pte_ciaa, *pte_ciab, *pte_vbr;
static u32 cia_pte_v[2];                          /* the CIA pages' descriptors, resident and write protected */
extern u8 cia_none_page[];                        /* link.ld: RAM behind $BFF000 (mmu_enable) */
#ifdef AKIKO
void akiko_init(volatile u32 *pte);           /* akiko.c: Akiko register trace, test builds */
int akiko_fault(u32 frame, u32 fa, u16 ssw);
int akiko_traced(void);
#endif
u32 ciafaults_c;
u16 intena = 0x4004, intreq, adkcon;              /* INTEN + SOFTINT: what exec enabled before us */
u16 dmacon = 0x0200;                              /* DMAEN: exec sets it before us (KS 40.063 $F80722 move.w #$8200,$96(a0)) */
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

static struct mm_tab mt;              /* the full tables (memmap.h) */
static u32 cells_phys, zero_phys, scratch_phys;   /* custom chip cells, zero page, scratch page */
u32 mmu_mapped[MM_MAXX];              /* bytes the full tables map of each extent of the layout */
static volatile u32 *pte_custom;     /* page descriptor of $DFF000 */
extern void mmu_on(u32 srp, u32 urp, u32 tt0, u32 tt1);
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
#define CHIP(a) ((a) & chip_mask)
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

/* serial.device (cart/devices/serial.c): the SCC receive FIFOs into the ring buffers; a blit runs at
 * IPL 7 here, and a long one drains them every 32 lines (3 characters last 0.5 ms at 57600 baud) */
extern void macser_rx(void) __attribute__((weak));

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
		if ((y & 31) == 31 && macser_rx) macser_rx();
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


/* Paula's audio channels: paula.c (custom_write hands over DMACON, AUDxPER/VOL/DAT, INTREQ acks).
 * Paula's disk DMA: cart/floppy/drive.c (DSKLEN; weak: optional). */
extern void fd_dsklen(u16 v) __attribute__((weak));
/* Paula's serial port: cart/devices/serial.c (SERPER, SERDAT, INTREQ RBF acks, ADKCON UARTBRK; weak) */
extern void paula_ser(u32 off, u16 v) __attribute__((weak));
extern void paula_ser_ack(void) __attribute__((weak));
extern void paula_ser_brk(int on) __attribute__((weak));


/* ---------------- register semantics ---------------- */
/* A bit per word register ($000-$1FE, bit (off >> 1) & 31 of word off >> 6): set for the plain ones, which custom_write
 * only stores (vecs.h CUS_PLAIN). Clear: the cases of custom_write's switch below (DSKLEN $024, SERDAT $030, SERPER $032,
 * BLTSIZE $058, BLTCON0L $05A, BLTSIZH $05E, DMACON $096, INTENA $09A, INTREQ $09C, ADKCON $09E, AUDxPER/VOL/DAT) and of
 * its default (SPRxCTL and SPRxDATA $142-$17C: arm, disarm; colours $180-$1BE: palette). The write sites vecs.c
 * patch_plain rewrites to the alias are checked against it, so a register that gets a meaning here, taken out of the
 * table, leaves them too. */
const u32 cus_plain[8] = { 0xFCFBFFFFu, 0xFFFF4FFFu, 0xC7C717FFu, 0xFFFFC7C7u,
                           0xFFFFFFFFu, 0x99999999u, 0x00000000u, 0xFFFFFFFFu };
void custom_write(u32 off, u16 v)
{
	u16 s;
	if (CUS_PLAIN(off)) { CW(off) = v; return; }
	switch (off) {
	case 0x096:
		s = sr_raise();
		{ u16 old = dmacon; dmacon = (u16)((setclr(dmacon, v) & 0x07ff) | (dmacon & 0x2000)); paula_dmacon(old, dmacon); }
		CW(0x002) = dmacon; CW(0x096) = v; sr_restore(s);
		break;
	case 0x0A6: case 0x0B6: case 0x0C6: case 0x0D6:            /* AUDxPER */
	case 0x0A8: case 0x0B8: case 0x0C8: case 0x0D8:            /* AUDxVOL */
	case 0x0AA: case 0x0BA: case 0x0CA: case 0x0DA:            /* AUDxDAT (manual mode with the DMA off) */
		CW(off) = v;
		s = sr_raise(); paula_reg(off, v); sr_restore(s);
		break;
	case 0x09A:
		s = sr_raise(); intena = (u16)(setclr(intena, v) & 0x7fff); CW(0x01C) = intena; CW(0x09A) = v; sr_restore(s);
		break;
	case 0x09C:
		s = sr_raise(); intreq = (u16)(setclr(intreq, v) & 0x7fff); CW(0x01E) = intreq; CW(0x09C) = v;
		if (!(v & 0x8000) && (v & 0x0780)) paula_ack(v);
		if (!(v & 0x8000) && (v & 0x0800) && paula_ser_ack) paula_ser_ack();
		sr_restore(s);
		break;
	case 0x09E:
		s = sr_raise();
		{ u16 old = adkcon; adkcon = (u16)(setclr(adkcon, v) & 0x7fff);
		  if (((old ^ adkcon) & 0x0800) && paula_ser_brk) paula_ser_brk(adkcon & 0x0800); }   /* UARTBRK */
		CW(0x010) = adkcon; CW(0x09E) = v; sr_restore(s);
		break;
	case 0x030: case 0x032:                                  /* SERDAT, SERPER: Paula's serial port on the SCC */
		CW(off) = v;
		if (paula_ser) { s = sr_raise(); paula_ser(off, v); sr_restore(s); }
		break;
	case 0x024:                                              /* DSKLEN: two writes with DMAEN start the disk DMA */
		CW(0x024) = v;
		if (fd_dsklen) { s = sr_raise(); fd_dsklen(v); sr_restore(s); }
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
		/* SPRxCTL disarms sprite x, SPRxDATA arms it (HRM "Sprite Hardware"; sprite.c) */
		if (off >= 0x140 && off < 0x180 && (off & 6) == 2) spr_arm &= (u8)~(1 << ((off - 0x140) >> 3));
		if (off >= 0x140 && off < 0x180 && (off & 6) == 4) spr_arm |= (u8)(1 << ((off - 0x140) >> 3));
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
extern u8 pra_dirty;                    /* vecs.c pra_apply */
static void cia_wrote(int b, u32 a, u32 n)
{
	u32 x;
	if (!b) pra_dirty = 1;
	for (x = a; x < a + n; x++)
		if ((x & 0xFF) == (b ? 0x00u : 0x01u)) cia_write(b, (x >> 8) & 15, (b ? ciab_p : ciaa_p)[x & 0xF00]);
}
static int cia_page(u32 a) { a &= 0xFFFFF000; return a == 0x00BFE000 ? 1 : a == 0x00BFD000 ? 2 : 0; }
static int vbr_page(u32 a) { return pte_vbr && (a & 0xFFFFF000) == (u32)vbr_tab; }
/* page 0 (vector table at address 0): write protected, guarded slots kept (vbr.c vbr_guard_low).
 * A program that writes page 0 above the vector table ($400-$FFF) while VBR is not 0 uses it as
 * its own memory, often its supervisor stack (Laser Squad: SP $690), where an exception frame that
 * faults while it is stacked halts the CPU: the page is then left writable (low_free) until a
 * program runs on VBR 0 (custom_rmode). WHDLoad swaps the vectors after it has set VBR 0. */
static int low_free;
static volatile u32 *pte_low;
static int low_page(u32 a) { return pte_low && a < 0x1000; }
/* a page below 16 MB with nothing behind it (on the zero page) */
static int void_page(u32 a)
{
	volatile u32 *d;
	if (!zero_phys || a >= MM_LOW16) return 0;
	d = mm_slot(&mt, a, 0);
	return d && (*d & 3) && (*d & ~0xFFFu) == zero_phys;
}
u32 voidfaults_c;

/* Custom page descriptors. Normally the page is resident and write protected: reads are plain RAM
 * reads, writes trap. While a program runs on VBR 0 (WHDLoad's installed program and its kernel at
 * IPL 7) the page is invalid, so reads trap as well: a read refreshes VPOSR/VHPOSR from the VIA
 * clock (beam_live), since a program that polls the beam position with interrupts masked (WHDLoad
 * waits for a display line at IPL 7 before it switches the display back) gets no VIA tick that
 * would move it. M68040 UM 3.2.4: a page descriptor with PDT 00 is invalid. */
#define PTE_CUS_WP  (cells_phys | MM_WP | MM_WT)  /* resident (PDT 01), write protected, write-through */
#define PTE_CUS_RW  (cells_phys | MM_WT)
#define PTE_CUS_INV MM_NEVER                      /* PDT 00, a page nothing maps (memmap.h MM_NEVER: erratum 12) */
static int rmode, rd_tr, cus_tr;
static int low_tr;                  /* tracing a write to page 0 */
static u16 trace_ipl;
static int tracing;
/* The CIA pages follow the same rule: invalid on VBR 0, so that a read of ICR clears the flags as an
 * 8520 does (8520 data sheet, interrupt control register: "the ICR is cleared on a read"; vecs.c
 * cia_icr_read). The Kickstart's own ICR reads go through the read-clear stubs (cart.S); a program
 * on VBR 0 reads the cells: WHDLoad's Kickstart emulation (kick31: cia.resource reads ICR again
 * until no enabled flag is left) looped in its level 2 server for ever on a flag that stayed set. */
/* Warm ATC (analysis/gap-plan.md G2): a descriptor the trap paths change is flushed from the ATCs by its own page,
 * not with PFLUSHA, so that the entries of every other page stay (the tick's, the interrupted program's): each table
 * search a PFLUSHA makes necessary costs about 25 clocks (UM 10.5, PTESTR/W with four-clock memory). PFLUSH (An)
 * invalidates "the entry in each address translation cache" (instruction and data) for An and the function code in
 * DFC: 1 or 2 the user entries, 5 or 6 the supervisor ones, 0, 3, 4 and 7 undefined (M68000 PRM 6-35, PFLUSH for the
 * MC68040). ATC entries are tagged with FC2 (UM figure 3-9), so a page is flushed twice, DFC 1 and DFC 5, and the DFC
 * of the interrupted code is put back. PFLUSHA instead: with 24-bit user tables (mmu_a24: every page below 16 MB has a
 * user alias in every 16 MB, mmu_user_tables: bit 1 of flush_all, set by mmu_enable), above ATC_FEW pages at once,
 * and while bit 0 of the diagnostic cell "flush all" (diag.h D_FLUSH_ALL) is set, so that one start can measure both
 * (HWProbe SPEED). Cost: per page two MOVEC to DFC
 * (7 clocks each) and two PFLUSH (11 each), once a MOVEC from DFC (11) and back (7), against PFLUSHA (11) and the
 * table searches after it (UM 10.5): ATC_FEW pages (306 clocks) cost what 12 table searches after a PFLUSHA cost
 * (computed). qemu flushes the page in every MMU index for PFLUSH (An) and its whole TLB for PFLUSHA (target/m68k
 * helper.c HELPER(pflush): tlb_flush_page, tlb_flush). */
u32 flush_all;                       /* diag.h D_FLUSH_ALL: bit 0 the cell's own (HWProbe SPEED), bit 1 mmu_a24 */
#define ATC_FEW 8
static inline __attribute__((always_inline)) void atc_flush(u32 a)
{
	u32 dfc, fu = 1, fs = 5;
	if (flush_all) { __asm__ volatile("nop\n\tpflusha" ::: "memory"); return; }
	__asm__ volatile("nop\n\tmovec %%dfc,%0\n\tmovec %2,%%dfc\n\tpflush (%1)\n\tmovec %3,%%dfc\n\tpflush (%1)\n\tmovec %0,%%dfc"
	                 : "=&d"(dfc) : "a"(a), "d"(fu), "d"(fs) : "memory");
}
/* pages pg[0..n), n > 0 */
static void atc_flush_n(const u32 *pg, u32 n)
{
	u32 dfc, fu = 1, fs = 5, a;
	if (flush_all || n > ATC_FEW) { __asm__ volatile("nop\n\tpflusha" ::: "memory"); return; }
	__asm__ volatile("nop\n\tmovec %%dfc,%0" : "=d"(dfc) :: "memory");
	while (n--) {
		a = *pg++;
		__asm__ volatile("movec %1,%%dfc\n\tpflush (%0)\n\tmovec %2,%%dfc\n\tpflush (%0)" :: "a"(a), "d"(fu), "d"(fs) : "memory");
	}
	__asm__ volatile("movec %0,%%dfc" :: "d"(dfc) : "memory");
}
/* descriptor d of page a set to v, the page flushed. Unchanged (U and M aside: the CPU's own bits): no flush, since
 * every change is flushed and the ATC holds no entry that differs from the descriptor */
static inline __attribute__((always_inline)) void pte_put(volatile u32 *d, u32 v, u32 a)
{
	if (!((*d ^ v) & ~0x18u)) return;
	*d = v;
	atc_flush(a);
}
static void cia_restore(int b)
{
	volatile u32 *p = b ? pte_ciab : pte_ciaa;
	if (p) pte_put(p, rmode ? MM_NEVER : cia_pte_v[b], b ? 0x00BFD000 : 0x00BFE000);   /* invalid: memmap.h MM_NEVER */
}
static void cus_restore(void)
{
	pte_put(pte_custom, rmode ? PTE_CUS_INV : PTE_CUS_WP, 0x00DFF000);
	cia_restore(0); cia_restore(1);
}
/* on = a program runs on VBR 0; called by the tick and after writes into page 0 (supervisor) */
static int rm_pend;                 /* rmode changed while an instruction was traced: trace_c puts the pages right */
void custom_rmode(int on)
{
	if (on == rmode || !pte_custom) return;
	rmode = on;
	if (on && low_free && pte_low && !low_tr && !vbr_virt0) {
		vbr_low_enter();                              /* the cartridge's handlers into the guarded cells */
		low_free = 0;
		pte_put(pte_low, *pte_low | 4u, 0);
	}
	if (!tracing) cus_restore();
	else rm_pend = 1;
}
/* page 0 writable: the vector table of a program on the virtual VBR 0 (vbr.c vbr_movec), which the
 * CPU does not use */
void low_open(void)
{
	if (!pte_low) return;
	low_free = 1;
	pte_put(pte_low, *pte_low & ~4u, 0);
}
/* bytes [a, a + n) of vbr_tab written (in the cells now, through the alias): each long touched goes
 * to the Amiga table, the slot gets its value from snap back (vbr.c vbr_wrote) */
static u32 vbr_snap[256];
static void vbr_took(u32 a, u32 n)
{
	u32 s = (a - (u32)vbr_tab) >> 2, e = (a + n - 1 - (u32)vbr_tab) >> 2;
	for (; s <= e && s < 256; s++) {
		u32 v = vbr_w[s];
		if (v == vbr_snap[s]) continue;
		vbr_w[s] = vbr_snap[s];
		vbr_wrote((int)s, v);
	}
}

/* bytes of an access of SIZE s (SSW, write-back status): 0 long, 1 byte, 2 word, 3 line (MOVE16) */
static u32 acc_n(u32 s) { return s == 0 ? 4 : s == 1 ? 1 : s == 2 ? 2 : 16; }

/* one write-back inside one page */
static void do_wb1(u32 a, u32 d, u32 size, int slot1, int custom_only, int skip_custom)
{
	int custom = (a & 0xFFFFF000) == 0x00DFF000, cia = cia_page(a);
	if (void_page(a)) return;                    /* nothing behind it: the write is dropped */
	if (slot1) d = wb1_align(a, d, size);
	if (low_page(a)) {
		u32 al = 0x00DFA000 + a;
		if (skip_custom) return;
		if (size == 0) *(volatile u32 *)al = d;
		else if (size == 2) *(volatile u16 *)al = (u16)d;
		else *(volatile u8 *)al = (u8)d;
		custom_rmode(vbr_low_fix());
		return;
	}
	if (vbr_page(a)) {
		u32 al = 0x00DFB000 + (a & 0xFFF), n = size == 0 ? 4 : size == 1 ? 1 : 2, i;
		if (skip_custom) return;
		for (i = 0; i < 256; i++) vbr_snap[i] = vbr_w[i];
		if (size == 0) *(volatile u32 *)al = d;
		else if (size == 2) *(volatile u16 *)al = (u16)d;
		else *(volatile u8 *)al = (u8)d;
		vbr_took(a, n);
		return;
	}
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
/* A write-back. One that crosses a page boundary (a misaligned write: UM 8.4.6.2 MA, 8.4.6.4: the slot holds the
 * whole operand at its first byte) goes out in the pieces the bus would write, a byte at an odd address, then words,
 * a last byte, so that each page's own rule takes its part: a plain write into the trapped page would fault again
 * inside this handler ([PIT] X3, X8). A line (SIZE 3, MOVE16) is never written here: complete_wbs leaves it to the
 * restarted instruction (UM Table 8-6 note d). */
static void do_wb(u32 a, u32 d, u32 size, int slot1, int custom_only, int skip_custom)
{
	u32 e;
	if (size == 3) return;
	e = a + acc_n(size);
	if (((a ^ (e - 1)) & 0xFFFFF000u) == 0) { do_wb1(a, d, size, slot1, custom_only, skip_custom); return; }
	if (slot1) d = wb1_align(a, d, size);
	while (a < e) {
		u32 k = e - a, w = !(a & 1) && k >= 2;
		do_wb1(a, (d >> (8 * (k - (w ? 2 : 1)))) & (w ? 0xFFFFu : 0xFFu), w ? 2 : 1, 0, custom_only, skip_custom);
		a += w ? 2 : 1;
	}
}

/* the frame's write-back slots WB1 (bus controller, oldest), WB2, WB3: status, address, data offsets */
static const u8 so[3] = { 0x12, 0x10, 0x0E }, ao[3] = { 0x28, 0x20, 0x18 }, dofs[3] = { 0x2C, 0x24, 0x1C };
static int wb_line;                 /* complete_wbs found a MOVE16 line pending (TT 01): not written */
static int complete_wbs(u32 frame, int skip_custom)
{
	int s, n = 0;
	wb_line = 0;
	for (s = 0; s < 3; s++) {                    /* WB1 (bus controller, oldest), WB2, WB3 */
		u16 st = F16(so[s]);
		if (!(st & 0x80)) continue;
		/* a MOVE16 write (TT 01, only ever in WB2): "do no write-backs and allow the instruction to restart"
		 * (UM 8.4.6.7 case 5, Table 8-6 "Write Page Fault"; it reads its RAM source again). Written and counted,
		 * RTE would restart it into the same protected page for ever ([PIT] X1). */
		if ((st & 0x18) == 0x08) { wb_line = 1; continue; }
		do_wb(F32(ao[s]), F32(dofs[s]), (st >> 5) & 3, s == 0, 0, skip_custom);
		F16(so[s]) = (u16)(st & ~0x80);
		n++;
	}
	return n;
}
/* The pending write-backs of a write fault into a trapped page (UM 8.4.6.7: the handler completes them, WB1 first).
 * 1: they held the faulted write, which is done now, and RTE goes on after the instruction. 0: the instruction is
 * restarted, so the caller lets the page through once (traced): a MOVEM (CM: restarted from its saved effective
 * address; the slots into trapped pages skipped, the restarted MOVEM writes them), a MOVE16 line (wb_line), a locked
 * read-modify-write (LK: TAS, CAS, CAS2; its read cycle faulted, so its write is in no slot and the slots written
 * were earlier writes), or no slot at all (qemu's 68040 restarts every faulted write). */
static int wbs_done(u32 frame, u16 ssw)
{
	if (ssw & 0x1000) { complete_wbs(frame, 1); return 0; }
	return complete_wbs(frame, 0) && !wb_line && !(ssw & 0x0200);
}

static u16 snap[256];
static u8 replay[256];
static u32 tr_lo, tr_hi;            /* cells [tr_lo, tr_hi) of the traced custom-page write */
static u32 ex_lo, ex_hi;            /* cells [ex_lo, ex_hi) among them: the faulted access's, written for certain */
u32 trfaults_c, rdfaults_c, lowfaults_c;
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
	case 0x024: *sent = 0x1A5A; return 1;   /* DSKLEN: the same value twice starts the DMA (DMA off, length $1A5A: unused) */
	case 0x096: case 0x09A: case 0x09C: case 0x09E: *sent = 0; return 1;
	case 0x0AA: case 0x0BA: case 0x0CA: case 0x0DA: *sent = 0xF5A5; return 1;     /* AUDxDAT: every write plays */
	case 0x030: *sent = 0xF5A5; return 1;   /* SERDAT: every write sends a character (two equal ones in a row) */
	}
	if (off >= 0x140 && off < 0x180 && ((off & 6) == 2 || (off & 6) == 4)) { *sent = 0xF5A5; return 1; }   /* SPRxCTL/SPRxDATA: (dis)arm */
	if (off >= 0x180 && off < 0x1C0) { *sent = 0xF5A5; return 1; }
	return 0;
}

static int cia_tr;                  /* tracing a write to a CIA page: 1 CIA-A, 2 CIA-B */
static int cia_rd, cia_icr;         /* tracing a read of a CIA page on VBR 0 (bit 0 CIA-A, bit 1 CIA-B), of its ICR */
u32 ciardfaults_c;
static int vbr_tr;                  /* tracing a write to the private vector table */
static volatile u32 *void_tr;       /* tracing a write to a page with nothing behind it: its descriptor */
static u32 cia_tr_a, cia_tr_n;
#ifndef RELEASE
/* Trapped writes by register and by site (diag.h struct dx_traps), for the A4000 gap's measurements
 * (analysis/gap-plan.md G1). Every write counts for its register; one write in DX_SITE_SMP (a count, odd so
 * that a loop over two or four sites does not show only one of them) is looked up as a site, in four slots
 * from a hash of its PC: a hit counts it, a new site takes a free slot, else the one with the fewest samples
 * among the four loses one and the new site takes it at 0 (Misra-Gries within the four slots: a hot site keeps
 * its slot against the cold ones; lost = the samples no site holds). The sampling keeps the trap's added cost
 * at an increment and a count for most writes (a lookup, a few dozen instructions, measured 2.4 to 3.4 us per
 * write in qemu's speed set when done for every write). The stacked PC is the writing instruction's when qemu
 * restarts it; after completed write-backs (real 68040) it is the PC of the instruction executing when the
 * fault was detected, a later one (M68040 UM 8.2.1, 8.4.6). */
struct dx_traps trap_tab;
static u32 trap_smp;
static void __attribute__((noinline)) trap_site(u32 pc, u32 o, u16 ssw, int wb)
{
	u32 h = ((pc >> 1) ^ (pc >> 7)) & (DX_SITES - 1), i;
	struct dx_site *s, *m = &trap_tab.site[h];
	for (i = 0; i < 4; i++) {
		s = &trap_tab.site[(h + i) & (DX_SITES - 1)];
		if (s->pc == pc) { s->n++; return; }
		if (s->n < m->n) m = s;
	}
	if (m->n && --m->n) { trap_tab.lost += 2; return; }
	if (m->pc) trap_tab.lost++;
	m->pc = pc; m->n = 1; m->reg = (u16)(o << 1);
	m->form = (u8)(((ssw >> 5) & 3) | ((ssw & 0x1000) ? 4 : 0) | (wb ? 8 : 0));
}
static inline void trap_note(u32 frame, u32 fa, u16 ssw, int wb)
{
	u32 o = (fa & 0xFFF) >> 1;
	trap_tab.reg[o]++;
	if (++trap_smp < DX_SITE_SMP) return;
	trap_smp = 0;
	trap_site(F32(2), o, ssw, wb);
}
#define TRAP_NOTE(wb) trap_note(frame, lo, ssw, wb)
#else
#define TRAP_NOTE(wb) ((void)0)
#endif
/* T1 and IPL 7 for the restarted instruction, once per instruction: a second trapped access of the
 * same instruction (a custom-page read on VBR 0, then its write into page 0, a CIA page or the
 * vector table) finds the frame at IPL 7 already. The IPL trace_c restores is the one of the first
 * trap; taken from the second frame it is 7, and the program runs on with no interrupt and no VIA1
 * tick (Zool 2 waits for a vertical blank in its main loop). tests/run.py test traps. */
static void trace_one(u32 frame)
{
	if (tracing) return;
	trace_ipl = (u16)(F16(0) & 0x0700);
	F16(0) |= 0x8700;
	tracing = 1;
}
/* A bus error (TEA: SSW ATC = 0) inside a range of cart.S fix_tab: resumed at the range's resume address. The frame's
 * PC is set to it and the SSW's continuation bits (CP, CU, CT, CM) cleared, so RTE pops the 60-byte frame and goes
 * on there (UM 8.4.6.7) instead of restarting the faulted instruction. The pending write-backs are completed first
 * (UM 8.4.6: the handler must), except
 * those into the page of the fault address: the device's own writes, which the resume code counts from the device
 * (scsi.c esp_blind: the transfer counter). A write-back to RAM done twice (erratum 11: a write-back repeated after
 * a table walk during stacking) writes the same value again. Returns 0 outside the table (the old vector).
 * fix_tea_c: the bus errors resumed (diag.h D_FIX_TEA). */
extern const u32 fix_tab[];
u32 fix_tea_c;
static int fix_fault(u32 frame)
{
	const u32 *f;
	u32 pc = F32(2), pg = F32(0x14) & 0xFFFFF000u, s;
	for (f = fix_tab; f[0]; f += 3) {
		if (pc < f[0] || pc >= f[1]) continue;
		for (s = 0; s < 3; s++) {
			u16 st = F16(so[s]);
			u32 a = F32(ao[s]);
			if ((st & 0x80) && (a & 0xFFFFF000u) != pg) do_wb(a, F32(dofs[s]), (st >> 5) & 3, s == 0, 0, 0);
		}
		fix_tea_c++;
		F32(2) = f[2];
		F16(0x0C) &= 0x0FFF;
		return 1;
	}
	return 0;
}
/* An ATC fault on a write: bytes [*lo, *hi) of the page that faulted (pg), the first *ehi - *lo of them written by
 * the access for certain. SIZE is the original access's; a line (MOVE16) is the 16 bytes of FA's line. MA: the
 * part on the next page faulted (FA: the first byte). qemu sets no MA (its fault address is the faulted part's own)
 * and reports a MOVE16 as its first 8-byte half, SIZE long at the line's start (target/m68k m68k_copy_line): a long
 * fault on a 16-byte boundary takes the line. An access whose rest lies on the next page faults there on its own. */
static inline __attribute__((always_inline)) void acc_range(u32 fa, u16 ssw, u32 pg, u32 *lo, u32 *hi, u32 *ehi)
{
	u32 x = acc_n((ssw >> 5) & 3), l = x == 16 ? fa & ~15u : fa, e = l + x, h = x == 4 && !(fa & 15) ? l + 16 : e;
	if (ssw & 0x0800) l = pg;
	else if ((l ^ (h - 1)) & 0xFFFFF000u) h = e = (l | 0xFFFu) + 1;
	*lo = l; *hi = h; *ehi = e;
}

/* The access fault contract (M68040 UM 8.4.6, Table 8-6; [PIT] 4.3): what acc_fault_c takes. Everything else goes to
 * the old vector (cart.S acc_orig: the program's or Kickstart's handler, else the crash record), and so does a fault
 * that the fault-loop guard (acc_fault_c, below) finds coming back without its instruction completing.
 * - An ATC fault on a write, or on the read of a locked read-modify-write (LK), into the custom page, a CIA page,
 *   page 0, the private vector table or a page with nothing behind it: the pending write-backs completed (a
 *   misaligned one split by page, do_wb), or the instruction restarted with the page let through once and traced
 *   (trace_c): MOVEM (CM), MOVE16 (a line in WB2, TT 01), TAS/CAS (LK), qemu's restarted writes (wbs_done).
 * - An ATC fault on a read of the custom page or a CIA page on VBR 0 (rmode): the page readable for the restarted
 *   instruction, traced.
 * - A bus error (ATC 0) inside a range of cart.S fix_tab: resumed there (fix_fault).
 * - Test builds: Akiko's registers.
 * The page that faulted is FA's, or with MA the next one. */
static inline __attribute__((always_inline)) int acc_take(u32 frame)
{
	u16 fv = F16(6), ssw = F16(0x0C);
	u32 fa = F32(0x14), i, lo, hi, ehi, pg, x;
	int cia, rd;
	if ((fv >> 12) != 7) return 0;
#ifdef AKIKO
	if ((fa & 0xFFFFF000) == 0x00B80000 && akiko_fault(frame, fa, ssw)) {   /* akiko.c, test builds */
		if (!tracing) { trace_ipl = (u16)(F16(0) & 0x0700); F16(0) |= 0x8700; tracing = 1; }
		return 1;
	}
#endif
	/* LK: the read cycle of a locked read-modify-write (TAS, CAS, CAS2), which the 68040 checks as a write: RW and
	 * LK both set (UM 8.4.6.7; [PIT] X2). It takes the write paths; as a read it would find the page readable and
	 * fault again for ever. MA: a misaligned access that faulted on its second page, FA its first byte (UM
	 * 8.4.6.2, 8.4.6.4; [PIT] X3): the page that faulted is the next one. */
	rd = (ssw & 0x0300) == 0x0100;
	pg = (fa & 0xFFFFF000u) + ((ssw & 0x0800) ? 0x1000u : 0);
	if ((ssw & 0x0400) && rd) {
		if (!rmode) return 0;
		if (pg == 0x00DFF000) {
			/* a read of the custom page on VBR 0: the beam position as it is now, the page readable
			 * for the restarted instruction (traced; trace_c makes it invalid again) */
			rdfaults_c++;
			if ((F16(0) & 0x0700) >= 0x0600) cia_live();   /* no tick at IPL 6-7: CIA timers, INTREQ (vecs.c) */
			beam_live();
			pte_put(pte_custom, PTE_CUS_WP, 0x00DFF000);
			rd_tr = 1;
			trace_one(frame);
			return 1;
		}
		cia = cia_page(pg);
		if (!cia || !pte_ciaa) return 0;
		/* a read of a CIA page on VBR 0: readable for the restarted instruction (traced); a read
		 * that covers ICR (CIA-A $BFED01, CIA-B $BFDD00) clears the flags in trace_c */
		ciardfaults_c++;
		if ((F16(0) & 0x0700) >= 0x0600) cia_live();   /* no tick at IPL 6-7: the timers as they stand (vecs.c) */
		x = acc_n((ssw >> 5) & 3);
		if ((cia == 1 ? 0x00BFED01u : 0x00BFDD00u) - (x == 16 ? fa & ~15u : fa) < x) cia_icr |= cia;
		pte_put(cia == 1 ? pte_ciaa : pte_ciab, cia_pte_v[cia - 1], pg);
		cia_rd |= cia;
		trace_one(frame);
		return 1;
	}
	if (!(ssw & 0x0400)) return fix_fault(frame);      /* a bus error: fix_tab */
	cia = cia_page(pg);
	if (low_page(pg)) {
		/* a write into page 0: completed write-backs (real 68040, do_wb), or the instruction let
		 * through once, traced (qemu, MOVEM); vbr_low_fix keeps the guarded slots */
		lowfaults_c++;
		if (!rmode && !(ssw & 0x0800) && (fa & 0xFFF) >= 0x400) {
			/* page 0 as a program's own memory (low_free): writable from here on, the write done */
			__asm__ volatile("movec %%vbr, %0" : "=d"(i));
			if (i != 0) {
				low_free = 1;
				pte_put(pte_low, *pte_low & ~4u, 0);
				puts_("[vecs] page 0 written above the vectors: writable until VBR 0\n");
				/* WHDLoad clears and loads the installed program's memory from 0 before it sets VBR 0:
				 * its MOVEC to VBR near this code are rerouted now (vbr.c), so VBR 0 is virtual from the start */
				if (vbr_whd_patch(F32(2))) puts_("[vecs] MOVEC to/from VBR rerouted near the page-0 writer\n");
				if (!(ssw & 0x1000)) complete_wbs(frame, 0);
				return 1;
			}
		}
		if (wbs_done(frame, ssw)) return 1;
		/* the instruction writes page 0 itself: on VBR 0 a guarded cell (the trace vector among
		 * them) may hold the program's value until trace_c, so the one instruction runs on vbr_tab */
		__asm__ volatile("movec %%vbr, %0" : "=d"(i));
		low_tr = i == 0 ? 2 : 1;
		if (i == 0) __asm__ volatile("movec %0, %%vbr" :: "d"((u32)vbr_tab));
		pte_put(pte_low, *pte_low & ~4u, 0);
		trace_one(frame);
		return 1;
	}
	if (vbr_page(pg)) {
		/* a write into the private vector table: as for a CIA page, completed write-backs (real
		 * 68040) or the instruction let through once, traced (qemu, MOVEM); trace_c compares the
		 * whole table, so a MOVEM is caught too */
		vbr_fault_c++;
		if (wbs_done(frame, ssw)) return 1;
		for (i = 0; i < 256; i++) vbr_snap[i] = vbr_w[i];
		vbr_tr = 1;
		pte_put(pte_vbr, *pte_vbr & ~4u, pg);
		trace_one(frame);
		return 1;
	}
	if (cia && pte_ciaa) {
		/* a CIA register write: complete the queued write-backs (real 68040), or let the restarted
		 * instruction write the page once, traced at IPL 7 (qemu), and give the register its
		 * meaning in trace_c (the bytes [lo, hi)) */
		ciafaults_c++;
		if (wbs_done(frame, ssw)) return 1;
		acc_range(fa, ssw, pg, &lo, &hi, &ehi);
		if ((ssw & 0x0200) && rmode) {
			/* TAS/CAS on VBR 0: its read cycle as the read path takes it (ICR among the bytes cleared) */
			if ((F16(0) & 0x0700) >= 0x0600) cia_live();
			for (x = lo; x < hi; x++) if ((x & 0xFFF) == (cia == 1 ? 0xD01u : 0xD00u)) cia_icr |= cia;
			cia_rd |= cia;
		}
		cia_tr = cia; cia_tr_a = lo; cia_tr_n = hi - lo;
		pte_put(cia == 1 ? pte_ciaa : pte_ciab, cia_pte_v[cia - 1] & ~4u, pg);
		trace_one(frame);
		return 1;
	}
	if (void_page(pg)) {
		/* a write to a page with nothing behind it: dropped (do_wb), or the instruction let through
		 * once onto the zeroed scratch page, traced (qemu, MOVEM); trace_c puts the zero page back */
		voidfaults_c++;
		if (wbs_done(frame, ssw)) return 1;
		for (i = 0; i < 1024; i++) ((volatile u32 *)MM_SCRATCH_PAGE)[i] = 0;
		void_tr = mm_slot(&mt, pg, 0);
		*void_tr = scratch_phys | MM_CB;
		/* PFLUSHA: the descriptor may be in the page table that every empty 256 KB span shares (memmap.h mm_void),
		 * so other logical pages use it too */
		__asm__ volatile("nop\n\tpflusha" ::: "memory");
		trace_one(frame);
		return 1;
	}
	if (pg != 0x00DFF000) return 0;
	wfaults_c++;
	acc_range(fa, ssw, pg, &lo, &hi, &ehi);
	if (wbs_done(frame, ssw)) { TRAP_NOTE(1); return 1; }
	/* No write-back completed the write: RTE restarts the instruction (qemu's 68040 restarts it instead of
	 * queueing the write; a MOVE16 line; TAS/CAS); MOVEM restarts from its effective address (CM) */
	if (ssw & 0x1000) cmfaults_c++;
	else trfaults_c++;
	TRAP_NOTE(0);
	if ((ssw & 0x0200) && rmode) {
		/* TAS/CAS on VBR 0: its read cycle sees the beam position as it is now (the read path's rule) */
		if ((F16(0) & 0x0700) >= 0x0600) cia_live();
		beam_live();
	}
	/* Let the restarted instruction write the cells directly, traced, with interrupts masked;
	 * trace_c() then replays them through custom_write(): the cells of the faulted access ([lo, ehi),
	 * ex_lo-ex_hi) always, since a restarted 68040 instruction writes its whole operand (CAS too: the value
	 * read is written back when the compare fails, UM 7.4.5), and they keep their values meanwhile for an
	 * instruction that reads them first (TAS, CAS; on qemu, which restarts them, ADD, OR, BSET...); the other
	 * cells the instruction may write (a MOVEM: the whole page; the rest of qemu's MOVE16 line) when they
	 * changed or, for the strobe cells, were written at all. The whole page is about 30000 instructions per
	 * write on qemu, whose 68040 restarts the instruction (HWProbe SPEED). */
	sent5a = CR(0x040) & 0x00FF;
	ex_lo = (lo & 0xFFF) >> 1; ex_hi = (((ehi - 1) & 0xFFF) >> 1) + 1;
	if (ssw & 0x1000) { tr_lo = 0; tr_hi = 256; }
	else { tr_lo = ex_lo; tr_hi = (((hi - 1) & 0xFFF) >> 1) + 1; if (tr_hi > 256) tr_hi = 256; }
	for (i = tr_lo; i < tr_hi; i++) { u16 sent; snap[i] = CR(i * 2); if ((i < ex_lo || i >= ex_hi) && strobe(i * 2, &sent)) CW(i * 2) = sent; }
	pte_put(pte_custom, PTE_CUS_RW, 0x00DFF000);   /* table page noncachable serialized: in RAM now */
	cus_tr = 1;
	trace_one(frame);                            /* T1 + IPL 7 for the one instruction */
	return 1;
}

/* The fault-loop guard ([PIT] 4.3, X13; analysis/gap-plan.md P1b). A case the contract above gets wrong shows as the
 * same access fault (PC, fault address, SSW) coming back for ever: a hang that the test suite saw only as a timeout.
 * - A fault while the instruction it restarted is still traced (tracing, and T1 in the stacked SR: a restarted
 *   instruction's trace exception comes after it completes) is that instruction's next fault; the same one LOOP_N
 *   times in a row is given up (fault_loop). One instruction that traps on two pages faults twice, each time with
 *   another address or SSW. trace_c, the instruction done, clears the count.
 * - A fault taken with no trace armed (write-backs completed: RTE goes on after the writing instruction; a bus error
 *   resumed by fix_tab) cannot be told from a loop that writes one register: the same one LOOP_PROBE times in a row
 *   has the instruction at the stacked PC traced once. Its trace exception shows that it ran (a loop); the same
 *   fault under the trace counts as above.
 * Given up: the trace state dropped without replaying the instruction's writes (it made none), the count in
 * faultloops_c (diag.h D_FAULT_LOOPS), the fault passed on to the old vector, and the crash record (crash.c
 * crash_exc, also for a program's own handler) names it with PC, address and SSW. Cost on the path of a fault that
 * arms a trace (every trapped write on qemu): a test of tracing before and after, and the count cleared in trace_c. */
#define LOOP_N     16
#define LOOP_PROBE 256
static u32 lp_pc, lp_fa, lp_n;      /* the fault under the trace, its count */
static u32 lq_pc, lq_fa, lq_n;      /* the fault taken with no trace armed, its count */
static u16 lp_ssw, lq_ssw;
static int tr_drop;                 /* trace_c from fault_loop: the traced instruction did not complete */
u32 faultloops_c;
extern u32 crash_loop_pc, crash_loop_n;   /* crash.c */
#ifndef RELEASE
u32 loop_test;                      /* development builds: a fault at this address is taken doing nothing, so that it
                                     * comes back (bench/crashtest; diag.h D_LOOP_TEST); cleared when given up */
#endif
int trace_c(u32 frame);
/* 1: the fault is the one before, the LOOP_N-th time in a row under the trace */
static int __attribute__((noinline)) loop_seen(u32 frame)
{
	u32 pc = F32(2), fa = F32(0x14);
	u16 ssw = F16(0x0C);
	if ((F16(6) >> 12) != 7) return 0;
	if (pc == lp_pc && fa == lp_fa && ssw == lp_ssw) return ++lp_n >= LOOP_N;
	lp_pc = pc; lp_fa = fa; lp_ssw = ssw; lp_n = 1;
	return 0;
}
static void __attribute__((noinline)) loop_probe(u32 frame)
{
	u32 pc = F32(2), fa = F32(0x14);
	u16 ssw = F16(0x0C);
	if (pc == lq_pc && fa == lq_fa && ssw == lq_ssw) {
		if (++lq_n >= LOOP_PROBE) { lq_n = 0; trace_one(frame); }
		return;
	}
	lq_pc = pc; lq_fa = fa; lq_ssw = ssw; lq_n = 1;
}
static int __attribute__((noinline)) fault_loop(u32 frame)
{
	faultloops_c++;
#ifndef RELEASE
	loop_test = 0;
#endif
	tr_drop = 1; (void)trace_c(frame); tr_drop = 0;
	lp_pc = lq_pc = 0; lq_n = 0;
	crash_loop_pc = F32(2); crash_loop_n = LOOP_N;
	puts_("[mmu] fault loop given up: pc $"); hex(F32(2), 8); puts_(" addr $"); hex(F32(0x14), 8);
	puts_(" ssw $"); hex(F16(0x0C), 4); puts_("\n");
	return 0;
}
int acc_fault_c(u32 frame)
{
	int r;
	if (tracing && (F16(0) & 0x8000) && loop_seen(frame)) return fault_loop(frame);
#ifndef RELEASE
	if (loop_test && F32(0x14) == loop_test && (F16(6) >> 12) == 7) r = 1;
	else
#endif
	r = acc_take(frame);
	if (r && !tracing) loop_probe(frame);
	return r;
}

int trace_c(u32 frame)
{
	u32 i;
	if (!tracing) return 0;
	tracing = 0;
	lp_n = 0;                                   /* the instruction completed (fault-loop guard) */
	F16(0) = (u16)((F16(0) & 0x38ff) | trace_ipl);
	/* every kind the instruction trapped for (one instruction can take several: a custom-page read
	 * on VBR 0 and a write into page 0 or a CIA page) */
#ifdef AKIKO
	(void)akiko_traced();                       /* test builds: the Akiko trace is one of the kinds too */
#endif
	if (low_tr) {
		pte_put(pte_low, *pte_low | 4u, 0);
		if (low_tr == 2) __asm__ volatile("movec %0, %%vbr" :: "d"(0));
		i = low_tr;
		low_tr = 0;
		custom_rmode(vbr_low_fix());
		if (i == 2) (void)vbr_whd_enter(F32(2));    /* VBR 0 set by WHDLoad's code here: virtual from now on (vbr.c) */
	}
	if (vbr_tr) {
		vbr_tr = 0;
		pte_put(pte_vbr, *pte_vbr | 4u, (u32)vbr_tab & ~0xFFFu);
		vbr_took((u32)vbr_tab, 1024);
	}
	if (void_tr) {
		*void_tr = zero_phys | MM_CB | MM_WP;
		void_tr = 0;
		__asm__ volatile("nop\n\tpflusha" ::: "memory");                /* the shared page table: as above */
	}
	if (cia_rd) {
		int b;
		for (b = 0; b < 2; b++) {
			if (((cia_icr >> b) & 1) && !tr_drop) cia_icr_read(b);
			if ((cia_rd >> b) & 1) cia_restore(b);
		}
		cia_rd = cia_icr = 0;
	}
	if (cia_tr) {
		int b = cia_tr - 1;
		cia_tr = 0;
		cia_restore(b);
		if (!tr_drop) cia_wrote(b, cia_tr_a, cia_tr_n);
	}
	/* the custom page as rmode has it; the CIA pages too after an rmode change during the instruction (else they are
	 * as rmode has them: cia_rd and cia_tr above) */
	if (rm_pend) { rm_pend = 0; cus_restore(); }
	else if (cus_tr || rd_tr) pte_put(pte_custom, rmode ? PTE_CUS_INV : PTE_CUS_WP, 0x00DFF000);
	rd_tr = 0;
	if (!cus_tr) return 1;                       /* a read on VBR 0, or none */
	cus_tr = 0;
	/* two passes: every strobe cell gets its value back before any replay, since a replayed
	 * write may read other cells (an INTREQ ack reads AUDxDAT, paula.c man_take) */
	for (i = tr_lo; i < tr_hi; i++) {
		u16 v = CR(i * 2), off = (u16)(i * 2), sent;
		if (i >= ex_lo && i < ex_hi) { CW(off) = snap[i]; replay[i] = !tr_drop || v != snap[i]; }   /* as complete_wbs: the old value until custom_write */
		else if (strobe(off, &sent)) {
			CW(off) = snap[i];
			replay[i] = v != sent;
		} else replay[i] = v != snap[i];
		snap[i] = v;
	}
	for (i = tr_lo; i < tr_hi; i++) if (replay[i]) custom_write(i * 2, snap[i]);
	return 1;
}

/* ---------------- MMU ---------------- */
COLD void chip_init(void)
{
	build_filltab();
}

/* CPU Caches (CPU Options, m68k.c cpu_settings): 0 Copyback (RAM pages copyback, both caches on),
 * 1 Write-Through (RAM pages write-through: memory holds every write at once, so code a program
 * writes and then runs is fetched as written once the instruction cache misses), 2 Data Only
 * (write-through, instruction cache off: self-modifying code runs as on a 68000), 3 Instruction
 * Only (data cache off, as on a 68020), 4 Disabled (both off, as on a 68000). The RAM pages of the
 * full tables get the mode (memmap.h mm_build, argument ram); cart.S mmu_on sets CACR from
 * mmu_cacr_and/or; exec's CacheControl cannot switch on what the setting leaves off (m68k.c
 * cc_allow). The caches are also pushed at the end of every disk DMA (floppy/drive.c). */
int cache_mode;
u32 mmu_cacr_and = 0xFFFFFFFF, mmu_cacr_or = 0x80008000;

/* 24-bit addressing (HWX[7] bit 8, memmap.h MM_A24; turned on with a 68000/68010/68EC020 CPU choice):
 * programs of that time keep flags in the top byte of addresses, which a 68000 ignores. The user
 * tables (URP) map every 16 MB of the address space onto the low 16 MB: one pointer table whose 128
 * entries are the full tables' entries for 0-16 MB, twice, under every root entry. Supervisor mode
 * keeps the full tables (SRP) and the TT registers turn supervisor only (S field 01, M68040 UM
 * 3.3.1), so user-mode accesses above 16 MB go through the user tables too. The Mac I/O and video
 * pages that task-level drivers use (macscsi.device, serial.device, audio.device: $50F00000-$50F3FFFF;
 * Mac.card: the video RAM $F9000000-$F91FFFFF and the DAFB registers $F9800000-$F983FFFF) are mapped
 * at their own addresses in the user tables, noncachable serialized: a top byte of $50 or $F9 does
 * not mirror. RAM above 16 MB is not given to exec then (vecs.c add_fast_ram). Returns the user root
 * table, 0 when the room ran out. */
int mmu_a24;

/* cart.S aline_hook (vector 10; analysis/gap-plan.md G5a): a Line-A site's write that is not to a plain register of
 * the custom page, completed as the write trap completes a write-back (do_wb, at IPL 7): custom_write for a register
 * with side effects, the cells' rules for a CIA page, page 0 and the vector table, dropped on a page with nothing
 * behind it, a plain write elsewhere. size as the SSW has it (2 word, 0 long); sr the stacked SR: from user mode with
 * 24-bit addressing the address is its low 24 bits (every 16 MB maps the low 16 MB there). */
void aline_wb(u32 a, u32 d, u32 size, u32 sr)
{
	if (mmu_a24 && !(sr & 0x2000)) a &= 0x00FFFFFFu;
	do_wb(a, d, size, 0, 0, 0);
}
static u32 mmu_user_tables(void)
{
	volatile u32 *root = (volatile u32 *)mt.w, *ur, *p24, *pio, *pvid, *src;
	u32 urp, x24, xio, xvid, i, k;
	static const u32 io[3][2] = { { 0x50F00000u, 0x50F40000u }, { 0xF9000000u, 0xF9200000u }, { 0xF9800000u, 0xF9840000u } };
	if (!(root[0] & 2) || !(urp = mm_alloc(&mt, 512)) || !(x24 = mm_alloc(&mt, 512)) || !(xio = mm_alloc(&mt, 512)) || !(xvid = mm_alloc(&mt, 512)))
		return 0;
	src = MM_TW(&mt, root[0] & ~0x1FFu);
	ur = MM_TW(&mt, urp); p24 = MM_TW(&mt, x24); pio = MM_TW(&mt, xio); pvid = MM_TW(&mt, xvid);
	for (i = 0; i < 128; i++) {                    /* through a register: net/chkautoinc.py */
		u32 v = src[i & 63];
		__asm__ volatile("" : "+d"(v));
		p24[i] = v; pio[i] = v; pvid[i] = v;
		ur[i] = x24 | 2;
	}
	ur[0x50000000u >> 25] = xio | 2;
	ur[0xF9000000u >> 25] = xvid | 2;
	for (k = 0; k < 3; k++) {
		volatile u32 *ptr = k ? pvid : pio;
		u32 a;
		for (a = io[k][0]; a < io[k][1]; a += 0x40000) {
			u32 pt = mm_alloc(&mt, 256);
			volatile u32 *d;
			if (!pt) return 0;
			d = MM_TW(&mt, pt);
			for (i = 0; i < 64; i++) d[i] = (a + i * 0x1000) | MM_NCS;
			ptr[(a >> 18) & 127] = pt | 2;
		}
	}
	return urp;
}

/* page descriptor slot of logical a in the full tables (tables taken as needed); 0: no room */
static volatile u32 *mmu_pte(u32 a) { return mm_slot(&mt, a, 1); }

/* M bit self-check (analysis/gap-plan.md G3a; [PIT] M5): the 68040 sets M (bit 4) in a page descriptor at the first
 * write through the page (M68040 UM 3.2.2.3), also when the page's ATC entry was made by a read before it (UM 3.3). qemu 11.1.2
 * did not: a read entered a clean writable page into its TLB with write permission, so the write after it found the
 * entry and set no M (target/m68k/helper.c get_physical_address; qemu issue 3486; tests/qemu-m68k-tlb-modified.patch).
 * Every start checks it on the page at $BFF000 (cia_none_page, plain RAM nothing has used yet), at IPL 7: U and M
 * cleared, the page flushed, a read, the descriptor, a write of the value read, the descriptor (the tables are
 * noncachable, memmap.h MM_NCS: the descriptor read is the table walk's write). Logged; mbit_self (diag.h
 * D_MBIT_SELF) holds the result for the renderer (G3b) and HWProbe: 1 right (M clear after the read, set after the
 * write), 2 M still clear after the write, 3 M set by the read, 0 not run. bench/traptest checks the same in user
 * mode through chip_mod_pages. mmu_enable runs in the exec task (user mode): the check through crash_super. */
u32 mbit_self;
static volatile u32 *mbit_d;
static COLD void mbit_run(void)
{
	volatile u32 *d = mbit_d, *p = (volatile u32 *)0x00BFF000;
	u32 v, mr, mw;
	*d &= ~0x18u;
	atc_flush(0x00BFF000);
	v = *p;
	mr = *d & 0x10;
	*p = v;
	__asm__ volatile("nop" ::: "memory");
	mw = *d & 0x10;
	mbit_self = mr ? 3 : mw ? 1 : 2;
}
static COLD void mbit_check(void)
{
	if (!(mbit_d = mmu_pte(0x00BFF000))) return;
	crash_super(mbit_run);
	puts_("[mmu] M bit after a read: "); puts_(mbit_self == 3 ? "set" : "clear");
	puts_(", after a write: "); puts_(mbit_self == 2 ? "clear" : "set");
	puts_(mbit_self == 1 ? " (right)\n" : " (wrong: modified pages are not seen)\n");
}

/* Build the full tables of the layout (memmap.h, MM_REC_ADDR) with the custom page write protected
 * (writable alias $DFE000), the CIA pages, page 0 and the cartridge's vector table likewise, and
 * switch to them. Returns 0, or 1 when the table room ran out (RAM above 16 MB cut short:
 * mmu_mapped). */
COLD int mmu_enable(void)
{
	const struct mm_rec *r = MREC;
	u32 i;
	int res;
	u32 pg_ram = cache_mode == 0 || cache_mode == 3 ? MM_CB : MM_WT;
	static const u32 cand[5] = { 0xFFFFFFFF, 0xFFFFFFFF, ~0x00008000u, ~0x80000000u, ~0x80008000u };
	static const u32 cor[5] = { 0x80008000, 0x80008000, 0x80000000, 0x00008000, 0 };
	if (cache_mode >= 0 && cache_mode <= 4) { mmu_cacr_and = cand[cache_mode]; mmu_cacr_or = cor[cache_mode]; }
	intena = 0x4004; intreq = 0; dmacon = 0x0200; adkcon = 0;
	for (i = 0; i < 32; i++) aga_setcol(aga_pal, i, CR(0x180 + i * 2), 0, 0);    /* colours written before the trap */
	CW(0x01C) = intena; CW(0x01E) = 0; CW(0x002) = dmacon; CW(0x010) = 0;
	cells_phys = MM_BPHYS(r, MM_CUSTOM_CELLS);
	scratch_phys = MM_BPHYS(r, MM_SCRATCH_PAGE);
	for (i = 0; i < 1024; i++) ((volatile u32 *)MM_ZERO_PAGE)[i] = 0;   /* writable under the boot tables */
	for (i = 0; i < MM_MAXX; i++) mmu_mapped[i] = 0;
	/* Data cache modes (memmap.h mm_build). Nothing but the CPU reads or writes Amiga RAM (no DMA
	 * masters: macscsi.device is PIO, the sound chip is fed through its FIFO, the Mac framebuffer is
	 * behind DTT1), and the 040 caches are physically tagged (M68040 UM 4.1), so copyback is coherent
	 * for RAM, aliases included. Exceptions, write-through or noncachable for the reason given:
	 * - the translation tables ($F53000-$F7EFFF): the table walker reads memory, not the cache, and
	 *   the access-fault/trace path toggles the WP bit of the custom page's descriptor;
	 * - the custom chip cells ($DFF000, write protected, alias $DFE000): the write-fault path
	 *   snapshots and compares the cells around a traced MOVEM; write-through keeps every cell in RAM
	 *   too, at no cost worth having (a few register writes per frame);
	 * - the CIA cells ($BFD000/$BFE000, write protected, aliases $DFC000/$DFD000), like the custom page;
	 * - the handoff page $F7F000 (HWINFO, RTGINFO, the layout record): state kept across ColdReboot
	 *   and read by the next exec cold start with the data cache off (exceptions.asm 507-536:
	 *   TypeOfCPU clears CACR and runs CINVA, no push), so it must be in RAM whatever reset path is
	 *   taken. */
	mm_tab_init(&mt, MM_FULL_TAB, MM_BPHYS(r, MM_FULL_TAB), MM_TAB_END - MM_FULL_TAB);
	res = mm_build(&mt, r, 1, mmu_mapped, pg_ram);
	zero_phys = MM_BPHYS(r, MM_ZERO_PAGE);
	pte_custom = mmu_pte(0x00DFF000);
	*pte_custom = PTE_CUS_WP;                        /* custom page: write protected */
	pte_ciaa = mmu_pte(0x00BFE000); *pte_ciaa |= MM_WP;   /* CIA pages: write protected (cia_write) */
	pte_ciab = mmu_pte(0x00BFD000); *pte_ciab |= MM_WP;
	cia_pte_v[0] = *pte_ciaa; cia_pte_v[1] = *pte_ciab;
	/* $BFF000-$BFFFFF: neither CIA decodes it (Amiga Hardware Reference Manual, appendix F: CIA-A is
	 * selected while A12 is low, CIA-B while A13 is low), so nothing is trapped there; it is plain RAM
	 * instead of the read-only zero page, since a program's supervisor stack can reach it (Turrican 3
	 * under WHDLoad 18.2: SSP $BFF008), and an exception frame stacked into a write-protected page
	 * halts the CPU (M68040 User's Manual, access error exception: a fault while
	 * its frame is stacked is a double bus fault) */
	for (i = 0; i < 1024; i++) ((volatile u32 *)cia_none_page)[i] = 0;
	*mmu_pte(0x00BFF000) = mm_phys(r, (u32)cia_none_page) | pg_ram;
	pte_low = mmu_pte(0); *pte_low |= MM_WP;          /* page 0: write protected (vbr.c vbr_guard_low; low_free) */
#ifdef AKIKO
	akiko_init(mmu_pte(0x00B80000));                 /* akiko.c, test builds */
#endif
	puts_("[mmu] full tables: "); dec_(mt.next); puts_(" of "); dec_(mt.size); puts_(" bytes at $");
	hex(MM_FULL_TAB, 8); puts_(" (physical $"); hex(mt.p, 8); puts_(")\n");
	for (i = 0; i < r->n; i++)
		if (mmu_mapped[i] < r->x[i].len) {
			puts_("[mmu] table room used up: RAM from $"); hex(r->x[i].log + mmu_mapped[i], 8); puts_(" on stays unmapped and unused\n");
			break;
		}
	acc_orig = vbr_w[2];                             /* the private vector table (vbr.c) */
	trace_orig = vbr_w[9];
	vbr_set(2, (u32)acc_fault);
	vbr_set(9, (u32)trace_hook);
	/* vbr_tab's page: write protected, so that a program writing vectors at the VBR it read goes
	 * into the Amiga table (vbr_wrote); the cartridge writes through the alias at $DFB000 */
	pte_vbr = mmu_pte((u32)vbr_tab);
	*pte_vbr |= MM_WP;
	*mmu_pte(0x00DFB000) = mm_phys(r, (u32)vbr_tab & ~0xFFFu) | MM_CB;
	{
		u32 urp = 0;
		if (mmu_a24 && !(urp = mmu_user_tables())) puts_("[mmu] no room for the 24-bit user tables\n");
		if (urp) puts_("[mmu] 24-bit addressing in user mode: every 16 MB maps the low 16 MB\n");
		mmu_on(mt.p, urp ? urp : mt.p, urp ? MM_TT0_SUPER : MM_TT0, urp ? MM_TT1_SUPER : MM_TT1);
		if (!urp) mmu_a24 = 0;
		flush_all = (flush_all & 1) | (urp ? 2 : 0);    /* the aliases' ATC entries: PFLUSHA (atc_flush) */
	}
	mbit_check();
	cw = (volatile u16 *)0x00DFE000;
	vbr_w = (volatile u32 *)0x00DFB000;
	ciaa_p = (volatile u8 *)0x00DFD001; ciab_p = (volatile u8 *)0x00DFC000;
	return res != MME_OK;
}

/* Picasso96 board memory in system RAM (memmap.h MM_P96_WIN; RTGINFO[11..14], vecs.c, p96/card.c):
 * the video RAM shows the bitmap in front, RTGINFO[13] for RTGINFO[14] bytes, by copy. Each VIA1
 * tick of an RTG display copies the pages of that bitmap the CPU wrote since the last one: the
 * 68040 sets M (bit 4) in a page descriptor at the first write through it (M68040 UM 3.2.2.3); the
 * bits are cleared and the ATC flushed before the copy, so a write during the copy marks its page
 * again. full: every page (a new bitmap in front, or the RTG display switched in). At most RS_MAX
 * pages a tick; the rest follow at the next ticks. A page goes by MOVE16 lines when the bitmap and the frame buffer
 * lie a multiple of 16 bytes apart (../move16.h m16_copy), else long by long. */
#define RS_MAX 64
#define RTGINFO ((volatile u32 *)0x00F7F100)   /* vecs.c */
u32 rtg_copied_c;
void rtg_shadow(int full)
{
	static u32 shown, pend;
	u32 src = RTGINFO[13], n = RTGINFO[14], fbp = RTGINFO[1], a, lo = src & ~0xFFFu, hi = src + n, pg[RS_MAX], k = 0, i;
	u32 fl[ATC_FEW], nf = 0;     /* the pages whose M was set: flushed (atc_flush_n: PFLUSHA above ATC_FEW) */
	if (!RTGINFO[11] || !src || !n || !fbp) return;
	if (src != shown || full) { shown = src; pend = lo; }
	for (a = lo; a < hi && k < RS_MAX; a += 0x1000) {
		volatile u32 *d = mm_slot(&mt, a, 0);
		if (!d) continue;
		if (*d & 0x10) { *d &= ~0x10u; if (nf < ATC_FEW) fl[nf] = a; nf++; pg[k++] = a; }
		else if (a >= pend) pg[k++] = a;
		if (a >= pend) pend = a + 0x1000;
	}
	if (pend >= hi) pend = 0xFFFFFFFFu;
	if (!k) return;
	if (nf) atc_flush_n(fl, nf);
	for (i = 0; i < k; i++) {
		u32 s = pg[i] < src ? src : pg[i], e = pg[i] + 0x1000 > hi ? hi : pg[i] + 0x1000;
		volatile u32 *f = (volatile u32 *)(fbp + (s - src));
		const volatile u32 *q = (const volatile u32 *)s;
		u32 w = (e - s) >> 2;
		if (m16_copy((u32)f, s, e - s)) continue;          /* by MOVE16 lines when the two meet (../move16.h) */
		while (w--) { u32 v = *q++; __asm__ volatile("" : "+d"(v)); *f++ = v; }
	}
	rtg_copied_c += k;
}

/* Modified pages (analysis/gap-plan.md G3a, for the renderer of G3b): the M bits of the page descriptors of [lo, hi),
 * read as rtg_shadow reads them. Each page whose M was set: bit i of bm[i / 32] (page i from the page of lo; every
 * word of bm the range reaches is written, bm 0: none), M cleared, the page flushed (atc_flush_n: PFLUSH (An) per page,
 * PFLUSHA above ATC_FEW pages, with 24-bit user tables and while "flush all" is set), so that the next write through
 * it sets M again (an ATC entry keeps its own M; M68040 UM 3.3). Pages with no resident descriptor are skipped.
 * Returns the number of modified pages. Supervisor mode (MOVEC, PFLUSH); bench/traptest and HWProbe SPEED call it
 * through the diagnostic table (D_FN_MOD_PAGES). */
u32 chip_mod_pages(u32 lo, u32 hi, u32 *bm)
{
	u32 a, i, v, n = 0, fl[ATC_FEW];
	volatile u32 *d = 0;
	for (a = lo & ~0xFFFu, i = 0; a < hi && a >= (lo & ~0xFFFu); a += 0x1000, i++) {
		d = d && (a & 0x3FFFF) ? d + 1 : mm_slot(&mt, a, 0);     /* a page table holds the 64 pages of 256 KB */
		if (bm && !(i & 31)) bm[i >> 5] = 0;
		if (!d || ((v = *d) & 0x11) != 0x11) continue;           /* one read of the noncachable descriptor */
		*d = v & ~0x10u;
		if (n < ATC_FEW) fl[n] = a;
		n++;
		if (bm) bm[i >> 5] |= 1u << (i & 31);
	}
	if (n) atc_flush_n(fl, n);
	return n;
}

/* diagnostic table part (diag.h) */
static const struct dx_ent dx_chip[] = {
	DX_V(D_INTENA, intena, DG_CHIP), DX_V(D_INTREQ, intreq, DG_CHIP), DX_V(D_DMACON, dmacon, DG_CHIP), DX_V(D_ADKCON, adkcon, DG_CHIP),
	DX_V(D_CHIPSET, chip_set, DG_CHIP), DX_V(D_BLITS, blits_c, DG_CHIP), DX_V(D_BIGBLITS, bigblits_c, DG_CHIP),
	DX_V(D_WFAULTS, wfaults_c, DG_CHIP), DX_V(D_CMFAULTS, cmfaults_c, DG_CHIP), DX_V(D_TRFAULTS, trfaults_c, DG_CHIP),
	DX_V(D_LOWFAULTS, lowfaults_c, DG_CHIP), DX_V(D_FIX_TEA, fix_tea_c, DG_CHIP), DX_V(D_FAULT_LOOPS, faultloops_c, DG_CHIP),
	DX_V(D_DIRTY_N, dr_n, DG_CHIP), DX_V(D_PAL_GEN, pal_gen, DG_CHIP), DX_V(D_PTE_CUSTOM, pte_custom, DG_CHIP),
	DX_V(D_MMU_PTR_NEXT, mt.p, DG_CHIP), DX_V(D_MMU_PT_NEXT, mt.next, DG_CHIP), DX_V(D_FLUSH_ALL, flush_all, DG_CHIP),
	DX_V(D_MBIT_SELF, mbit_self, DG_CHIP), DX_P(D_FN_MOD_PAGES, chip_mod_pages, DG_FUNC),
#ifndef RELEASE
	DX_S(D_TRAPS, trap_tab, DG_CHIP), DX_V(D_LOOP_TEST, loop_test, DG_CHIP),
#endif
};
const struct dx_part dx_part_chip = { dx_chip, DX_N(dx_chip) };
