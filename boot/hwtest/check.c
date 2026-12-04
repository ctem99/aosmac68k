/* Full Check, Mac part (docs/diagnostics.md "Full check"): what is measured before AmigaOS starts, read-only,
 * while the Mac ROM runs; one item line each (status, measured value, expected range). Sources:
 * GestaltEqu.a (selectors; 'hdwr' bit 19 = soft power off), Guide to the Macintosh Family Hardware (ROM
 * checksum: sum of the 16-bit words after the first long), SysEqu.a (MemTop $108, Time $20C, SPValid
 * $1F8 = $A8 when the parameter RAM was valid at startup), VIA1 CA2 = the clock chip's one-second
 * interrupt (IFR bit 0; Guide to the Macintosh Family Hardware, "VIA1"), Inside Macintosh: Operating
 * System Utilities (extended parameter RAM bytes $0C-$0F 'NuMc' after InitUtil validated it). */
#include "hwtest.h"

static void machine(void)
{
	char m[40], x[40];
	u32 mach = gestalt(0x6D616368, 0), proc = gestalt(0x70726F63, 0), fpu = gestalt(0x66707520, 0), mmu = gestalt(0x6D6D7520, 0);
	sfmt(m, sizeof m, T_V_MACH, mach);
	o_item(mach == 35 ? ST_PASS : ST_CHECK, T_I_MACHINE, m, T_E_MACH);
	sfmt(m, sizeof m, T_V_PFM, proc, fpu, mmu);
	o_item(proc == 5 && fpu == 3 && mmu == 4 ? ST_PASS : ST_FAIL, T_I_CPUID, m, T_E_PFM);
	{
		u32 base = C->rombase, size = gestalt(0x726F6D20, 0), sum = 0, a;
		if (size < 0x10000 || size > 0x400000) size = 0x100000;
		for (a = 4; a < size; a += 2) sum += R16(base + a);
		sfmt(m, sizeof m, T_V_HEX8, sum);
		sfmt(x, sizeof x, T_E_STORED, R32(base));
		o_item(sum == R32(base) ? ST_PASS : ST_FAIL, T_I_ROMSUM, m, x);
	}
}

static void ram_layout(void)
{
	char m[48], x[48];
	u32 i, tot = 0, ram = gestalt(0x72616D20, 0);
	for (i = 0; i < C->ck_n && i < 8; i++) tot += C->ck[2 * i + 1];
	sfmt(m, sizeof m, C->ck_n == 1 ? T_V_RAMCK1 : T_V_RAMCK, tot >> 10, C->ck_n);
	sfmt(x, sizeof x, T_E_RAMG, ram >> 10);
	o_item(tot == ram && C->ck_n ? ST_PASS : ST_FAIL, T_I_RAMLAYOUT, m, x);
	for (i = 0; i < C->ck_n && i < 8; i++) o_line(T_L_CHUNK, i, C->ck[2 * i], C->ck[2 * i] + C->ck[2 * i + 1] - 1, C->ck[2 * i + 1] >> 10);
	sfmt(m, sizeof m, T_V_KB, R32(0x108) >> 10);
	sfmt(x, sizeof x, T_E_LRAM, gestalt(0x6C72616D, 0) >> 10);
	o_item(R32(0x108) >= gestalt(0x6C72616D, 0) ? ST_PASS : ST_CHECK, T_I_MEMTOP, m, x);
}

/* VIA1 timer 2 clocks per second of the clock chip: one-second edges of VIA1 CA2 polled at IPL 7 (the
 * ROM's handler does not run meanwhile, so Time gets those seconds added afterwards) */
static int edge(struct clk *k)
{
	u32 t0 = clk_poll(k);
	while (!(R8(VIA1 + 0x1A00) & 0x01)) if (clk_poll(k) - t0 > VIA_HZ + VIA_HZ / 2) return -1;
	R8(VIA1 + 0x1A00) = 0x01;
	return 0;
}
static u32 via_per_second(u32 secs, u32 *edges)
{
	struct clk k;
	u32 sr = ht_ipl7(), n, start, r = 0;
	*edges = 0;
	R8(VIA1 + 0x1A00) = 0x01;
	clk_start(&k);
	if (!edge(&k)) {
		(*edges)++;
		start = clk_poll(&k);
		for (n = 0; n < secs && !edge(&k); n++) (*edges)++;
		if (n == secs) r = (clk_poll(&k) - start) / secs;
	}
	R32(0x20C) += *edges;
	ht_setsr(sr);
	return r;
}

