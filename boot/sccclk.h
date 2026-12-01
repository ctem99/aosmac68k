/* External clock on the TRxC pin of an SCC channel. On the Mac serial ports HSKi (pin 2) is wired to
 * the channel's CTS and TRxC inputs (Guide to the Macintosh Family Hardware, "Serial I/O Ports";
 * SuperMario Internal/C/SerialHALEqu.h extHskI); Mac MIDI interfaces drive their clock there: 1 MHz on
 * most (x32 = 31250 baud), 0.5 MHz (x16) or 2 MHz (x64) on some. Shared by stage 2 (stage2.c, at every
 * Mac startup, for the capability table), serial.device (cart/devices/serial.c, at an open in MIDI
 * mode with the MIDI Clock setting Automatic) and the hardware probe. Plain C, static functions only.
 *
 * sccclk_measure(ctl, dat, &toggles): the clock in kHz, 0 = none or not measurable. The caller masks
 * interrupts, the channel is idle, and the caller sets the channel up again afterwards (the function
 * leaves it asynchronous x16, receiver and transmitter off, baud rate generator off; with no clock
 * seen in step 1 it changes WR15 only).
 *  1. presence: RR0 bit 5 (CTS, transparent while WR15 bit 5 is 0) sampled SCCCLK_SAMPLES times with
 *     uneven spacing, so a clock in step with the sampling cannot hide; fewer than SCCCLK_TOGGLES
 *     changes = no clock (a handshake line changes a few times at most), and nothing is sent.
 *  2. rate: the transmitter in monosync mode with the x1 clock, 8-bit characters of all ones and the
 *     sync characters all ones, so TxD stays at mark and an attached interface sees an idle line.
 *     SCCCLK_BYTES characters are sent with the transmit clock from the TRxC pin, then as many with
 *     the clock from the baud rate generator at a known rate (RTxC 3.6864 MHz / (2 x (TC + 2)), TC 0:
 *     921.6 kHz). Each run counts the RR0 polls while the Tx buffer is full; the poll costs the same
 *     in both runs, so the ratio of the counts is the ratio of the clocks. Without a clock on TRxC
 *     nothing is shifted and the first wait ends at SCCCLK_LIMIT polls (0). A reference run of fewer
 *     than 2 polls a character, or a TRxC run of less than 1, cannot tell the rate (0): the CPU is too
 *     slow for it, or the SCC is an emulation whose Tx buffer is empty at once (qemu hw/char/escc.c).
 * Zilog Z85C30 Product Specification: WR4 (clock mode, sync modes, monosync), WR5 (Tx enable, 8 bits),
 * WR6/WR7 (sync characters), WR10 (8-bit sync, NRZ), WR11 (receive and transmit clock sources), WR12
 * to WR14 (baud rate generator), RR0 bit 2 (Tx buffer empty). */
#ifndef SCCCLK_H
#define SCCCLK_H
#define SCCCLK_SAMPLES 4000
#define SCCCLK_TOGGLES 100
#define SCCCLK_BYTES   64
#define SCCCLK_LIMIT   20000
#define SCCCLK_REF_10K 9216u          /* the reference clock, 921.6 kHz, in units of 100 Hz */

static void sccclk_w(volatile unsigned char *c, unsigned char r, unsigned char v) { *c = r; *c = v; }

/* polls while the Tx buffer is full over SCCCLK_BYTES characters (the first two fill the transmitter
 * and are not counted); 0xFFFFFFFF = a character not taken within SCCCLK_LIMIT polls */
static unsigned int sccclk_run(volatile unsigned char *c, volatile unsigned char *d, unsigned char wr11)
{
	unsigned int polls = 0, i, n;
	sccclk_w(c, 5, 0x60);                            /* transmitter off, 8 bits */
	sccclk_w(c, 11, wr11);
	sccclk_w(c, 5, 0x68);                            /* transmitter on */
	for (i = 0; i < SCCCLK_BYTES + 2; i++) {
		for (n = 0; !(*c & 4); n++)
			if (n >= SCCCLK_LIMIT) return 0xFFFFFFFFu;
		*d = 0xFF;
		if (i >= 2) polls += n;
	}
	for (n = 0; !(*c & 4) && n < SCCCLK_LIMIT; n++) ;  /* the last character into the shift register */
	return polls;
}

static unsigned int sccclk_measure(volatile unsigned char *c, volatile unsigned char *d, unsigned int *toggles)
{
	unsigned int i, t = 0, last, ext, ref, khz = 0;
	volatile unsigned int spin;
	sccclk_w(c, 15, 0x00);                           /* RR0 follows the lines */
	*c = 0x10;                                       /* reset ext/status */
	last = *c & 0x20;
	for (i = 0; i < SCCCLK_SAMPLES; i++) {
		unsigned int v;
		for (spin = (i * 7) & 3; spin; spin--) ;     /* uneven spacing */
		v = *c & 0x20;
		if (v != last) { t++; last = v; }
	}
	if (toggles) *toggles = t;
	if (t < SCCCLK_TOGGLES) return 0;
	sccclk_w(c, 3, 0xC0);                            /* receiver off */
	sccclk_w(c, 5, 0x60);                            /* transmitter off */
	sccclk_w(c, 4, 0x00);                            /* x1 clock, monosync, 8-bit sync character, no parity */
	sccclk_w(c, 6, 0xFF); sccclk_w(c, 7, 0xFF);      /* sync characters: all ones */
	sccclk_w(c, 10, 0x00);                           /* 8-bit sync, NRZ */
	sccclk_w(c, 14, 0x00);                           /* baud rate generator off, source RTxC */
	sccclk_w(c, 12, 0x00); sccclk_w(c, 13, 0x00);    /* TC 0: 3.6864 MHz / 4 */
	sccclk_w(c, 14, 0x01);                           /* baud rate generator on */
	ext = sccclk_run(c, d, 0x08);                    /* Tx clock: TRxC pin */
	ref = ext == 0xFFFFFFFFu ? 0 : sccclk_run(c, d, 0x10);   /* Tx clock: baud rate generator */
	if (ext != 0xFFFFFFFFu && ref != 0xFFFFFFFFu && ref >= 2 * SCCCLK_BYTES && ref < 400000 && ext >= SCCCLK_BYTES)
		khz = (SCCCLK_REF_10K * ref / ext + 5) / 10;
	sccclk_w(c, 5, 0x60);                            /* transmitter off */
	sccclk_w(c, 4, 0x44);                            /* asynchronous x16, 1 stop bit */
	sccclk_w(c, 11, 0x50);
	sccclk_w(c, 14, 0x00);
	*c = 0x10; *c = 0x30;                            /* reset ext/status, error reset */
	return khz;
}
#endif
