/* aosmac68k: serial.device on the Macintosh SCC (Z85C30). Unit 0 = modem port (SCC channel A),
 * unit 1 = printer port (channel B), only when the debug console is off (HWINFO[48] below);
 * otherwise opening unit 1 fails with SerErr_DevBusy (the port carries the console).
 *
 * API: AmigaOS 3.1 autodocs serial.doc and devices/serial.h; behaviour after the 3.1 Paula driver
 * (v40_src/workbench/devs/serial): CMD_READ (SERF_EOFMODE: ends after a character of the SETPARAMS
 * io_TermArray), CMD_WRITE (io_Length -1: up to the NUL), CMD_CLEAR, CMD_RESET, CMD_FLUSH (queued
 * requests; the current read and write stay), CMD_STOP/CMD_START, SDCMD_QUERY, SDCMD_BREAK
 * (SERF_QUEUEDBRK: after the queued writes), SDCMD_SETPARAMS, AbortIO, SERF_SHARED. SETPARAMS is
 * refused with SerErr_DevBusy while requests are queued, except for the SERF_XDISABLED bit (Paula).
 * In 3.1 serial.device is a disk module; this resident is in the device list first, so
 * DEVS:serial.device (which drives Paula) is never loaded.
 *
 * SCC (Linux arch/m68k/mac/config.c MAC_SCC_QUADRA, qemu hw/char/escc.c): base from HWINFO[8];
 * channel A ctl +2, data +6; channel B ctl +0, data +4. Baud rate generator from RTxC = 3.6864 MHz
 * (SuperMario Internal/Rez/HardwarePrivateEqu.r nuMacClock 36864, Drivers/IOP/SCCIOPSysEqu.aii;
 * qemu q800.c MAC_CLOCK; the loader's 9600 = TC 10), x16 clock mode: TC = 115200 / baud - 2, so
 * 110..57600 baud, accepted within 2.5 % (others: SerErr_BaudMismatch). 5-8 data bits, odd/even
 * parity, mark/space parity up to 7 bits (one more data bit, set and checked here), 1 or 2 stop bits.
 * MIDI mode: io_Baud 31250 (within 2.5 %) on a port with a MIDI Clock (HWINFO[48] bits 16-19, the
 * clock a Mac MIDI interface drives on the TRxC pin): receive and transmit clock from TRxC (WR11 $28,
 * baud rate generator off) in the clock mode that divides it to 31250: x16 for 0.5 MHz, x32 for 1 MHz,
 * x64 for 2 MHz (WR4 bits 6-7). With the MIDI Clock setting Automatic, HWINFO holds the clock stage 2
 * measured at the Mac startup (sccclk.h, autocfg.h). Without a clock 31250 gives SerErr_BaudMismatch.
 * Mac port lines (SuperMario Internal/C/SerialHALEqu.h: extHskI = RR0 $20, extGPi = RR0 $08):
 * HSKo = DTR (WR5 bit 7); HSKi = CTS, which reads inverted on Mac hardware (RR0 bit 5 clear =
 * asserted; Linux pmac_zilog, qemu escc.c); GPi = DCD; no DSR (reported asserted); RTS (WR5 bit 1)
 * stays asserted. SERF_7WIRE: send only while HSKi is asserted; HSKo drops when the receive buffer
 * is 3/4 full (or CMD_STOP holds input) and comes back at 1/2. xON/xOFF (on unless SERF_XDISABLED):
 * received xON/xOFF are not stored and start/stop our output; xOFF is sent at 3/4 full and by
 * CMD_STOP, xON at 1/2 and by CMD_START.
 *
 * Receive is interrupt driven: the SCC interrupt (Mac level 4 in the GLUE A/UX mapping; cart.S
 * scc_irq, IPL 7 while it runs) drains the 3-character receive FIFO (Z85C30 Product Specification,
 * "Receive Data FIFO") of both channels into the ring buffers (macser_rx) with each character's RR1
 * status; WR1 = $10, receive interrupt on every character or special condition; WR9 MIE with NV
 * (no vector: the Mac takes the interrupt through an autovector, Linux pmac_zilog). Level 4 is held
 * off only by Amiga level 4-5 handlers and IPL 7 code: the renderer draws at IPL 3 (vecs.c) and a
 * long blit drains the FIFOs every 32 lines (chip.c). The VIA tick (3917 Hz, IPL 6) drains as well, as
 * the fallback for IPL 4-6 stretches: at 57600 baud the FIFO and the shift register hold 0.7 ms.
 * macser_rx is lock-free (also while dev_lock is held, also while a tick waits on the debug console),
 * and a nested call returns at once (the outer one drains). A receive error
 * completes the read that reaches it (Paula): overrun and framing SerErr_LineErr (overrun also
 * io_Status bit 8), parity SerErr_ParityErr, full buffer SerErr_BufOverflow, break
 * SerErr_DetectedBreak (io_Status bit 10). The tick (macser_tick, dev_lock clear) completes requests
 * and sends, up to 2 characters a tick (Tx buffer + shift register). Every register access through
 * the WR0 pointer runs at IPL 7: the debug console (vecs.c putc_) reads RR0 from any context.
 *
 * HWINFO[48] ($F7F0C0): serial configuration from the boot selector; 0 when absent. Read on the
 * real-Mac path only (HWINFO[0] = 'AOSH'); the qemu -kernel bench behaves as 0.
 *   bits 0-1   debug console: 0 = default (printer port when the loader set up both ports, else the
 *              modem port), 1 = off (vecs.c putc_ never touches the SCC; unit 1 available),
 *              2, 3 = reserved (as 0)
 *   bits 2-7   reserved, 0
 *   bits 8-15  default baud rate of both units (first open, CMD_RESET): 0 = 9600, 1 = 110, 2 = 300,
 *              3 = 600, 4 = 1200, 5 = 2400, 6 = 4800, 7 = 14400, 8 = 19200, 9 = 28800, 10 = 38400,
 *              11 = 57600; other values = 9600
 *   bits 16-31 reserved, 0 */
#include "devs.h"

