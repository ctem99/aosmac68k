/* Diagnostic run (level 2 of the machine reports; docs/diagnostics.md "Machine reports"): started from the
 * Early Startup Control (Hardware Diagnostic..., cart/bootmenu/bootmenu.c) before DOS starts. It
 * runs the Kickstart extension's own probes and writes "Diagnostics.txt" and "Diagnostics.bin" on the
 * HFS partition of the boot disk through the 53C96 (scsi.c scsi_diag), as the crash capture does.
 * Probes: the hand-off page, CPU and MMU registers, exec's memory list with its free-chunk sizes, a
 * RAM test of the largest free fast RAM block (address in address, $AAAAAAAA, $55555555, caches
 * pushed between write and read), VIA1/VIA2 registers and timer 2, both SCC channels' RR0, the sound
 * chip's version register, ADB traffic, the VIA1 tick rate against VIA1 T2 (frames_c), the SCSI bus
 * (INQUIRY, TEST UNIT READY, READ CAPACITY), the resident modules, every cell of the diagnostic table
 * (diag.h), the crash report entries and the RAM log tail. Registers read here have no read side
 * effects (VIA: Synertek/Rockwell 6522 data sheet, IFR/IER/ACR/PCR/DDR; SCC RR0: Z8530 manual; sound
 * chip $800 version: Linux asc.h). Structures: exec/execbase.i (MemList 322, ResModules $12C),
 * exec/memory.i (mh_Attributes 14, mh_First 16, mh_Lower 20, mh_Upper 24, mh_Free 28; mc_Next 0,
 * mc_Bytes 4), exec/resident.i (rt_Flags 10, rt_Version 11, rt_Type 12, rt_Pri 13, rt_Name 14). */
#include "vecs.h"
#include "diag.h"
#include "../report.h"

/* report strings (LANGUAGE.md LR-10): the diagnostics' string table */
#define G_TITLE   "Diagnostics (level 2: Kickstart extension, before DOS)"
#define G_SUB     "Written from the Early Startup Control; raw records in Diagnostics.bin."
#define G_H_HAND  "== Hand-off =="
#define G_H_CPU   "== CPU and MMU =="
#define G_H_MEM   "== Memory list =="
#define G_H_RAMT  "== RAM test =="
#define G_H_CHIPS "== Mac chips =="
#define G_H_TIME  "== Timer =="
#define G_H_ADB   "== ADB =="
#define G_H_SCSI  "== SCSI bus =="
#define G_H_RES   "== Resident modules =="
#define G_H_DX    "== Diagnostic table =="
#define G_H_CRASH "== Crash report entries =="
#define G_H_LOG   "== RAM log =="
#define G_H_SUM   "== Summary =="
#define G_H_END   "== End =="
#define G_NOHW    "Not read: hand-off page (no boot loader hand-off)"
#define G_FREE    " free, largest "
#define G_CHUNKS  ", chunks: "
#define G_TESTED  "Tested: "
#define G_ERRORS  ", errors: "
#define G_FIRST   ", first at "
#define G_EXP     " (expected "
#define G_GOT     ", read "
#define G_NORAM   "Not tested: RAM (no free fast RAM block of 64 KB)"
#define G_T2      ": timer 2 counting"
#define G_T2STOP  ": timer 2 stopped"
#define G_TICKS   "VIA1 ticks in 1 s: "
#define G_EXPECT  " (3917 expected at 783360 Hz / 200)"
#define G_ADBSR   "Shift register interrupts in 0.5 s: "
#define G_ID      "ID "
#define G_NODEV   ": no device"
#define G_TYPE    ": type "
#define G_READY   ", ready"
#define G_NREADY  ", not ready"
#define G_BLOCKS  ", blocks "
#define G_PART    "Part "
#define G_WORK    ": working"
#define G_DEF     ": defective"
#define G_ABS     ": not present"
#define G_NOENT   "No entries"
#define G_NOLOG   "Not recorded: RAM log (release build)"
#define G_NOTAB   "Not read: crash report entries (no report table)"

