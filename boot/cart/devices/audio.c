/* aosmac68k: native audio.device on the Macintosh sound chip (ASC/EASC, Quadra 800).
 *
 * Same API as the Kickstart audio.device (AmigaOS 3.1 autodocs audio.doc, devices/audio.h), but no
 * Paula underneath: the four channels are mixed in software (8-bit signed samples, rate =
 * 3546895 / period, PAL) into the two ASC FIFOs (A = left: channels 0 and 3, B = right: 1 and 2)
 * at 22254.5 Hz. Sample data may be anywhere in memory (no Chip RAM needed).
 * The mixer runs from the VIA tick (romdev.c dev_tick) and keeps FIFO A about half full. It also
 * renders Paula's own channels (cart/paula.c: programs that program AUDxLC/LEN/PER/VOL/DAT and DMACON
 * directly) into the same stream: per side the two audio.device channels plus the two Paula channels
 * (left 0 and 3, right 1 and 2), each at volume 64 half the 8-bit range as on the Amiga, the sum
 * clipped. While only Paula plays, the mixer runs as it does for audio.device.
 * ASC: qemu hw/audio/asc.c (registers at +$800: 1 MODE (1 = FIFO), 3 FIFOMODE ($80 = clear),
 * 4 FIFOIRQ status: bit 0 = FIFO A less than half full, cleared by reading; FIFO A +$000, B +$400).
 *
 * Real hardware (Quadra 800: Batman-derived EASC, "djMEMC" sound block), from Apple's ROM sources
 * (SuperMario OS/IoPrimitives/SndPrimitives.a DJMEMCInitSoundHW/FinishBatmanInit, OS/StartMgr/
 * USTNonCritTsts.a Batman FIFO test) and NetBSD sys/arch/mac68k/obio/ascaudio.c:
 *  - $804 is a live status register; on Batman derivatives bit 0 is not a channel A play flag (an
 *    empty FIFO pair reads $0E, not $0F), so playback is paced on bit 2 = FIFO B less than half full
 *    (NetBSD does the same). qemu sets both bits, which is why pacing on bit 0 only worked there.
 *  - The ROM leaves the chip set up: FIFO mode, sample-rate converter on (bmFifoControl $F08/$F28
 *    = $80), interrupts masked ($F09/$F29 = 1), pan scales, volume = PRAM volume << 5 at $806. A
 *    mode change needs Batman's "mode-change housekeeping" ($F08/$F28 0 then $80), so on Batman
 *    FIFO mode is left on and only the FIFO pointers are pulsed ($803 bit 7, other bits kept);
 *    $807 (clock) is not written.
 * Interrupt: in FIFO mode the chip interrupts at Mac level 5 (GLUE A/UX mapping, not through VIA2)
 * on FIFO half-empty/empty events. cart.S l5_handler acknowledges it (vecs.c l5_service) and leaves
 * the status bits in asc_irq_st; the mixer is still paced from the VIA tick. On a classic ASC, FIFO
 * mode is on only while something plays (plus 0.2 s). If the chip ever storms (asc_dead, vecs.c), the mixer keeps the timing without the chip, so
 * writes still complete.
 *
 * Simplifications: ADIOF_SYNCCYCLE is honoured for ADCMD_FINISH only (ADCMD_PERVOL applies at once);
 * CMD_STOP/CMD_START pause and resume instead of restarting the write. */
#include "devs.h"

struct ioa { struct ioreq r; s16 key; u8 *data; u32 length; u16 period, volume, cycles; struct msg wmsg; };
_Static_assert(sizeof(struct ioa) == 68, "struct IOAudio");

#define ADCMD_FREE      9
#define ADCMD_SETPREC   10
#define ADCMD_FINISH    11
#define ADCMD_PERVOL    12
#define ADCMD_LOCK      13
#define ADCMD_WAITCYCLE 14
#define ADCMD_ALLOCATE  32
#define ADIOF_PERVOL       0x10
#define ADIOF_SYNCCYCLE    0x20
#define ADIOF_NOWAIT       0x40
#define ADIOF_WRITEMESSAGE 0x80
#define ADIOERR_NOALLOCATION  (-10)
#define ADIOERR_ALLOCFAILED   (-11)
#define ADIOERR_CHANNELSTOLEN (-12)