struct ioser { struct iostd s; u32 ctlchar, rbuflen, extflags, baud, brktime; u8 term[8];
               u8 readlen, writelen, stopbits, serflags; u16 status; };
_Static_assert(sizeof(struct ioser) == 82, "struct IOExtSer");
#define SDCMD_QUERY     9
#define SDCMD_BREAK     10
#define SDCMD_SETPARAMS 11
#define SERF_XDISABLED  0x80
#define SERF_EOFMODE    0x40
#define SERF_SHARED     0x20
#define SERF_RAD_BOOGIE 0x10
#define SERF_QUEUEDBRK  0x08
#define SERF_7WIRE      0x04
#define SERF_PARTY_ODD  0x02
#define SERF_PARTY_ON   0x01
#define SEXTF_MSPON     0x02
#define SEXTF_MARK      0x01
#define SerErr_DevBusy       1
#define SerErr_BaudMismatch  2
#define SerErr_BufErr        4
#define SerErr_InvParam      5
#define SerErr_LineErr       6
#define SerErr_ParityErr     9
#define SerErr_BufOverflow   12
#define SerErr_DetectedBreak 15
#define HWINFO ((volatile u32 *)0x00F7F000)
#define HW_MAGIC 0x414F5348
#define RBUF_DEF 1024
#define MEMF_PUBLIC 1

struct unit {
	volatile u8 *ctl, *dat;
	volatile u8 on;                          /* open: the tick serves this channel */
	u16 opens;
	u32 ctlchar, extflags, baud, brktime;    /* current parameters (OpenDevice: "most recent values") */
	u8 term[8], readlen, writelen, stopbits;
	volatile u8 serflags;
	u8 wr3, wr4, wr5base, rmask, tmask, rpar, rparv, tpar;   /* rpar/tpar: mark/space data bit */
	volatile u8 wr5;                         /* as last written (HSKo, break) */
	u16 tc;
	u8 wr11, wr14;                           /* clock sources (BRG or TRxC), BRG enable */
	u8 midiclk, midi;                        /* MIDI Clock of the port (0 None, 1-3: 0.5, 1, 2 MHz); in use */
	u8 wr1, paula;                           /* interrupt enables; channel driven by Paula's serial registers */
	u8 *rb, *nrb;                            /* receive ring; nrb: new ring, swapped in at IPL 7 */
	u32 rbsize, nrbsize;
	volatile u32 rb_h, rb_t;                 /* written by the tick (h) and by readers (t) */
	volatile u32 err_pos;                    /* first receive error and its ring position */
	volatile u8 err;
	volatile u8 ovr, rbrk, wbrk;             /* io_Status bits 8, 10, 9 */
	volatile u8 rxoff, txoff, stopped, xchar, rr0;
	struct ioser *rq_h, *rq_t, *wq_h, *wq_t, *brk;
	u32 brk_left;                            /* VIA clocks left of the break in progress (brk) */
};
static struct unit un[2];
static u8 unit1_ok, ps_ch;                  /* ps_ch: Paula's serial port, SCC channel (0 A, 1 B) */
static u32 def_baud = 9600;
u32 mser_rx_c, mser_tx_c, mser_irq_c, mser_rxi_c;   /* characters received, sent; SCC interrupts, characters
                                                      * the interrupt drained */
static u8 in_irq;

static inline u16 ipl7(void) { u16 s; __asm__ volatile("move.w %%sr,%0\n\tori.w #0x0700,%%sr" : "=d"(s) :: "memory"); return s; }
static inline void ipl_set(u16 s) { __asm__ volatile("move.w %0,%%sr" :: "d"(s) : "memory"); }
static void wreg(struct unit *u, u8 r, u8 v) { *u->ctl = r; *u->ctl = v; }       /* at IPL 7 */
static u32 rr1_sv(u32 a) { struct unit *u = (struct unit *)a; *u->ctl = 1; return *u->ctl; }
static u32 wr5_sv(u32 a) { struct unit *u = (struct unit *)a; wreg(u, 5, u->wr5); return 0; }
static u32 brk_on_sv(u32 a) { struct unit *u = (struct unit *)a; u->wr5 |= 0x10; return wr5_sv(a); }
static u32 brk_off_sv(u32 a) { struct unit *u = (struct unit *)a; u->wr5 &= (u8)~0x10; return wr5_sv(a); }
static u32 dtr_on_sv(u32 a) { struct unit *u = (struct unit *)a; u->wr5 |= 0x80; return wr5_sv(a); }
static u32 quiet_sv(u32 a) { struct unit *u = (struct unit *)a; wreg(u, 1, 0x00); return 0; }   /* no interrupts */
static u32 clear_sv(u32 a) { struct unit *u = (struct unit *)a; u->rb_t = u->rb_h; u->err = 0; u->ovr = 0; return 0; }
static void wr5_tick(struct unit *u) { u16 s = ipl7(); wreg(u, 5, u->wr5); ipl_set(s); }

static u32 fill(struct unit *u) { u32 h = u->rb_h, t = u->rb_t; return h >= t ? h - t : h + u->rbsize - t; }
static u32 brk_clocks(u32 us) { return (u32)(((unsigned long long)us * 783360u) / 1000000u); }

/* full channel set-up from the unit's mode registers (Zilog order: WR4 first, BRG off while TC
 * changes); swaps in a new ring buffer. Supervisor, IPL 7. */
