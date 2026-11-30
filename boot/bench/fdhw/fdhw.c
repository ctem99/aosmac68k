/* fdhw: test of the floppy hardware as a trackloader sees it (cart/floppy/drive.c), booted from
 * DF0: by its own boot block (bb.S) like a game. The disk (mkadf.py): blocks 0-1 boot block (with
 * the mode: 1 hardware test, 2 "kept image" check after a ColdReboot), from block 2 this program,
 * the blocks from 44 on a pattern (byte i of block b = (b * 7 + i) & 255).
 * Mode 1, with exec's interrupts off and the program's own level-1 handler at $64 (DSKBLK):
 *  1. drive select with motor on (CIA-B PRB): /RDY low; steps out to cylinder 0: /TK0 low, /CHNG
 *     high after a step; /WPRO high; the index pulse (CIA-B ICR FLG) seen;
 *  2. DMA reads with WORDSYNC ($4489) of tracks 4, 5, 79, 80 and 159 (6800 words): every sector's
 *     header and data sums correct, data = the pattern; DSKBLK through the level-1 handler,
 *     DSKSYN in INTREQR;
 *  3. cylinder 81 (unformatted): a WORDSYNC read does not end;
 *  4. DMA write of track 150 (MFM made here, another pattern), read back by DMA, then through
 *     trackdisk.device (CMD_READ) once exec runs again.
 * Then DF0: is ejected (TD_EJECT) and the machine restarts (ColdReboot). Mode 2 only reports. Mode 3
 * (the disk loaded from a Floppies drawer, cart/floppy/adffile.c): the test, then ColdReboot with the
 * disk in DF0:; at the next start the cartridge writes the modified image back into its file and the
 * disk boots again: track 150 then holds the written pattern, and the program ejects and restarts.
 * Results on the cartridge's console (RTGINFO[8]); "[fdhw] done, errors 0000" when all passed.
 * Position independent (-mpcrel), linked at 0, loaded by the boot block into chip RAM. */
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef int s32;

#define RTGINFO ((volatile u32 *)0x00F7F100)
static void say(const char *s) { if (RTGINFO[8]) ((void (*)(const char *))RTGINFO[8])(s); }
static void hx(u32 v, int n) { if (RTGINFO[9]) ((void (*)(u32, int))RTGINFO[9])(v, n); }

#define CUST(o)  (*(volatile u16 *)(0x00DFF000 + (o)))
#define CUSTL(o) (*(volatile u32 *)(0x00DFF000 + (o)))
#define PRB  (*(volatile u8 *)0x00BFD100)
#define DDRB (*(volatile u8 *)0x00BFD300)
#define PRA  (*(volatile u8 *)0x00BFE001)
#define ICRB (*(volatile u8 *)0x00BFDD00)
#define WORDS 6800
#define M 0x55555555u

extern void l1_handler(void);
extern volatile u32 blk_c;
__asm__(
	"	.text\n"
	"l1_handler:\n"
	"	move.l	%a0, -(%sp)\n"
	"	lea	blk_c(%pc), %a0\n"
	"	addq.l	#1, (%a0)\n"
	"	move.w	#0x0002, 0xDFF09C\n"                   /* INTREQ: DSKBLK off */
	"	move.l	(%sp)+, %a0\n"
	"	rte\n"
	"	.even\n"
	"blk_c:	.long	0\n");

static int errors;
static void check(int ok, const char *what) { say(ok ? "[fdhw] ok: " : "[fdhw] FAIL: "); say(what); say("\n"); if (!ok) errors++; }

/* u32 lvocall(base, lvo, regs[8] = d0, d1, d2, d3, a0, a1, a2, a3): a separate function, so that a6 is
 * never a register variable of a C function (GCC may use a6 as its frame pointer) */
u32 lvocall(void *base, s32 off, u32 *r);
__asm__("	.text\n"
	"	.globl	lvocall\n"
	"lvocall:	movem.l	%d2-%d7/%a2-%a6, -(%sp)\n"
	"	move.l	48(%sp), %a6\n"
	"	move.l	52(%sp), %d4\n"
	"	move.l	56(%sp), %a5\n"
	"	movem.l	(%a5), %d0-%d3/%a0-%a3\n"
	"	jsr	0(%a6, %d4.l)\n"
	"	movem.l	(%sp)+, %d2-%d7/%a2-%a6\n"
	"	rts\n");