#define ASC ((volatile u8 *)0x50F14000)
#define STEP_K ((u32)(3546895.0 * 65536.0 / 22254.5))    /* 16.16 input samples per output sample, times period */
#define CHUNK 48

struct chan {
	struct ioa *cur, *qh, *qt, *lockio, *waith;      /* playing write, queued writes, ADCMD_LOCK, ADCMD_WAITCYCLEs */
	u8 *ptr;
	u32 len, idx, frac, step;
	u16 vol, cycles;
	s16 key; s8 prec; u8 stopped;
};
static struct chan ch[4];
static struct ioa *allocq;               /* ADCMD_ALLOCATEs waiting for channels */
static s16 nextkey;
static u8 asc_up, asc_on, asc_bm;          /* asc_bm: Batman/EASC (version $Bx) */
static u32 since, silent_acc, pace_acc;
static s32 level_est;
static u8 rom_vol, rom_fifo, asc_vol;      /* $806, $803 as the Mac left them; $806 in use */
u8 maud_time_pace;                         /* sound test variant 4: feed by elapsed time, not by status */
#define B_HALF 0x04                        /* $804 bit 2: FIFO B less than half full */
static u16 tail;
extern volatile u8 asc_irq_st, asc_dead;      /* vecs.c: level-5 acknowledged status bits; chip given up */

static u8 asc_status(void)               /* FIFO interrupt status (reading acknowledges) + what the level-5 handler saw */
{
	u8 s = ASC[0x804];
	s |= asc_irq_st; asc_irq_st = 0;
	return s;
}
u32 maud_samples_c, maud_writes_c;

static void setpervol(struct chan *p, u16 per, u16 vol)
{
	p->step = STEP_K / (per ? per : 1);
	p->vol = vol > 64 ? 64 : vol;
}

static int load(struct chan *p, struct ioa *io)          /* returns: the write wants its ioa_WriteMsg */
{
	p->cur = io; p->ptr = io->data; p->len = io->length; p->idx = p->frac = 0; p->cycles = io->cycles;
	if (io->r.flags & ADIOF_PERVOL) setpervol(p, io->period, io->volume);
	maud_writes_c++;
	return io->r.flags & ADIOF_WRITEMESSAGE;
}
static struct ioa *pop(struct chan *p)
{
	struct ioa *io = p->qh;
	if (io && !(p->qh = NEXT(io))) p->qt = 0;
	return io;
}

/* ---- tick context ---- */
static void cycle_end(struct chan *p)
{
	struct ioa *io;
	p->idx -= p->len;
	if (p->idx >= p->len) p->idx = 0;
	while ((io = p->waith)) { p->waith = NEXT(io); dev_done(io); }
	if (p->cycles && --p->cycles == 0) {
		dev_done(p->cur);
		p->cur = 0;
		if ((io = pop(p)) && load(p, io)) dev_done(&io->wmsg);
	}
}

/* CPU cost of Paula's level: the VIA clocks spent rendering (and filtering) while a channel plays,
 * against the time those samples last (35.2 VIA clocks per sample: 783360 / 22254.5), logged in per
 * mille of the CPU after each stretch of at least 2 s of playing (docs/bootmenu.md "Paula levels").
 * busy, not clk, marks the stretch: a chunk rendered within one VIA tick (1.277 us) measures 0 clocks
 * and still counts its samples */
static u32 dith = 1, pc_clk, pc_smp;
u32 paula_cost_pm;                       /* the last stretch's cost, per mille */
static void paula_cost(int busy, u32 clk, int n)
{
	static const char *const nm[4] = { "Disabled", "Minimum", "Standard", "Maximum" };
	if (busy) { pc_clk += clk; pc_smp += (u32)n; return; }
	if (pc_smp >= 44509) {
		paula_cost_pm = (u32)(((unsigned long long)pc_clk * 5000) / ((unsigned long long)pc_smp * 176));
		puts_("[paula] level "); puts_(nm[paula_level & 3]); puts_(": "); dec_(paula_cost_pm);
		puts_(" per mille of the CPU over "); dec_(pc_smp); puts_(" samples\n");
	}
	pc_clk = pc_smp = 0;
}

