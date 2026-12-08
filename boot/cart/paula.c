/* aosmac68k: Paula's four audio channels (Amiga HRM "Audio Hardware"), played on the Mac sound chip.
 *
 * custom_write (chip.c) hands over DMACON (AUDxEN, DMAEN), AUDxPER, AUDxVOL and AUDxDAT; AUDxLC and
 * AUDxLEN stay in their cells and are read when the channel latches them. Channel state machine after
 * the HRM and WinUAE audio.cpp (audio_state_channel2, loaddat):
 *  - DMA (AUDxEN with DMAEN): on 0->1 the channel latches AUDxLC/AUDxLEN (LEN 0 = 65536 words) and
 *    raises its interrupt (INTREQ bit 7+x, level 4; the HRM: once the first word is fetched); it plays
 *    2 samples per word, high byte first, 8-bit signed, each for AUDxPER colour clocks (3546895 Hz
 *    PAL; 0 = 65536, below 124 = 124, the DMA limit). After the last word it latches AUDxLC/AUDxLEN
 *    again and raises the interrupt again, so a player writes the next buffer (or the loop) in the
 *    interrupt or after the start (WinUAE does both one word earlier, at the fetch of the last word).
 *    1->0 stops the channel.
 *  - manual (DMA off): an AUDxDAT write to an idle channel whose interrupt request is clear starts it
 *    and raises the interrupt; each time the channel takes a word it raises the interrupt again, and
 *    it takes the next word once the CPU has written AUDxDAT and cleared the request (in either
 *    order). Out of words with the request clear it plays AUDxDAT again, as Paula does; with the
 *    request still set it waits, and goes idle after 20 ms (WinUAE states 0, 2, 3: at once).
 *  - AUDxVOL: bits 0-6, above 64 = 64. AUDxPER and AUDxVOL apply from the next output sample.
 *  - ADKCON attach (USExVy bit x, USExPy bit x+4): channel x is silent and its DMA words set channel
 *    x+1's volume (bits 0-6) or period, one word per 2 periods; with both bits the words alternate
 *    volume, period, one per period. Channel 3 attached is only silent (no channel 4).
 *
 * Output: audio.c's FIFO mixer (macaudio_tick) renders the channels into the 22254.5 Hz stream it feeds
 * the sound chip, added to the audio.device channels: left = channels 0 and 3, right = 1 and 2 as on the
 * Amiga. A Paula channel at volume 64 has the level of an audio.device channel at 64; the sum is clipped
 * to 8 bits. Resampling picks the Paula sample current at each output sample (Paula holds each sample
 * for its period; no interpolation, no output low-pass, the LED filter bit is ignored).
 * Timing: channels advance with the output stream, so buffer ends and their interrupts follow the
 * sound chip's clock, ahead of the loudspeaker by the FIFO fill (about 10-25 ms), and the stream is
 * rendered in blocks of up to 48 samples (2.2 ms) from the VIA tick: DMA buffer ends closer together
 * than that, or than the CPU takes to answer, give one interrupt. Manual mode cannot follow word by
 * word (the CPU supplies one word per interrupt, the tick renders 48 samples at once), so the words
 * go through a queue that the channel keeps about 12 ms ahead of playback (it takes a word, and
 * raises the interrupt, while the queue holds less): the CPU sees the interrupts at the word rate
 * on average, early by up to that much, as fast as it can serve them (two trapped custom-chip
 * writes per word). Until audio.device starts the mixer (paula_mixer = 0), and whenever the mixer
 * falls 50 ms behind the wall clock, the channels advance silently on the VIA clock (audio_tick), so
 * their interrupts still come.
 * Levels (Early Startup Control ▸ Hardware Options, Paula; HWX[3], autocfg.h PAULA_*):
 *  - Disabled: the channels run (DMA, interrupts) but add nothing to the output;
 *  - Minimum: as above, the sample current at each output sample (no interpolation);
 *  - Standard: DMA channels interpolate linearly between a sample and the next (8-bit sample times
 *    6-bit volume kept at 8 more bits, so the mix keeps Paula's precision), and audio.c dithers the
 *    sum to the chip's 8 bits (triangular dither of one LSB); manual-mode words stay unchanged;
 *  - Maximum: Standard, then the Amiga's output filters on Paula's mix (paula_filter): the fixed
 *    low-pass of the A500 (one pole, 4.9 kHz) and the LED filter (two-pole Butterworth, 3.3 kHz;
 *    on while CIA-A PRA bit 1, /LED, is 0: Amiga Hardware Reference Manual, "Audio filter").
 * Cost: audio.c measures the VIA clocks spent in paula_render and paula_filter while a channel plays
 * and logs it per level (docs/bootmenu.md "Paula levels"); a channel at volume 0 only advances its pointer. */
