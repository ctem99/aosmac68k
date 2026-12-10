/* aosmac68k stage 2 loader (D4: Mac-side loader, A/UX-Startup style but from boot blocks).
 * Runs with the Mac ROM alive (boot-block environment, supervisor, 32-bit mode), after gate.c has
 * found a machine of the supported family (stage2.S entry). It:
 *  1. sets up the SCC (both ports, 57600 8N1) and prints what it finds;
 *  2. reads machine facts: low memory (SysEqu.a), Gestalt, the main screen's GDevice/PixMap;
 *  3. checks the takeover preconditions with PTESTR (identity-mapped code, payload and stack);
 *  4. sets a CLUT the cartridge renderer knows (8 bpp RGB332, 2/4 bpp gray) via the video driver;
 *  5. lays out AmigaOS's memory in the physical RAM (memmap.h: chip RAM at 0, the 1 MB block of
 *     cartridge, MMU tables, handoff page and Kickstart directly above it, fast RAM in the rest) and
 *     builds the boot tables that map the block to $F00000-$FFFFFF;
 *  6. masks interrupts, silences VIA1/VIA2, selects the GLUE A/UX interrupt mapping (VIA1 -> level 6,
 *     as Linux arch/m68k/mac/via.c does for Quadras: vDirB |= $40, vBufB &= ~$40), and calls takeover()
 *     (stage2.S): caches and MMU off, the payload buffer moved out of the block's way when they
 *     overlap, cartridge, boot tables, handoff page and Kickstart copied into the block, translation
 *     on, jump to exec ColdStart $F800D2.
 * Physical RAM: PTESTR of every logical page below max(Gestalt 'lram', MemTop) (MemTop also covers
 * the ROM's own MMU tables/boot globals at the top, outside 'lram'; dead after takeover), runs of
 * contiguous physical pages merged into chunks, sorted by address (ram_scan).
 * HWINFO (64 longs at $F7F000, format 3): [0] 'AOSH', [1] format, [2] flags (1 loader, 2 both SCC
 * channels), [3..7] framebuffer phys/row/width/height/depth, [8] SCC, [9] VIA1, [10] VIA2, [11] Gestalt
 * 'mach', [12] Gestalt 'ram ', [13] boot count (cartridge), [14] render divisor (Display Updates, bootcfg.h), [15] CLUT mode,
 * [16] SCSI ID; [17..21] boot settings (format 3, bootcfg.h: chip set, P96, joystick, fast RAM limit,
 * joystick keys); [22] bit 1 Mac mouse button down at takeover, bit 2 Full Check Mac part written (its
 * AmigaOS part pending); [23] settings block LBA; [24] number of physical RAM chunks n (1..8), [25 + 2k] chunk k start,
 * [26 + 2k] chunk k size in bytes (page aligned, ascending, merged); [41..47] video (format 4,
 * bootcfg.h: Display Mode setting, mode set, video RAM end, mode list); [48..55] serial
 * (bootcfg.h; [48] only so far); [56..62] mode list continued; [63] cartridge.
 * Capability table (caps.h, s2prof.c caps_fill): 64 longs, in the handoff page at $F7F800.
 * Boot settings (bootcfg.c): the settings block saved on this disk by Kickstart's Early Startup
 * Control (the cartridge's fork; hold the mouse button while Kickstart starts), else the built-in
 * defaults.
 * Built position independent (-mpcrel); mkimage.py checks it links identically at two addresses. */
typedef unsigned char u8; typedef unsigned short u16; typedef unsigned int u32; typedef short s16;
#include "bootcfg.h"
#include "caps.h"
#include "autocfg.h"
#include "memmap.h"
#include "sccclk.h"
#include "hwctx.h"
#include "report.h"
#ifdef CHIPSET_AGA
#define DEF_CHIPSET CS_AGA
#else
#define DEF_CHIPSET CS_OCS
#endif

#define LM8(a)  (*(volatile u8 *)(a))
#define LM16(a) (*(volatile u16 *)(a))
#define LM32(a) (*(volatile u32 *)(a))

/* VIA register offsets (HardwareEqu.a): vBufB 0, vDirB $400, vDirA $600, vIFR $1A00, vIER $1C00, vBufA $1E00 */
#define vBufB 0x0000
#define vDirB 0x0400
#define vDirA 0x0600
#define vIFR  0x1A00
#define vIER  0x1C00
#define vBufA 0x1E00

extern u32 ptest_r(u32 a);
extern u32 get_tc(void), get_vbr(void), get_cacr(void), get_sr(void), fsave_reset(void);
extern void get_tt(u32 *o);
extern long mac_gestalt(u32 sel, u32 *resp);
extern long mac_control(void *pb);
extern long mac_status(void *pb);
extern long mac_slot(u32 selector, void *spb);
extern void mac_hidecursor(void);
extern void mac_restart(void) __attribute__((noreturn));
extern void takeover(void *h) __attribute__((noreturn));
/* gate.c: the message on the screen, then back to the ROM (the Mac starts from its next disk) */
extern void gate_stop(const char *l1) __attribute__((noreturn));

/* screen strings (LANGUAGE.md LR-10) */
#define S_PAYLOAD "Not started: Kickstart (startup partition damaged)."
#define S_RAM     "Not started: Kickstart (at least 8 MB of RAM needed)."
#define S_MAP     "Not started: Kickstart (memory map not supported)."
#define S_CPU     "Not started: Kickstart (68040 needed)."
/* Mac profile (s2prof.c, level 1 of the machine reports); s2_log: its progress on the console */
void s2_log(const char *s);
extern long mac_profile(int always, u32 scsi_id, u32 *bytes, u8 *buf, u32 room);
extern int key_p(void);
extern int key_down(u32 code);
extern u32 rpt_flags(u32 scsi_id, u32 cfg_lba);
extern void caps_fill(u32 *c);   /* s2prof.c: the capability table (caps.h) */
extern long rpt_clear(u32 scsi_id, u32 cfg_lba, u32 mask);
extern long scsi_io(u32 id, const u8 *cdb, u32 cdblen, void *buf, u32 len, u32 write);
extern void cache_push(void);

struct hdr { u32 bra, magic, alloc, cart_off, cart_len, ks_off, ks_len, file_len, cfg_lba, s2_len, alloc2, hw_lba, hw_len, hw_off, hw_room; };

static u32 scc;            /* SCC base: ch B ctl +0, ch A ctl +2, ch B data +4, ch A data +6 */
static u32 fb, fbrow, fbw, fbh, fbdepth;
static u32 tc, pgmask;
static u32 hwinfo[64];
static struct mm_rec mrec[1];      /* the memory layout (memmap.h) */
static u32 p96_vram;               /* video RAM from the frame buffer on (vid_setup) */
static u32 handoff[14];
static u32 romx;                   /* the payload holds an extension ROM image after Kickstart (ks_len 1 MB) */
static u32 caps[2 * CAPS_LONGS];   /* the capability table, then HWX (autocfg.h): $F7F800-$F7F9FF */
static u32 meas[3];                /* CAPS_M0..: CPU index, RAM read KB/s, video RAM read and write KB/s */
/* the big buffers last in the image (stage2.ld .bss.big): code reaches the rest with 16-bit PC offsets */
static u8 stack_area[8192] __attribute__((section(".bss.big")));
static u8 cspec[256 * 8] __attribute__((section(".bss.big")));
static u8 cpb[64];
#define MAXCK 8
static u32 ck[2 * MAXCK];  /* physical RAM chunks: start, size (sorted, merged) */
static int ck_n, ck_over;

/* ---- serial ---- */
static u8 scc_dead[2], scc_to[2];
static int quiet;          /* saved settings: debug console off (HWINFO[48] bits 0-1 = 1): stage 2 prints nothing */
static u32 extclk[2], extclk_tog[2];   /* the clock on each port's TRxC pin (sccclk.h), kHz; CTS changes seen */
static __attribute__((unused)) void putc1(u32 ctl, u32 dat, char c)
{
	int n = 20000, ch = (ctl & 2) ? 0 : 1;
	if (scc_dead[ch] || quiet) return;
	while (!(LM8(ctl) & 4) && --n) ;
	if (!n) { if (++scc_to[ch] >= 4) scc_dead[ch] = 1; return; }
	scc_to[ch] = 0;
	LM8(dat) = (u8)c;
}
/* RELEASE: the console calls reduce to the evaluation of their arguments (no log text in the binary) */
#ifdef RELEASE
#define putc_(c) ((void)(c))
#define puts_(s) ((void)(s))
#define hex(v, n) ((void)(v), (void)(n))
#define dec(v) ((void)(v))
#define kv(k, v) ((void)(k), (void)(v))
#else
static void putc_(char c) { putc1(scc + 2, scc + 6, c); putc1(scc + 0, scc + 4, c); }
static void puts_(const char *s) { while (*s) { if (*s == '\n') putc_('\r'); putc_(*s++); } }
static void hex(u32 v, int n) { const char *h = "0123456789abcdef"; while (n--) putc_(h[(v >> (4 * n)) & 15]); }
static void dec(u32 v) { char b[12]; int i = 0; do { b[i++] = (char)('0' + v % 10); v /= 10; } while (v); while (i--) putc_(b[i]); }
static void kv(const char *k, u32 v) { puts_(k); hex(v, 8); }
#endif

