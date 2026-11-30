/* aos31mac68k: boot-time self test of the cartridge devices; built only with
 * make DEVFLAGS=-DDEV_SELFTEST (RomTag "devices.selftest", priority -55, in romtags.S).
 * Plays 0.5 s of 440 Hz on channel 0 (left) and 880 Hz on channel 1 (right) through audio.device,
 * writes a line through serial.device, and reports what the dummies answer. */
#ifdef DEV_SELFTEST
#include "devs.h"

struct ioa { struct ioreq r; s16 key; u8 *data; u32 length; u16 period, volume, cycles; struct msg wmsg; };
extern u32 maud_samples_c, maud_writes_c, mser_tx_c;

static const s8 sine[32] = { 0, 20, 38, 56, 71, 83, 92, 98, 100, 98, 92, 83, 71, 56, 38, 20,
                             0, -20, -38, -56, -71, -83, -92, -98, -100, -98, -92, -83, -71, -56, -38, -20 };
static u8 map[] = { 3 };                         /* channels 0 + 1 */
static struct ioa a0, a1;
static struct { struct iostd s; u8 ext[34]; } ser, par;

static void res(const char *s, u32 v) { puts_(s); hex(v, 8); }

u32 dev_selftest(void)
{
	u32 port = ex(-666, 0, 0, 0, 0), r[6] = { 0, 0, 0, 0, 0, 0 }, e;          /* CreateMsgPort */
	if (!port) return 0;
	a0.r.m.port = port; a0.r.m.len = sizeof a0; a0.data = map; a0.length = sizeof map;
	e = ex(-444, 0, 0, (u32)"audio.device", (u32)&a0);                        /* OpenDevice */
	res("[dev] selftest: audio open ", e); res(" unit ", a0.r.unit); res(" key ", (u32)a0.key); puts_("\n");
	if (!e) {
		{ u32 i; for (i = 0; i < sizeof a0; i++) ((volatile u8 *)&a1)[i] = ((u8 *)&a0)[i]; }
		a0.r.unit = 1; a1.r.unit = 2;
		a0.r.cmd = a1.r.cmd = CMD_WRITE; a0.r.flags = a1.r.flags = 0x10;      /* ADIOF_PERVOL */
		a0.data = a1.data = (u8 *)sine; a0.length = a1.length = 32;
		a0.volume = a1.volume = 64;
		a0.period = 252; a0.cycles = 220;                                    /* 14075 Hz / 32 = 440 Hz, 0.5 s */
		a1.period = 126; a1.cycles = 440;                                    /* 880 Hz, 0.5 s */
		r[3] = (u32)&a0; lvo_call(a0.r.device, -30, r);                      /* BeginIO */
		r[3] = (u32)&a1; lvo_call(a1.r.device, -30, r);
		ex(-474, 0, 0, 0, (u32)&a0); ex(-474, 0, 0, 0, (u32)&a1);            /* WaitIO */
		res("[dev] selftest: audio writes done, errors ", (u32)(u8)a0.r.error << 8 | (u8)a1.r.error);
		res(" samples mixed ", maud_samples_c); res(" writes ", maud_writes_c); puts_("\n");
		a0.r.unit = 3;
		ex(-450, 0, 0, 0, (u32)&a0);                                         /* CloseDevice */
	}
	ser.s.r.m.port = port; ser.s.r.m.len = sizeof ser;
	e = ex(-444, 0, 0, (u32)"serial.device", (u32)&ser);
	if (!e) {
		ser.s.r.cmd = CMD_WRITE; ser.s.data = (u8 *)"\r\n<serial.device CMD_WRITE on the modem port>\r\n"; ser.s.length = 0xFFFFFFFF;
		ex(-456, 0, 0, 0, (u32)&ser);                                        /* DoIO */
		res("[dev] selftest: serial write error ", (u32)(u8)ser.s.r.error); res(" actual ", ser.s.actual); res(" tx ", mser_tx_c); puts_("\n");
		ex(-450, 0, 0, 0, (u32)&ser);
	} else { res("[dev] selftest: serial open ", e); puts_("\n"); }
	par.s.r.m.port = port; par.s.r.m.len = sizeof par;
	res("[dev] selftest: parallel open ", ex(-444, 0, 0, (u32)"parallel.device", (u32)&par));
	res(" card.resource ", ex(-498, 0, 0, 0, (u32)"card.resource"));           /* OpenResource */
	par.s.r.error = 0;
	res(" carddisk open ", ex(-444, 0, 0, (u32)"carddisk.device", (u32)&par)); puts_("\n");
	ex(-672, 0, 0, port, 0);                                                 /* DeleteMsgPort */
	return 0;
}
#endif