#include "vecs.h"

typedef signed char s8;
#define STEP_K ((u32)(3546895.0 * 65536.0 / 22254.5))   /* 16.16 Paula samples per output sample, x period */
#define BLK  48                 /* render block (audio.c CHUNK): modulation arrays */
enum { P_IDLE, P_DMA, P_MAN };

struct pch {
	const u8 *pos, *end;        /* DMA: next byte, end of the latched buffer */
	const u8 *mlast;            /* modulator: word last applied */
	u32 frac;                   /* fraction of a sample (16 bits) */
	u32 per;                    /* period, 124..65536 */
	u16 vol;                    /* 0-64 */
	u8 mode, alt;               /* alt: attach both, the next word is a period */
	u8 mq_r, mq_w, mrun, mb;    /* manual: word queue read/write index, playing, byte of the head word */
	u8 dw, starved, waited;     /* manual: AUDxDAT written since the last take; out of words; blocks waited */
	u32 idle_clk;               /* manual: VIA clocks out of words with the request set */
	u16 *mq;                    /* manual: the word queue, 256 words (mq_buf) */
};
/* the queues in .bss: in pc[] they made it .data, which the cartridge keeps twice (vecs.c cart_state's copy) */
static u16 mq_buf[4][256];
static struct pch pc[4] = { { .per = 124, .mq = mq_buf[0] }, { .per = 124, .mq = mq_buf[1] },
                            { .per = 124, .mq = mq_buf[2] }, { .per = 124, .mq = mq_buf[3] } };
u8 paula_mixer;                 /* audio.c renders Paula into the sound chip FIFOs */
u8 paula_level = 1;             /* autocfg.h PAULA_*: 0 Disabled .. 3 Maximum (vecs.c boot settings) */
static s32 lag;                 /* output samples the wall clock is ahead of rendering */
static u32 wall_acc;
u32 aud_irqs_c, paula_under_c;  /* AUDx interrupts raised; manual-mode queue underruns */

static void raise_irq(int c) { intreq |= (u16)(0x80 << c); CW(0x01E) = intreq; aud_irqs_c++; }

static void latch(struct pch *p, int c)
{
	u32 len = CR(0x0A4 + c * 16);
	p->pos = (const u8 *)(CRL(0x0A0 + c * 16) & chip_mask);      /* chip RAM (chip_mask, vecs.h) */
	p->end = p->pos + (len ? len : 65536) * 2;
}
static const u8 *wrap(struct pch *p, int c, const u8 *pos)     /* buffer end: next buffer, interrupt */
{
	do {
		u32 over = (u32)(pos - p->end);
		latch(p, c);
		raise_irq(c);
		pos = p->pos + over;
	} while (pos >= p->end);
	return pos;
}
static u32 mq_target(struct pch *p) { u32 t = 21280 / p->per + 4; return t > 200 ? 200 : t; }   /* ~12 ms of words */
static void mq_push(struct pch *p, u16 w)
{
	if ((u8)(p->mq_w + 1) != p->mq_r) { p->mq[p->mq_w] = w; p->mq_w++; }
}
/* manual mode: take the word the CPU wrote to AUDxDAT once it has cleared the request, while the
 * queue holds less than about 12 ms */
