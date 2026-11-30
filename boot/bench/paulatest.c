/* paulatest: Paula audio test (cart/paula.c), for a WAV capture (qemu -audiodev wav) or by ear.
 * Bangs the audio registers directly, like a game or a tracker, and logs to the cartridge's serial
 * console (RTGINFO[8]). Segments, 0.5 s of silence between them (PAL: 3546895 colour clocks/s):
 *  A  DMA, channel 0 (left), volume 64: a one-shot "attack" buffer (1024 words, 64-sample sine cycle,
 *     period 200: 277.1 Hz for 115.5 ms), then the loop buffer written right after the start
 *     interrupt (32 words, two 32-sample sine cycles, period 200: 554.2 Hz), stopped after 1000 loop
 *     interrupts (polled in INTREQR): 115.5 + 1000 x 3.6088 = 3724 ms in all.
 *  B  DMA on channels 1, 2, 3 at once: right 436.4 Hz (ch 1, period 254, volume 64) + 346.4 Hz square
 *     (ch 2, 16 samples, period 640, volume 16); left 369.5 Hz (ch 3, period 300, volume 32);
 *     873 channel-1 interrupts = 2001 ms.
 *  C1 manual mode (AUDxDAT, DMA off), channel 2 (right), period 300: 8000 words of a 32-sample sine,
 *     369.5 Hz, 1353 ms; the CPU clears the request, then writes the word.
 *  C2 the same at period 200 (554.2 Hz, 902 ms); the CPU writes the word, then clears the request.
 *  D  audio.device and Paula together: audio.device channel 1 (right) CMD_WRITE 32-sample sine,
 *     period 400, 600 cycles = 277.1 Hz for 2165 ms, while Paula channel 0 (left) loops 554.2 Hz with
 *     its interrupt taken over (SetIntVector INTB_AUD0, INTENA on) and counted by the handler
 *     (32-word loop, 3.6088 ms: about 600 calls).
 *  E1 attach, volume: channel 0 modulates channel 1's volume (ADKCON USE0V1): 64 words 0..63, period
 *     3546 (one word per 2 periods = 2 ms: a 128 ms saw envelope) on channel 1's 436.4 Hz (right),
 *     436 channel-1 interrupts = 999 ms.
 *  E2 attach, period: channel 2 modulates channel 3's period (USE2P3): words 254, 508 at period 65535
 *     (37 ms each) on channel 3's 32-sample sine (left): 436.4 / 218.2 Hz alternating, 1000 ms.
 * "paulatest dev" runs only the audio.device write of D, 1800 cycles (6.5 s), without Paula and with
 * allocation precedence 127: for running beside a player that has allocated the channels.
 * Built by "make paulatest" (bench/), position independent, one hunk, no relocations. */
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef signed char s8;

#define RTGINFO ((volatile u32 *)0x00F7F100)
#define REG(o)  (*(volatile u16 *)(0x00DFF000 + (o)))
#define REGL(o) (*(volatile u32 *)(0x00DFF000 + (o)))

/* library call through an assembler stub (an a6 register variable in C miscompiles here: a6 is the
 * frame pointer register, and addresses of locals came out relative to it) */
u32 lvo(void *base, int off, u32 d0, u32 d1, u32 a0, u32 a1);
__asm__(".text\n\t.even\nlvo:\n\tmovem.l %d2/%a6,-(%sp)\n\tmove.l 12(%sp),%a6\n\tmove.l 16(%sp),%d2\n"
	"\tmove.l 20(%sp),%d0\n\tmove.l 24(%sp),%d1\n\tmove.l 28(%sp),%a0\n\tmove.l 32(%sp),%a1\n"
	"\tjsr 0(%a6,%d2.l)\n\tmovem.l (%sp)+,%d2/%a6\n\trts\n");
#define call(b, o, d0, d1, a0, a1) lvo((void *)(b), (o), (u32)(d0), (u32)(d1), (u32)(a0), (u32)(a1))
static void say(const char *s) { if (RTGINFO[8]) ((void (*)(const char *))RTGINFO[8])(s); }
static void hx(u32 v, int n) { if (RTGINFO[9]) ((void (*)(u32, int))RTGINFO[9])(v, n); }

static const s8 sin64[64] = { 0, 12, 25, 37, 49, 60, 71, 81, 90, 98, 106, 112, 117, 122, 125, 126, 127, 126, 125, 122, 117, 112, 106, 98, 90, 81, 71, 60, 49, 37, 25, 12, 0, -12, -25, -37, -49, -60, -71, -81, -90, -98, -106, -112, -117, -122, -125, -126, -127, -126, -125, -122, -117, -112, -106, -98, -90, -81, -71, -60, -49, -37, -25, -12 };
static volatile u32 h_count;
static void aud0_handler(void) { REG(0x09C) = 0x0080; h_count++; }    /* exec level-4 dispatch */