#define HWINFO ((volatile u32 *)0x00F7F000)
#define RTGINFO ((volatile u32 *)0x00F7F100)
#define L32(a) (*(volatile u32 *)(a))
#define W16(a) (*(volatile u16 *)(a))
#define B8(a)  (*(volatile u8 *)(a))
#define SYS L32(4)

extern u32 lvo_call(u32 base, s32 lvo, u32 *regs);        /* cart.S: regs d0, d1, a0, a1, a2, a3 */
static u32 ex(s32 lvo, u32 d0, u32 d1, u32 a0, u32 a1) { u32 r[6]; r[0] = d0; r[1] = d1; r[2] = a0; r[3] = a1; r[4] = r[5] = 0; return lvo_call(SYS, lvo, r); }
#define AllocMem(n, f) ex(-198, (n), (f), 0, 0)
#define FreeMem(p, n)  ex(-210, (n), 0, 0, (p))
#define AvailMem(f)    ex(-216, 0, (f), 0, 0)
#define Forbid()       ex(-132, 0, 0, 0, 0)
#define Permit()       ex(-138, 0, 0, 0, 0)
#define CacheClearU()  ex(-636, 0, 0, 0, 0)
extern volatile u32 ticks_c, frames_c, blog_pos;
extern volatile u32 adb_sr_c;
extern u8 blog_buf[];
extern struct dx_tab dx_tab;
int vecs_ram_addr(u32 a);
int scsi_diag(int id, const u8 *cdb, int clen, u8 *buf, u32 len, u8 *st);

static char *T; static u32 tn, tmax;
static u8 *D; static u32 dn, dmax;
static void ps(const char *s) { while (*s && tn < tmax) T[tn++] = *s++; }
static void pc(char c) { if (tn < tmax) T[tn++] = c; }
static void nl(void) { pc('\r'); }
static void line(const char *s) { ps(s); nl(); }
static void pd(u32 v) { char b[12]; int i = 0; do { b[i++] = (char)('0' + v % 10); v /= 10; } while (v); while (i--) pc(b[i]); }
static void psd(s32 v) { if (v < 0) { pc('-'); v = -v; } pd((u32)v); }
static void ph(u32 v, int n) { static const char h[] = "0123456789ABCDEF"; pc('$'); while (n--) pc(h[(v >> (4 * n)) & 15]); }
static void pstr(u32 s, u32 max) { u32 i; if (!s || !vecs_ram_addr(s)) { pc('?'); return; } for (i = 0; i < max && B8(s + i) && B8(s + i) != '\r' && B8(s + i) != '\n'; i++) pc(B8(s + i) >= 32 && B8(s + i) < 127 ? (char)B8(s + i) : '.'); }
static void drec(u32 tag, const void *src, u32 n)
{
	u32 i, m = (n + 3) & ~3u;
	if (dn + 8 + m > dmax) return;
	*(u32 *)(D + dn) = tag; *(u32 *)(D + dn + 4) = n;
	for (i = 0; i < m; i++) D[dn + 8 + i] = i < n ? ((const volatile u8 *)src)[i] : 0;
	dn += 8 + m;
}

/* CPU registers in supervisor mode (exec Supervisor, LVO -30): CACR TC VBR ITT0 ITT1 DTT0 DTT1 URP SRP
 * and RR0 of SCC channels B and A at IPL 7 */