/* Sound test (make DEVFLAGS=-DDEV_SNDTEST, RomTag "devices.sndtest", priority -55): four beeps through
 * audio.device (channels 0 and 1 = FIFO A and B, the same tone), one per sound chip set-up
 * (audio.c macaudio_variant): 440 Hz = 1 as built, 554 Hz = 2 volume $B4, 659 Hz = 3 Batman
 * housekeeping + non-compressed FIFO, 880 Hz = 4 fed by time. 0.6 s tone, 0.4 s silence each. */
#ifdef DEV_SNDTEST
#ifndef DEV_SELFTEST
#include "devs.h"
struct ioa { struct ioreq r; s16 key; u8 *data; u32 length; u16 period, volume, cycles; struct msg wmsg; };
extern u32 maud_samples_c, maud_writes_c;
static const s8 sine[32] = { 0, 20, 38, 56, 71, 83, 92, 98, 100, 98, 92, 83, 71, 56, 38, 20,
                             0, -20, -38, -56, -71, -83, -92, -98, -100, -98, -92, -83, -71, -56, -38, -20 };
#endif
void macaudio_variant(int v);
static const s8 quiet[32];
static u8 smap[] = { 3 };                        /* channels 0 + 1 */
static struct ioa s0, s1;

static void play2(const s8 *wave, u16 period, u16 cycles)
{
	u32 r[6] = { 0, 0, 0, 0, 0, 0 };
	s0.r.cmd = s1.r.cmd = CMD_WRITE; s0.r.flags = s1.r.flags = 0x11;      /* IOF_QUICK | ADIOF_PERVOL */
	s0.r.unit = 1; s1.r.unit = 2;
	s0.data = s1.data = (u8 *)wave; s0.length = s1.length = 32;
	s0.period = s1.period = period; s0.volume = s1.volume = 64; s0.cycles = s1.cycles = cycles;
	r[3] = (u32)&s0; lvo_call(s0.r.device, -30, r);                        /* BeginIO */
	r[3] = (u32)&s1; lvo_call(s1.r.device, -30, r);
	ex(-474, 0, 0, 0, (u32)&s0); ex(-474, 0, 0, 0, (u32)&s1);            /* WaitIO */
}

u32 dev_sndtest(void)
{
	static const u16 hz[4] = { 440, 554, 659, 880 };
	u32 port = ex(-666, 0, 0, 0, 0), e, i, w0;                             /* CreateMsgPort */
	if (!port) return 0;
	s0.r.m.port = port; s0.r.m.len = sizeof s0; s0.data = smap; s0.length = sizeof smap;
	e = ex(-444, 0, 0, (u32)"audio.device", (u32)&s0);                     /* OpenDevice + allocate */
	puts_("[snd] sound test: audio.device open "); hex(e, 8); puts_(" key "); hex((u32)(u16)s0.key, 4); puts_("\n");
	if (e) { ex(-672, 0, 0, port, 0); return 0; }
	{ u32 k; for (k = 0; k < sizeof s0; k++) ((u8 *)&s1)[k] = ((u8 *)&s0)[k]; }
	for (i = 0; i < 4; i++) {
		macaudio_variant((int)i + 1);
		puts_("[snd] beep "); hex(i + 1, 1); puts_(" = "); hex(hz[i], 3); puts_(" (hex) Hz\n");
		w0 = maud_samples_c;
		play2(sine, (u16)(3546895u / (32u * hz[i])), (u16)(hz[i] * 6 / 10));   /* 0.6 s */
		play2(quiet, 252, 176);                                                 /* 0.4 s */
		puts_("[snd] beep "); hex(i + 1, 1); puts_(" done, errors "); hex((u32)(u8)s0.r.error << 8 | (u8)s1.r.error, 4);
		puts_(" samples mixed "); hex(maud_samples_c - w0, 6); puts_("\n");
	}
	macaudio_variant(1);
	s0.r.unit = 3;
	ex(-450, 0, 0, 0, (u32)&s0);                                             /* CloseDevice */
	ex(-672, 0, 0, port, 0);                                                 /* DeleteMsgPort */
	return 0;
}
#endif
