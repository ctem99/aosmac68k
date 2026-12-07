/* aosmac68k: battclock.resource on the Macintosh real-time clock (VIA1 port B serial RTC/PRAM chip).
 *
 * API (AmigaOS 3.1 autodocs, battclock.resource): ResetBattClock -6, ReadBattClock -12 (d0 = seconds
 * since 1 Jan 1978), WriteBattClock -18 (d0 = seconds).
 * Mac RTC protocol: Linux arch/m68k/mac/misc.c (via_rtc_send/recv/command, via_read_time,
 * via_set_rtc_time); the chip counts seconds since 1 Jan 1904, local time. qemu: hw/misc/mac_via.c.
 *
 * Port B is shared with the ADB driver (adb.c, IPL 6): every transfer runs in supervisor mode at
 * IPL 7 (rtc_super in romtags.S), touches only bits 0-2 and puts their data/direction back. */
#include "../vecs.h"

#define VIA1   ((volatile u8 *)0x50F00000)
#define vBufB  0x0000
#define vDirB  0x0400
#define RTC_DATA 0x01
#define RTC_CLK  0x02
#define RTC_ENB  0x04            /* active low */
#define RTC_BITS 0x07

/* 1 Jan 1904 .. 1 Jan 1978: 74 years, 19 leap years (1904..1976) = 27029 days */
#define MAC_TO_AMIGA (27029u * 86400u)          /* 2335305600 */

#define SYSBASE (*(u32 *)4)
extern u32 lvo_call(u32 base, s32 lvo, u32 *regs);          /* cart.S: regs = d0, d1, a0, a1, a2, a3 */
extern u32 rtc_super(u32 (*fn)(u32), u32 arg);              /* romtags.S */
extern const u32 bc_vectors[];
extern const char bc_name[], bc_id[];

static u8 rtc_recv(void)
{
	u8 reg = VIA1[vBufB] & ~RTC_CLK, data = 0;
	int i;
	VIA1[vDirB] &= ~RTC_DATA;
	for (i = 0; i < 8; i++) {
		VIA1[vBufB] = reg;
		VIA1[vBufB] = reg | RTC_CLK;
		data = (u8)((data << 1) | (VIA1[vBufB] & RTC_DATA));
	}
	VIA1[vDirB] |= RTC_DATA;
	return data;
}

static void rtc_send(u8 data)
{
	u8 reg = VIA1[vBufB] & ~(RTC_CLK | RTC_DATA);
	int i;
	for (i = 0; i < 8; i++, data <<= 1) {
		u8 bit = (data & 0x80) ? 1 : 0;
		VIA1[vBufB] = reg | bit;
		VIA1[vBufB] = reg | bit | RTC_CLK;
	}
}

/* one-byte command: bit 7 = read, bits 6-2 = register, bits 1-0 = 01 */
static u8 rtc_cmd(u8 cmd, u8 data)
{
	cmd = (u8)((cmd & ~3) | 1);
	VIA1[vBufB] = (u8)((VIA1[vBufB] | RTC_CLK) & ~RTC_ENB);
	rtc_send(cmd);
	if (cmd & 0x80) data = rtc_recv(); else rtc_send(data);
	VIA1[vBufB] |= RTC_ENB;
	return data;
}
#define RD(r) (0x80 | ((r) << 2))
#define WR(r) ((r) << 2)
#define REG_WPROT 13

static u8 sv_b, sv_d;
static void rtc_begin(void)
{
	sv_b = VIA1[vBufB]; sv_d = VIA1[vDirB];
	VIA1[vBufB] = sv_b | RTC_ENB | RTC_CLK;
	VIA1[vDirB] = sv_d | RTC_BITS;
}
static void rtc_end(void)
{
	VIA1[vBufB] = (u8)((VIA1[vBufB] & ~RTC_BITS) | (sv_b & RTC_BITS) | RTC_ENB);
	VIA1[vDirB] = (u8)((VIA1[vDirB] & ~RTC_BITS) | (sv_d & RTC_BITS));
}

static u32 rd_secs(void)
{
	u32 v = rtc_cmd(RD(0), 0);
	v |= (u32)rtc_cmd(RD(1), 0) << 8;
	v |= (u32)rtc_cmd(RD(2), 0) << 16;
	v |= (u32)rtc_cmd(RD(3), 0) << 24;
	return v;
}