void diag_ctl(u32 *out);
__asm__(
"	.globl	diag_ctl\n"
"diag_ctl:\n"
"	movem.l	%a5-%a6, -(%sp)\n"
"	move.l	12(%sp), %a0\n"
"	move.l	4.w, %a6\n"
"	lea	1f(%pc), %a5\n"
"	jsr	-30(%a6)\n"
"	movem.l	(%sp)+, %a5-%a6\n"
"	rts\n"
"1:	move.w	%sr, -(%sp)\n"
"	ori.w	#0x0700, %sr\n"
"	movec	%cacr, %d0\n	move.l	%d0, (%a0)+\n"
"	movec	%tc, %d0\n	move.l	%d0, (%a0)+\n"
"	movec	%vbr, %d0\n	move.l	%d0, (%a0)+\n"
"	movec	%itt0, %d0\n	move.l	%d0, (%a0)+\n"
"	movec	%itt1, %d0\n	move.l	%d0, (%a0)+\n"
"	movec	%dtt0, %d0\n	move.l	%d0, (%a0)+\n"
"	movec	%dtt1, %d0\n	move.l	%d0, (%a0)+\n"
"	movec	%urp, %d0\n	move.l	%d0, (%a0)+\n"
"	movec	%srp, %d0\n	move.l	%d0, (%a0)+\n"
"	moveq	#0, %d0\n"
"	move.b	0x50F0C020, %d0\n	move.l	%d0, (%a0)+\n"
"	move.b	0x50F0C022, %d0\n	move.l	%d0, (%a0)+\n"
"	move.w	(%sp)+, %sr\n"
"	rte\n");

enum { DR_MEM, DR_SCSI, DR_VIA1, DR_VIA2, DR_SCC, DR_SOUND, DR_ADB, DR_TIMER, DR_REPORT, DR_N };
enum { DRR_WORKING = 1, DRR_DEFECTIVE, DRR_ABSENT, DRR_SAVED, DRR_NOTSAVED };
static u8 *res;
static const char *const part_name[DR_N] = { "memory", "SCSI bus", "VIA1", "VIA2", "SCC", "sound chip", "ADB", "VIA1 tick", "report" };

static void wait_frames(u32 n) { u32 f = frames_c; while (frames_c - f < n) ; }

static void handoff(void)
{
	u32 i;
	line(G_H_HAND);
	if (HWINFO[0] != 0x414F5348) { line(G_NOHW); nl(); return; }
	for (i = 0; i < 64; i += 8) {
		u32 k;
		ps("  ["); pd(i); ps("]");
		for (k = 0; k < 8; k++) { pc(' '); ph(HWINFO[i + k], 8); }
		nl();
	}
	drec(0x4857494E, (const void *)0x00F7F000, 256);           /* 'HWIN' */
	drec(0x52544749, (const void *)0x00F7F100, 64);            /* 'RTGI' */
	nl();
}

static void cpu(void)
{
	u32 r[11], i;
	static const char nm[9][5] = { "CACR", "TC", "VBR", "ITT0", "ITT1", "DTT0", "DTT1", "URP", "SRP" };
	diag_ctl(r);
	line(G_H_CPU);
	for (i = 0; i < 9; i++) { ps(nm[i]); pc(' '); ph(r[i], 8); pc(i == 8 ? '\r' : ' '); }
	drec(0x43505520, r, sizeof r);                             /* 'CPU ' */
	nl();
	line(G_H_CHIPS);
	ps("SCC RR0: channel B "); ph(r[9], 2); ps(", channel A "); ph(r[10], 2); nl();
	res[DR_SCC] = (r[9] & 4) || (r[10] & 4) ? DRR_WORKING : DRR_DEFECTIVE;   /* Tx buffer empty on an idle channel */
	{
		static const u16 vr[7] = { 0x0000, 0x0400, 0x0600, 0x1600, 0x1800, 0x1A00, 0x1C00 };
		static const char vn[7][5] = { "IRB", "DDRB", "DDRA", "ACR", "PCR", "IFR", "IER" };
		u32 b, k;
		for (b = 0; b < 2; b++) {
			u32 base = b ? 0x50F02000 : 0x50F00000;
			u8 v[8];
			u8 t0, t1;
			ps(b ? "VIA2" : "VIA1"); pc(':');
			for (k = 0; k < 7; k++) { v[k] = B8(base + vr[k]); pc(' '); ps(vn[k]); pc(' '); ph(v[k], 2); }
			t0 = B8(base + 0x1000); wait_frames(1); t1 = B8(base + 0x1000);
			v[7] = (u8)(t0 != t1);
			ps(t0 != t1 ? G_T2 : G_T2STOP); nl();
			res[b ? DR_VIA2 : DR_VIA1] = t0 != t1 ? DRR_WORKING : DRR_DEFECTIVE;
			drec(b ? 0x56494132 : 0x56494131, v, 8);           /* 'VIA1', 'VIA2' */
		}
	}
	{
		u8 ver = B8(0x50F14800), mode = B8(0x50F14801);
		ps("Sound chip: version "); ph(ver, 2); ps(", mode "); ph(mode, 2); nl();
		res[DR_SOUND] = ver == 0x00 || ver == 0xFF ? DRR_ABSENT : DRR_WORKING;
	}
	nl();
}