/* ---- the AROS ROM (boot/rom/aros/NOTICE.md) ----
 * Changes to AROS's code in the payload's copy of the ROM, before the takeover copies it to $F80000: each found by its
 * words. Each entry: the pattern's length (| AF_ALL: every occurrence, else the first), its words (AF_ANY: any word),
 * the number of changes, then (index, word) for each. */
#define AF_ALL 0x8000u
#define AF_ANY 0xFFFFu
static const u16 aros_fix[] = {
	/* kernel.resource's Timer_Init (arch/m68k-amiga/kernel/kernel_timer.c) waits twice for CIA-A's TOD to tick, before
	 * any resident's init; the cartridge's TOD runs from the VIA1 tick, which vecs_init starts later. The waits
	 * ("move.b $BFE801,d0; cmp.b d1,d0; beq.s") lose their branch: PowerSupplyFrequency then comes from whatever
	 * timer A reads. */
	AF_ALL | 5, 0x1039, 0x00BF, 0xE801, 0xB001, 0x67F6, 1, 4, 0x4E71,
	/* its DebugPutChar ("link a5,#0; move.l d2,-(sp); move.l 8(a5),d2; moveq #10,d0" and the TBE poll of SERDATR):
	 * "jmp $F00008.l", the cartridge's console (cart.S aros_putc_slot, cart/devices/romdev.c aros_putc) */
	19, 0x4E55, 0x0000, 0x2F02, 0x242D, 0x0008, 0x700A, AF_ANY, AF_ANY, AF_ANY, AF_ANY, AF_ANY, AF_ANY, AF_ANY, AF_ANY,
	AF_ANY, AF_ANY, 0x3039, 0x00DF, 0xF018, 3, 0, 0x4EF9, 1, 0x00F0, 2, 0x0008,
	/* expansion.library's ConfigChain (arch/m68k-amiga/expansion/configchain.c) reads Zorro III configuration space
	 * at $FF000000 when AttnFlags has AFF_ADDR32 ("move.w AttnFlags(a0),d5; andi.w #$2000,d5; move.l #$FF000000,d3;
	 * move.l #$E80000,d4"): on the Mac that address is TT1's, NuBus slot space, and the read faults. maybeZ3 becomes 0
	 * ("moveq #0,d5; nop"): Zorro II space only, as Kickstart 3.1 on an A1200. */
	10, 0x3A28, 0x0128, 0x0245, 0x2000, 0x263C, 0xFF00, 0x0000, 0x283C, 0x00E8, 0x0000, 2, 2, 0x7A00, 3, 0x4E71,
	/* and its findmbram (the same file) scans $01000000-$7F000000 for motherboard RAM ("move.w AttnFlags(a0),d0;
	 * btst #1,d0; beq.w out; andi.w #$2002,d0; cmpi.w #2,d0"): through TT0 that reaches the Mac's I/O at $50000000.
	 * The beq.w becomes bra.w: the cartridge adds the RAM above 16 MB itself. */
	10, 0x3028, 0x0128, 0x0800, 0x0001, 0x6700, AF_ANY, 0x0240, 0x2002, 0x0C40, 0x0002, 1, 4, 0x6000,
	/* cpu_detect (arch/m68k-amiga/boot/cpu_detect.S) sets ITT1 = 0, DTT0 = $0000E040, DTT1 = ITT0 = $00FFE000, which
	 * leaves the cartridge's mappings behind (the first exception after them was a double fault): the four MOVECs
	 * become NOPs, as Kickstart's in cart/vecs.c patch_ttregs */
	14, 0x4E7B, 0x0005, 0x203C, 0x0000, 0xE040, 0x4E7B, 0x0006, 0x203C, 0x00FF, 0xE000, 0x4E7B, 0x0007, 0x4E7B, 0x0004,
	8, 0, 0x4E71, 1, 0x4E71, 5, 0x4E71, 6, 0x4E71, 10, 0x4E71, 11, 0x4E71, 12, 0x4E71, 13, 0x4E71,
	0 };
/* RomTags disabled (RT_MATCHWORD cleared, as cart/devices/romdev.c does for Kickstart's): mmu (on a 68040 AROS builds
 * its own MMU tables, which replaced the cartridge's: double fault), and in the extension image audio.device and
 * battclock.resource, which the cartridge's replace (trackdisk.device: romdev.c's list) */
static const char aros_off[][20] = { "mmu", "audio.device", "battclock.resource", "" };   /* no pointers: position independent */

/* rom: the payload's ROM, 512 KB for $F80000 then the extension image's 512 KB for $E00000. Returns the changes made:
 * 4 bits per aros_fix entry from bit 0, 1 << 20 per RomTag disabled; 0 for a ROM that is not AROS's. */
static u32 aros_patch(u8 *rom)
{
	const u16 *e;
	u32 n = 0, sh = 0, half, i;
	int k, len, nr;
	u16 *w = (u16 *)rom;
	if (rom[0x18] != 'A' || rom[0x19] != 'R' || rom[0x1A] != 'O' || rom[0x1B] != 'S') return 0;
	for (e = aros_fix; *e; e += len + 2 + 2 * nr, sh += 4) {
		const u16 *pat = e + 1, *rep;
		len = *e & 0xFF; nr = e[len + 1]; rep = e + len + 2;
		for (i = 0; i + len <= 0x40000; i++) {
			for (k = 0; k < len && (pat[k] == AF_ANY || w[i + k] == pat[k]); k++) ;
			if (k < len) continue;
			for (k = 0; k < nr; k++) w[i + rep[2 * k]] = rep[2 * k + 1];
			n += 1u << sh;
			if (!(*e & AF_ALL)) break;
		}
	}
	for (half = 0; half < 2; half++) {
		u32 at = half ? 0x00E00000u : 0x00F80000u;
		u16 *h = w + half * 0x40000;
		for (i = 0; i + 9 <= 0x40000; i++) {
			u32 name;
			if (h[i] != 0x4AFC || (((u32)h[i + 1] << 16) | h[i + 2]) != at + 2 * i) continue;
			name = ((u32)h[i + 7] << 16) | h[i + 8];
			if (name < at || name >= at + 0x7FFFF) continue;
			for (k = 0; aros_off[k][0]; k++) {
				const char *a = aros_off[k], *b = (const char *)h + (name - at);
				while (*a && *a == *b) a++, b++;
				if (*a || *b) continue;
				h[i] = 0;
				n += 1u << 20;
				puts_("[s2] AROS ROM: "); puts_(aros_off[k]); kv(" at ", at + 2 * i); puts_(" disabled (cartridge replacement)\n");
			}
		}
	}
	return n;
}

/* Measurements for the Automatic settings (autocfg.h), each over 6 ticks of the 60.15 Hz Ticks
 * counter ($16A, 99.8 ms), interrupts on:
 *  [0] CPU index: iterations of subq.l/bne.s (3 cycles each on a 68040: MC68040 User's Manual,
 *      section 10, integer instruction timings), scaled to 100 for a 25 MHz 68040 (8333 per ms);
 *  [1] RAM read in KB/s: longs summed over 64 KB of the payload buffer (larger than the data cache);
 *  [2] video RAM in KB/s: each long of the frame buffer's first 64 KB read and written back unchanged. */