static u32 chan_sv(u32 a)
{
	struct unit *u = (struct unit *)a;
	u->wr5 = (u8)(u->wr5base | (u->brk ? 0x10 : 0) | ((u->serflags & SERF_7WIRE) && u->rxoff ? 0 : 0x80));
	wreg(u, 4, u->wr4);
	wreg(u, 3, (u8)(u->wr3 & ~1));
	wreg(u, 5, (u8)(u->wr5 & ~8));
	wreg(u, 11, u->wr11);                    /* Rx and Tx clock: BRG ($50) or the TRxC pin ($28); TRxC input */
	wreg(u, 14, 0x00);                       /* BRG off, source RTxC */
	wreg(u, 12, (u8)u->tc); wreg(u, 13, (u8)(u->tc >> 8));
	wreg(u, 14, u->wr14);                    /* BRG on ($01), or off in MIDI mode */
	wreg(u, 3, u->wr3);
	wreg(u, 5, u->wr5);
	wreg(u, 15, 0x00);                       /* no ext/status latching: RR0 follows the lines */
	wreg(u, 1, u->wr1);                      /* receive interrupt on every character or special condition ($10);
	                                          * Paula's serial port: and the Tx interrupt ($12) */
	wreg(u, 9, 0x0A);                        /* MIE, NV (WR9 is shared by both channels) */
	*u->ctl = 0x10; *u->ctl = 0x10; *u->ctl = 0x30;      /* reset ext/status (twice), error reset */
	if (u->nrb) {
		u->rb = u->nrb; u->rbsize = u->nrbsize; u->nrb = 0;
		u->rb_h = u->rb_t = 0; u->err = 0; u->ovr = 0;
	}
	return 0;
}

/* ---- tick side ---- */
static void rx_err(struct unit *u, u8 e) { if (!u->err) { u->err_pos = u->rb_h; u->err = e; } }

static void ps_rx(u8 c, u8 r1);
static void rx_char(struct unit *u, u8 c, u8 r1, u8 r0)
{
	u32 h, nx;
	mser_rx_c++;
	if (in_irq) mser_rxi_c++;
	if (u->paula) { ps_rx(c, r1); return; }
	if (r1 & 0x20) { u->ovr = 1; rx_err(u, SerErr_LineErr); }   /* overrun: characters lost before this one */
	if (r1 & 0x40) {                                             /* framing error */
		if (!c && ((r0 | u->rr0) & 0x80)) return;               /* the NUL a break leaves in the FIFO */
		rx_err(u, SerErr_LineErr);
		return;
	}
	if ((r1 & 0x10) || (u->rpar && !(c & u->rpar) != !u->rparv)) { rx_err(u, SerErr_ParityErr); return; }
	c &= u->rmask;
	if (!(u->serflags & SERF_XDISABLED)) {
		if (c == (u8)(u->ctlchar >> 16)) { u->txoff = 1; return; }      /* xOFF: not stored */
		if (c == (u8)(u->ctlchar >> 24)) { u->txoff = 0; return; }      /* xON */
	}
	h = u->rb_h; nx = h + 1 == u->rbsize ? 0 : h + 1;
	if (nx == u->rb_t) { rx_err(u, SerErr_BufOverflow); return; }
	u->rb[h] = c;
	u->rb_h = nx;
}

static void ps_status(struct unit *u, u8 r0);
void macser_rx(void)                         /* romdev.c dev_tick: every VIA tick, IPL 6, also under dev_lock;
                                              * vecs.c putc1 while the tick waits on the console; macser_irq;
                                              * chip.c during a long blit (IPL 7) */
{
	static volatile u8 busy;
	int k, n;
	if (busy) return;                        /* nested tick during a console wait: the outer call drains */
	busy = 1;
	for (k = 0; k < 2; k++) {
		struct unit *u = &un[k];
		u8 r0, r1, c, want;
		u16 s;
		u32 f;
		if (!u->on) continue;
		for (n = 0; n < 8 && ((r0 = *u->ctl) & 1); n++) {
			s = ipl7();
			*u->ctl = 1; r1 = *u->ctl; c = *u->dat;          /* RR1 belongs to the character on top */
			if (r1 & 0x70) *u->ctl = 0x30;                   /* error reset */
			ipl_set(s);
			rx_char(u, c, r1, r0);
		}
		r0 = *u->ctl;
		*u->ctl = 0x10;                                      /* reset ext/status interrupts */
		if (u->paula) { ps_status(u, r0); continue; }
		if ((r0 & 0x80) && !(u->rr0 & 0x80)) { u->rbrk = 1; rx_err(u, SerErr_DetectedBreak); }
		u->rr0 = r0;
		f = fill(u);
		want = u->stopped || f >= u->rbsize - u->rbsize / 4 || (u->rxoff && f > u->rbsize / 2);
		if (want != u->rxoff) {                              /* input flow control */
			u->rxoff = want;
			if (!(u->serflags & SERF_XDISABLED)) u->xchar = (u8)(u->ctlchar >> (want ? 16 : 24));
			if (u->serflags & SERF_7WIRE) {
				u->wr5 = (u8)(want ? u->wr5 & ~0x80 : u->wr5 | 0x80);
				wr5_tick(u);
			}
		}
		if (u->xchar && (r0 & 4)) { *u->dat = u->xchar; u->xchar = 0; }
	}
	busy = 0;
}

/* SCC interrupt (cart.S scc_irq through vecs.c scc_service, IPL 7): both receive FIFOs into the ring
 * buffers. RR3 (read through channel A: Z85C30 Product Specification, "Read Register 3") names the
 * channels with an interrupt pending, B in bits 0-2, A in bits 3-5; a channel without an open unit
 * gets its interrupts switched off. More than SCC_STORM interrupts between two ticks: master
 * interrupt enable off, the tick drains alone. Returns the INTREQ bit to dispatch into the Amiga side,
 * or -1. */