static void mix(int n)           /* n <= CHUNK stereo samples into the FIFOs */
{
	static s16 acc[2][CHUNK];
	int c, i;
	for (i = 0; i < n; i++) acc[0][i] = acc[1][i] = 0;
	for (c = 0; c < 4; c++) {
		struct chan *p = &ch[c];
		s16 *a = acc[c == 1 || c == 2];
		if (p->stopped) continue;
		for (i = 0; i < n && p->cur; i++) {
			u32 f = p->frac + (p->step & 0xffff);
			a[i] += (s16)((s8)p->ptr[p->idx] * (s16)p->vol);
			p->idx += (p->step >> 16) + (f >> 16);
			p->frac = f & 0xffff;
			if (p->idx >= p->len) cycle_end(p);
		}
	}
	{
		/* Paula at its level (paula.c), with the VIA clocks it takes while a channel plays */
		u16 t0 = vecs_t2(), t1;
		if (!paula_level)
			paula_render(0, 0, n);
		else if (paula_level < 3)
			paula_render(acc[0], acc[1], n);
		else {
			static s16 pacc[2][CHUNK];
			for (i = 0; i < n; i++) pacc[0][i] = pacc[1][i] = 0;
			paula_render(pacc[0], pacc[1], n);
			paula_filter(pacc[0], pacc[1], n);
			for (i = 0; i < n; i++) { acc[0][i] += pacc[0][i]; acc[1][i] += pacc[1][i]; }
		}
		t1 = vecs_t2();
		paula_cost(paula_busy(), (u16)(t0 - t1), n);
	}
	if (!asc_dead)
		for (i = 0; i < n; i++) {
			s16 a, b;
			if (paula_level >= 2) {        /* triangular dither of one 8-bit LSB (128 here): two 7-bit randoms */
				dith = dith * 1664525 + 1013904223;
				acc[0][i] += (s16)(((dith >> 25) & 127) + ((dith >> 18) & 127)) - 127;
				acc[1][i] += (s16)(((dith >> 11) & 127) + ((dith >> 4) & 127)) - 127;
			}
			a = (s16)(acc[0][i] >> 7); b = (s16)(acc[1][i] >> 7);
			if (a > 127) a = 127; else if (a < -128) a = -128;
			if (b > 127) b = 127; else if (b < -128) b = -128;
			ASC[0x000] = (u8)(a + 128);
			ASC[0x400] = (u8)(b + 128);
		}
	maud_samples_c += (u32)n;
}

/* Batman "mode-change housekeeping" (SndPrimitives.a FinishBatmanInit): SRC off and on again for
 * both channels with the rate the ROM programmed */
static void bm_housekeeping(void)
{
	ASC[0xF08] = 0; ASC[0xF28] = 0;
	ASC[0xF08] = 0x80; ASC[0xF28] = 0x80;
}