static u32 ticks6(void) { u32 t = LM32(0x16A); while (LM32(0x16A) == t) ; return LM32(0x16A); }
static void measure(u32 buf, u32 vram, u32 vlen)
{
	u32 t, n, i, s = 0;
	volatile u32 *p;
	t = ticks6(); n = 0;
	while (LM32(0x16A) - t < 6) { u32 k = 1000; __asm__ volatile("1: subq.l #1,%0\n\tbne.s 1b" : "+d"(k)); n++; }
	meas[0] = n * 10 * 100 / 8333;
	t = ticks6(); n = 0;
	while (LM32(0x16A) - t < 6) { for (p = (volatile u32 *)buf, i = 0; i < 16384; i++) s += p[i]; n++; }
	meas[1] = n * 64 * 10 + (s & 0);
	if (vlen > 65536) vlen = 65536;
	t = ticks6(); n = 0;
	while (vlen && LM32(0x16A) - t < 6) { for (p = (volatile u32 *)vram, i = 0; i < vlen / 4; i++) p[i] = p[i]; n++; }
	meas[2] = n * (vlen >> 10) * 10;
}

/* the Mac profile's progress (s2prof.c, 68000 code): called only after stage2_main set s2_console, so
 * never on a machine the gate (gate.c) turned away */
extern int s2_console;    /* s2prof.c */
void s2_log(const char *s) { puts_("[s2] Mac profile: "); puts_(s); puts_("\n"); }

/* Z8530 setup per channel, after Apple's Test Manager table (SuperMario OS/StartMgr/USTTestMgr.a
 * PortSetUp): x16 clock, BRG from RTxC (3.6864 MHz), TC = 115200/baud - 2 -> 10 for 9600. */
static void scc_chan(u32 ctl)
{
	static const u8 t[] = { 15, 0x00, 4, 0x44, 11, 0x50, 14, 0x00, 12, 0x0A, 13, 0x00, 14, 0x01,
				10, 0x00, 3, 0xC1, 5, 0xEA, 1, 0x00 };
	unsigned i;
	for (i = 0; i < sizeof t; i += 2) { LM8(ctl) = t[i]; LM8(ctl) = t[i + 1]; }
}
static void scc_setup(u32 via1)
{
	(void)LM8(scc + 2);
	LM8(scc + 2) = 9; LM8(scc + 2) = 0xC0;     /* WR9: force hardware reset */
	scc_chan(scc + 2);
	scc_chan(scc + 0);
	LM8(via1 + vDirA) |= 0x08;                 /* VIA1 PA3 "sync" low: async modem port (USTTestMgr.a InitSCC) */
	LM8(via1 + vBufA) &= (u8)~0x08;
}

/* ---- MMU facts ---- */
static u32 phys(u32 a)
{
	u32 m;
	if (!(tc & 0x8000)) return a;               /* translation off */
	m = ptest_r(a);
	if (m & 2) return a;                        /* transparent translation hit */
	if (!(m & 1) || (m & 0x800)) return 0xFFFFFFFF;
	return (m & pgmask) | (a & ~pgmask);
}
static int identity(u32 a, u32 len)
{
	u32 p;
	for (p = a & pgmask; p < a + len; p += 0x1000)
		if (phys(p) != p) return 0;
	return 1;
}

/* add [s, s + len) to the chunk list: sorted by start, overlapping or touching chunks merged */
static void ck_add(u32 s, u32 len)
{
	u32 e = s + len;
	int i, j, k;
	for (i = 0; i < ck_n; i++) {
		u32 cs = ck[2 * i], ce = cs + ck[2 * i + 1];
		if (e < cs) break;
		if (s <= ce) {
			if (s < cs) cs = s;
			if (e > ce) ce = e;
			for (j = i + 1; j < ck_n && ck[2 * j] <= ce; j++)
				if (ck[2 * j] + ck[2 * j + 1] > ce) ce = ck[2 * j] + ck[2 * j + 1];
			ck[2 * i] = cs; ck[2 * i + 1] = ce - cs;
			for (k = j; k < ck_n; k++) { ck[2 * (k - j + i + 1)] = ck[2 * k]; ck[2 * (k - j + i + 1) + 1] = ck[2 * k + 1]; }
			ck_n -= j - (i + 1);
			return;
		}
	}
	if (ck_n == MAXCK) { ck_over++; return; }
	for (j = ck_n; j > i; j--) { ck[2 * j] = ck[2 * j - 2]; ck[2 * j + 1] = ck[2 * j - 1]; }
	ck[2 * i] = s; ck[2 * i + 1] = len; ck_n++;
}

/* physical RAM behind logical [0, lsize): one PTESTR per page, runs of contiguous physical pages */
static void ram_scan(u32 lsize)
{
	u32 step = ~pgmask + 1, a, rp = 0, rn = 0;
	for (a = 0; a < lsize; a += step) {
		u32 p = phys(a);
		if (p != 0xFFFFFFFF && rn && p == rp + rn) { rn += step; continue; }
		if (rn) ck_add(rp, rn);
		rn = 0;
		if (p < 0x40000000) { rp = p; rn = step; }     /* invalid (all ones) and I/O space skipped */
	}
	if (rn) ck_add(rp, rn);
}

/* ---- screen marks (before the CLUT change: all-ones = black in indexed modes, 0 = black direct) ---- */
static void band(int i)
{
	u32 y, x, v = fbdepth >= 16 ? 0 : 0xFFFFFFFF;
	if (!fb) return;
	for (y = 24 + i * 10; y < 24 + i * 10 + 6 && y < fbh; y++)
		for (x = 0; x + 4 <= fbrow && x < (fbw * fbdepth) / 8; x += 4) LM32(fb + y * fbrow + x) = v;
}

/* ---- Mac video modes (Slots.a, Video.a, ROMDefs.a; DAFBDriver.a / PrimaryInit.a of System 7.1) ----
 * The video sResources of the main screen's slot (catDisplay/typVideo, enabled or disabled:
 * PrimaryInit keeps the members of the attached display's mode family, e.g. VGA and SuperVGA,
 * as disabled sResources) each hold depth lists $80.. with a VPBlock (mVidParams). The depth of the
 * current sResource switches live (Control cscSetMode); another family member is selected with
 * Control cscSetDefaultMode (slot PRAM) and takes effect at the next Mac startup (DAFB drivers of this
 * ROM generation have no cscSwitchMode), so the loader then restarts the Mac (ShutDwnStart). */
#define MAXVM 32
struct vmode { u8 sid, mode, fits; u32 w, h, d, row, off, vram; };
static struct vmode vm[MAXVM];
static int vm_n;
static u8 spb[64], vpb[64];
#define SPL(o) (*(u32 *)(spb + (o)))
#define SPW(o) (*(u16 *)(spb + (o)))

static long slot_call(u32 sel) { return (s16)mac_slot(sel, spb); }

static void vm_scan(u8 slot)
{
	u8 id = 0;
	int n, i;
	vm_n = 0;
	for (n = 0; n < 64; n++) {
		u32 rs, minor = 0;
		int m;
		for (i = 0; i < 56; i++) spb[i] = 0;
		spb[0x31] = slot; spb[0x32] = id;
		SPW(0x28) = 3; SPW(0x2A) = 1; spb[0x30] = 3;      /* catDisplay, typVideo; any drvrSW/drvrHW */
		SPL(0x18) = 7;                                     /* fall | foneslot | fnext */
		if (slot_call(0x0C) || spb[0x31] != slot) break;   /* sGetTypeSRsrc */
		id = spb[0x32]; rs = SPL(4);
		spb[0x32] = 11;                                    /* MinorLength: the video RAM */
		if (!slot_call(0x02)) minor = SPL(0);              /* sReadLong */
		for (m = 0x80; m < 0x88 && vm_n < MAXVM; m++) {
			struct vmode *v = &vm[vm_n];
			const u8 *p = vpb + 4;                     /* sBlock: size long, then the VPBlock */
			SPL(4) = rs; spb[0x32] = (u8)m;
			if (slot_call(0x06)) break;                /* sFindStruct: the mode list */
			spb[0x32] = 1;                             /* mVidParams */
			if (slot_call(0x06)) continue;
			SPL(0) = (u32)vpb; SPL(8) = 46;            /* sReadStruct */
			if (slot_call(0x07)) continue;
			v->sid = id; v->mode = (u8)m; v->vram = minor;
			v->off = *(const u32 *)p; v->row = *(const u16 *)(p + 4) & 0x3FFF;
			v->h = (u32)(*(const s16 *)(p + 10) - *(const s16 *)(p + 6));
			v->w = (u32)(*(const s16 *)(p + 12) - *(const s16 *)(p + 8));
			v->d = *(const u16 *)(p + 32);
			v->fits = !minor || v->off + v->row * v->h <= minor;
			vm_n++;
		}
	}
}