static void clock(void)
{
	char m[48], x[48];
	u32 edges, r = via_per_second(2, &edges), t0, s0 = R32(0x20C), y;
	s32 ppm;
	if (!r) o_item(ST_FAIL, T_I_VIACLK, T_V_NOEDGE, T_E_VIACLK);
	else {
		ppm = (s32)(((long long)r - (long long)VIA_HZ) * 1000000 / (long long)VIA_HZ);
		sfmt(m, sizeof m, T_V_HZPPM, r, ppm);
		o_item(ppm > -5000 && ppm < 5000 ? ST_PASS : ST_FAIL, T_I_VIACLK, m, T_E_VIACLK);
	}
	t0 = ticks();
	while (R32(0x20C) == s0 && ticks() - t0 < 90) ;
	y = 1904 + R32(0x20C) / 31557600u;
	sfmt(m, sizeof m, T_V_YEAR, y, R32(0x20C) != s0 ? T_COUNTING : T_STOPPED);
	o_item(R32(0x20C) != s0 && y >= 1993 ? ST_PASS : ST_CHECK, T_I_RTC, m, T_E_RTC);
	(void)x;
}

static void pram(void)
{
	u8 p[256];
	char m[64];
	u32 i, sum = 0;
	if (mac_readxpram((256u << 16) | 0, p)) { o_item(ST_FAIL, T_I_PRAM, T_V_NOTREAD, T_E_PRAM); return; }
	for (i = 0; i < 256; i++) sum += p[i];
	sfmt(m, sizeof m, T_V_PRAM, p[12], p[13], p[14], p[15], R8(0x1F8), sum & 0xFFFF);
	o_item(p[12] == 'N' && p[13] == 'u' && p[14] == 'M' && p[15] == 'c' && R8(0x1F8) == 0xA8 ? ST_PASS : ST_FAIL, T_I_PRAM, m, T_E_PRAM);
}

static void softpower(void)
{
	int ok;
	u32 h = gestalt(0x68647772, &ok);
	o_item(ok && (h & (1u << 19)) ? ST_PASS : ST_CHECK, T_I_SOFTPWR, ok && (h & (1u << 19)) ? T_V_PRESENT : T_V_NOSOFT, T_E_SOFTPWR);
}

static void sound_chip(void)
{
	char m[32];
	u32 v;
	if (peek(ASC + 0x800, 1, &v)) { o_item(ST_FAIL, T_I_SNDCHIP, T_V_NOTREAD, T_E_EASC); return; }
	sfmt(m, sizeof m, T_V_HEX2, v);
	o_item((v & 0xF0) == 0xB0 ? ST_PASS : ST_CHECK, T_I_SNDCHIP, m, T_E_EASC);
}

static void scsi_bus(void)
{
	u32 id, n = 0, boot = 0;
	char m[48], x[32];
	for (id = 0; id < 7; id++) {
		u8 cdb[6] = { 0x12, 0, 0, 0, 36, 0 }, inq[37];
		u32 k;
		mset(inq, 0, sizeof inq);
		if (scsi_io(id, cdb, 6, inq, 36, 0)) continue;
		n++;
		if (id == C->scsi_id) boot = 1;
		for (k = 8; k < 36; k++) if (inq[k] < 32 || inq[k] > 126) inq[k] = '.';
		inq[36] = 0;
		o_line(T_L_SCSIDEV, id, inq[0] & 0x1F, (const char *)inq + 8);
	}
	sfmt(m, sizeof m, n == 1 ? T_V_DEV1 : T_V_DEVN, n);
	sfmt(x, sizeof x, T_E_SCSIBOOT, C->scsi_id);
	o_item(boot ? ST_PASS : ST_FAIL, T_I_SCSIBUS, m, x);
}

void check_run(void)
{
	o_head(T_H_MACHINE); machine(); ram_layout();
	o_head(T_H_CLOCK); clock(); pram(); softpower();
	o_head(T_H_SOUND); sound_chip();
	o_head(T_H_VIDEO); video_info(1);
	o_head(T_H_ADB); adb_rom(1);
	o_head(T_H_SCSI); scsi_bus();
	o_head(T_H_FLOPPY); swim_probe(1);
	o_head(T_H_SONIC); sonic_prom(1);
	o_head(T_H_NUBUS); nubus_scan(1);
}