void macaudio_tick(u32 d)
{
	int act;
	if (!asc_up) return;
	act = paula_busy_tick ||                  /* paula.c audio_tick, earlier in the same tick */
	      (ch[0].cur && !ch[0].stopped) || (ch[1].cur && !ch[1].stopped) ||
	      (ch[2].cur && !ch[2].stopped) || (ch[3].cur && !ch[3].stopped);
	if (act) tail = 800;                     /* then ~0.2 s of silence, and the chip is switched off again */
	else if (!tail) return;
	else if (!--tail) {                      /* Batman: FIFO mode stays on (ROM state), the FIFO runs empty */
		if (!asc_bm) ASC[0x801] = 0;
		(void)asc_status(); asc_on = 0; return;
	}
	if (asc_dead) {                          /* no chip: 22254.5 Hz from the VIA clock (783360 Hz), 1862/65536 */
		silent_acc += d * 1862;
		while (silent_acc >= (CHUNK << 16)) { mix(CHUNK); silent_acc -= CHUNK << 16; }
		return;
	}
	if (!asc_on) {
		if (ASC[0x801] != 1) {           /* classic ASC; Batman only if something changed the mode */
			ASC[0x801] = 1;          /* FIFO mode */
			if (asc_bm) bm_housekeeping();
		}
		{ u8 v = ASC[0x803]; ASC[0x803] = (u8)(v | 0x80); ASC[0x803] = (u8)(v & 0x7F); }   /* reset FIFO pointers */
		asc_on = 1; since = 15000; level_est = 0; pace_acc = 0;
	}
	if (maud_time_pace) {                    /* 783360 / 22254.5454 = 35.2 = 176/5 VIA clocks per sample */
		u32 n;
		pace_acc += d * 5; n = pace_acc / 176; pace_acc -= n * 176;
		level_est -= (s32)n; if (level_est < 0) level_est = 0;
		n = level_est < 768 ? (u32)(768 - level_est) : 0;
		if (n > 128) n = 128;
		level_est += (s32)n;
		while (n) { u32 k = n > CHUNK ? CHUNK : n; mix((int)k); n -= k; }
		return;
	}
	since += d;
	if (!(asc_status() & B_HALF)) {          /* not "below half": full enough, or no news since the last read */
		if (since < 15000) return;       /* 19 ms without news (qemu): one sample refreshes the status */
		since = 0;
		mix(1);
		if (!(asc_status() & B_HALF)) return;
		mix(CHUNK - 1);
		return;
	}
	since = 0;
	mix(CHUNK);
}

/* ---- task context (inside dev_enter/dev_leave) ---- */
static void start_next(struct chan *p)
{
	struct ioa *io;
	while (!p->cur && !p->stopped && (io = pop(p))) {
		if (load(p, io)) dev_reply(&io->wmsg);
		since = 15000;
	}
}
static void abort_io(struct ioa *io, s8 err) { io->r.error = err; dev_reply(io); }

static void flush_chan(struct chan *p)
{
	struct ioa *io, *nx;
	if ((io = p->cur)) { p->cur = 0; abort_io(io, IOERR_ABORTED); }
	for (io = p->qh; io; io = nx) { nx = NEXT(io); abort_io(io, IOERR_ABORTED); }
	p->qh = p->qt = 0;
	for (io = p->waith; io; io = nx) { nx = NEXT(io); abort_io(io, IOERR_ABORTED); }
	p->waith = 0;
}
static void unlock(struct ioa *io, s8 err)
{
	int k;
	if (!io) return;
	for (k = 0; k < 4; k++) if (ch[k].lockio == io) ch[k].lockio = 0;
	abort_io(io, err);
}
static void free_chan(struct chan *p, s8 lockerr)
{
	flush_chan(p);
	unlock(p->lockio, lockerr);
	p->key = 0; p->prec = 0; p->stopped = 0;
}

/* channel combinations ioa_Data[0..ioa_Length): the first one that is free, else the first one
 * whose channels all have a lower precedence (those are stolen) */
static int try_alloc(struct ioa *io)
{
	u32 i, n = io->length;
	s8 prec = io->r.m.n.pri;
	int c, pass;
	for (pass = 0; pass < 2; pass++)
		for (i = 0; i < n; i++) {
			u8 m = io->data[i] & 15;
			int ok = 1;
			for (c = 0; c < 4; c++)
				if (((m >> c) & 1) && ch[c].key && (!pass || ch[c].prec >= prec)) ok = 0;
			if (!ok) continue;
			if (!io->key) { if (++nextkey == 0) nextkey = 1; io->key = nextkey; }
			for (c = 0; c < 4; c++)
				if ((m >> c) & 1) {
					if (ch[c].key) free_chan(&ch[c], ADIOERR_CHANNELSTOLEN);
					ch[c].key = io->key; ch[c].prec = prec;
				}
			io->r.unit = m;
			return 1;
		}
	if (!n) { io->r.unit = 0; return 1; }
	return 0;
}
static void retry_allocs(void)
{
	void **pp = (void **)&allocq;
	struct ioa *io;
	while ((io = *pp)) {
		if (try_alloc(io)) { *pp = NEXT(io); dev_reply(io); }
		else pp = (void **)io;
	}
}
static int key_ok(struct ioa *io, int c) { return ch[c].key && ch[c].key == io->key; }