static void memlist(void)
{
	static struct { u32 mh, lo, hi, fr, at, n, big, h[5]; char name[24]; } m[8];
	u32 nm = 0, nd, i, k;
	line(G_H_MEM);
	Forbid();
	for (nd = L32(SYS + 322); nd && L32(nd) && nm < 8; nd = L32(nd)) {
		u32 c, nc = 0;
		m[nm].mh = nd; m[nm].lo = L32(nd + 20); m[nm].hi = L32(nd + 24); m[nm].fr = L32(nd + 28); m[nm].at = W16(nd + 14);
		m[nm].big = 0; for (k = 0; k < 5; k++) m[nm].h[k] = 0;
		for (k = 0; k < 23 && vecs_ram_addr(L32(nd + 10) + k) && B8(L32(nd + 10) + k); k++) m[nm].name[k] = (char)B8(L32(nd + 10) + k);
		m[nm].name[k] = 0;
		for (c = L32(nd + 16); c && vecs_ram_addr(c) && nc < 100000; c = L32(c), nc++) {
			u32 b = L32(c + 4);
			if (b > m[nm].big) m[nm].big = b;
			m[nm].h[b < 64 ? 0 : b < 1024 ? 1 : b < 16384 ? 2 : b < 262144 ? 3 : 4]++;
		}
		m[nm].n = nc;
		nm++;
	}
	Permit();
	for (i = 0; i < nm; i++) {
		ps("\""); ps(m[i].name); ps("\" "); ph(m[i].lo, 8); pc('-'); ph(m[i].hi - 1, 8); ps(", attributes "); ph(m[i].at, 4); nl();
		ps("  "); pd(m[i].fr >> 10); ps(" KB"); ps(G_FREE); pd(m[i].big >> 10); ps(" KB"); ps(G_CHUNKS); pd(m[i].n);
		ps(" (<64 B "); pd(m[i].h[0]); ps(", <1 KB "); pd(m[i].h[1]); ps(", <16 KB "); pd(m[i].h[2]); ps(", <256 KB "); pd(m[i].h[3]); ps(", larger "); pd(m[i].h[4]); ps(")"); nl();
	}
	drec(0x4D454D4C, m, nm * sizeof m[0]);                     /* 'MEML' */
	nl();
}

static void ramtest(void)
{
	u32 size = AvailMem(4 | 0x20000), p, a, err = 0, fa = 0, fe = 0, fg = 0, pass;
	line(G_H_RAMT);
	if (size > 0x00800000 + 0x40000) size = 0x00800000; else if (size > 0x50000) size -= 0x40000; else size = 0;
	p = size ? AllocMem(size, 4) : 0;
	if (!p) { line(G_NORAM); res[DR_MEM] = DRR_ABSENT; nl(); return; }
	for (pass = 0; pass < 3; pass++) {
		for (a = p; a < p + size; a += 4) L32(a) = pass == 0 ? a : pass == 1 ? 0xAAAAAAAA : 0x55555555;
		CacheClearU();
		for (a = p; a < p + size; a += 4) {
			u32 e = pass == 0 ? a : pass == 1 ? 0xAAAAAAAA : 0x55555555, g = L32(a);
			if (g != e) { if (!err) { fa = a; fe = e; fg = g; } err++; }
		}
	}
	FreeMem(p, size);
	ps(G_TESTED); ph(p, 8); pc('-'); ph(p + size - 1, 8); ps(" ("); pd(size >> 10); ps(" KB, 3 patterns)"); ps(G_ERRORS); pd(err);
	if (err) { ps(G_FIRST); ph(fa, 8); ps(G_EXP); ph(fe, 8); ps(G_GOT); ph(fg, 8); pc(')'); }
	nl();
	{ u32 r[6]; r[0] = p; r[1] = size; r[2] = err; r[3] = fa; r[4] = fe; r[5] = fg; drec(0x52414D54, r, 24); }   /* 'RAMT' */
	res[DR_MEM] = err ? DRR_DEFECTIVE : DRR_WORKING;
	nl();
}