/* CntrlParam (Devices.a): ioCRefNum 24, csCode 26, csParam 28; video drivers take a pointer to
 * their parameter record in csParam (Video.a VDPageInfo, VDDefModeRec, VDSetEntryRecord) */
static u8 vrec[16];
static long vid_call(s16 refnum, int ctl, s16 code)
{
	u32 i;
	for (i = 0; i < 64; i++) cpb[i] = 0;
	*(s16 *)(cpb + 24) = refnum;
	*(s16 *)(cpb + 26) = code;
	*(u32 *)(cpb + 28) = (u32)vrec;
	return ctl ? mac_control(cpb) : mac_status(cpb);
}
static void vrec_clear(void) { u32 i; for (i = 0; i < sizeof vrec; i++) vrec[i] = 0; }

/* Display Mode setting -> Mac video mode. Returns the mode now set (DM()); fb/fbrow/fbw/fbh/fbdepth
 * follow a depth switch. A family switch restarts the Mac (does not return) unless it fails. */
static u32 vid_setup(s16 refnum, struct cfg *c, int saved, u32 scsi_id, u32 lba, u32 *list, u32 *vram_rel)
{
	u32 utab = LM32(0x11C), dceh, dce, n = 0, cur;
	u8 slot, curid;
	int curmode, want = -1, k;
	cur = DM(fbw, fbh, fbdepth);
	*vram_rel = 0;
	if (!refnum || !utab) return cur;
	dceh = LM32(utab + 4 * (u32)(~refnum));
	dce = dceh ? LM32(dceh) : 0;
	if (!dce) return cur;
	slot = LM8(dce + 40); curid = LM8(dce + 41);          /* AuxDCE dCtlSlot, dCtlSlotId */
	vrec_clear();
	curmode = vid_call(refnum, 0, 2) ? -1 : (int)*(u16 *)vrec;          /* cscGetMode: csMode */
	vm_scan(slot);
	puts_("[s2] video: slot "); dec(slot); puts_(" sRsrc "); hex(curid, 2); puts_(" mode "); hex((u32)curmode, 2);
	puts_(", the driver's modes:\n");
	for (k = 0; k < vm_n; k++) {
		struct vmode *v = &vm[k];
		int is_cur = v->sid == curid && v->mode == curmode;
		puts_("[s2]   "); hex(v->sid, 2); puts_("/"); hex(v->mode, 2); puts_(" "); dec(v->w); puts_("x"); dec(v->h);
		puts_("x"); dec(v->d); puts_(" row "); dec(v->row); puts_(" needs "); dec((v->off + v->row * v->h) >> 10);
		puts_(" KB of "); dec(v->vram >> 10); puts_(v->fits ? " KB: fits" : " KB: does not fit");
		puts_(is_cur ? " (current)\n" : "\n");
		if (is_cur && v->vram) *vram_rel = v->vram - v->off;   /* from the frame buffer to the end of video RAM */
		if (v->fits && (v->d == 8 || v->d == 16 || v->d == 32)) {
			u32 dm = DM(v->w, v->h, v->d), j;
			for (j = 0; j < n && list[j] != dm; j++) ;
			if (j == n && n < DM_MAX) list[n++] = dm;
			if (saved && c->disp == dm && (want < 0 || v->sid == curid)) want = k;
		}
	}
	if (!saved || !c->disp) return cur;
	puts_("[s2] Display Mode "); dec(DM_W(c->disp)); puts_("x"); dec(DM_H(c->disp)); puts_("x"); dec(DM_D(c->disp));
	if (want < 0) { puts_(": not offered by the video driver, Mac mode kept\n"); return cur; }
	if (vm[want].sid != curid) {
		if (c->disp_try == c->disp) {
			puts_(": not set (the Mac restart for it did not select it), Mac mode kept\n");
			return cur;                            /* block [12] stays: no restart loop; Save clears it */
		}
		vrec_clear();
		vrec[0] = vm[want].sid;                        /* VDDefModeRec csID */
		if (vid_call(refnum, 1, 9)) { puts_(": cscSetDefaultMode failed, Mac mode kept\n"); return cur; }
		if (cfg_mark(scsi_id, lba, c->disp)) {
			puts_(": settings block not writable, Mac mode kept\n");
			vrec_clear();
			vrec[0] = curid;
			vid_call(refnum, 1, 9);
			return cur;
		}
		puts_(": sRsrc "); hex(vm[want].sid, 2); puts_(" set as the default, restarting the Mac\n");
		mac_restart();                                 /* does not return */
	}
	if (c->disp_try) cfg_mark(scsi_id, lba, 0);
	if (vm[want].mode == curmode) { puts_(": already set\n"); return cur; }
	mac_hidecursor();
	vrec_clear();
	*(u16 *)vrec = vm[want].mode;                      /* VDPageInfo csMode, csData 0, csPage 0 */
	if (vid_call(refnum, 1, 2)) { puts_(": cscSetMode failed, Mac mode kept\n"); return cur; }
	fb = *(u32 *)(vrec + 8);                           /* csBaseAddr */
	fbrow = vm[want].row; fbw = vm[want].w; fbh = vm[want].h; fbdepth = vm[want].d;
	if (vm[want].vram) *vram_rel = vm[want].vram - vm[want].off;
	puts_(": set, base "); hex(fb, 8); puts_("\n");
	return DM(fbw, fbh, fbdepth);
}

/* a precondition failed: nothing of the takeover was done; the message, then the Mac starts from its
 * next startup disk (gate.c gate_stop, ApplScratch status 8) */
#ifdef RELEASE
#define halt(why, scr) halt_(0, scr)
static void __attribute__((noreturn)) halt_(const char *why, const char *scr)
#else
static void __attribute__((noreturn)) halt(const char *why, const char *scr)
#endif
{
	puts_("\n[s2] STOP: "); puts_(why); puts_("\n[s2] nothing was changed; the Mac starts from its next disk.\n");
	LM32(0xA78) = 0x53320008;
	gate_stop(scr);
}

#ifdef RELEASE
#define gestalt_kv(k, sel, out) gestalt_kv_(0, sel, out)
static void gestalt_kv_(const char *k, u32 sel, u32 *out)
#else
static void gestalt_kv(const char *k, u32 sel, u32 *out)
#endif
{
	u32 r = 0;
	long e = mac_gestalt(sel, &r);
	puts_(k);
	if (e) { puts_("err "); dec((u32)-e); } else hex(r, 8);
	if (out) *out = e ? 0 : r;
}

static long set_clut(s16 refnum, int depth, u32 *mode)
{
	u32 n = 1u << depth, i;
	for (i = 0; i < 64; i++) cpb[i] = 0;
	for (i = 0; i < n; i++) {
		u16 r, g, b;
		if (depth == 8) {
			r = (u16)(((i >> 5) & 7) * 0xFFFF / 7); g = (u16)(((i >> 2) & 7) * 0xFFFF / 7); b = (u16)((i & 3) * 0xFFFF / 3);
		} else {
			r = g = b = (u16)(i * 0xFFFF / (n - 1));
		}
		*(u16 *)(cspec + i * 8) = (u16)i;
		*(u16 *)(cspec + i * 8 + 2) = r; *(u16 *)(cspec + i * 8 + 4) = g; *(u16 *)(cspec + i * 8 + 6) = b;
	}
	/* SetEntries = csCode 3, csParam -> VDSetEntryRecord: csTable (Ptr), csStart (0 = sequential),
	 * csCount (n - 1) */
	vrec_clear();
	*(u32 *)vrec = (u32)cspec;
	*(s16 *)(vrec + 4) = 0;
	*(s16 *)(vrec + 6) = (s16)(n - 1);
	{
		long e = vid_call(refnum, 1, 3);
		if (!e) *mode = depth == 8 ? 1 : 2;
		return e;
	}
}

/* ---- hardware test (hwtest/, hwctx.h) ----
 * The image after the payload: read with READ(10) in 64-block steps (as stage 1), its 32-bit
 * relocations applied (hwtest/mkimg.py: header 'MHWT', version, code bytes, bss bytes, relocation
 * count, entry offset; code; offsets), its bss cleared, both caches pushed, then its entry called.
 * Returns the test's result (HWC_CHECK), -1 when the image is absent or not read; HWC_TEST does not
 * return. */
