/* fdtest: trackdisk.device on disk images (cart/floppy/trackdisk.c) from an AmigaDOS program; run
 * from S:User-Startup after "Floppy DF0: <unformatted image>" and "Floppy DF1: <FFS image with
 * hello.txt>" (tests/run.py "floppy"). Reports on the cartridge's console (RTGINFO[8]):
 *  unit 0: TD_CHANGESTATE, TD_PROTSTATUS, TD_GETDRIVETYPE, TD_GETNUMTRACKS, TD_GETGEOMETRY,
 *    NSCMD_DEVICEQUERY; CMD_WRITE/CMD_READ of a track; TD_RAWREAD with IOTDF_WORDSYNC decoded here;
 *    TD_RAWWRITE of an MFM track made here, read back with CMD_READ; IOERR_BADLENGTH for a bad
 *    offset and length; ETD_READ with an old change count (TDERR_DiskChanged); TD_ADDCHANGEINT,
 *    write protection (TDX_PROTECT: the change interrupt, TD_PROTSTATUS, TDERR_WriteProt),
 *    TD_REMCHANGEINT; TD_EJECT (TD_CHANGESTATE, TDERR_DiskChanged), TDX_INSERT; TD_MOTOR, TD_SEEK;
 *  DF1: reads hello.txt through DOS, writes new.txt and reads it back.
 * "fdtest LATE": one line, for the boot after the ColdReboot. Built by "make fdtest", position
 * independent, one hunk. */
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef int s32;

#define RTGINFO ((volatile u32 *)0x00F7F100)
static void say(const char *s) { if (RTGINFO[8]) ((void (*)(const char *))RTGINFO[8])(s); }
static void hx(u32 v, int n) { if (RTGINFO[9]) ((void (*)(u32, int))RTGINFO[9])(v, n); }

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
static u32 lvo(void *base, int off, u32 d0, u32 d1, u32 a0, u32 a1, u32 d2, u32 d3)
{
	u32 r[8] = { d0, d1, d2, d3, a0, a1, 0, 0 };
	return lvocall(base, off, r);
}
#define EX(off, d0, d1, a0, a1) lvo(sys, off, d0, d1, a0, a1, 0, 0)

extern void chg_code(void);
__asm__("	.text\n"
	"chg_code:	addq.l	#1, (%a1)\n"                /* is_Data: the counter */
	"	moveq	#0, %d0\n"
	"	rts\n");

static void *sys;
static int errors;
/* the change interrupt is a software interrupt (exec Cause): it runs when the cartridge next
 * dispatches the Amiga levels (its VIA tick). Waited for up to 1 s of beam lines (VPOSR V8,
 * VHPOSR V7-V0): a fixed count of loop passes was too short when qemu's host thread stalled. */
static u32 vline(void)
{
	u16 a, h, b, h2;
	do { a = *(volatile u16 *)0xDFF004; h = *(volatile u16 *)0xDFF006; b = *(volatile u16 *)0xDFF004; h2 = *(volatile u16 *)0xDFF006; }
	while (((a ^ b) & 1) || ((h ^ h2) & 0xFF00));
	return ((u32)(a & 1) << 8) | (h >> 8);
}
static void settle(volatile u32 *c, u32 was)
{
	u32 seen = 0, last = vline(), v;
	while (*c == was && seen < 15625) { v = vline(); if (v != last) { seen += v > last ? v - last : v + 312 - last; last = v; } }
}
static void check(int ok, const char *what) { say(ok ? "[fdtest] ok: " : "[fdtest] FAIL: "); say(what); say("\n"); if (!ok) errors++; }

static u8 *io, tdflags;
static int td(u16 cmd, u32 data, u32 len, u32 off, u32 count)
{
	*(u16 *)(io + 28) = cmd; io[30] = tdflags;
	*(u32 *)(io + 32) = 0; *(u32 *)(io + 36) = len; *(u32 *)(io + 40) = data; *(u32 *)(io + 44) = off;
	*(u32 *)(io + 48) = count; *(u32 *)(io + 52) = 0;
	EX(-456, 0, 0, 0, (u32)io);                                 /* DoIO */
	return (int)(signed char)io[31];
}
static u32 actual(void) { return *(u32 *)(io + 32); }
static u8 pat(u32 blk, u32 i, int alt) { return (u8)(alt ? blk * 3 + i + 0x21 : blk * 5 + i); }