static u32 ex(void *sys, int off, u32 d0, u32 d1, u32 a0, u32 a1)
{
	u32 r[8] = { d0, d1, 0, 0, a0, a1, 0, 0 };
	return lvocall(sys, off, r);
}

/* the beam's line, 0-311: V8 in VPOSR bit 0, V7-V0 in VHPOSR bits 8-15; read until two readings
 * agree (the VIA tick moves both cells) */
static u32 vline(void)
{
	u16 a, h, b, h2;
	do { a = CUST(0x004); h = CUST(0x006); b = CUST(0x004); h2 = CUST(0x006); } while (((a ^ b) & 1) || ((h ^ h2) & 0xFF00));
	return ((u32)(a & 1) << 8) | (h >> 8);
}
/* n lines of 64 us (moves every VIA tick). Counting VHPOSR's high byte alone took the step back
 * from line 311 to 0 as 201 lines: 4000 "lines" were about 2440, 156 ms, less than the 200 ms
 * revolution the index check waits for. */
static void wait_lines(u32 n)
{
	u32 seen = 0, last = vline();
	while (seen < n) { u32 v = vline(); if (v != last) { seen += v > last ? v - last : v + 312 - last; last = v; } }
}
static void step(int out)
{
	u8 v = PRB;
	v = out ? (u8)(v | 0x02) : (u8)(v & ~0x02);
	PRB = v; PRB = (u8)(v & ~0x01); PRB = (u8)(v | 0x01);
	wait_lines(50);                                 /* 3 ms */
}
static int cyl;
static void seek(int c, int side)
{
	while (cyl < c) { step(0); cyl++; }
	while (cyl > c) { step(1); cyl--; }
	PRB = side ? (u8)(PRB & ~0x04) : (u8)(PRB | 0x04);
}
/* DMA of n words at buf; 1 = DSKBLK seen within the time out (about 0.1 s) */
static int dma(u16 *buf, u32 n, int write, int sync)
{
	u32 c0 = blk_c, t;
	CUST(0x09E) = 0x7F00;                           /* ADKCON: clear the disk bits */
	CUST(0x09E) = (u16)(0x9100 | (sync ? 0x0400 : 0));   /* SET, MFMPREC, FAST (+ WORDSYNC) */
	CUST(0x07E) = 0x4489;                           /* DSKSYNC */
	CUSTL(0x020) = (u32)buf;                        /* DSKPT */
	CUST(0x024) = 0x4000;
	CUST(0x024) = (u16)(0x8000 | (write ? 0x4000 : 0) | n);
	CUST(0x024) = (u16)(0x8000 | (write ? 0x4000 : 0) | n);
	for (t = 0; t < 40 && blk_c == c0; t++) wait_lines(40);
	CUST(0x024) = 0x4000;
	return blk_c != c0;
}
static u32 rl(const u16 *b, u32 i) { return ((u32)b[i] << 16) | b[i + 1]; }
static u8 pat(u32 blk, u32 i, int alt) { return (u8)(alt ? blk * 13 + i + 0x55 : blk * 7 + i); }

/* decode the sectors of track t in buf (n words from a sync on); returns sectors with correct
 * sums and the pattern */
