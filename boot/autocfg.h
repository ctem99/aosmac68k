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
#define AUTO_MIDICLK   0x0400        /* per port the clock measured at the Mac startup (caps.h CAPS_EXTCLK), else None */
#define AUTO_PAULASER  0x0800        /* the printer port when only it has a MIDI clock, else the modem port */
#define AUTO_CPU       0x00FF0000    /* CPU Options */
#define AUTO_ALL       (0x0FFF | AUTO_CPU)

/* HWX: handoff page $F7F900, 64 longs, handed over by stage 2 with the capability table:
 * [0] 'AOSX', [1] version 1, [2] automatic mask, [3] Paula level (PAULA_*), [4] profile in use
 * (0 none, 1-8), [5] number key 1-8 held at the takeover (0 none); others 0 */
#define HWX_OFF      0x900           /* from HWINFO ($F7F000) */
#define HWX_MAGIC    0x414F5358      /* 'AOSX' */
enum { PAULA_DISABLED, PAULA_MINIMUM, PAULA_STANDARD, PAULA_MAXIMUM, PAULA_LEVELS };

/* CPU cost of each Paula level in per mille of a 25 MHz 68040 at 22254.5 Hz, four channels playing
 * (cart/paula.c); a level is ghosted above 500 (half the CPU) and Automatic takes the highest level
 * up to 200 */
static __attribute__((unused)) const unsigned short paula_cost[PAULA_LEVELS] = { 0, 50, 120, 170 };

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
	if (mask & AUTO_MIDICLK)   hw[48] = (hw[48] & ~0xF0000u) | (auto_midi(c, 0) << 16) | (auto_midi(c, 1) << 18);
	if (mask & AUTO_PAULASER)  hw[48] = (hw[48] & ~0x100000u) | (!auto_midi(c, 0) && auto_midi(c, 1) ? 0x100000u : 0);
	x[2] = mask;
}

/* settings that do not fit this machine (saved on another one) -> Automatic */
static __attribute__((unused)) unsigned int auto_fit(const volatile unsigned int *c, unsigned int mask, const volatile unsigned int *hw,
                             const volatile unsigned int *x)
{
	if (!(hw[17] & 0x100u) && auto_p96_off(c)) mask |= AUTO_P96;
	if (x[3] >= PAULA_LEVELS || ((paula_ghost(c) >> x[3]) & 1)) mask |= AUTO_PAULA;
	if (caps_ok(c) && hw[18] != 0xFFFFFFFFu && c[6] && hw[18] > c[6]) mask |= AUTO_MEMORY;
	return mask;
}
#endif