static void man_take(struct pch *p, int c)
{
	if (!(intreq & (0x80 << c)) && p->dw && (u8)(p->mq_w - p->mq_r) < mq_target(p)) {
		mq_push(p, CR(0x0AA + c * 16));
		p->dw = 0; p->idle_clk = 0;
		if (p->starved) { p->starved = 0; paula_under_c++; }
		raise_irq(c);
	}
}

/* ---- custom_write (CPU context, called at IPL 7) ---- */
void paula_dmacon(u16 old, u16 now)
{
	int c;
	for (c = 0; c < 4; c++) {
		struct pch *p = &pc[c];
		int was = (old & 0x200) && (old & (1 << c)), is = (now & 0x200) && (now & (1 << c));
		if (is && !was) {
			p->mode = P_DMA; p->mq_r = p->mq_w; p->mrun = 0; p->mb = 0;
			p->frac = 0; p->alt = 0; p->mlast = 0;
			latch(p, c);
			raise_irq(c);
		} else if (!is && was) p->mode = P_IDLE;
	}
}
void paula_reg(u32 off, u16 v)          /* AUDxPER, AUDxVOL, AUDxDAT; the cell is already written */
{
	int c = (int)((off - 0x0A0) >> 4);
	struct pch *p = &pc[c];
	switch (off & 15) {
	case 6: p->per = v ? (v < 124 ? 124 : v) : 65536; break;
	case 8: v &= 127; p->vol = v > 64 ? 64 : v; break;
	case 10:
		if (p->mode == P_IDLE && !(intreq & (0x80 << c))) {
			p->mode = P_MAN; p->dw = 0; p->starved = 0; p->idle_clk = 0;
			mq_push(p, v);
			raise_irq(c);
		} else if (p->mode == P_MAN) { p->dw = 1; man_take(p, c); }
		break;
	}
}
void paula_ack(u16 v)                   /* INTREQ write clearing AUDx requests */
{
	int c;
	for (c = 0; c < 4; c++) if ((v & (0x80 << c)) && pc[c].mode == P_MAN) man_take(&pc[c], c);
}
static inline int busy_now(void)
{
	return (pc[0].mode | pc[1].mode | pc[2].mode | pc[3].mode) != P_IDLE ||
	       pc[0].mq_r != pc[0].mq_w || pc[1].mq_r != pc[1].mq_w || pc[2].mq_r != pc[2].mq_w || pc[3].mq_r != pc[3].mq_w;
}
int paula_busy(void) { return busy_now(); }
u8 paula_busy_tick;             /* paula_busy() as this tick's audio_tick found it (audio.c macaudio_tick) */

/* ---- rendering (tick context, IPL 6) ---- */
static u16 vol_of(u16 w) { w &= 127; return w > 64 ? 64 : w; }
static u32 per_of(u16 w) { return w ? (w < 124 ? 124 : w) : 65536; }