static void ps_tbe(void);
#define SCC_STORM 2000
static u32 irq_tick;
static u8 storm;
int macser_irq(int ipl)
{
	u8 ip;
	int k;
	(void)ipl;
	mser_irq_c++;
	in_irq = 1;
	macser_rx();
	in_irq = 0;
	*un[0].ctl = 3; ip = *un[0].ctl;
	for (k = 0; k < 2; k++) {
		if (((ip >> (k ? 0 : 3)) & 7) && !un[k].on) { wreg(&un[k], 1, 0x00); *un[k].ctl = 0x10; *un[k].ctl = 0x30; (void)*un[k].dat; }
		/* Tx empty: reset Tx IP. Also when RR3 does not show it but RR0 has the Tx buffer empty: qemu
		 * (hw/char/escc.c set_txint) enters TXINTA in RR3 only when WR1 enabled the Tx interrupt at the
		 * time the buffer emptied, yet raises the line for a Tx IP set before WR1 enabled it; RR3 then
		 * stayed clear, the IP was never reset, and the interrupt came back at once for ever (Gloom
		 * AGA sets SERPER at start: the game never got the CPU). On the Z85C30 the reset is a no-op
		 * without a Tx IP. */
		if (un[k].paula && (((ip >> (k ? 0 : 3)) & 2) || (*un[k].ctl & 4))) { *un[k].ctl = 0x28; ps_tbe(); }
	}
	if (++irq_tick > SCC_STORM && !storm) { storm = 1; wreg(&un[0], 9, 0x00); }
	/* reset highest IUS, through both channels: qemu (hw/char/escc.c escc_update_irq) drives one line
	 * per channel with the state of both and updates only the line of the channel a register access
	 * names, so the other line stays raised after the condition cleared (q800 ORs the lines); on the
	 * Z85C30 the command acts on the chip and no IUS is set without an interrupt acknowledge cycle */
	*un[0].ctl = 0x38; *un[1].ctl = 0x38;
	if (!un[ps_ch].paula) return -1;
	k = vecs_disp(ipl, 11);                  /* RBF (level 5), else TBE (level 1), into the Amiga side now */
	return k >= 0 ? k : vecs_disp(ipl, 0);
}

/* move buffered input into a read request (dev_lock held, or the tick with dev_lock clear); 1 = done */
static int serve(struct unit *u, struct ioser *io)
{
	u32 t = u->rb_t, h = u->rb_h;
	int done = 0, k;
	while (!done && io->s.actual < io->s.length) {
		u8 b;
		if (u->err && u->err_pos == t) {
			io->s.r.error = (s8)u->err;
			u->err = 0; u->ovr = u->rbrk = u->wbrk = 0;
			done = 1;
			break;
		}
		if (t == h) break;
		b = u->rb[t];
		t = t + 1 == u->rbsize ? 0 : t + 1;
		io->s.data[io->s.actual++] = b;
		if (io->serflags & SERF_EOFMODE)
			for (k = 0; k < 8; k++) if (u->term[k] == b) done = 1;
	}
	u->rb_t = t;
	return done || io->s.actual >= io->s.length;
}

void macser_tick(u32 d)                      /* romdev.c dev_tick: IPL 6, dev_lock clear */
{
	int k, n;
	irq_tick = 0;
	for (k = 0; k < 2; k++) {
		struct unit *u = &un[k];
		struct ioser *io;
		if (!u->on || u->paula) continue;
		while ((io = u->rq_h) && serve(u, io)) { if (!(u->rq_h = NEXT(io))) u->rq_t = 0; dev_done(io); }
		if ((io = u->brk)) {                                 /* break in progress */
			if (u->brk_left > d) { u->brk_left -= d; continue; }
			u->wr5 &= (u8)~0x10; wr5_tick(u);
			u->brk = 0; u->wbrk = 1;
			dev_done(io);
			continue;
		}
		for (n = 0; n < 3 && (io = u->wq_h); n++) {
			u8 r0;
			if (io->s.r.cmd == SDCMD_BREAK) {                 /* queued break: once all is sent */
				u16 s = ipl7();
				u32 r1 = rr1_sv((u32)u);
				ipl_set(s);
				if (!(r1 & 1)) break;
				if (!(u->wq_h = NEXT(io))) u->wq_t = 0;
				u->brk = io; u->brk_left = brk_clocks(u->brktime);
				u->wr5 |= 0x10; wr5_tick(u);
				break;
			}
			r0 = *u->ctl;
			if (u->stopped || u->txoff || ((u->serflags & SERF_7WIRE) && (r0 & 0x20)) || !(r0 & 4)) break;
			*u->dat = (u8)((io->s.data[io->s.actual++] & u->tmask) | u->tpar);
			mser_tx_c++;
			if (io->s.actual >= io->s.length) { if (!(u->wq_h = NEXT(io))) u->wq_t = 0; dev_done(io); }
		}
	}
}

/* ---- Paula's serial port ----
 * Programs that drive the Amiga serial port themselves (MIDI sequencers, terminal programs, exec's
 * RawPutChar) write SERPER ($032) and SERDAT ($030), read SERDATR ($018) and take the TBE (INTREQ
 * bit 0, level 1) and RBF (bit 11, level 5) interrupts (Amiga Hardware Reference Manual, "Interface
 * Hardware: Serial Interface"; custom register list). Here they drive the SCC channel ps_ch (Serial
 * Options ▸ Paula Serial, HWINFO[48] bit 20), through chip.c custom_write at IPL 7:
 *  - the first SERPER or SERDAT write takes the channel while serial.device has that unit closed
 *    (while it is open the writes are dropped and counted); serial.device's first open takes it back;
 *  - SERPER: bit rate = 3546895 / (period + 1) (PAL colour clock); 31250 within 3 % (periods 109-115,
 *    PAL and NTSC values) on a port with a MIDI Clock uses the TRxC clock as serial.device's MIDI mode
 *    does; every other rate the baud rate generator's nearest (TC = 115200 / rate - 2, at most 57600).
 *    8 data bits, 1 stop bit: SERDAT's low 8 bits go out, bits above them are stop bits on Paula too
 *    (a 7-bit frame then reads as 8 bits with bit 7 set); LONG (bit 15, 9 bits) sends 8;
 *  - SERDAT: the character into the Tx buffer; SERDATR TBE and TSRE clear. The SCC's Tx interrupt
 *    (WR1 $12) when the buffer is empty again sets TBE in SERDATR and INTREQ, as Paula does when the
 *    character moves to its shift register; TSRE = RR1 bit 0 (all sent), at every drain;
 *  - received characters wait in a queue of 64 (Paula holds 1): the first goes into SERDATR with RBF
 *    (bits 9-8 stop bits, 0 after a framing error) and INTREQ RBF; clearing INTREQ RBF (paula_ser_ack)
 *    loads the next one and sets RBF again. OVRUN with the character after a loss (SCC overrun or a
 *    full queue). RXD (bit 11) low while the SCC sees a break (RR0 bit 7);
 *  - ADKCON UARTBRK (bit 11): WR5 send break;
 *  - TBE and RBF are dispatched into the Amiga side by the SCC interrupt itself (vecs_disp) when the
 *    interrupted code is below their level, else by the next VIA tick. */