static void timer_adb(void)
{
	u32 t0, s0, t, s;
	line(G_H_TIME);
	wait_frames(1);
	t0 = ticks_c; s0 = adb_sr_c;
	wait_frames(50);
	t = ticks_c - t0; s = adb_sr_c - s0;
	ps(G_TICKS); pd(t); ps(G_EXPECT); nl();
	res[DR_TIMER] = t ? DRR_WORKING : DRR_DEFECTIVE;
	nl();
	line(G_H_ADB);
	ps(G_ADBSR); pd(s); nl();
	res[DR_ADB] = s ? DRR_WORKING : DRR_ABSENT;
	{ u32 r[2]; r[0] = t; r[1] = s; drec(0x54494D45, r, 8); }      /* 'TIME' */
	nl();
}

static void scsibus(void)
{
	u32 id, found = 0;
	line(G_H_SCSI);
	for (id = 0; id < 7; id++) {
		u8 cdb[10], inq[36], cap[8], st = 0xFF, rec[48];
		u32 k;
		int r;
		for (k = 0; k < 10; k++) cdb[k] = 0;
		for (k = 0; k < 36; k++) inq[k] = 0;
		cdb[0] = 0x12; cdb[4] = 36;
		r = scsi_diag((int)id, cdb, 6, inq, 36, &st);
		ps(G_ID); pd(id);
		if (r || st) { line(G_NODEV); continue; }
		found++;
		ps(G_TYPE); pd(inq[0] & 0x1F); ps(" \""); for (k = 8; k < 36; k++) pc(inq[k] >= 32 && inq[k] < 127 ? (char)inq[k] : '.'); pc('"');
		for (k = 0; k < 10; k++) cdb[k] = 0;
		r = scsi_diag((int)id, cdb, 6, 0, 0, &st);
		ps(!r && !st ? G_READY : G_NREADY);
		rec[0] = (u8)id; rec[1] = rec[2] = rec[3] = 0; for (k = 0; k < 36; k++) rec[4 + k] = inq[k];
		*(u32 *)(rec + 40) = *(u32 *)(rec + 44) = 0;
		if ((inq[0] & 0x1F) == 0 || (inq[0] & 0x1F) == 5 || (inq[0] & 0x1F) == 7) {
			for (k = 0; k < 10; k++) cdb[k] = 0;
			cdb[0] = 0x25;
			if (!scsi_diag((int)id, cdb, 10, cap, 8, &st) && !st) {
				ps(G_BLOCKS); pd(*(u32 *)cap + 1); ps(" x "); pd(*(u32 *)(cap + 4));
				*(u32 *)(rec + 40) = *(u32 *)cap + 1; *(u32 *)(rec + 44) = *(u32 *)(cap + 4);
			}
		}
		nl();
		drec(0x494E5120, rec, 48);                                 /* 'INQ ' */
	}
	res[DR_SCSI] = found ? DRR_WORKING : DRR_ABSENT;
	nl();
}

static void residents(void)
{
	u32 a = L32(SYS + 0x12C), k, n = 0;
	line(G_H_RES);
	for (k = 0; a && vecs_ram_addr(a) && k < 256; k++, a += 4) {
		u32 rt = L32(a);
		if (!rt) break;
		if (rt & 0x80000000) { a = (rt & 0x7FFFFFFF) - 4; continue; }
		ph(rt, 8); ps(" \""); pstr(L32(rt + 14), 40); ps("\" version "); pd(B8(rt + 11)); ps(", priority "); psd((signed char)B8(rt + 13));
		ps(", flags "); ph(B8(rt + 10), 2); ps(", type "); pd(B8(rt + 12)); nl();
		n++;
	}
	{ u32 r[1]; r[0] = n; drec(0x5245534D, r, 4); }               /* 'RESM': count */
	nl();
}