static void render_blk(s16 *l, s16 *r, int n)
{
	static u16 mv[BLK];
	static u32 ms[BLK];
	int c, i, modded = 0;
	for (c = 0; c < 4; c++) {
		struct pch *p = &pc[c];
		s16 *o = l ? (c == 0 || c == 3 ? l : r) : 0;
		u8 att = (u8)((adkcon >> c) & 0x11);
		int mod_in = modded;                            /* channel c-1 modulates this one */
		modded = 0;
		if (p->mode == P_DMA) {
			const u8 *pos = p->pos, *end = p->end;
			u32 frac = p->frac, step = STEP_K / p->per;
			if (att && c < 3) {                     /* modulator: silent, words -> channel c+1 */
				struct pch *t = &pc[c + 1];
				u32 tper = 0, tstep = 0;
				if (att == 0x11) step <<= 1;   /* both: one word per period */
				for (i = 0; i < n; i++) {
					const u8 *wa = (const u8 *)((u32)pos & ~1u);
					if (wa != p->mlast) {
						u16 w = (u16)(wa[0] << 8 | wa[1]);
						p->mlast = wa;
						if (att == 0x11) { if (p->alt) t->per = per_of(w); else t->vol = vol_of(w); p->alt ^= 1; }
						else if (att & 1) t->vol = vol_of(w);
						else t->per = per_of(w);
					}
					if (t->per != tper) { tper = t->per; tstep = STEP_K / tper; }
					mv[i] = t->vol; ms[i] = tstep;
					frac += step; pos += frac >> 16; frac &= 0xffff;
					if (pos >= end) { pos = wrap(p, c, pos); end = p->end; }
				}
				modded = 1;
			} else if (mod_in) {                    /* modulated: volume and period per sample */
				for (i = 0; i < n; i++) {
					if (o && !att) o[i] += (s16)((s8)*pos * (s16)mv[i]);
					frac += ms[i]; pos += frac >> 16; frac &= 0xffff;
					if (pos >= end) { pos = wrap(p, c, pos); end = p->end; }
				}
			} else if (!o || !p->vol || att) {      /* silent: advance only */
				frac += step * (u32)n; pos += frac >> 16; frac &= 0xffff;
				if (pos >= end) pos = wrap(p, c, pos);
			} else if (paula_level >= 2) {          /* Standard, Maximum: linear interpolation */
				s32 vol = (s32)p->vol;
				for (i = 0; i < n; i++) {
					s32 s0 = (s8)pos[0], s1 = pos + 1 < end ? (s8)pos[1] : s0;
					o[i] += (s16)((((s0 << 8) + (s1 - s0) * (s32)(frac >> 8)) * vol) >> 8);
					frac += step; pos += frac >> 16; frac &= 0xffff;
					if (pos >= end) { pos = wrap(p, c, pos); end = p->end; }
				}
			} else {
				s16 vol = (s16)p->vol;
				for (i = 0; i < n; i++) {
					o[i] += (s16)((s8)*pos * vol);
					frac += step; pos += frac >> 16; frac &= 0xffff;
					if (pos >= end) { pos = wrap(p, c, pos); end = p->end; }
				}
			}
			p->pos = pos; p->frac = frac;
		} else if (p->mq_r != p->mq_w) {                /* manual: queued words */
			u32 frac = p->frac, step = STEP_K / p->per;
			s16 vol = att ? 0 : (s16)p->vol;
			if (!p->mrun) {                         /* (re)start with half the queue, or after 3 blocks */
				if (p->mode == P_MAN && (u8)(p->mq_w - p->mq_r) < mq_target(p) / 2 && ++p->waited < 3) continue;
				p->mrun = 1; p->waited = 0;
			}
			for (i = 0; i < n; i++) {
				u16 w = p->mq[p->mq_r];
				if (o) o[i] += (s16)((s8)(p->mb ? w : w >> 8) * vol);
				frac += step; p->mb += (u8)(frac >> 16); frac &= 0xffff;
				while (p->mb >= 2) {
					p->mb -= 2;
					if (++p->mq_r != p->mq_w) continue;
					/* out of words: request served -> AUDxDAT again (Paula), else wait for the CPU */
					if (p->mode == P_MAN && !(intreq & (0x80 << c))) { mq_push(p, CR(0x0AA + c * 16)); p->dw = 0; raise_irq(c); }
					else break;
				}
				if (p->mq_r == p->mq_w) {
					if (p->mode == P_MAN) p->starved = 1;
					p->mrun = 0; p->mb = 0;
					break;
				}
			}
			p->frac = frac;
		}
	}
}
void paula_render(s16 *l, s16 *r, int n)        /* add n output samples into l/r (0: advance silently) */
{
	lag -= n;
	while (n > 0) {
		int k = n > BLK ? BLK : n;
		render_blk(l, r, k);
		if (l) { l += k; r += k; }
		n -= k;
	}
}

/* Maximum: the Amiga's output filters on Paula's mix, per side, at 22254.5 Hz (coefficients Q14):
 * A500 fixed low-pass y += a (x - y), a = 1 - exp(-2 pi 4900 / fs) = 12276; LED filter, Butterworth
 * low-pass 3275 Hz by the bilinear transform (b0 b1 b2 = 2083 4167 2083, a1 a2 = -12611 4560) */