static u16 ps_dr = 0x3800, ps_per;           /* SERDATR as programs read it (TBE, TSRE, RXD at rest); SERPER */
static u8 ps_q[64], ps_qs[64];               /* received characters waiting, the RR1 status of each */
static volatile u8 ps_h, ps_t, ps_ovr;
u32 ps_rx_c, ps_tx_c, ps_drop_c;

static void ps_cell(void) { CW(0x018) = ps_dr; }
static void ps_load(void)                    /* IPL 7: the next character into SERDATR, RBF set */
{
	u8 c, r1;
	if (ps_h == ps_t || (ps_dr & 0x4000)) return;
	c = ps_q[ps_t]; r1 = ps_qs[ps_t]; ps_t = (u8)((ps_t + 1) & 63);
	ps_dr = (u16)((ps_dr & 0x3800) | 0x4000 | (ps_ovr ? 0x8000 : 0) | (r1 & 0x40 ? 0 : 0x0300) | c);
	ps_ovr = 0;
	intreq |= 0x0800; CW(0x01E) = intreq;
	ps_cell();
}
static void ps_rx(u8 c, u8 r1)
{
	u16 s = ipl7();
	u8 nx = (u8)((ps_h + 1) & 63);
	ps_rx_c++;
	if (r1 & 0x20) ps_ovr = 1;               /* SCC overrun: characters lost before this one */
	if (nx == ps_t) ps_ovr = 1;              /* queue full: this one lost */
	else { ps_q[ps_h] = c; ps_qs[ps_h] = r1; ps_h = nx; ps_load(); }
	ipl_set(s);
}
static void ps_tbe(void)                     /* IPL 7: the Tx buffer is empty again */
{
	if (ps_dr & 0x2000) return;
	ps_dr |= 0x2000;
	intreq |= 0x0001; CW(0x01E) = intreq;
	ps_cell();
}
static void ps_status(struct unit *u, u8 r0)    /* every drain: TBE, TSRE, RXD */
{
	u16 s = ipl7(), d = ps_dr;
	u8 r1;
	*u->ctl = 1; r1 = *u->ctl;
	if (r0 & 4) ps_tbe();
	ps_dr = (u16)((ps_dr & ~0x1800) | (r1 & 1 ? 0x1000 : 0) | (r0 & 0x80 ? 0 : 0x0800));
	if (ps_dr != d) ps_cell();
	ipl_set(s);
}
static void ps_setup(struct unit *u)         /* IPL 7: the channel for Paula's serial port, as SERPER says */
{
	u32 baud = 3546895u / ((ps_per & 0x7FFF) + 1u), tc;
	u8 mclk = baud >= 30300 && baud <= 32200 ? u->midiclk : 0;
	tc = (115200 + baud / 2) / baud;
	tc = tc > 2 ? tc - 2 : 0;
	u->tc = (u16)(tc > 0xFFFF ? 0xFFFF : tc);
	u->wr4 = (u8)(mclk ? (u8)(mclk << 6) | 0x04 : 0x44);
	u->wr3 = 0xC1; u->wr5base = 0x6A; u->wr1 = 0x12;
	u->wr11 = mclk ? 0x28 : 0x50; u->wr14 = mclk ? 0x00 : 0x01;
	u->serflags = SERF_XDISABLED; u->rmask = u->tmask = 0xFF; u->rpar = u->tpar = 0;
	u->midi = mclk; u->baud = baud; u->rxoff = u->txoff = u->stopped = u->xchar = 0;
	if (!u->paula) { puts_("[dev] Paula serial port on SCC "); puts_(ps_ch ? "B" : "A"); puts_("\n"); }
	u->paula = 1;
	chan_sv((u32)u);
	u->on = 1;
	if (mclk) { puts_("[dev] Paula serial port: MIDI mode, TRxC x"); dec_(8u << mclk); puts_("\n"); }
	ps_dr |= 0x3000;
	ps_cell();
}
void paula_ser(u32 off, u16 v)               /* chip.c custom_write: SERPER, SERDAT; IPL 7 */
{
	struct unit *u = &un[ps_ch];
	if (u->opens) { ps_drop_c++; return; }   /* serial.device has the channel */
	if (off == 0x032) { ps_per = v; ps_setup(u); return; }
	if (!u->paula) ps_setup(u);
	*u->dat = (u8)v;
	ps_tx_c++;
	ps_dr &= (u16)~0x3000;
	ps_cell();
}
void paula_ser_ack(void)                     /* chip.c custom_write: INTREQ RBF cleared; IPL 7 */
{
	if (!un[ps_ch].paula) return;
	ps_dr &= (u16)~0x4000;
	ps_cell();
	ps_load();
}
void paula_ser_brk(int on)                   /* chip.c custom_write: ADKCON UARTBRK changed; IPL 7 */
{
	struct unit *u = &un[ps_ch];
	if (!u->paula) return;
	u->wr5 = (u8)(on ? u->wr5 | 0x10 : u->wr5 & ~0x10);
	wreg(u, 5, u->wr5);
}

/* ---- task side ---- */
static int midi_baud(u32 baud) { return baud >= 30469 && baud <= 32031; }     /* 31250 within 2.5 % */
static u32 tc_for(u32 baud)                  /* 0xFFFFFFFF: not within 2.5 % */
{
	u32 d, x;
	if (baud < 110 || baud > 57600) return 0xFFFFFFFF;
	d = (115200 + baud / 2) / baud;          /* TC + 2 */
	x = baud * d;
	if ((x > 115200 ? x - 115200 : 115200 - x) * 40 > 115200) return 0xFFFFFFFF;
	return d - 2;
}

