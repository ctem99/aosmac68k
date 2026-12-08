/* Automatic settings: what every setting resolves to on this machine, from the capability table
 * (caps.h) and stage 2's measurements; shared by stage 2 (stage2.c, at every Mac startup) and the
 * Early Startup Control (cart/bootmenu/bootmenu.c: the "Automatic (...)" entries, Optimal Settings).
 * Plain C, static functions only: each side includes it.
 *
 * The automatic mask (HWX[2], settings block v4 [48]) holds one bit per setting; a set bit means the
 * setting follows this machine, and the HWINFO/HWX value is the resolved one. A manual choice clears
 * the bit of its setting. Settings that do not fit this machine (saved on another one) fall back to
 * Automatic (auto_fit). Bits 16-23 belong to CPU Options (its own resolution). */
#ifndef AUTOCFG_H
#define AUTOCFG_H
#define AUTO_CHIPSET   0x0001        /* build default: HWINFO[17] bits 0-1 = 0 */
#define AUTO_MEMORY    0x0002        /* Maximum: HWINFO[18] = all */
#define AUTO_P96       0x0004        /* Enabled with a video chip and at least 1 MB of video RAM */
#define AUTO_DISPLAY   0x0008        /* Mac Default: the mode the ROM chose from the monitor sense lines */
#define AUTO_FLOPPY    0x0010        /* 2 drives */
#define AUTO_JOYLAYER  0x0020        /* Disabled */
#define AUTO_JOYLAYOUT 0x0040        /* CD32 */
#define AUTO_CONSOLE   0x0080        /* Enabled */
#define AUTO_BAUD      0x0100        /* 9600 */
#define AUTO_PAULA     0x0200        /* the highest level within the CPU budget (auto_paula) */
#define AUTO_CHIPRAM   0x0400        /* 2 MB: HWINFO[17] bits 29-31 = 0 (memmap.h mm_chip_bytes) */
#define AUTO_P96MEM    0x0800        /* the video RAM only: HWX[7] bits 0-2 = 0 (memmap.h mm_p96_bytes) */
#define AUTO_MIDICLK   0x1000        /* per port the clock measured at the Mac startup (caps.h CAPS_EXTCLK), else None */
#define AUTO_PAULASER  0x2000        /* the printer port when only it has a MIDI clock, else the modem port */
#define AUTO_UPDATES   0x4000        /* Display Updates: Every Frame (HWINFO[14] render divisor 1) */
#define AUTO_CPU       0x00FF0000    /* CPU Options: */
#define AUTO_CPUSEL    0x00010000    /*   CPU: the CPU equipped (HWINFO[17] bits 24-26 = 0; 24-bit addressing off) */
#define AUTO_CACHES    0x00020000    /*   CPU Caches: the CPU's default (auto_cpu_caches) */
#define AUTO_COMPAT    0x00040000    /*   68000 Compatibility: Enabled */
#define AUTO_ALL       (0x7FFF | AUTO_CPU)

/* HWX: handoff page $F7F900, 64 longs, handed over by stage 2 with the capability table:
 * [0] 'AOSX', [1] version 1, [2] automatic mask, [3] Paula level (PAULA_*), [4] profile in use
 * (0 none, 1-8), [5] number key 1-8 held at the takeover (0 none), [6] CPU Caches (CPU Options), [7]
 * the RAM layout (memmap.h: bits 0-2 Picasso96 memory, bit 8 24-bit addressing; settings block [53]);
 * others 0. Automatic bits 0x0400 (chip RAM) and 0x0800 (Picasso96 memory) belong to the RAM layout. */
#define HWX_OFF      0x900           /* from HWINFO ($F7F000) */
#define HWX_MAGIC    0x414F5358      /* 'AOSX' */
enum { PAULA_DISABLED, PAULA_MINIMUM, PAULA_STANDARD, PAULA_MAXIMUM, PAULA_LEVELS };