static void dxtable(void)
{
	u32 p, e;
	line(G_H_DX);
	if (dx_tab.magic != DX_MAGIC) { line(G_NOTAB); nl(); return; }
	for (p = 0; p < dx_tab.nparts; p++)
		for (e = 0; e < dx_tab.part[p].n; e++) {
			const struct dx_ent *x = &dx_tab.part[p].ent[e];
			u32 k, n = x->size ? (x->count > 8 ? 8 : x->count) : 1;
			ps("  "); pd(x->id); pc(':');
			for (k = 0; k < n; k++) {
				u32 a = x->addr + k * x->stride, v = !x->size ? a : x->size == 1 ? B8(a) : x->size == 2 ? W16(a) : L32(a);
				pc(' '); ph(v, x->size == 1 ? 2 : x->size == 2 ? 4 : 8);
			}
			if (x->size && x->count > 8) ps(" ...");
			nl();
			{ u8 r[40]; u32 kk; *(u16 *)r = x->id; r[2] = x->size; r[3] = x->count; *(u32 *)(r + 4) = x->addr;
			  for (kk = 0; kk < 32; kk++) r[8 + kk] = x->size && kk < (u32)x->size * n ? B8(x->addr + (kk / x->size) * x->stride + kk % x->size) : 0;
			  drec(0x44584345, r, 40); }                          /* 'DXCE' */
		}
	nl();
}

static u32 tab[128], blk[128];
static int tab_ok(void)
{
	u8 cdb[10], st = 0xFF;
	u32 i, s = 0, lba;
	if (HWINFO[0] != 0x414F5348 || !HWINFO[23]) return 0;
	lba = HWINFO[23] - 1;
	for (i = 0; i < 10; i++) cdb[i] = 0;
	cdb[0] = 0x28; cdb[2] = (u8)(lba >> 24); cdb[3] = (u8)(lba >> 16); cdb[4] = (u8)(lba >> 8); cdb[5] = (u8)lba; cdb[8] = 1;
	if (scsi_diag((int)HWINFO[16], cdb, 10, (u8 *)tab, 512, &st) || st || tab[0] != RPT_MAGIC) return 0;
	for (i = 0; i < 127; i++) s += tab[i];
	return tab[127] == ~s;
}
static struct rpt_ent *find_ent(u32 kind)
{
	u32 i;
	for (i = 0; i < tab[2] && i < RPT_MAXF; i++) if (RPT_ENT(tab, i)->kind == kind) return RPT_ENT(tab, i);
	return 0;
}
static int blocks_io(int write, u32 lba, u32 n, u8 *buf)
{
	u8 cdb[10], st = 0xFF;
	u32 i;
	for (i = 0; i < 10; i++) cdb[i] = 0;
	cdb[0] = write ? 0x2A : 0x28;
	cdb[2] = (u8)(lba >> 24); cdb[3] = (u8)(lba >> 16); cdb[4] = (u8)(lba >> 8); cdb[5] = (u8)lba; cdb[7] = (u8)(n >> 8); cdb[8] = (u8)n;
	return scsi_diag((int)HWINFO[16], cdb, 10, buf, n * 512, &st) || st;
}

static void crashes(int have)
{
	struct rpt_ent *t = have ? find_ent(RK_CRASH) : 0;
	u32 k, n = 0;
	line(G_H_CRASH);
	if (!t || !t->slots) { line(G_NOTAB); nl(); return; }
	for (k = 0; k < t->slots; k++) {
		const char *p = (const char *)blk;
		u32 i;
		if (blocks_io(0, t->lba + k * (t->blocks / t->slots), 1, (u8 *)blk)) continue;
		if (p[0] != 'C' || p[1] != 'r') continue;
		for (i = 0; i < 100 && p[i] != '\r'; i++) pc(p[i]);
		nl();
		n++;
	}
	if (!n) line(G_NOENT);
	nl();
}