static void defaults(struct ioser *p)
{
	int k;
	p->ctlchar = 0x11130000; p->rbuflen = RBUF_DEF; p->extflags = 0; p->baud = def_baud; p->brktime = 250000;
	for (k = 0; k < 8; k++) p->term[k] = 0;
	p->readlen = p->writelen = 8; p->stopbits = 1; p->serflags = 0;
}

static void getpar(struct unit *u, struct ioser *io)
{
	int k;
	io->ctlchar = u->ctlchar; io->rbuflen = u->rbsize; io->extflags = u->extflags;
	io->baud = u->baud; io->brktime = u->brktime;
	for (k = 0; k < 8; k++) io->term[k] = u->term[k];
	io->readlen = u->readlen; io->writelen = u->writelen; io->stopbits = u->stopbits;
	io->serflags = u->serflags; io->status = 0;
}

/* validate, then set all parameters of p with io_SerFlags f (task context, dev_lock clear) */
static s8 apply(struct unit *u, const struct ioser *p, u8 f)
{
	static const u8 rxb[] = { 0x00, 0x80, 0x40, 0xC0 }, txb[] = { 0x00, 0x40, 0x20, 0x60 };    /* 5-8 bits */
	u8 ms = (p->extflags & SEXTF_MSPON) != 0, *nb = 0, *ob = 0, mclk;
	u32 tc, osz = 0, n;
	int k;
	if (p->readlen < 5 || p->readlen > 8 - ms || p->writelen < 5 || p->writelen > 8 - ms ||
	    p->stopbits < 1 || p->stopbits > 2 || !p->ctlchar || !p->brktime || p->rbuflen < 64)
		return SerErr_InvParam;
	mclk = midi_baud(p->baud) ? u->midiclk : 0;
	if (mclk) tc = 0;
	else if ((tc = tc_for(p->baud)) == 0xFFFFFFFF) return SerErr_BaudMismatch;
	if (!u->rb || p->rbuflen != u->rbsize) {
		nb = (u8 *)ex(-198, p->rbuflen, MEMF_PUBLIC, 0, 0);          /* AllocMem */
		if (!nb) return SerErr_BufErr;
	}
	if (u->on)                                   /* let the last characters out at the old settings */
		for (n = 0; n < 100000 && !(rtc_super(rr1_sv, (u32)u) & 1); n++) ;
	if (ms) f |= SERF_PARTY_ON;
	dev_enter();
	u->ctlchar = p->ctlchar; u->extflags = p->extflags; u->baud = p->baud; u->brktime = p->brktime;
	for (k = 0; k < 8; k++) u->term[k] = p->term[k];
	u->readlen = p->readlen; u->writelen = p->writelen; u->stopbits = p->stopbits;
	if ((f & SERF_XDISABLED) && !(u->serflags & SERF_XDISABLED) && u->rxoff) u->xchar = (u8)(p->ctlchar >> 24);
	if (f & SERF_XDISABLED) u->txoff = 0;
	u->serflags = f;
	u->tc = (u16)tc;
	u->wr4 = (u8)((mclk ? (u8)(mclk << 6) : 0x40) | (p->stopbits == 2 ? 0x0C : 0x04) |    /* x16, or x16/x32/x64 of TRxC */
	              ((f & SERF_PARTY_ON) && !ms ? 0x01 | (f & SERF_PARTY_ODD ? 0 : 0x02) : 0));
	u->wr11 = mclk ? 0x28 : 0x50;
	u->wr14 = mclk ? 0x00 : 0x01;
	u->wr1 = 0x10;
	u->midi = mclk;
	if (mclk) { puts_("[dev] serial.device: MIDI mode, TRxC x"); dec_(8u << mclk); puts_("\n"); }
	u->wr3 = (u8)(rxb[p->readlen + ms - 5] | 0x01);          /* Rx enable */
	u->wr5base = (u8)(txb[p->writelen + ms - 5] | 0x0A);     /* Tx enable, RTS */
	u->rmask = (u8)((1 << p->readlen) - 1); u->tmask = (u8)((1 << p->writelen) - 1);
	u->rpar = ms ? (u8)(1 << p->readlen) : 0;
	u->rparv = (u8)(p->extflags & SEXTF_MARK);
	u->tpar = ms && (p->extflags & SEXTF_MARK) ? (u8)(1 << p->writelen) : 0;
	if (nb) { ob = u->rb; osz = u->rbsize; u->nrb = nb; u->nrbsize = p->rbuflen; }
	rtc_super(chan_sv, (u32)u);
	dev_leave();
	if (ob) ex(-210, osz, 0, 0, (u32)ob);                    /* FreeMem */
	return 0;
}

static void drop(struct ioser *io)
{
	struct ioser *nx;
	for (; io; io = nx) { nx = NEXT(io); io->s.r.error = IOERR_ABORTED; dev_reply(io); }
}
static void abort_all(struct unit *u)        /* dev_lock held */
{
	struct ioser *io = u->brk;
	drop(u->rq_h); drop(u->wq_h);
	u->rq_h = u->rq_t = u->wq_h = u->wq_t = 0;
	if (io) { u->brk = 0; rtc_super(brk_off_sv, (u32)u); io->s.r.error = IOERR_ABORTED; dev_reply(io); }
}
static void enqueue(struct ioser **h, struct ioser **t, struct ioser *io)
{
	io->s.r.flags &= ~IOF_QUICK;
	NEXT(io) = 0;
	if (*t) NEXT(*t) = io; else *h = io;
	*t = io;
}

static s8 setparams(struct unit *u, struct ioser *io)
{
	u8 f = io->serflags, busy;
	s8 e;
	if (f & SERF_RAD_BOOGIE) f |= SERF_XDISABLED;
	dev_enter();                                 /* xON/xOFF on/off is taken even while busy (Paula) */
	if ((f & SERF_XDISABLED) && !(u->serflags & SERF_XDISABLED) && u->rxoff) u->xchar = (u8)(u->ctlchar >> 24);
	if (f & SERF_XDISABLED) u->txoff = 0;
	u->serflags = (u8)((u->serflags & ~SERF_XDISABLED) | (f & SERF_XDISABLED));
	busy = u->rq_h || u->wq_h || u->brk;
	dev_leave();
	if (busy) return SerErr_DevBusy;
	f |= u->serflags & SERF_SHARED;
	e = apply(u, io, f);
	if (!e) io->serflags = u->serflags;
	return e;
}