/* CPU cost of each Paula level in per mille of a 25 MHz 68040 at 22254.5 Hz, four channels playing
 * (cart/paula.c). Minimum: the estimate of paula.c's loop (a byte load, multiply, add and a 16.16
 * step per channel and sample: 4-5 %); Standard and Maximum: Minimum times the ratios the cartridge's
 * cost counter measured on qemu (docs/bootmenu.md "Paula levels": Standard about the same, Maximum 1.6 times).
 * A level is ghosted above 500 (half the CPU) and Automatic takes the highest level up to 200. */
static __attribute__((unused)) const unsigned short paula_cost[PAULA_LEVELS] = { 0, 50, 60, 85 };

/* CPU Options (cart/m68k.c): HWINFO[17] bits 24-26 CPU (0 the CPU equipped, 1-6 68000 .. 68040),
 * bit 27 68000 Compatibility off; HWX[6] bits 0-2 CPU Caches (0 Copyback, 1 Write-Through, 2 Data
 * Only, 3 Instruction Only, 4 Disabled). The caches by CPU: */
static __attribute__((unused)) const unsigned char auto_cpu_caches[7] = { 0, 4, 4, 3, 3, 1, 0 };
/* the CPU equipped, 1-6 as above, from the capability table (Gestalt 'proc': 1 68000 .. 5 68040); 0 unknown */
static __attribute__((unused)) unsigned int caps_cpu(const volatile unsigned int *c)
{
	static const unsigned char m[6] = { 0, 1, 2, 4, 5, 6 };
	return c && c[0] == 0x43415053 && c[3] >= 1 && c[3] <= 5 ? m[c[3]] : 0;
}

static __attribute__((unused)) int caps_ok(const volatile unsigned int *c) { return c && c[0] == 0x43415053; }

/* Paula levels this machine cannot take: bit n = level n */
static __attribute__((unused)) unsigned int paula_ghost(const volatile unsigned int *c)
{
	unsigned int m = 0, i, idx;
	if (!caps_ok(c)) return 0;
	if (!(c[8] & 0x80000000u)) return 0xE;                  /* no sound chip: Disabled only */
	idx = c[22] ? c[22] : 100;                             /* CPU index (CAPS_M0), 100 = 25 MHz 68040 */
	for (i = 1; i < PAULA_LEVELS; i++) if (paula_cost[i] * 100 / idx > 500) m |= 1u << i;
	return m;
}
static __attribute__((unused)) unsigned int auto_paula(const volatile unsigned int *c)
{
	unsigned int l = PAULA_MAXIMUM, idx;
	if (!caps_ok(c)) return PAULA_MINIMUM;
	if (!(c[8] & 0x80000000u)) return PAULA_DISABLED;
	idx = c[22] ? c[22] : 100;
	while (l > PAULA_MINIMUM && paula_cost[l] * 100 / idx > 200) l--;
	return l;
}
/* MIDI Clock (HWINFO[48] bits 16-17 modem port, 18-19 printer port): 0 None, 1 0.5 MHz, 2 1 MHz,
 * 3 2 MHz; a measured clock (kHz, sccclk.h) within 10 % of one of them */
static __attribute__((unused)) unsigned int midi_clk_class(unsigned int khz)
{
	return khz >= 450 && khz <= 550 ? 1 : khz >= 900 && khz <= 1100 ? 2 : khz >= 1800 && khz <= 2200 ? 3 : 0;
}
static __attribute__((unused, noinline)) unsigned int auto_midi(const volatile unsigned int *c, int port)
{
	return caps_ok(c) ? midi_clk_class(c[25 + port]) : 0;
}
static __attribute__((unused)) int auto_p96_off(const volatile unsigned int *c)
{
	return caps_ok(c) && (!c[11] || (c[7] && c[7] < 0x100000));
}