static int decode(const u16 *buf, u32 n, int t, int alt)
{
	u32 p, i, found = 0;
	for (p = 0; p + 600 < n; p++) {
		u32 a, info, s, sum, ok;
		if (buf[p] != 0x4489) continue;
		a = p + 1;
		if (buf[a] == 0x4489) a++;
		info = ((rl(buf, a) & M) << 1) | (rl(buf, a + 2) & M);
		if ((info >> 24) != 0xFF || ((info >> 16) & 0xFF) != (u32)t) continue;
		s = (info >> 8) & 0xFF;
		for (sum = 0, i = 0; i < 10; i++) sum ^= rl(buf, a + 2 * i);
		if ((sum & M) != (((rl(buf, a + 20) & M) << 1) | (rl(buf, a + 22) & M))) continue;
		for (sum = 0, i = 0; i < 256; i++) sum ^= rl(buf, a + 28 + 2 * i);
		if ((sum & M) != (((rl(buf, a + 24) & M) << 1) | (rl(buf, a + 26) & M))) continue;
		for (ok = 1, i = 0; i < 128 && ok; i++) {
			u32 v = ((rl(buf, a + 28 + 2 * i) & M) << 1) | (rl(buf, a + 28 + 256 + 2 * i) & M), k;
			for (k = 0; k < 4; k++) if ((u8)(v >> (24 - 8 * k)) != pat((u32)t * 11 + s, 4 * i + k, alt)) ok = 0;
		}
		if (ok && s < 11 && !((found >> s) & 1)) found |= 1u << s;
		p = a + 28 + 511;
	}
	for (i = 0, p = 0; i < 11; i++) p += (found >> i) & 1;
	return (int)p;
}

/* MFM of track t with the alternate pattern (mfm.c layout), into buf */
static u16 *o;
static u32 prevbit;
static void dlong(u32 x) { u32 v; x &= M; v = x | (~((x << 1) | (x >> 1) | (prevbit << 31)) & 0xAAAAAAAAu); *o++ = (u16)(v >> 16); *o++ = (u16)v; prevbit = v & 1; }
static u32 patl(u32 blk, u32 i) { return ((u32)pat(blk, i, 1) << 24) | ((u32)pat(blk, i + 1, 1) << 16) | ((u32)pat(blk, i + 2, 1) << 8) | pat(blk, i + 3, 1); }
static u32 encode(u16 *buf, int t)
{
	u32 s, i;
	o = buf; prevbit = 0;
	for (i = 0; i < 100; i++) dlong(0);
	for (s = 0; s < 11; s++) {
		u32 info = 0xFF000000u | ((u32)t << 16) | (s << 8) | (11 - s), hs, ds = 0, b = (u32)t * 11 + s;
		dlong(0); *o++ = 0x4489; *o++ = 0x4489; prevbit = 1;
		dlong(info >> 1); dlong(info);
		hs = ((info >> 1) ^ info) & M;
		for (i = 0; i < 8; i++) dlong(0);
		dlong(hs >> 1); dlong(hs);
		for (i = 0; i < 128; i++) { u32 v = patl(b, 4 * i); ds ^= (v >> 1) ^ v; }
		ds &= M; dlong(ds >> 1); dlong(ds);
		for (i = 0; i < 128; i++) dlong(patl(b, 4 * i) >> 1);
		for (i = 0; i < 128; i++) dlong(patl(b, 4 * i));
	}
	for (i = 0; i < 20; i++) dlong(0);
	return (u32)(o - buf);
}