static s8 reset(struct unit *u, struct ioser *io)
{
	struct ioser p;
	s8 e;
	dev_enter();
	abort_all(u);
	u->stopped = u->txoff = 0;
	rtc_super(clear_sv, (u32)u);
	u->rbrk = u->wbrk = 0;
	dev_leave();
	defaults(&p);
	e = apply(u, &p, u->serflags & SERF_SHARED);
	getpar(u, io);
	return e;
}

static void query(struct unit *u, struct ioser *io)
{
	u8 r0 = *u->ctl;
	u16 st = 0;
	if (r0 & 0x20) st |= 0x0010;                 /* CTS: HSKi negated (RR0 bit 5 reads inverted) */
	if (!(r0 & 0x08)) st |= 0x0020;              /* CD: GPi negated */
	if (!(u->wr5 & 0x80)) st |= 0x00C0;          /* RTS, DTR: HSKo negated */
	if (u->ovr) st |= 0x0100;
	if (u->wbrk) st |= 0x0200;
	if (u->rbrk) st |= 0x0400;
	if (u->txoff) st |= 0x0800;
	if (u->rxoff && !(u->serflags & SERF_XDISABLED)) st |= 0x1000;
	u->wbrk = u->rbrk = 0;                       /* "cleared by a query" */
	io->status = st;
	io->s.actual = fill(u);
}

u32 macser_open(u32 base, struct ioser *io, u32 unit, u32 flags)
{
	struct unit *u = &un[unit & 1];
	s8 e = 0;
	(void)flags;
	if (unit > 1) e = IOERR_OPENFAIL;
	else if (unit == 1 && !unit1_ok) e = SerErr_DevBusy;              /* the printer port carries the debug console */
	else if (u->opens) {
		if (!(u->serflags & SERF_SHARED) || !(io->serflags & SERF_SHARED)) e = SerErr_DevBusy;
	} else {                                                          /* first open: boot defaults */
		struct ioser p;
		if (u->paula) { rtc_super(quiet_sv, (u32)u); u->paula = 0; }  /* Paula's serial port lets go of the channel */
		defaults(&p);
		u->stopped = u->txoff = u->rxoff = u->xchar = 0;
		u->ovr = u->rbrk = u->wbrk = 0;
		u->rr0 = *u->ctl;
		e = apply(u, &p, io->serflags & (SERF_SHARED | SERF_7WIRE));
		if (!e) u->on = 1;
	}
	if (e) { io->s.r.error = e; io->s.r.device = 0xFFFFFFFF; return (u32)(s32)e; }
	dev_enter();
	u->opens++;
	(*(u16 *)(base + 32))++;
	dev_leave();
	io->s.r.error = 0; io->s.r.m.n.type = 7;
	io->s.r.unit = (u32)u;
	getpar(u, io);
	return 0;
}

u32 macser_close(u32 base, struct ioser *io)
{
	struct unit *u = (struct unit *)io->s.r.unit;
	u8 *ob = 0;
	u32 osz = 0;
	dev_enter();
	if (u->opens && !--u->opens) {
		abort_all(u);                                                /* requests left behind (user error) */
		u->on = 0;
		rtc_super(quiet_sv, (u32)u);
		if (!(u->wr5 & 0x80)) rtc_super(dtr_on_sv, (u32)u);         /* HSKo back up */
		ob = u->rb; osz = u->rbsize; u->rb = 0; u->rbsize = 0;
	}
	(*(u16 *)(base + 32))--;
	io->s.r.device = 0xFFFFFFFF;
	dev_leave();
	if (ob) ex(-210, osz, 0, 0, (u32)ob);
	if (ob) { puts_("[dev] serial.device unit closed: "); dec_(mser_rx_c); puts_(" characters received, "); dec_(mser_rxi_c);
	          puts_(" by the receive interrupt, "); dec_(mser_irq_c); puts_(" interrupts\n"); }
	return 0;
}

void macser_begin(u32 base, struct ioser *io)
{
	struct unit *u = (struct unit *)io->s.r.unit;
	u32 n;
	(void)base;
	io->s.r.error = 0;
	io->s.r.m.n.type = 5;
	if (io->s.r.cmd == SDCMD_SETPARAMS || io->s.r.cmd == CMD_RESET) {      /* may allocate: no dev_lock */
		io->s.r.error = io->s.r.cmd == CMD_RESET ? reset(u, io) : setparams(u, io);
		dev_finish(&io->s.r);
		return;
	}
	dev_enter();
	switch (io->s.r.cmd) {
	case CMD_READ:
		io->s.actual = 0;
		if (!u->rq_h && serve(u, io)) break;
		enqueue(&u->rq_h, &u->rq_t, io);
		dev_leave();
		return;
	case CMD_WRITE:
		io->s.actual = 0;
		if (io->s.length == 0xFFFFFFFF) { for (n = 0; io->s.data[n]; n++) ; io->s.length = n; }
		if (!io->s.length) break;
		enqueue(&u->wq_h, &u->wq_t, io);
		dev_leave();
		return;
	case CMD_CLEAR: rtc_super(clear_sv, (u32)u); break;
	case CMD_FLUSH:                                /* queued requests; the current ones (heads) stay */
		if (u->rq_h) { drop(NEXT(u->rq_h)); NEXT(u->rq_h) = 0; u->rq_t = u->rq_h; }
		if (u->wq_h) { drop(NEXT(u->wq_h)); NEXT(u->wq_h) = 0; u->wq_t = u->wq_h; }
		break;
	case CMD_STOP:  u->stopped = 1; break;         /* our output paused; the tick sends xOFF / drops HSKo */
	case CMD_START: u->stopped = 0; u->txoff = 0; break;
	case SDCMD_QUERY: query(u, io); break;
	case SDCMD_BREAK:
		if ((io->serflags & SERF_QUEUEDBRK) || u->brk) enqueue(&u->wq_h, &u->wq_t, io);
		else {
			io->s.r.flags &= ~IOF_QUICK;
			u->brk_left = brk_clocks(u->brktime);
			u->brk = io;
			rtc_super(brk_on_sv, (u32)u);
		}
		dev_leave();
		return;
	default: io->s.r.error = IOERR_NOCMD;
	}
	dev_finish(&io->s.r);
	dev_leave();
}