static int fails;
static int wait_irq(u16 bit)            /* poll INTREQR, then clear the request */
{
	u32 n = 0;
	while (!(REG(0x01E) & bit)) if (++n > 40000000) { say("[pt] timeout waiting for INTREQR "); hx(bit, 4); say("\n"); fails++; return 0; }
	REG(0x09C) = bit;
	return 1;
}
static void chan(int c, const void *lc, u16 len, u16 per, u16 vol)
{
	REGL(0x0A0 + c * 16) = (u32)lc; REG(0x0A4 + c * 16) = len; REG(0x0A6 + c * 16) = per; REG(0x0A8 + c * 16) = vol;
}

/* D: audio.device CMD_WRITE on channel 1 (right), 32-sample sine, period 400 (277.1 Hz), with Paula
 * channel 0 (left, 554.2 Hz) and its interrupt taken over (SetIntVector INTB_AUD0) when paula is set */
static void dev_test(void *exec, u8 *mem, u8 *s32, u8 *s2, int paula, u32 cycles)
{
	u32 i, port = call(exec, -666, 0, 0, 0, 0);                   /* CreateMsgPort */
	u8 *io = mem + 2048 + 512, chans[1] = { 2 };
	struct { u32 succ, pred; u8 type; s8 pri; const char *name; u32 data; void (*code)(void); } __attribute__((packed)) is;
	u32 old = 0, err;
	say(paula ? "[pt] D audio.device ch1 + paula ch0 with SetIntVector(AUD0)\n" : "[pt] D audio.device ch1 alone\n");
	for (i = 0; i < 68; i++) io[i] = 0;
	*(u32 *)(io + 14) = port; *(u16 *)(io + 18) = 68;
	if (!paula) io[9] = 127;                                  /* ln_Pri: allocation precedence over a player */
	*(u32 *)(io + 34) = (u32)chans; *(u32 *)(io + 38) = 1;
	err = call(exec, -444, 0, 0, (u32)"audio.device", (u32)io);   /* OpenDevice, allocates channel 1 */
	if (err || !port) { say("[pt] D OpenDevice failed "); hx(err, 2); say("\n"); fails++; }
	else if (*(u32 *)(io + 24) != 2) { say("[pt] D allocated channel mask "); hx(*(u32 *)(io + 24), 8); say(", not 2\n"); fails++; }
	else {
		is.succ = is.pred = 0; is.type = 2; is.pri = 0; is.name = "paulatest"; is.data = 0; is.code = aud0_handler;
		h_count = 0;
		if (paula) {
			old = call(exec, -162, 7, 0, 0, (u32)&is);        /* SetIntVector(INTB_AUD0) */
			REG(0x09C) = 0x0080; REG(0x09A) = 0x8080;
		}
		*(u16 *)(io + 28) = 3; io[30] = 0x10;                     /* CMD_WRITE, ADIOF_PERVOL */
		*(u32 *)(io + 34) = (u32)s32; *(u32 *)(io + 38) = 32;
		*(u16 *)(io + 42) = 400; *(u16 *)(io + 44) = 64; *(u16 *)(io + 46) = (u16)cycles;
		io[30] = 0x10;                                            /* (SendIO would clear io_Flags) */
		call(*(void **)(io + 20), -30, 0, 0, 0, (u32)io);         /* BeginIO, ADIOF_PERVOL kept */
		if (paula) { chan(0, s2, 32, 200, 64); REG(0x096) = 0x8201; }
		call(exec, -474, 0, 0, 0, (u32)io);                       /* WaitIO */
		if (paula) { REG(0x096) = 0x0001; REG(0x09A) = 0x0080; call(exec, -162, 7, 0, 0, old); }
		say("[pt] D done, write error "); hx(io[31], 2); say(", AUD0 handler calls "); hx(h_count, 8); say("\n");
		call(exec, -450, 0, 0, 0, (u32)io);                       /* CloseDevice */
	}
	if (port) call(exec, -672, 0, 0, port, 0);
}