__attribute__((section(".text.entry"))) void _start(u8 *tio, u32 mode)
{
	void *sys = *(void **)4;
	u16 *buf;
	u32 old64, inten, i, n;
	u8 *blk;
	say("[fdhw] start, mode "); hx(mode, 1); say("\n");
	if (mode == 2) { say("[fdhw] kept image booted\n"); goto out; }
	if (mode == 3) {                                /* from a Floppies drawer: written back at the last start? */
		u8 *b3 = (u8 *)ex(sys, -198, 512, 1, 0, 0);
		*(u16 *)(tio + 28) = 2; *(u32 *)(tio + 36) = 512; *(u32 *)(tio + 40) = (u32)b3; *(u32 *)(tio + 44) = 150 * 11 * 512;
		ex(sys, -456, 0, 0, 0, (u32)tio);
		if (b3 && b3[0] == pat(150 * 11, 0, 1) && b3[1] == pat(150 * 11, 1, 1)) {
			say("[fdhw] track 150 as written at the last start\n");
			goto out;
		}
	}
	buf = (u16 *)ex(sys, -198, 16384, 3, 0, 0);       /* AllocMem(MEMF_CHIP | MEMF_PUBLIC) */
	blk = (u8 *)ex(sys, -198, 11 * 512, 1, 0, 0);
	if (!buf || !blk) { check(0, "memory"); goto out; }
	*(u16 *)(tio + 28) = 9; *(u32 *)(tio + 36) = 0; ex(sys, -456, 0, 0, 0, (u32)tio);   /* TD_MOTOR off */

	inten = CUST(0x01C);
	CUST(0x09A) = 0x7FFF;                           /* INTENA: all off, as a trackloader starts */
	old64 = *(volatile u32 *)0x64;
	*(volatile u32 *)0x64 = (u32)l1_handler;        /* level 1: DSKBLK */
	CUST(0x09C) = 0x7FFF;
	CUST(0x09A) = 0xC002;                           /* INTEN | DSKBLK */
	CUST(0x096) = 0x8210;                           /* DMACON: DMAEN | DSKEN */

	DDRB = 0xFF;
	PRB = 0xFF; PRB = 0x7F; PRB = 0x77;             /* motor on, DF0: selected (motor latched) */
	wait_lines(200);
	check(!(PRA & 0x20), "/RDY low with the motor on");
	check((PRA & 0x08) != 0, "/WPRO high (disk writable)");
	cyl = 90;
	for (i = 0; i < 90 && (PRA & 0x10); i++) step(1);
	step(1);                                        /* at least one step: resets /CHNG */
	cyl = 0;
	check(!(PRA & 0x10), "/TK0 low at cylinder 0");
	check((PRA & 0x04) != 0, "/CHNG high after a step with a disk");
	wait_lines(4000);                               /* > one revolution */
	check((ICRB & 0x10) != 0, "index pulse (CIA-B ICR FLG)");

	{
		static const u8 tr[5] = { 4, 5, 79, 80, 159 };
		int k;
		for (k = 0; k < 5; k++) {
			int t = tr[k], ok, good;
			seek(t / 2, t & 1);
			CUST(0x09C) = 0x1000;
			ok = dma(buf, WORDS, 0, 1);
			good = ok ? decode(buf, WORDS, t, 0) : 0;
			say("[fdhw] track "); hx((u32)t, 2); say(": "); hx((u32)good, 2); say(" sectors\n");
			check(ok && good == 11 && (CUST(0x01E) & 0x1000), "WORDSYNC DMA read, 11 sectors with the pattern, DSKSYN");
		}
	}
	seek(81, 0);
	check(!dma(buf, WORDS, 0, 1), "no sync on an unformatted cylinder: the read does not end");

	seek(75, 0);
	n = encode(buf, 150);
	check(dma(buf, n, 1, 0), "DMA write of track 150");
	for (i = 0; i < WORDS; i++) buf[i] = 0;
	check(dma(buf, WORDS, 0, 1) && decode(buf, WORDS, 150, 1) == 11, "track 150 read back by DMA");

	PRB = 0xFF;                                     /* deselect */
	CUST(0x09E) = 0x0400;
	CUST(0x09A) = 0x7FFF;
	*(volatile u32 *)0x64 = old64;
	CUST(0x09A) = (u16)(0x8000 | inten);

	*(u16 *)(tio + 28) = 2; *(u32 *)(tio + 36) = 11 * 512; *(u32 *)(tio + 40) = (u32)blk; *(u32 *)(tio + 44) = 150 * 11 * 512;
	ex(sys, -456, 0, 0, 0, (u32)tio);              /* DoIO: CMD_READ track 150 */
	for (n = 0, i = 0; i < 11 * 512; i++) if (blk[i] != pat(150 * 11 + i / 512, i % 512, 1)) n++;
	check(!tio[31] && !n, "track 150 through trackdisk.device CMD_READ");
	say("[fdhw] done, errors "); hx((u32)errors, 4); say("\n");
	if (mode == 3) {                                /* the modified disk stays in DF0: across the restart */
		ex(sys, -726, 0, 0, 0, 0);                  /* ColdReboot */
		for (;;) ;
	}
out:
	*(u16 *)(tio + 28) = 23; *(u32 *)(tio + 36) = 1; ex(sys, -456, 0, 0, 0, (u32)tio);   /* TD_EJECT */
	ex(sys, -726, 0, 0, 0, 0);                      /* ColdReboot */
	for (;;) ;
}