/* supervisor, IPL 7 */
static u32 rtc_read_sv(u32 unused)
{
	u32 a, b;
	int n = 10;
	(void)unused;
	rtc_begin();
	a = rd_secs();
	do { b = a; a = rd_secs(); } while (a != b && --n);      /* until two reads agree */
	rtc_end();
	return a;
}

static u32 rtc_write_sv(u32 secs)
{
	rtc_begin();
	rtc_cmd(WR(REG_WPROT), 0x55);                /* write protect off */
	rtc_cmd(WR(0), (u8)secs);
	rtc_cmd(WR(1), (u8)(secs >> 8));
	rtc_cmd(WR(2), (u8)(secs >> 16));
	rtc_cmd(WR(3), (u8)(secs >> 24));
	rtc_cmd(WR(REG_WPROT), 0xD5);                /* write protect on */
	rtc_end();
	return 0;
}

static u32 read_calls;

/* ---- resource functions (romtags.S bc_vectors) ---- */
u32 battclock_read(void)
{
	u32 m = rtc_super(rtc_read_sv, 0);
	u32 t = m > MAC_TO_AMIGA ? m - MAC_TO_AMIGA : 0;
	if (read_calls < 2) { read_calls++; puts_("[dev] ReadBattClock -> "); hex(t, 8); puts_("\n"); }
	return t;
}

void battclock_write(u32 t)
{
	rtc_super(rtc_write_sv, t + MAC_TO_AMIGA);
	puts_("[dev] WriteBattClock "); hex(t, 8); puts_("\n");
}

/* The autodoc resets the clock to 1 Jan 1978; here the RTC is the Mac's own clock (shared with Mac OS),
 * so a reset is not passed on to it. */
void battclock_reset(void) { }

/* ---- init ---- */
static void dec2(u32 v) { hex((v / 10) * 16 + v % 10, 2); }
static void log_date(u32 t)                              /* Amiga seconds -> yyyy-mm-dd hh:mm:ss */
{
	static const u8 ml[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
	u32 d = t / 86400, s = t % 86400, y = 1978, m = 0, n;
	for (;; y++) { n = (y % 4 == 0) ? 366 : 365; if (d < n) break; d -= n; }     /* valid 1978..2099 */
	for (;; m++) { n = ml[m] + (m == 1 && y % 4 == 0); if (d < n) break; d -= n; }
	dec2(y / 100); dec2(y % 100); puts_("-"); dec2(m + 1); puts_("-"); dec2(d + 1);
	puts_(" "); dec2(s / 3600); puts_(":"); dec2(s / 60 % 60); puts_(":"); dec2(s % 60);
}

u32 battclock_init(void)
{
	u32 r[6], base, m, t;                               /* r set a long at a time: under -Os gcc makes an initialiser a memcpy call, which the cartridge lacks */
	r[0] = 34; r[1] = 0; r[2] = (u32)bc_vectors; r[3] = r[4] = r[5] = 0;   /* MakeLibrary(a0 vectors, a1 0, a2 0, d0 size, d1 0) */
	base = lvo_call(SYSBASE, -84, r);
	if (!base) { puts_("[dev] battclock: MakeLibrary failed\n"); return 0; }
	*(u8 *)(base + 8) = 8;                              /* ln_Type = NT_RESOURCE */
	*(u32 *)(base + 10) = (u32)bc_name;                 /* ln_Name */
	*(u8 *)(base + 14) = 0x06;                          /* lib_Flags = LIBF_SUMUSED | LIBF_CHANGED */
	*(u16 *)(base + 20) = 40; *(u16 *)(base + 22) = 1;  /* lib_Version, lib_Revision */
	*(u32 *)(base + 24) = (u32)bc_id;                   /* lib_IdString */
	r[0] = r[1] = r[2] = 0; r[3] = base;
	lvo_call(SYSBASE, -486, r);                         /* AddResource(a1) */
	m = rtc_super(rtc_read_sv, 0);
	t = m > MAC_TO_AMIGA ? m - MAC_TO_AMIGA : 0;
	puts_("[dev] battclock.resource 40.1 on the Mac RTC: mac "); hex(m, 8); puts_(" amiga "); hex(t, 8);
	puts_(" = "); log_date(t); puts_("\n");
	return base;
}