u32 macaudio_open(u32 base, struct ioa *io, u32 unit, u32 flags)
{
	(void)unit; (void)flags;
	io->r.error = 0;
	dev_enter();
	if (io->length && !try_alloc(io)) {
		io->r.unit = 0; io->r.device = 0xFFFFFFFF; io->r.error = ADIOERR_ALLOCFAILED;
	} else {
		if (!io->length) io->r.unit = 0;
		(*(u16 *)(base + 32))++;                 /* lib_OpenCnt */
		io->r.m.n.type = 7;                      /* NT_REPLYMSG */
	}
	dev_leave();
	return (u32)(s32)io->r.error;
}

u32 macaudio_close(u32 base, struct ioa *io)
{
	int c;
	dev_enter();
	for (c = 0; c < 4; c++) if (((io->r.unit >> c) & 1) && key_ok(io, c)) free_chan(&ch[c], 0);
	retry_allocs();
	io->r.unit = 0; io->r.device = 0xFFFFFFFF;
	(*(u16 *)(base + 32))--;
	dev_leave();
	return 0;
}

void macaudio_begin(u32 base, struct ioa *io)
{
	u16 cmd = io->r.cmd;
	u32 u;
	int c, again = 0, locked = 0;
	struct chan *p;
	(void)base;
	io->r.error = 0;
	io->r.m.n.type = 5;                              /* NT_MESSAGE */
	dev_enter();
	u = io->r.unit & 15;
	if (cmd == ADCMD_ALLOCATE) {
		if (try_alloc(io)) dev_finish(&io->r);
		else if (io->r.flags & ADIOF_NOWAIT) { io->r.unit = 0; io->r.error = ADIOERR_ALLOCFAILED; dev_finish(&io->r); }
		else { io->r.flags &= ~IOF_QUICK; NEXT(io) = allocq; allocq = io; }
	} else if (cmd == CMD_WRITE || cmd == CMD_READ || cmd == ADCMD_WAITCYCLE) {     /* single channel */
		for (c = 0; c < 4 && !((u >> c) & 1); c++) ;
		p = &ch[c & 3];
		if (c == 4 || !key_ok(io, c)) { io->r.unit = 0; io->r.error = ADIOERR_NOALLOCATION; dev_finish(&io->r); }
		else if (cmd == CMD_READ) { io->data = (u8 *)p->cur; dev_finish(&io->r); }
		else if (cmd == ADCMD_WAITCYCLE) {
			if (p->cur) { io->r.flags &= ~IOF_QUICK; NEXT(io) = p->waith; p->waith = io; }
			else dev_finish(&io->r);
		} else if (!io->length || !io->data) dev_finish(&io->r);
		else {
			io->r.flags &= ~IOF_QUICK;
			NEXT(io) = 0;
			if (p->qt) NEXT(p->qt) = io; else p->qh = io;
			p->qt = io;
			start_next(p);
		}
	} else {
		for (c = 0; c < 4; c++) {
			if (!((u >> c) & 1)) continue;
			if (!key_ok(io, c)) { io->r.unit &= ~(1u << c); io->r.error = ADIOERR_NOALLOCATION; continue; }
			p = &ch[c];
			switch (cmd) {
			case CMD_RESET: flush_chan(p); p->stopped = 0; break;
			case CMD_FLUSH: flush_chan(p); break;
			case CMD_STOP:  p->stopped = 1; break;
			case CMD_START: p->stopped = 0; start_next(p); break;
			case CMD_UPDATE: case CMD_CLEAR: break;
			case ADCMD_FREE: free_chan(p, 0); again = 1; break;
			case ADCMD_SETPREC: p->prec = io->r.m.n.pri; again = 1; break;
			case ADCMD_PERVOL: setpervol(p, io->period, io->volume); break;
			case ADCMD_FINISH:
				if (!p->cur) break;
				if (io->r.flags & ADIOF_SYNCCYCLE) p->cycles = 1;
				else { struct ioa *x = p->cur; p->cur = 0; abort_io(x, IOERR_ABORTED); start_next(p); }
				break;
			case ADCMD_LOCK: p->lockio = io; locked = 1; break;
			default: io->r.error = IOERR_NOCMD;
			}
		}
		if (again) retry_allocs();
		if (locked) io->r.flags &= ~IOF_QUICK; else dev_finish(&io->r);
	}
	dev_leave();
}