#define M 0x55555555u
static u32 rl(const u16 *b, u32 i) { return ((u32)b[i] << 16) | b[i + 1]; }
static int decode(const u16 *buf, u32 n, int t)
{
	u32 p, i, found = 0, c = 0;
	for (p = 0; p + 600 < n; p++) {
		u32 a, info, s, sum, ok;
		if (buf[p] != 0x4489) continue;
		a = p + 1;
		if (buf[a] == 0x4489) a++;
		info = ((rl(buf, a) & M) << 1) | (rl(buf, a + 2) & M);
		if ((info >> 24) != 0xFF || ((info >> 16) & 0xFF) != (u32)t) continue;
		s = (info >> 8) & 0xFF;
		for (sum = 0, i = 0; i < 256; i++) sum ^= rl(buf, a + 28 + 2 * i);
		if ((sum & M) != (((rl(buf, a + 24) & M) << 1) | (rl(buf, a + 26) & M))) continue;
		for (ok = 1, i = 0; i < 128 && ok; i++) {
			u32 v = ((rl(buf, a + 28 + 2 * i) & M) << 1) | (rl(buf, a + 284 + 2 * i) & M), k;
			for (k = 0; k < 4; k++) if ((u8)(v >> (24 - 8 * k)) != pat((u32)t * 11 + s, 4 * i + k, 0)) ok = 0;
		}
		if (ok && s < 11) found |= 1u << s;
		p = a + 539;
	}
	for (i = 0; i < 11; i++) c += (found >> i) & 1;
	return (int)c;
}
static u16 *o;
static u32 prevbit;
static void dlong(u32 x) { u32 v; x &= M; v = x | (~((x << 1) | (x >> 1) | (prevbit << 31)) & 0xAAAAAAAAu); *o++ = (u16)(v >> 16); *o++ = (u16)v; prevbit = v & 1; }
static u32 patl(u32 b, u32 i) { return ((u32)pat(b, i, 1) << 24) | ((u32)pat(b, i + 1, 1) << 16) | ((u32)pat(b, i + 2, 1) << 8) | pat(b, i + 3, 1); }
static u32 encode(u16 *buf, int t)
{
	u32 s, i;
	o = buf; prevbit = 0;
	for (i = 0; i < 60; i++) dlong(0);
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
	return (u32)(o - buf) * 2;
}

static const char tdname[] = "trackdisk.device", dosname[] = "dos.library";
static const char hello[] = "DF1:hello.txt", newf[] = "DF1:new.txt";
static const char hello_text[] = "Hello from a floppy image.\n", new_text[] = "Written by fdtest.\n";
static const char insname[] = "fdtest";

/* AmigaDOS starts a command with a0 = argument line, d0 = its length */
__asm__("	.section .text.entry\n"
	"	.globl	_start\n"
	"_start:	move.l	%d0, -(%sp)\n"
	"	move.l	%a0, -(%sp)\n"
	"	bsr.w	main_c\n"
	"	addq.l	#8, %sp\n"
	"	rts\n"
	"	.text\n");