/* runs the probes and writes the report; res[DR_N] gets the result per part (bootmenu.c shows it) */
int diag_run(u8 *result)
{
	u32 tsz = 32768, dsz = 65536, i;
	int have;
	struct rpt_ent *te, *be;
	res = result;
	for (i = 0; i < DR_N; i++) res[i] = 0;
	T = (char *)AllocMem(tsz, 0x10001); D = (u8 *)AllocMem(dsz, 0x10001);
	if (!T || !D) { if (T) FreeMem((u32)T, tsz); if (D) FreeMem((u32)D, dsz); res[DR_REPORT] = DRR_NOTSAVED; return -1; }
	tn = 0; tmax = tsz - 256; dn = 16; dmax = dsz;
	puts_("[diag] diagnostic run\n");
	line(G_TITLE); line(G_SUB); nl();
	handoff();
	cpu();
	memlist();
	ramtest();
	timer_adb();
	scsibus();
	residents();
	dxtable();
	have = tab_ok();
	crashes(have);
	line(G_H_LOG);
#ifdef RELEASE
	line(G_NOLOG);
#else
	{
		u32 p = blog_pos, n = p < 4096 ? p : 4096, k = p - n;
		if (k) while (k < p && blog_buf[k++ & (BLOG_SIZE - 1)] != '\n') ;
		for (; k < p; k++) { char c = (char)blog_buf[k & (BLOG_SIZE - 1)]; pc(c == '\n' ? '\r' : c); }
		n = p < BLOG_SIZE ? p : BLOG_SIZE;                          /* 'BLOG': the whole ring, oldest first */
		if (dn + 8 + n <= dmax) {
			*(u32 *)(D + dn) = 0x424C4F47; *(u32 *)(D + dn + 4) = n;
			for (k = 0; k < n; k++) D[dn + 8 + k] = blog_buf[(p - n + k) & (BLOG_SIZE - 1)];
			dn += 8 + ((n + 3) & ~3u);
		}
	}
#endif
	nl();
	te = have ? find_ent(RK_DIAG) : 0; be = have ? find_ent(RK_DIAG_BIN) : 0;
	res[DR_REPORT] = te ? DRR_SAVED : DRR_NOTSAVED;
	tmax = tsz - 1;
	line(G_H_SUM);
	for (i = 0; i < DR_N - 1; i++) {
		ps(G_PART); ps(part_name[i]);
		ps(res[i] == DRR_WORKING ? G_WORK : res[i] == DRR_DEFECTIVE ? G_DEF : G_ABS); nl();
	}
	line(G_H_END);
	*(u32 *)D = 0x44494147; *(u32 *)(D + 4) = 1; *(u32 *)(D + 8) = dn; *(u32 *)(D + 12) = 0;   /* 'DIAG', version */
	drec(0x454E4420, 0, 0);                                         /* 'END ' */
	if (te) {
		u32 sz = te->blocks * 512 < tsz ? te->blocks * 512 : tsz;
		for (i = tn; i < sz - 1; i++) T[i] = ' ';
		T[sz - 1] = '\r';
		if (blocks_io(1, te->lba, sz / 512, (u8 *)T)) res[DR_REPORT] = DRR_NOTSAVED;
		if (be && res[DR_REPORT] == DRR_SAVED) {
			u32 bs = be->blocks * 512 < dsz ? be->blocks * 512 : dsz;
			for (i = dn; i < bs; i++) D[i] = 0;
			if (blocks_io(1, be->lba, bs / 512, D)) res[DR_REPORT] = DRR_NOTSAVED;
		}
	}
	puts_(res[DR_REPORT] == DRR_SAVED ? "[diag] report written to Diagnostics.txt/.bin\n" : "[diag] report not written (no report table or SCSI error)\n");
	FreeMem((u32)T, tsz); FreeMem((u32)D, dsz);
	return 0;
}