__attribute__((section(".text.entry"))) int _start(void)
{
	void *exec = *(void **)4, *dos;
	u8 *mem, *atk, *s32, *sq16, *ramp, *pers, *s2;
	u32 i, k;
	dos = (void *)call(exec, -552, 36, 0, 0, (u32)"dos.library");
	mem = (u8 *)call(exec, -198, 4096, 0x10002, 0, 0);                  /* AllocMem CHIP|CLEAR */
	if (!dos || !mem) { say("[pt] no dos or chip memory\n"); return 20; }
	atk = mem; s32 = mem + 2048; sq16 = mem + 2048 + 32; ramp = mem + 2048 + 64; pers = mem + 2048 + 192; s2 = mem + 2048 + 200;
	for (i = 0; i < 2048; i++) atk[i] = (u8)sin64[i & 63];
	for (i = 0; i < 32; i++) s32[i] = s2[i] = s2[i + 32] = (u8)sin64[i * 2];
	for (i = 0; i < 16; i++) sq16[i] = i < 8 ? 100 : (u8)-100;
	for (i = 0; i < 64; i++) { ramp[i * 2] = 0; ramp[i * 2 + 1] = (u8)i; }
	pers[0] = 0; pers[1] = 254; pers[2] = 508 >> 8; pers[3] = 508 & 255;
	for (i = 0; i < 32; i++) s32[i] = s2[i] = s2[i + 32] = (u8)sin64[i * 2];
	{
		const char *a = (const char *)call(dos, -534, 0, 0, 0, 0);          /* GetArgStr */
		if (a && (a[0] == 'd' || a[0] == 'D')) {                          /* "paulatest dev": audio.device alone, 6.5 s */
			dev_test(exec, mem, s32, s2, 0, 1800);
			call(exec, -210, 0, 4096, 0, (u32)mem);
			call(exec, -414, 0, 0, 0, (u32)dos);
			return 0;
		}
	}
	REG(0x096) = 0x000F; REG(0x09A) = 0x0780; REG(0x09C) = 0x0780; REG(0x09E) = 0x00FF;
	say("[pt] paulatest start\n");
	call(dos, -198, 0, 50, 0, 0);

	say("[pt] A dma ch0 attack+loop\n");
	chan(0, atk, 1024, 200, 64);
	REG(0x096) = 0x8201;
	wait_irq(0x80);
	REGL(0x0A0) = (u32)s2; REG(0x0A4) = 32;
	for (k = 0; k < 1001 && wait_irq(0x80); k++) ;
	REG(0x096) = 0x0001;
	say("[pt] A done\n");
	call(dos, -198, 0, 25, 0, 0);

	say("[pt] B dma ch1+ch2+ch3\n");
	chan(1, s32, 16, 254, 64); chan(2, sq16, 8, 640, 16); chan(3, s32, 16, 300, 32);
	REG(0x09C) = 0x0780;
	REG(0x096) = 0x820E;
	for (k = 0; k < 874 && wait_irq(0x100); k++) ;                  /* start + 873 */
	REG(0x096) = 0x000E;
	say("[pt] B done\n");
	call(dos, -198, 0, 25, 0, 0);

	say("[pt] C1 manual ch2 per 300\n");
	REG(0x0C6) = 300; REG(0x0C8) = 64; REG(0x09C) = 0x0200;
	for (k = 0; k < 8000; k++) {
		u16 w = (u16)(s32[(k * 2) & 31] << 8 | s32[(k * 2 + 1) & 31]);
		if (k) { if (!wait_irq(0x200)) break; }
		REG(0x0CA) = w;
	}
	wait_irq(0x200);
	say("[pt] C1 done\n");
	call(dos, -198, 0, 25, 0, 0);

	say("[pt] C2 manual ch2 per 200, write then clear\n");
	REG(0x0C6) = 200; REG(0x09C) = 0x0200;
	REG(0x0CA) = (u16)(s32[0] << 8 | s32[1]);
	for (k = 1; k < 8000; k++) {
		u32 n = 0;
		while (!(REG(0x01E) & 0x200)) if (++n > 40000000) break;
		if (n > 40000000) { say("[pt] C2 timeout\n"); fails++; break; }
		REG(0x0CA) = (u16)(s32[(k * 2) & 31] << 8 | s32[(k * 2 + 1) & 31]);
		REG(0x09C) = 0x0200;
	}
	wait_irq(0x200);
	say("[pt] C2 done\n");
	call(dos, -198, 0, 25, 0, 0);

	dev_test(exec, mem, s32, s2, 1, 600);
	call(dos, -198, 0, 25, 0, 0);

	say("[pt] E1 ch0 modulates ch1 volume\n");
	REG(0x09E) = 0x8001;
	chan(0, ramp, 64, 3546, 0); chan(1, s32, 16, 254, 0);
	REG(0x09C) = 0x0180;
	REG(0x096) = 0x8203;
	for (k = 0; k < 437 && wait_irq(0x100); k++) ;
	REG(0x096) = 0x0003; REG(0x09E) = 0x0001;
	say("[pt] E1 done\n");
	call(dos, -198, 0, 25, 0, 0);

	say("[pt] E2 ch2 modulates ch3 period\n");
	REG(0x09E) = 0x8040;
	chan(2, pers, 2, 65535, 0); chan(3, s32, 16, 254, 64);
	REG(0x096) = 0x820C;
	call(dos, -198, 0, 50, 0, 0);
	REG(0x096) = 0x000C; REG(0x09E) = 0x0040;
	say("[pt] E2 done\n");

	say(fails ? "[pt] paulatest end, with failures\n" : "[pt] paulatest end\n");
	call(exec, -210, 0, 4096, 0, (u32)mem);                               /* FreeMem(a1, d0) */
	call(exec, -414, 0, 0, 0, (u32)dos);
	return 0;
}