int main_c(char *arg, u32 argl)
{
	u32 port, i, n, cc;
	u8 *buf, *chip;
	volatile u32 g[8], q[4];
	volatile u32 chg = 0;
	struct { u8 node[14]; u32 data, code; } is;
	void *dos;
	sys = *(void **)4;
	if (argl >= 4 && arg[0] == 'L') { say("[fdtest] later boot\n"); return 0; }
	say("[fdtest] start\n");
	port = EX(-666, 0, 0, 0, 0);                                /* CreateMsgPort */
	io = (u8 *)EX(-654, 56, 0, port, 0);                        /* CreateIORequest */
	buf = (u8 *)EX(-198, 11 * 512, 1, 0, 0);
	chip = (u8 *)EX(-198, 16384, 3, 0, 0);                      /* MEMF_CHIP | MEMF_PUBLIC */
	if (!io || !buf || !chip || EX(-444, 0, 0, (u32)tdname, (u32)io)) { check(0, "trackdisk.device unit 0 open"); goto out; }

	check(!td(14, 0, 0, 0, 0) && actual() == 0, "TD_CHANGESTATE: disk in DF0:");
	check(!td(15, 0, 0, 0, 0) && actual() == 0, "TD_PROTSTATUS: writable");
	check(!td(18, 0, 0, 0, 0) && actual() == 1, "TD_GETDRIVETYPE: DRIVE3_5");
	check(!td(19, 0, 0, 0, 0) && actual() == 160, "TD_GETNUMTRACKS: 160");
	check(!td(22, (u32)g, 32, 0, 0) && g[0] == 512 && g[1] == 1760 && g[2] == 80 && g[4] == 2 && g[5] == 11, "TD_GETGEOMETRY: 512 x 1760, 80 x 2 x 11");
	check(!td(0x4000, (u32)q, 16, 0, 0) && (q[2] >> 16) == 5, "NSCMD_DEVICEQUERY: NSDEVTYPE_TRACKDISK");

	for (i = 0; i < 11 * 512; i++) buf[i] = pat(110 + i / 512, i % 512, 0);
	check(!td(3, (u32)buf, 11 * 512, 10 * 11 * 512, 0), "CMD_WRITE track 10");
	for (i = 0; i < 11 * 512; i++) buf[i] = 0;
	check(!td(2, (u32)buf, 11 * 512, 10 * 11 * 512, 0), "CMD_READ track 10");
	for (n = 0, i = 0; i < 11 * 512; i++) if (buf[i] != pat(110 + i / 512, i % 512, 0)) n++;
	check(!n, "track 10 read as written");
	tdflags = 0x20;                                             /* IOTDF_WORDSYNC */
	check(!td(16, (u32)chip, 14000, 10, 0), "TD_RAWREAD track 10 (IOTDF_WORDSYNC)");
	tdflags = 0;
	check(decode((u16 *)chip, 7000, 10) == 11, "TD_RAWREAD: 11 sectors with their sums and data");
	n = encode((u16 *)chip, 12);
	check(!td(17, (u32)chip, n, 12, 0), "TD_RAWWRITE track 12");
	check(!td(2, (u32)buf, 11 * 512, 12 * 11 * 512, 0), "CMD_READ track 12");
	for (n = 0, i = 0; i < 11 * 512; i++) if (buf[i] != pat(132 + i / 512, i % 512, 1)) n++;
	check(!n, "track 12 written raw, read as sectors");
	check(td(2, (u32)buf, 512, 901120, 0) == -4 && td(2, (u32)buf, 100, 0, 0) == -4, "IOERR_BADLENGTH for a bad offset and length");
	td(13, 0, 0, 0, 0); cc = actual();
	check(td(0x8002, (u32)buf, 512, 0, cc - 1) == 29 && td(0x8002, (u32)buf, 512, 0, cc) == 0, "ETD_READ: TDERR_DiskChanged with an old change count");

	for (i = 0; i < 14; i++) is.node[i] = 0;
	is.node[8] = 2;                                             /* NT_INTERRUPT */
	is.data = (u32)&chg; is.code = (u32)chg_code;
	{
		u8 *aio = (u8 *)EX(-654, 56, 0, port, 0);
		*(u32 *)(aio + 20) = *(u32 *)(io + 20); *(u32 *)(aio + 24) = *(u32 *)(io + 24);
		*(u16 *)(aio + 28) = 20; aio[30] = 0; *(u32 *)(aio + 36) = 22; *(u32 *)(aio + 40) = (u32)&is;
		EX(-462, 0, 0, 0, (u32)aio);                            /* SendIO TD_ADDCHANGEINT */
		n = chg;
		check(!td(0xB0F2, 0, 1, 0, 0), "TDX_PROTECT on");
		settle(&chg, n);
		check(chg >= 1, "change interrupt on a protection change");
		check(!td(15, 0, 0, 0, 0) && actual() != 0, "TD_PROTSTATUS: protected");
		check(td(3, (u32)buf, 512, 0, 0) == 28, "CMD_WRITE: TDERR_WriteProt");
		td(0xB0F2, 0, 0, 0, 0);
		n = chg;
		check(!td(23, 0, 1, 0, 0), "TD_EJECT");
		settle(&chg, n);
		check(chg > n, "change interrupt on the eject");
		*(u16 *)(aio + 28) = 21; aio[30] = 1;                    /* TD_REMCHANGEINT, IOF_QUICK */
		EX(-456, 0, 0, 0, (u32)aio);                             /* DoIO */
		EX(-660, 0, 0, (u32)aio, 0);                             /* DeleteIORequest */
	}
	check(!td(14, 0, 0, 0, 0) && actual() != 0, "TD_CHANGESTATE: no disk after TD_EJECT");
	check(td(2, (u32)buf, 512, 0, 0) == 29, "CMD_READ: TDERR_DiskChanged without a disk");
	{
		u8 *img = (u8 *)EX(-198, 901120, 0x10001, 0, 0);       /* MEMF_PUBLIC | MEMF_CLEAR */
		*(u32 *)(io + 52) = 0;
		if (img) {
			*(u16 *)(io + 28) = 0xB0F0; io[30] = 0; *(u32 *)(io + 36) = 901120; *(u32 *)(io + 40) = (u32)img;
			*(u32 *)(io + 44) = 0; *(u32 *)(io + 48) = 1; *(u32 *)(io + 52) = (u32)insname;
			EX(-456, 0, 0, 0, (u32)io);
			check(!io[31], "TDX_INSERT");
			EX(-210, 901120, 0, 0, (u32)img);
		}
	}
	check(!td(14, 0, 0, 0, 0) && actual() == 0, "TD_CHANGESTATE: disk again");
	{
		/* in Forbid: DF0:'s file system checks the disk inserted above and switches the motor off
		 * when it is done (TD_MOTOR runs in the caller's task, so DoIO does not wait here) */
		int e1, e2;
		u32 prev;
		EX(-132, 0, 0, 0, 0);                                   /* Forbid */
		e1 = td(9, 0, 1, 0, 0); e2 = td(9, 0, 0, 0, 0); prev = actual();
		EX(-138, 0, 0, 0, 0);                                   /* Permit */
		check(!e1 && !e2 && prev == 1, "TD_MOTOR: previous state");
	}
	check(!td(10, 0, 0, 70 * 11 * 512, 0), "TD_SEEK");
	EX(-450, 0, 0, 0, (u32)io);                                 /* CloseDevice */

	dos = (void *)EX(-552, 37, 0, 0, (u32)dosname);
	if (dos) {
		static char rb[64];
		u32 fh = lvo(dos, -30, 0, (u32)hello, 0, 0, 1005, 0), len;   /* Open(MODE_OLDFILE) */
		len = fh ? lvo(dos, -42, 0, fh, 0, 0, (u32)rb, sizeof rb) : 0;
		if (fh) lvo(dos, -36, 0, fh, 0, 0, 0, 0);
		for (n = 0, i = 0; hello_text[i]; i++) if (i >= len || rb[i] != hello_text[i]) n++;
		check(fh && len == sizeof hello_text - 1 && !n, "DF1:hello.txt read through DOS");
		fh = lvo(dos, -30, 0, (u32)newf, 0, 0, 1006, 0);         /* Open(MODE_NEWFILE) */
		len = fh ? lvo(dos, -48, 0, fh, 0, 0, (u32)new_text, sizeof new_text - 1) : 0;
		if (fh) lvo(dos, -36, 0, fh, 0, 0, 0, 0);
		check(fh && len == sizeof new_text - 1, "DF1:new.txt written through DOS");
		fh = lvo(dos, -30, 0, (u32)newf, 0, 0, 1005, 0);
		len = fh ? lvo(dos, -42, 0, fh, 0, 0, (u32)rb, sizeof rb) : 0;
		if (fh) lvo(dos, -36, 0, fh, 0, 0, 0, 0);
		for (n = 0, i = 0; new_text[i]; i++) if (i >= len || rb[i] != new_text[i]) n++;
		check(fh && !n, "DF1:new.txt read back");
		EX(-414, 0, 0, 0, (u32)dos);
	}
out:
	say("[fdtest] done, errors "); hx((u32)errors, 4); say("\n");
	return 0;
}