u32 macser_abort(u32 base, struct ioser *io)
{
	struct unit *u = (struct unit *)io->s.r.unit;
	struct ioser *t;
	int found;
	(void)base;
	dev_enter();
	found = dev_unlink((void **)&u->rq_h, io) || dev_unlink((void **)&u->wq_h, io);
	for (u->rq_t = 0, t = u->rq_h; t; t = NEXT(t)) u->rq_t = t;
	for (u->wq_t = 0, t = u->wq_h; t; t = NEXT(t)) u->wq_t = t;
	if (!found && u->brk == io) { u->brk = 0; rtc_super(brk_off_sv, (u32)u); found = 1; }
	if (found) { io->s.r.error = IOERR_ABORTED; dev_reply(io); }
	dev_leave();
	return 0;
}

extern const u32 macser_vectors[];
extern const char ser_name[], ser_id[];
COLD u32 macser_init(void)
{
	static const u32 baudtab[] = { 9600, 110, 300, 600, 1200, 2400, 4800, 14400, 19200, 28800, 38400, 57600 };
	int hw = HWINFO[0] == HW_MAGIC;
	u32 scc = hw ? HWINFO[8] : 0x5000C020, cfg = hw ? HWINFO[48] : 0, bi = (cfg >> 8) & 0xFF;
	dev_core_init();
	un[0].ctl = (volatile u8 *)(scc + 2); un[0].dat = (volatile u8 *)(scc + 6);
	un[1].ctl = (volatile u8 *)(scc + 0); un[1].dat = (volatile u8 *)(scc + 4);
	unit1_ok = hw && (cfg & 3) == 1;
	un[0].midiclk = (u8)((cfg >> 16) & 3); un[1].midiclk = (u8)((cfg >> 18) & 3);
	ps_ch = (u8)((cfg >> 20) & 1);
	ps_dr = 0x3800; ps_h = ps_t = 0; ps_cell();         /* SERDATR at rest: TBE, TSRE, RXD high */
	def_baud = bi < sizeof baudtab / sizeof baudtab[0] ? baudtab[bi] : 9600;
	puts_("[dev] serial.device 40.1: unit 0 modem port (SCC A), unit 1 printer port (SCC B) ");
	puts_(unit1_ok ? "available" : "off (debug console on)");
	puts_(", receive interrupt; default baud "); dec_(def_baud);
	puts_(", MIDI Clock "); dec_(un[0].midiclk); puts_("/"); dec_(un[1].midiclk);
	puts_(", Paula serial port on SCC "); puts_(ps_ch ? "B\n" : "A\n");
	return dev_add(macser_vectors, ser_name, ser_id, 36);
}

/* diagnostic table part (cart/diag.h) */
#include "../diag.h"
static const struct dx_ent dx_serial[] = {
	DX_F(D_S_ON, un, on, DG_SERIAL), DX_F(D_S_OPENS, un, opens, DG_SERIAL), DX_F(D_S_BAUD, un, baud, DG_SERIAL),
	DX_F(D_S_READLEN, un, readlen, DG_SERIAL), DX_F(D_S_STOPBITS, un, stopbits, DG_SERIAL), DX_F(D_S_SERFLAGS, un, serflags, DG_SERIAL),
	DX_F(D_S_WR3, un, wr3, DG_SERIAL), DX_F(D_S_WR4, un, wr4, DG_SERIAL), DX_F(D_S_WR5, un, wr5, DG_SERIAL),
	DX_F(D_S_TC, un, tc, DG_SERIAL), DX_F(D_S_RBSIZE, un, rbsize, DG_SERIAL), DX_F(D_S_RBH, un, rb_h, DG_SERIAL),
	DX_F(D_S_RBT, un, rb_t, DG_SERIAL), DX_F(D_S_ERR, un, err, DG_SERIAL), DX_F(D_S_OVR, un, ovr, DG_SERIAL),
	DX_F(D_S_RXOFF, un, rxoff, DG_SERIAL), DX_F(D_S_TXOFF, un, txoff, DG_SERIAL), DX_F(D_S_STOPPED, un, stopped, DG_SERIAL),
	DX_F(D_S_RR0, un, rr0, DG_SERIAL), DX_V(D_UNIT1_OK, unit1_ok, DG_SERIAL), DX_V(D_DEF_BAUD, def_baud, DG_SERIAL),
	DX_V(D_SER_RX, mser_rx_c, DG_SERIAL), DX_V(D_SER_TX, mser_tx_c, DG_SERIAL),
	DX_F(D_S_WR11, un, wr11, DG_SERIAL), DX_F(D_S_MIDICLK, un, midiclk, DG_SERIAL), DX_F(D_S_MIDI, un, midi, DG_SERIAL),
	DX_F(D_S_PAULA, un, paula, DG_SERIAL), DX_V(D_PS_CH, ps_ch, DG_SERIAL), DX_V(D_PS_DR, ps_dr, DG_SERIAL),
	DX_V(D_PS_PER, ps_per, DG_SERIAL), DX_V(D_PS_RX, ps_rx_c, DG_SERIAL), DX_V(D_PS_TX, ps_tx_c, DG_SERIAL),
	DX_V(D_PS_DROP, ps_drop_c, DG_SERIAL),
	DX_V(D_SER_IRQ, mser_irq_c, DG_SERIAL), DX_V(D_SER_RXI, mser_rxi_c, DG_SERIAL), DX_V(D_SER_STORM, storm, DG_SERIAL),
};
const struct dx_part dx_part_serial = { dx_serial, DX_N(dx_serial) };