/* the resolved values of the automatic settings into HWINFO (hw) and HWX (x) */
static __attribute__((unused)) void auto_apply(const volatile unsigned int *c, unsigned int mask, volatile unsigned int *hw, volatile unsigned int *x)
{
	if (mask & AUTO_CHIPSET)   hw[17] &= ~3u;
	if (mask & AUTO_MEMORY)    hw[18] = 0xFFFFFFFFu;
	if (mask & AUTO_P96)       hw[17] = (hw[17] & ~0x100u) | (auto_p96_off(c) ? 0x100u : 0);
	if (mask & AUTO_DISPLAY)   hw[41] = 0;
	if (mask & AUTO_FLOPPY)    hw[17] &= ~0x00700000u;
	if (mask & AUTO_JOYLAYER)  hw[17] &= ~0x200u;
	if (mask & AUTO_JOYLAYOUT) hw[17] = (hw[17] & ~0x3000u) | 0x2000u;
	if (mask & AUTO_CONSOLE)   hw[48] = (hw[48] & ~3u) | (auto_midi(c, 1) ? 1u : 0);   /* off: a MIDI interface on the printer port */
	if (mask & AUTO_BAUD)      hw[48] &= ~0xFF00u;
	if (mask & AUTO_PAULA)     x[3] = auto_paula(c);
	if (mask & AUTO_CPUSEL)    { hw[17] &= ~0x07000000u; x[7] &= ~0x100u; }   /* the CPU equipped: no 24-bit addressing */
	if (mask & AUTO_CACHES)    x[6] = auto_cpu_caches[((hw[17] >> 24) & 7) % 7];
	if (mask & AUTO_COMPAT)    hw[17] &= ~0x08000000u;
	if (mask & AUTO_CHIPRAM)   hw[17] &= ~0xE0000000u;
	if (mask & AUTO_P96MEM)    x[7] &= ~7u;
	if (mask & AUTO_MIDICLK)   hw[48] = (hw[48] & ~0xF0000u) | (auto_midi(c, 0) << 16) | (auto_midi(c, 1) << 18);
	if (mask & AUTO_PAULASER)  hw[48] = (hw[48] & ~0x100000u) | (!auto_midi(c, 0) && auto_midi(c, 1) ? 0x100000u : 0);
	if (mask & AUTO_UPDATES)   hw[14] = 1;
	x[2] = mask;
}

/* settings that do not fit this machine (saved on another one) -> Automatic */
static __attribute__((unused)) unsigned int auto_fit(const volatile unsigned int *c, unsigned int mask, const volatile unsigned int *hw,
                             const volatile unsigned int *x)
{
	if (!(hw[17] & 0x100u) && auto_p96_off(c)) mask |= AUTO_P96;
	if (x[3] >= PAULA_LEVELS || ((paula_ghost(c) >> x[3]) & 1)) mask |= AUTO_PAULA;
	if (caps_ok(c) && hw[18] != 0xFFFFFFFFu && c[6] && hw[18] > c[6]) mask |= AUTO_MEMORY;
	if (caps_cpu(c) && ((hw[17] >> 24) & 7) > caps_cpu(c)) mask |= AUTO_CPUSEL;     /* a CPU above the one equipped */
	/* chip RAM, the 1 MB block and 1 MB of fast RAM (memmap.h mm_chip_fits) */
	if (caps_ok(c) && c[6] && (hw[17] >> 29) == 5 && c[6] < 0x00A00000u) mask |= AUTO_CHIPRAM;
	if (caps_ok(c) && c[6] && (hw[17] >> 29) == 4 && c[6] < 0x00600000u) mask |= AUTO_CHIPRAM;
	if ((hw[17] >> 29) >= 6) mask |= AUTO_CHIPRAM;
	if ((x[7] & 7) >= 6 || (caps_ok(c) && c[6] && (x[7] & 7) >= 2 && (0x00040000u << (x[7] & 7)) + 0x00600000u > c[6]))
		mask |= AUTO_P96MEM;
	return mask;
}
#endif