static struct hwctx hwc;
static long hwtest_run(struct hdr *h, u32 base)
{
	u8 *dst = (u8 *)base + h->hw_off, cdb[10];
	u32 n = (h->hw_len + 511) / 512, lba = h->hw_lba, i, done = 0, code, bss, nrel, entry;
	u32 *rel;
	if (!h->hw_lba || !h->hw_len || h->hw_off + h->hw_room > h->alloc) { puts_("[s2] hardware test: not in this image\n"); return -1; }
	while (done < n) {
		u32 k = n - done > 64 ? 64 : n - done;
		for (i = 0; i < 10; i++) cdb[i] = 0;
		cdb[0] = 0x28; cdb[2] = (u8)(lba >> 24); cdb[3] = (u8)(lba >> 16); cdb[4] = (u8)(lba >> 8); cdb[5] = (u8)lba; cdb[8] = (u8)k;
		if (scsi_io(hwc.scsi_id, cdb, 10, dst + done * 512, k * 512, 0)) { puts_("[s2] hardware test: not read (SCSI error)\n"); return -1; }
		lba += k; done += k;
	}
	if (*(u32 *)dst != 0x4D485754) { puts_("[s2] hardware test: not loaded (no image header)\n"); return -1; }   /* 'MHWT' */
	code = *(u32 *)(dst + 8); bss = *(u32 *)(dst + 12); nrel = *(u32 *)(dst + 16); entry = *(u32 *)(dst + 20);
	rel = (u32 *)(dst + 32 + code);
	for (i = 0; i < nrel; i++) *(u32 *)(dst + 32 + rel[i]) += (u32)(dst + 32);
	for (i = 0; i < bss; i++) dst[32 + code + i] = 0;
	cache_push();
	kv("[s2] hardware test at ", (u32)(dst + 32)); kv(" code ", code); kv(" bss ", bss); puts_("\n");
	return ((long (*)(struct hwctx *))(dst + 32 + entry))(&hwc);
}

/* AmigaOS's memory in the physical RAM (memmap.h) and the boot tables. final 0: a check before the
 * video mode is set; final 1: the layout handed over (the frame buffer at its final address).
 * Test builds: make S2FLAGS=-DMMTOP=n places AmigaOS's memory at the top of RAM with n bytes of fast
 * RAM. Returns nonzero when the RAM cannot hold it. */
static int mem_layout(struct cfg *c, int final)
{
	struct mm_par par;
	u32 i, fsz = fbrow * fbh, code = c->autom & AUTO_CHIPRAM ? 0 : (c->mach >> 13) & 7;
	int e;
	par.chip = mm_chip_bytes(code);
#ifdef MMCHIP
	par.chip = MMCHIP;                 /* test builds (make S2FLAGS=-DMMCHIP=n): n bytes of chip RAM */
#endif
	par.place = MMP_LOW; par.arg = 0; par.rlo = 0; par.rhi = 0xFFFFFFFFu;
	par.romx = romx;
#ifdef MMTOP
	par.place = MMP_TOP; par.arg = MMTOP;
#endif
	par.fb_lo = par.fb_hi = 0;
#ifdef MMP96
	/* test builds (make S2FLAGS=-DMMP96=n): Picasso96 Memory setting n (memmap.h mm_p96_bytes) */
	c->memx = (c->memx & ~MM_X7_P96) | (MMP96); c->autom &= ~AUTO_P96MEM;
#endif
	par.p96 = mm_p96_bytes(c->autom & AUTO_P96MEM ? 0 : c->memx & MM_X7_P96);
	if (par.p96) par.p96 += p96_vram ? p96_vram : MM_BLOCK_SIZE;   /* the video RAM's share too */
	for (i = 0; i < (u32)ck_n && fb < MM_IO; i++)
		if (fb - ck[2 * i] < ck[2 * i + 1]) { par.fb_lo = fb & ~0xFFFu; par.fb_hi = (fb + fsz + 0xFFFu) & ~0xFFFu; }
	e = mm_layout(mrec, ck, ck_n, &par);
	if (e == MME_NORAM && par.chip != 0x00200000u) {
		puts_("[s2] chip RAM size does not fit this RAM: 2 MB (Automatic)\n");
		c->autom |= AUTO_CHIPRAM;
		par.chip = 0x00200000u;
		e = mm_layout(mrec, ck, ck_n, &par);
	}
	if (e == MME_ALIAS) {
		puts_("[s2] memory at the top of RAM: the block would lie at the Amiga hardware addresses; placed low\n");
		par.place = MMP_LOW;
		e = mm_layout(mrec, ck, ck_n, &par);
	}
	if (e || !final) return e;
	mrec->boot_root = MM_BPHYS(mrec, MM_BOOT_TAB);
	puts_("[s2] memory: block at $"); hex(mrec->block, 8); puts_(mrec->flags & MMF_TOP ? " (top of RAM)" : "");
	puts_(", chip RAM "); dec(mrec->chip >> 10); puts_(" KB, $C00000 memory "); dec(mrec->ext >> 10); puts_(" KB\n");
	for (i = 0; i < mrec->n; i++) {
		kv("[s2]   $", mrec->x[i].log); kv("-$", mrec->x[i].log + mrec->x[i].len - 1);
		kv(" <- phys $", mrec->x[i].phys); puts_(" kind "); dec(mrec->x[i].kind); puts_("\n");
	}
	return e;
}

/* The handoff page (HWINFO at 0, the layout record at $C00) and the boot tables as the block gets
 * them, built in the room after the payload file (stage 1 allocates it with the payload: the Mac
 * profile's buffers, free again here): 4 KB page, then the 16 KB tables (512-aligned). */
static void handoff_build(u32 room, u32 *page, u32 *tab)
{
	struct mm_tab t;
	u32 i, *p = (u32 *)((room + 511) & ~511u);
	for (i = 0; i < 1024; i++) p[i] = 0;
	mm_tab_init(&t, (u32)(p + 1024), mrec->boot_root, MM_FULL_TAB - MM_BOOT_TAB);
	if (mm_build(&t, mrec, 0, 0, MM_CB)) halt("boot tables do not fit (memmap.h)", S_MAP);
	for (i = 0; i < 64; i++) p[i] = hwinfo[i];
	for (i = 0; i < 2 * CAPS_LONGS; i++) p[(CAPS_ADDR - MM_HANDOFF) / 4 + i] = caps[i];
	for (i = 0; i < sizeof *mrec / 4; i++) p[(MM_REC_ADDR - MM_HANDOFF) / 4 + i] = ((u32 *)mrec)[i];
	*page = (u32)p; *tab = (u32)(p + 1024);
}

/* The payload buffer (stage 2, cartridge and Kickstart images, the boot tables) must not lie in the
 * block that takeover fills: then takeover first moves it to a range clear of both and goes on
 * there. Returns that move's distance (0: no overlap). */
static u32 relocation(u32 base, u32 len)
{
	u32 b = mrec->block, be = b + MM_BLOCK_SIZE, s, i;
	if (base + len <= b || base >= be) return 0;
	for (i = (u32)ck_n; i-- > 0;) {
		u32 cs = ck[2 * i], ce = cs + ck[2 * i + 1];
		if (ce > MM_IO) ce = MM_IO;
		if (ce - cs < len) continue;
		s = (ce - len) & ~0xFFFu;
		if (s >= be || s + len <= b) if (s >= base + len || s + len <= base) return s - base;
		s = be;
		if (s >= cs && s + len <= ce && s >= base + len) return s - base;
	}
	halt("no RAM to move the payload buffer to (it overlaps the block)", S_MAP);
	return 0;
}
#ifdef DRVBENCH
/* Test build (make S2FLAGS=-DDRVBENCH O=out/drvbench): read speed through the disk driver of the boot drive
 * (BootDrive $210, its drive queue element in DrvQHdr $308: dQDrive +6, dQRefNum +8, dQDrvSz +12,
 * dQDrvSz2 +14), into the room after the payload (PROFILE_ROOM of mkimage.py), timed with Ticks ($16A, 60.15 per second): 64 KB requests over the whole partition four
 * times, then 2048 requests of 512 bytes. _Read parameter block (IOParam): ioVRefNum +22 (drive),
 * ioRefNum +24, ioBuffer +32, ioReqCount +36, ioPosMode +44 (1 = from the start), ioPosOffset +46. */