u32 macaudio_abort(u32 base, struct ioa *io)
{
	int c, k, found;
	(void)base;
	dev_enter();
	found = dev_unlink((void **)&allocq, io);
	for (c = 0; c < 4 && !found; c++) {
		struct chan *p = &ch[c];
		if (p->cur == io) { p->cur = 0; found = 2; }
		else if (dev_unlink((void **)&p->qh, io)) {
			struct ioa *t;
			for (p->qt = 0, t = p->qh; t; t = NEXT(t)) p->qt = t;
			found = 1;
		} else if (dev_unlink((void **)&p->waith, io)) found = 1;
		else if (p->lockio == io) { for (k = 0; k < 4; k++) if (ch[k].lockio == io) ch[k].lockio = 0; found = 1; }
		if (found == 2) { abort_io(io, IOERR_ABORTED); start_next(p); found = 3; }
	}
	if (found == 1) abort_io(io, IOERR_ABORTED);
	dev_leave();
	return 0;
}

extern const u32 macaudio_vectors[];
extern const char aud_name[], aud_id[];
COLD u32 macaudio_init(void)
{
	u32 base;
	dev_core_init();
	{
		u8 ver = ASC[0x800];
		asc_bm = (ver & 0xF0) == 0xB0;
		rom_vol = ASC[0x806]; rom_fifo = ASC[0x803];
		puts_("[dev] sound chip as the Mac left it: version "); hex(ver, 2); puts_(" mode "); hex(ASC[0x801], 2);
		puts_(" ctl "); hex(ASC[0x802], 2); puts_(" fifo "); hex(rom_fifo, 2); puts_(" vol "); hex(rom_vol, 2);
		puts_(" clock "); hex(ASC[0x807], 2); puts_(" playrec "); hex(ASC[0x80A], 2);
		if (asc_bm) {
			puts_(" bm fifoctl "); hex(ASC[0xF08], 2); hex(ASC[0xF28], 2); puts_(" intctl "); hex(ASC[0xF09], 2); hex(ASC[0xF29], 2);
			puts_(" scale "); hex(ASC[0xF06], 2); hex(ASC[0xF07], 2); hex(ASC[0xF26], 2); hex(ASC[0xF27], 2);
		}
		puts_("\n");
	}
	/* volume: the Mac's (PRAM volume << 5, SndPrimitives.a ASCSetVol) when it has one, else $B4 (5 in
	 * both 3-bit fields, NetBSD ascaudio.c; also what the qemu bench needs, where the register is 0) */
	asc_vol = (rom_vol & 0xE0) ? rom_vol : 0xB4;
	ASC[0x806] = asc_vol;
	if (asc_bm) {                    /* keep the ROM's set-up (see above); interrupts masked as the ROM does */
		ASC[0xF09] = 1; ASC[0xF29] = 1;
		if (ASC[0x801] != 1) { ASC[0x801] = 1; bm_housekeeping(); }
	} else {
		ASC[0x801] = 0;          /* off while nothing plays (see the interrupt note above) */
		ASC[0x807] = 0;          /* 22254.5 Hz */
	}
	(void)ASC[0x804];
	/* A write without ADIOF_PERVOL plays at the channel's last period, as Paula keeps AUDxPER (exec
	 * DoIO() replaces io_Flags with IOF_QUICK, so DoIO writes never carry PERVOL). Before any PERVOL
	 * the period is 428, volume 0: never step 0, which would play the write forever. */
	{ int c; for (c = 0; c < 4; c++) setpervol(&ch[c], 428, 0); }
	asc_up = 1;
	paula_mixer = 1;                 /* Paula's channels are rendered by mix() from here on */
	base = dev_add(macaudio_vectors, aud_name, aud_id, 36);
	puts_("[dev] audio.device 40.1 native on the Mac sound chip, version reg "); hex(ASC[0x800], 2);
	puts_(", 4 channels mixed to FIFO A/B at 22254 Hz\n");
	return base;
}