static s32 f1[2], fx[2][2], fy[2][2];
void paula_filter(s16 *l, s16 *r, int n)
{
	int led = !(ciaa_p[0] & 2), sd, i;
	for (sd = 0; sd < 2; sd++) {
		s16 *o = sd ? r : l;
		s32 y1 = f1[sd], x1 = fx[sd][0], x2 = fx[sd][1], z1 = fy[sd][0], z2 = fy[sd][1];
		for (i = 0; i < n; i++) {
			y1 += ((o[i] - y1) * 12276) >> 14;
			if (led) {
				s32 z = (2083 * y1 + 4167 * x1 + 2083 * x2 + 12611 * z1 - 4560 * z2) >> 14;
				x2 = x1; x1 = y1; z2 = z1; z1 = z;
				o[i] = (s16)z;
			} else {
				x2 = x1; x1 = y1; z2 = z1; z1 = y1;
				o[i] = (s16)y1;
			}
		}
		f1[sd] = y1; fx[sd][0] = x1; fx[sd][1] = x2; fy[sd][0] = z1; fy[sd][1] = z2;
	}
}

/* VIA tick (vecs.c, IPL 6), elapsed VIA T2 clocks: manual-mode queue top-up and idle timeout, and
 * the wall-clock catch-up */
void audio_tick(u32 d)
{
	int c;
	if (!busy_now()) {                            /* no channel playing or queued: nothing owed */
		paula_busy_tick = 0;
		wall_acc = (wall_acc + d * 1862) & 0xffff;
		lag = 0;
		return;
	}
	for (c = 0; c < 4; c++) {
		struct pch *p = &pc[c];
		if (p->mode != P_MAN) continue;
		man_take(p, c);                               /* the mixer made room */
		if (p->mq_r == p->mq_w && (intreq & (0x80 << c)) && (p->idle_clk += d) > 15667) {
			p->mode = P_IDLE; p->starved = 0;    /* 20 ms without a word: idle */
		}
	}
	/* Wall clock in output samples (22254.5 / 783360 = 1862/65536 per VIA clock). Without the mixer
	 * (before audio.device starts) the channels advance silently with it; with the mixer they may lag
	 * at most 50 ms (1113 samples) and are then advanced silently to 20 ms (445) behind, so their
	 * interrupts keep the wall-clock rate when the sound chip stops taking samples (qemu's ASC stalls
	 * now and then). Idle channels owe nothing; the mixer runs ahead by up to the FIFO fill. */
	wall_acc += d * 1862;
	lag += (s32)(wall_acc >> 16); wall_acc &= 0xffff;
	paula_busy_tick = (u8)busy_now();
	if (!paula_busy_tick) lag = 0;
	else if (!paula_mixer) { if (lag > 0) paula_render(0, 0, lag); }
	else if (lag > 1113) paula_render(0, 0, lag - 445);
	if (lag < -8192) lag = -8192;
}

/* diagnostic table part (diag.h) */
#include "diag.h"
static const struct dx_ent dx_paula[] = {
	DX_F(D_P_POS, pc, pos, DG_PAULA), DX_F(D_P_END, pc, end, DG_PAULA), DX_F(D_P_PER, pc, per, DG_PAULA),
	DX_F(D_P_VOL, pc, vol, DG_PAULA), DX_F(D_P_MODE, pc, mode, DG_PAULA), DX_F(D_P_STARVED, pc, starved, DG_PAULA),
	DX_F(D_P_MQR, pc, mq_r, DG_PAULA), DX_F(D_P_MQW, pc, mq_w, DG_PAULA), DX_V(D_PAULA_MIXER, paula_mixer, DG_PAULA),
	DX_V(D_PAULA_LAG, lag, DG_PAULA), DX_V(D_AUD_IRQS, aud_irqs_c, DG_PAULA), DX_V(D_PAULA_UNDER, paula_under_c, DG_PAULA),
	DX_V(D_PAULA_LEVEL, paula_level, DG_PAULA),
};
const struct dx_part dx_part_paula = { dx_paula, DX_N(dx_paula) };