extern long mac_read(void *pb);
static void drv_bench(u8 *buf)
{
	static const u32 req[2] = { 65536, 512 };
	u8 pb[64];
	u32 q = LM32(0x30A), drive = LM16(0x210), size = 0, k, n, done, t0, t;
	s16 ref = 0;
	long e = 0;
	for (; q; q = LM32(q))
		if (LM16(q + 6) == drive) { ref = (s16)LM16(q + 8); size = (LM16(q + 4) ? (u32)LM16(q + 14) << 16 : 0) | LM16(q + 12); break; }
	puts_("[s2] driver bench: drive "); dec(drive); puts_(" refnum "); dec((u32)(-ref)); puts_(" blocks "); dec(size); puts_("\n");
	if (!ref || size < 128) return;
	for (k = 0; k < 2; k++) {
		u32 total = k ? 2048 * 512 : 4 * (size / 128) * 65536;
		done = 0; n = 0;
		t0 = LM32(0x16A);
		while (done < total) {
			for (t = 0; t < sizeof pb; t++) pb[t] = 0;
			*(u16 *)(pb + 22) = (u16)drive; *(s16 *)(pb + 24) = ref;
			*(u32 *)(pb + 32) = (u32)buf; *(u32 *)(pb + 36) = req[k];
			*(u16 *)(pb + 44) = 1; *(u32 *)(pb + 46) = (n * req[k]) % ((size / 128) * 65536);
			e = mac_read(pb);
			if (e) break;
			done += req[k]; n++;
		}
		t = LM32(0x16A) - t0;
		puts_("[s2] driver read: "); dec(req[k]); puts_(" bytes a request, "); dec(done >> 10); puts_(" KB in ");
		dec(t); puts_(" ticks, "); dec(t ? (done >> 10) * 60 / t : 0); puts_(" KB/s");
		if (e) { puts_(", Not read: error "); dec((u32)(-e)); }
		puts_("\n");
	}
}
#endif