/* Sound test (selftest.c, make DEVFLAGS=-DDEV_SNDTEST): one beep per set-up, so the one that sounds on
 * real hardware tells which register is missing. 1 = as built (Mac volume, $B4 if none); 2 = 1 + volume $B4 (5 in both 3-bit
 * fields, NetBSD's default); 3 = 2 + Batman housekeeping, FIFO "non-compressed" ($803 bit 1, NetBSD)
 * and test register $80F = 0; 4 = 2 + FIFO fed by elapsed time instead of the status register. */
void macaudio_variant(int v)
{
	dev_enter();
	maud_time_pace = v == 4;
	ASC[0x806] = v == 1 ? asc_vol : 0xB4;
	ASC[0x803] = v == 3 ? (u8)(rom_fifo | 0x02) : rom_fifo;
	if (v == 3) { if (asc_bm) bm_housekeeping(); ASC[0x80F] = 0; }
	dev_leave();
	puts_("[snd] set-up "); hex((u32)v, 1); puts_(": vol "); hex(ASC[0x806], 2); puts_(" fifo "); hex(ASC[0x803], 2);
	puts_(maud_time_pace ? " fed by time\n" : " fed by status bit 2\n");
}

/* diagnostic table part (cart/diag.h) */
#include "../diag.h"
static const struct dx_ent dx_audio[] = {
	DX_F(D_A_CUR, ch, cur, DG_AUDIO), DX_F(D_A_QH, ch, qh, DG_AUDIO), DX_F(D_A_PTR, ch, ptr, DG_AUDIO),
	DX_F(D_A_LEN, ch, len, DG_AUDIO), DX_F(D_A_IDX, ch, idx, DG_AUDIO), DX_F(D_A_STEP, ch, step, DG_AUDIO),
	DX_F(D_A_VOL, ch, vol, DG_AUDIO), DX_F(D_A_CYCLES, ch, cycles, DG_AUDIO), DX_F(D_A_KEY, ch, key, DG_AUDIO),
	DX_F(D_A_PREC, ch, prec, DG_AUDIO), DX_F(D_A_STOPPED, ch, stopped, DG_AUDIO),
	DX_V(D_A_ALLOCQ, allocq, DG_AUDIO), DX_V(D_A_NEXTKEY, nextkey, DG_AUDIO), DX_V(D_ASC_UP, asc_up, DG_AUDIO),
	DX_V(D_ASC_ON, asc_on, DG_AUDIO), DX_V(D_ASC_BM, asc_bm, DG_AUDIO), DX_V(D_ROM_VOL, rom_vol, DG_AUDIO),
	DX_V(D_ROM_FIFO, rom_fifo, DG_AUDIO), DX_V(D_ASC_VOL, asc_vol, DG_AUDIO), DX_V(D_TIME_PACE, maud_time_pace, DG_AUDIO),
	DX_V(D_SAMPLES, maud_samples_c, DG_AUDIO), DX_V(D_WRITES, maud_writes_c, DG_AUDIO), DX_V(D_LEVEL_EST, level_est, DG_AUDIO),
	DX_V(D_PACE_ACC, pace_acc, DG_AUDIO), DX_V(D_SINCE, since, DG_AUDIO),
	DX_P(D_FN_SNDVARIANT, macaudio_variant, DG_FUNC),
};
const struct dx_part dx_part_audio = { dx_audio, DX_N(dx_audio) };