void stage2_main(u32 base, u32 scsi_id)
{
	struct hdr *h = (struct hdr *)base;
	u32 via1 = LM32(0x1D4), via2 = LM32(0xCEC), sccrd = LM32(0x1D8), sccwr = LM32(0x1DC);
	u32 rombase = LM32(0x2AE), cpu = LM8(0x12F), ram = 0, lram = 0, mach = 0, i, ok;
	u32 tt[4], clut_mode = 0, dm_cur, vram_rel = 0;
	static u32 dm_list[DM_MAX];
	s16 refnum = 0;
	int src, cfg_r, prof_key, prof_done = 0;
	u32 auto_disp = 0;
	u32 keys = 0, rflags, fb_log = 0;
	long chk = -1;
	struct cfg cfg;

	s2_console = 1;
	if ((via1 >> 24) != 0x50) via1 = 0x50F00000;
	if ((via2 >> 24) != 0x50) via2 = 0x50F02000;
	scc = (sccrd >> 24) == 0x50 ? sccrd : 0x50F0C020;
	scc_setup(via1);
	/* a MIDI interface's clock on either port's TRxC pin (sccclk.h; capability table, Automatic MIDI
	 * Clock), with interrupts masked; a port with a MIDI interface gets no console text, which would
	 * reach the MIDI devices */
	{
		u16 sr;
		__asm__ volatile("move.w %%sr,%0\n\tori.w #0x0700,%%sr" : "=d"(sr) :: "memory");
		extclk[0] = sccclk_measure((volatile u8 *)(scc + 2), (volatile u8 *)(scc + 6), &extclk_tog[0]);
		extclk[1] = sccclk_measure((volatile u8 *)(scc + 0), (volatile u8 *)(scc + 4), &extclk_tog[1]);
		scc_chan(scc + 2);
		scc_chan(scc + 0);
		__asm__ volatile("move.w %0,%%sr" :: "d"(sr) : "memory");
		for (i = 0; i < 2; i++) if (midi_clk_class(extclk[i])) scc_dead[i] = 1;
	}
	/* boot settings first (bootcfg.h): the built-in defaults, then the block saved on this disk;
	 * with the debug console off in them, stage 2 stays silent on both ports too */
	cfg_defaults(&cfg, DEF_CHIPSET);
	cfg_r = cfg_load(scsi_id, h->cfg_lba, &cfg);
	src = cfg_r == 1 ? SRC_SAVED : SRC_DEFAULT;
	quiet = (cfg.ser & 3) == 1;
	prof_key = key_p();          /* P held at the Mac startup: the Mac profile (s2prof.c) */
	if (key_down(0x02)) keys |= HWC_KEY_D;   /* D: hardware test (hwtest/); F: Full Check, Mac part (ADB key codes) */
	if (key_down(0x03)) keys |= HWC_KEY_F;

	puts_("\n\n==== aosmac68k stage 2 loader v0 (30.11.2026) ====\n");
	puts_("[s2] serial: 9600 8N1 on both ports (modem = SCC A, printer = SCC B)\n");
	puts_("[s2] TRxC clock: modem port "); dec(extclk[0]); puts_(" kHz ("); dec(extclk_tog[0]); puts_(" CTS changes), printer port ");
	dec(extclk[1]); puts_(" kHz ("); dec(extclk_tog[1]); puts_(" CTS changes)\n");
	kv("[s2] payload base ", base); puts_(" scsi id "); dec(scsi_id);
	kv(" alloc ", h->alloc); kv(" cart ", h->cart_len); kv(" ks ", h->ks_len); puts_("\n");
	kv("[s2] ROM ", rombase); kv(" cksum ", LM32(rombase)); kv(" id ", LM16(rombase + 8)); puts_("  cpuflag "); dec(cpu); puts_("\n");
	puts_("[s2] Ticks at entry "); dec(LM32(0x16A)); puts_("\n");
#ifdef DRVBENCH
	drv_bench((u8 *)((base + h->file_len + 31) & ~15u));
#endif
	kv("[s2] lowmem VIA ", via1); kv(" VIA2 ", via2); kv(" SCCRd ", sccrd); kv(" SCCWr ", sccwr); puts_("\n");
	kv("[s2] MemTop ", LM32(0x108)); kv(" BufPtr ", LM32(0x10C)); kv(" SysZone ", LM32(0x2A6)); kv(" ApplZone ", LM32(0x2AA)); puts_("\n");
	gestalt_kv("[s2] gestalt mach ", 0x6D616368, &mach);   /* 'mach' */
	gestalt_kv(" ram ", 0x72616D20, &ram);                  /* 'ram ' */
	gestalt_kv(" lram ", 0x6C72616D, &lram);                /* 'lram' */
	gestalt_kv(" addr ", 0x61646472, 0);                    /* 'addr' */
	puts_("\n");

	tc = get_tc();
	pgmask = (tc & 0x4000) ? 0xFFFFE000 : 0xFFFFF000;
	get_tt(tt);
	kv("[s2] sr ", get_sr()); kv(" tc ", tc); kv(" cacr ", get_cacr()); kv(" vbr ", get_vbr());
	kv(" itt0 ", tt[0]); kv(" itt1 ", tt[1]); kv(" dtt0 ", tt[2]); kv(" dtt1 ", tt[3]); puts_("\n");
	{
		/* FSAVE in the FPU reset state (Gestalt 'fpu ': 0 = no FPU, LC040): a null frame on a 68040.
		 * qemu 11.1 writes an idle frame always (target/m68k/translate.c fsave): exec then stores the
		 * FPU registers at every task switch, and the 512-byte coroutine stacks of the ROM
		 * FastFileSystem overflow (tests/qemu-m68k-fsave.patch). */
		u32 fpu = 0, f;
		if (mac_gestalt(0x66707520, &fpu) == 0 && fpu) {
			f = fsave_reset();
			kv("[s2] FPU reset state: FSAVE frame ", f);
			puts_(f ? " (not null: emulator fault, exec stores 112 bytes of FPU registers at each task switch)\n" : " (null)\n");
		}
	}

	/* main screen: MainDevice ($8A4) -> GDevice (gdRefNum 0, gdPMap $16) -> PixMap (Quickdraw.a) */
	{
		u32 gdh = LM32(0x8A4);
		if (gdh && LM32(gdh)) {
			u32 gd = LM32(gdh), pmh = LM32(gd + 0x16), pm = pmh ? LM32(pmh) : 0;
			refnum = (s16)LM16(gd);
			if (pm) {
				fb = LM32(pm); fbrow = LM16(pm + 4) & 0x3FFF;
				fbh = (u32)((s16)LM16(pm + 10) - (s16)LM16(pm + 6));
				fbw = (u32)((s16)LM16(pm + 12) - (s16)LM16(pm + 8));
				fbdepth = LM16(pm + 32);
			}
		}
		if (!fb) { fb = LM32(0x824); fbrow = LM16(0x106); fbw = 640; fbh = 480; fbdepth = 1; }
		kv("[s2] screen ", fb); puts_(" "); dec(fbw); puts_("x"); dec(fbh); puts_("x"); dec(fbdepth);
		puts_(" row "); dec(fbrow); puts_(" driver "); dec((u32)(-refnum)); puts_("\n");
	}
	band(0);

	/* translation checks */
	kv("[s2] phys: base ", phys(base)); kv(" stack ", phys((u32)stack_area)); kv(" screen ", phys(fb));
	kv(" scc ", phys(scc)); kv(" via1 ", phys(via1)); puts_("\n");
	puts_("[s2] phys:");
	for (i = 0; i < 0x01000000; i += 0x00200000) { puts_(" "); hex(phys(i + 0x1000), 8); }
	kv(" ", phys(0x00FFF000)); puts_("\n");

	if (cpu != 4) halt("not a 68040 (CPUFlag != 4)", S_CPU);
	if ((h->ks_len != 0x80000 && h->ks_len != 0x100000) || !h->cart_len) halt("payload header is wrong", S_PAYLOAD);
	romx = h->ks_len == 0x100000;
	ok = identity(base, h->alloc) && identity((u32)stack_area, sizeof stack_area) && identity((u32)handoff, sizeof handoff);
	if (!ok) halt("loader memory is not identity mapped; cannot switch the MMU off here", S_MAP);
	{
		u32 lsize = lram > LM32(0x108) ? lram : LM32(0x108), tot = 0;
		if (lsize > 0x40000000) lsize = 0x40000000;
		ram_scan(lsize);
#ifdef RAMCAP
		/* test builds (make S2FLAGS=-DRAMCAP=n): the chunks cut to n bytes from the bottom, as a Mac
		 * with that much RAM reports them (qemu's q800 boots the Mac ROM with 2^n MB only) */
		{
			u32 left = RAMCAP;
			for (i = 0; i < (u32)ck_n; i++) {
				if (ck[2 * i + 1] > left) ck[2 * i + 1] = left;
				left -= ck[2 * i + 1];
				if (!ck[2 * i + 1]) { ck_n = (int)i; break; }
			}
		}
#endif
		kv("[s2] RAM chunks (PTESTR, logical $0-", lsize - 1); puts_("):");
		for (i = 0; i < (u32)ck_n; i++) {
			kv(" $", ck[2 * i]); kv("-$", ck[2 * i] + ck[2 * i + 1] - 1);
			tot += ck[2 * i + 1];
		}
		puts_(", total "); dec(tot >> 10); puts_(" KB\n");
		if (ck_over) { puts_("[s2] WARNING: more than 8 RAM chunks, "); dec((u32)ck_over); puts_(" not handed over\n"); }
	}
	if (mem_layout(&cfg, 0)) halt("RAM too small for chip RAM and the 1 MB block (memmap.h)", S_RAM);
	/* video mode after the checks: a halt above leaves the Mac as it was */
	{
		u32 i2;
		for (i2 = 0; i2 < DM_MAX; i2++) dm_list[i2] = 0;
		if (cfg.autom & AUTO_DISPLAY) cfg.disp = 0;
		dm_cur = vid_setup(refnum, &cfg, cfg_r == 1, scsi_id, h->cfg_lba, dm_list, &vram_rel);
		if (cfg.disp) {                       /* a mode this machine does not offer: Automatic */
			for (i2 = 0; i2 < DM_MAX && dm_list[i2] != cfg.disp; i2++) ;
			if (i2 == DM_MAX) auto_disp = AUTO_DISPLAY;
		}
		kv("[s2] screen ", fb); puts_(" "); dec(fbw); puts_("x"); dec(fbh); puts_("x"); dec(fbdepth);
		puts_(" row "); dec(fbrow); puts_("\n");
	}
	fb_log = fb;
	measure(base, fb, fbrow * fbh);
	fb = phys(fb);
	p96_vram = vram_rel;
	if (mem_layout(&cfg, 1)) halt("RAM too small for chip RAM and the 1 MB block (memmap.h)", S_RAM);
	band(1);

	{
		int r = cfg_r;
		puts_("[s2] boot settings: "); puts_(r == 1 ? "saved on this disk" : r < 0 ? "built-in defaults (settings block unreadable)" : "built-in defaults");
		if (h->cfg_lba) { puts_(", block "); dec(h->cfg_lba); }
		puts_("\n");
	}

	/* CLUT for the cartridge renderer */
	if (fbdepth == 8 || fbdepth == 4 || fbdepth == 2) {
		long e = set_clut(refnum, (int)fbdepth, &clut_mode);
		puts_("[s2] SetEntries "); puts_(e ? "failed, err -" : "ok, mode "); dec(e ? (u32)-e : clut_mode); puts_("\n");
	}

	/* countdown (Ticks $16A at 60 Hz); P pressed during it also asks for the Mac profile */
	puts_("[s2] taking over in 3 s ");
	{
		u32 t0 = LM32(0x16A), n = 0, last = t0;
		while (LM32(0x16A) - t0 < 180 && ++n < 400000000) {
			if (LM32(0x16A) - last >= 30) { last = LM32(0x16A); putc_('.'); }
			if (!prof_key) prof_key = key_p();
			if (key_down(0x02)) keys |= HWC_KEY_D;
			if (key_down(0x03)) keys |= HWC_KEY_F;
		}
	}
	puts_("\n");

	/* Mac profile: P held, or the report table's "every startup" flag (report.h). Before the
	 * takeover, while the Mac ROM's File Manager, Slot Manager, ADB and SCSI Managers run. */
	rflags = rpt_flags(scsi_id, h->cfg_lba);
	{
		int always = (rflags & RPT_F_PROFILE_ALWAYS) != 0;
		if (prof_key || always) {
			u32 n = 0;
			long e;
			puts_("[s2] Mac profile: collecting\n");
			u32 spare = (h->file_len + 15) & ~15u;
			e = mac_profile(!prof_key, scsi_id, &n, (u8 *)base + spare, h->alloc > spare ? h->alloc - spare : 0);
			if (e == 1) puts_("[s2] Mac profile: not written (no room in the payload buffer)\n");
			else if (e) { puts_("[s2] Mac profile: not written (File Manager error "); dec((u32)-e); puts_(")\n"); }
			else { puts_("[s2] Mac profile: written, "); dec(n); puts_(" bytes of text\n"); band(3); prof_done = 1; }
		}
	}

	/* hardware test (D held: does not return) or the Full Check's Mac part (F held, or the report
	 * table's one-shot flag set by the Early Startup Control: cleared first, so a test that hangs is
	 * not started again at the next startup), while the Mac ROM still runs (hwctx.h) */
	if (rflags & RPT_F_CHECK_ONCE) { keys |= HWC_KEY_ONCE; rpt_clear(scsi_id, h->cfg_lba, RPT_F_CHECK_ONCE); }
	if (keys & (HWC_KEY_D | HWC_KEY_F | HWC_KEY_ONCE)) {
		hwc.magic = HWC_MAGIC; hwc.mode = (keys & HWC_KEY_D) ? HWC_TEST : HWC_CHECK;
		hwc.scsi_id = scsi_id; hwc.cfg_lba = h->cfg_lba;
		hwc.fb = fb_log; hwc.fb_phys = fb; hwc.fbrow = fbrow; hwc.fbw = fbw; hwc.fbh = fbh; hwc.fbdepth = fbdepth;
		hwc.refnum = (u32)(int)refnum; hwc.via1 = via1; hwc.via2 = via2; hwc.scc = scc; hwc.rombase = rombase;
		hwc.mach = mach; hwc.ram = ram; hwc.lram = lram; hwc.tc = tc;
		hwc.ck_n = (u32)ck_n;
		for (i = 0; i < 2 * MAXCK; i++) hwc.ck[i] = ck[i];
		hwc.self = base; hwc.self_len = h->alloc;
		hwc.keys = keys | (prof_key ? HWC_KEY_P : 0); hwc.ticks = LM32(0x16A); hwc.profile = (u32)prof_done; hwc.clut = clut_mode;
		puts_(hwc.mode == HWC_TEST ? "[s2] hardware test: starting\n" : "[s2] Full Check, Mac part: starting\n");
		chk = hwtest_run(h, base);
		if (hwc.mode == HWC_CHECK) { puts_("[s2] Full Check, Mac part: "); puts_(chk == 0 ? "written\n" : "not written\n"); }
	}

	caps_fill(caps);
	caps[CAPS_M0] = meas[0]; caps[CAPS_M0 + 1] = meas[1]; caps[CAPS_M0 + 2] = meas[2];
	caps[CAPS_EXTCLK] = extclk[0]; caps[CAPS_EXTCLK + 1] = extclk[1];
#ifdef CAPS_FAKE
	{ u32 *c = caps; CAPS_FAKE; }   /* test builds (make S2FLAGS=-DCAPS_FAKE=...): capabilities changed, e.g. c[CAPS_SERIAL]=0 */
#endif
	kv("[s2] capabilities: machine ", caps[CAPS_MACH]); kv(" cpu ", caps[CAPS_CPU]); kv(" fpu ", caps[CAPS_FPU]);
	kv(" mmu ", caps[CAPS_MMU]); kv(" sound ", caps[CAPS_SND]); kv(" bits ", caps[CAPS_SNDBITS]);
	kv(" video ", caps[CAPS_VIDEO]); kv(" depths ", caps[CAPS_DEPTHS]); kv(" vram ", caps[CAPS_VRAM]);
	kv(" net ", caps[CAPS_NET]); kv(" serial ", caps[CAPS_SERIAL]); kv(" floppy ", caps[CAPS_FLOPPY]); puts_("\n");
	puts_("[s2] measured: CPU index "); dec(meas[0]); puts_(", RAM read "); dec(meas[1]); puts_(" KB/s, video RAM "); dec(meas[2]); puts_(" KB/s\n");

	for (i = 0; i < 64; i++) hwinfo[i] = 0;
	hwinfo[0] = 0x414F5348;    /* 'AOSH' */
	hwinfo[1] = 4;             /* format 4: + boot settings [17..21], serial [48]; video modes [41..47], [56..62] */
	hwinfo[2] = 1 | 2;         /* loader present, both SCC channels */
	hwinfo[3] = fb; hwinfo[4] = fbrow; hwinfo[5] = fbw; hwinfo[6] = fbh; hwinfo[7] = fbdepth;
	hwinfo[8] = scc; hwinfo[9] = via1; hwinfo[10] = via2;
	hwinfo[11] = mach; hwinfo[12] = ram; hwinfo[13] = 0; hwinfo[14] = 1; hwinfo[15] = clut_mode;
	hwinfo[16] = scsi_id;
	hwinfo[24] = (u32)ck_n;
	for (i = 0; i < (u32)ck_n; i++) { hwinfo[25 + 2 * i] = ck[2 * i]; hwinfo[26 + 2 * i] = ck[2 * i + 1]; }
	cfg_hwinfo(&cfg, src, hwinfo);
	hwinfo[42] = dm_cur;
	hwinfo[43] = vram_rel ? fb + vram_rel : 0;
	for (i = 0; i < DM_MAX; i++) hwinfo[HW_DM_SLOT(i)] = dm_list[i];
#ifdef HWINFO48
	hwinfo[48] = HWINFO48;     /* test builds (make S2FLAGS=-DHWINFO48=n): this serial word whatever was saved */
#endif
	hwinfo[23] = h->cfg_lba;         /* settings block, for the Early Startup Control's "Save" */
	/* HWX (autocfg.h) and the Automatic settings: those set so, and those that do not fit this machine */
	{
		u32 *x = caps + CAPS_LONGS, m;
		x[0] = HWX_MAGIC; x[1] = 1; x[3] = cfg.paula; x[7] = cfg.memx;
		x[6] = ((cfg.mach >> 8) & 7) <= 4 ? (cfg.mach >> 8) & 7 : 0;   /* CPU Caches (CPU Options) */
		m = auto_fit(caps, cfg.autom | auto_disp, hwinfo, x);
		auto_apply(caps, m, hwinfo, x);
		/* the chip RAM size the layout has (memmap.h): a ColdReboot lays out again when it differs */
		if (mm_chip_bytes((hwinfo[17] >> MM_CHIP_SHIFT) & 15) != mrec->chip)
			hwinfo[17] = (hwinfo[17] & ~0xE0000000u) | (mm_chip_code(mrec->chip) << MM_CHIP_SHIFT);
		if (!mrec->p96) x[7] &= ~MM_X7_P96;     /* no board memory in RAM laid out */
#ifdef MMA24
		x[7] |= MM_A24;                    /* test builds (make S2FLAGS=-DMMA24): 24-bit addressing on */
#endif
		kv("[s2] automatic settings ", m); puts_(", Paula level "); dec(x[3]); puts_("\n");
	}
	kv("[s2] HWINFO boot settings [17] ", hwinfo[17]); kv(" [18] ", hwinfo[18]); kv(" keys ", hwinfo[19]); kv(" ", hwinfo[20]);
	kv(" ", hwinfo[21]); kv(" serial [48] ", hwinfo[48]); puts_("\n");

	handoff[0] = base + h->cart_off; handoff[1] = h->cart_len;
	handoff[2] = base + h->ks_off;   handoff[3] = 0x80000;
	handoff[5] = ((u32)stack_area + sizeof stack_area) & ~15u;
	handoff[6] = mrec->block;
	handoff[8] = relocation(base, (h->alloc + 15) & ~15u);
	handoff[9] = base;
	handoff[10] = (h->alloc + 15) & ~15u;
	handoff[11] = mrec->boot_root;
	handoff[12] = 0;                         /* the ROM's vectors in low memory (physical) -> MM_ROMVEC */
	/* +52: where the extension image goes (physical; 0: none). takeover copies it after Kickstart and before the boot
	 * tables and the handoff page, which handoff_build puts after the payload file (512-aligned: page 4 KB, tables
	 * 16 KB): it must not lie on the payload file or on them. */
	handoff[13] = romx ? mm_phys(mrec, MM_ROMX) : 0;
	if (handoff[13]) {
		u32 pb = base + handoff[8], pe = pb + ((h->file_len + 15) & ~15u) + 511 + 0x1000 + 0x4000;
		if (handoff[13] < pe && handoff[13] + MM_ROMX_SIZE > pb) halt("the extension ROM's RAM lies on the payload buffer", S_MAP);
		kv("[s2]   extension ROM -> $E00000 at phys $", handoff[13]); puts_("\n");
	}
	if (romx) {
		u32 na = aros_patch((u8 *)(base + h->ks_off));
		if (na) { kv("[s2] AROS ROM patched: ", na); puts_("\n"); }
	}

	puts_("[s2] takeover: interrupts off, VIA1/VIA2 quiet, GLUE A/UX mapping, caches+MMU off,\n");
	if (handoff[8]) { kv("[s2]   payload buffer moved to $", base + handoff[8]); puts_(" (it overlaps the block),\n"); }
	kv("[s2]   cartridge, tables, handoff page and Kickstart 40.063 -> block at $", mrec->block);
	puts_(", MMU on, jump $F800D2. Next lines come from the cartridge.\n");
	band(2);
	LM32(0xA78) = 0x53320009;                /* ApplScratch status (gate.c): takeover */
	if (cfg_button()) hwinfo[22] |= 2;       /* Mac mouse button down at takeover: the cartridge starts with it down */
	caps[CAPS_LONGS + 5] = (u32)cfg_numkey(); /* HWX[5]: a number key held at takeover chooses that profile (the cartridge's stub) */
	if (caps[CAPS_LONGS + 5]) { puts_("[s2] number key held: profile "); dec(caps[CAPS_LONGS + 5]); puts_("\n"); }
	if (chk == 0) hwinfo[22] |= 4;           /* Full Check: Mac part written, the AmigaOS part pending (HWProbe VALIDATE PENDING) */
	handoff_build(base + ((h->file_len + 15) & ~15u), &handoff[4], &handoff[7]);
	__asm__ volatile("ori.w #0x0700,%%sr" ::: "memory");
	LM8(via1 + vIER) = 0x7F; LM8(via1 + vIFR) = 0x7F;
	LM8(via2 + vIER) = 0x7F; LM8(via2 + vIFR) = 0x7F;
	LM8(via1 + vDirB) |= 0x40;               /* PB6 output, low: A/UX mapping (Linux via.c, qemu q800-glue.c) */
	LM8(via1 + vBufB) &= (u8)~0x40;
	takeover(handoff);
}
