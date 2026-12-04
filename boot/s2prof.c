/* Mac profile (level 1 of the machine reports; docs/diagnostics.md "Machine reports"): what only the Mac ROM can
 * tell about the machine, collected by stage 2 before the takeover and written through the ROM File
 * Manager to "Mac profile.txt" and "Mac profile.bin" on the HFS partition of the boot disk, so Mac OS
 * and the host read it without AmigaOS. Started by P held at the Mac startup (KeyMap, SysEqu.a $174)
 * or by the report table flag RPT_F_PROFILE_ALWAYS (report.h).
 * Sources: SuperMario Interfaces/AIncludes: GestaltEqu.a (selectors, 'hdwr' bits), Slots.a (SpBlock
 * fields, selectors sReadByte 0, sReadWord 1, sReadLong 2, sGetCString 3, sFindStruct 6, sReadStruct 7,
 * sGetsRsrc $0B, sReadInfo $10, sReadFHeader $13, sDisposePtr $17; flags fall 0, fnext 2; GetsRsrc
 * returns spParamData 0 enabled / 1 disabled: OS/SlotMgr/SlotMgr.a 2173-2208), ROMDefs.a (sRsrc ids:
 * sRsrcType 1, sRsrcName 2, hwDevId 6, sRsrcFlags 7, MinorBaseOS 10, MinorLength 11, MajorBaseOS 12,
 * MajorLength 13; video mode lists $80.., mVidParams 1, mDevType 3), Video.a (VPBlock: vpBaseOffset 0,
 * vpRowBytes 4, vpBounds 6, vpPixelSize 32), SysErr.a (error codes), FSEqu.a (IOParam: ioResult 16,
 * ioNamePtr 18, ioVRefNum 22, ioRefNum 24, ioPermssn 27, ioMisc 28, ioBuffer 32, ioReqCount 36,
 * ioActCount 40, ioPosMode 44, ioPosOffset 46), SysEqu.a (low memory), Inside Macintosh: Devices
 * (ADB Manager: CountADBs, GetIndADB, ADBDataBlock; SCSI Manager), Operating System Utilities
 * (ReadXPRam), Guide to the Macintosh Family Hardware (ROM checksum: the sum of the ROM's 16-bit words
 * after the first long, which holds it). Position independent like the rest of stage 2. */
typedef unsigned char u8; typedef unsigned short u16; typedef unsigned int u32; typedef short s16; typedef int s32;
#include "report.h"
#include "caps.h"
/* Built for the 68000 (-mcpu=68000) like gate.c, so the profile runs on every Mac that reaches the
 * loader: byte buffers read with word and long casts are long aligned (the 68000 takes an address
 * error on odd word addresses, MC68000UM 6.3.4); traps a ROM lacks are skipped (gate.c gate_trap). */
#define AL __attribute__((aligned(4)))
extern int gate_trap(u32 trap);
extern u32 gate_gestalt(u32 sel);
extern u32 gate_romsize(void);
extern void gate_model(char *d);
extern int gate_ok(void);
extern int gate_sumok(void);

/* report strings (LANGUAGE.md LR-10): the profile's string table */
#define T_TITLE    "Mac profile (level 1: Mac ROM, before AmigaOS starts)"
#define T_SUB      "Written by the boot loader under the Mac ROM; raw records in Mac profile.bin."
#define T_H_MACH   "== Machine =="
#define T_H_GEST   "== Gestalt =="
#define T_H_ROM    "== ROM =="
#define T_H_LOWM   "== Low memory =="
#define T_H_SLOTS  "== Slots =="
#define T_H_SRSRC  "== sResources =="
#define T_H_VIDEO  "== Video modes =="
#define T_H_PRAM   "== PRAM =="
#define T_H_ADB    "== ADB devices =="
#define T_H_SCSI   "== SCSI bus =="
#define T_H_END    "== End =="
#define T_MACHINE  "Machine: "
#define T_GESTALT  "Gestalt machine type "
#define T_UNKNOWN  "unknown"
#define T_CPU      "Processor: "
#define T_FPU      ", FPU: "
#define T_MMU      ", MMU: "
#define T_RAM      "RAM: "
#define T_LRAM     " KB physical, logical "
#define T_KB       " KB"
#define T_CLOCK    "Mac clock: "
#define T_STARTKEY "Started by: "
#define T_KEYP     "P held at the Mac startup"
#define T_ALWAYS   "report table setting (every startup)"
#define T_BOOTID   "Boot SCSI ID: "
#define T_ERRWORD  "error "
#define T_NOTREAD  "Not read: "
#define T_ROMBASE  "ROM base: "
#define T_ROMVER   ", version word "
#define T_ROMSIZE  ", size "
#define T_CKSTORED "Checksum stored: "
#define T_CKCALC   ", calculated: "
#define T_CKOK     " (matches)"
#define T_CKBAD    " (does not match: ROM damaged or patched)"
#define T_SLOT     "Slot "
#define T_SINFO    ": state "
#define T_INITST   ", init status "
#define T_LANES    ", byte lanes "
#define T_ROMADDR  ", declaration ROM top "
#define T_FHDR     "  Format header: directory offset "
#define T_FHLEN    ", length "
#define T_FHCRC    ", CRC "
#define T_FHREV    ", revision "
#define T_FHFMT    ", format "
#define T_FHPAT    ", test pattern "
#define T_SR       " sRsrc "
#define T_SRTYPE   " type "
#define T_SRDIS    " (disabled)"
#define T_SRREF    " driver refnum "
#define T_SRHW     " hwDevId "
#define T_SRFLAGS  " flags "
#define T_MINOR    "  Minor base "
#define T_MAJOR    "  Major base "
#define T_LEN      " length "
#define T_MODE     " mode "
#define T_ROW      " row "
#define T_VRAMNEED " needs "
#define T_PRAMAT   "Startup device ($78): "
#define T_PRAM8A   ", $8A (addressing mode): "
#define T_ADBN     "Devices: "
#define T_ADBDEV   "Address "
#define T_ADBORIG  ": original address "
#define T_ADBHID   ", handler ID "
#define T_ID       "ID "
#define T_TYPE     ": type "
#define T_RMB      " removable"
#define T_BLOCKS   ", blocks "
#define T_BSIZE    " x "
#define T_TUR      ", TEST UNIT READY: "
#define T_READY    "ready"
#define T_NOTREADY "status "
#define T_NODEV    ": no device"
#define T_SELF     ": host adapter (the Mac)"
#define T_TRUNC    "Not written: rest of the Mac profile (file full)"
#define T_LOADER   "Loader: "
#define T_SUPP     "supported model, Kickstart started after the profile"
#define T_NOSUPP   "not supported yet, the Mac starts from its next disk"
#define T_CPUFLAG  " (CPUFlag)"
#define R_NOTRAP   "trap not in this ROM"
#define R_NOSCAN   "SCSI ID (model not supported yet)"
#define R_NODEF    "selector not defined"
#define R_EMPTY    "no card in the slot"
#define R_CRC      "declaration data CRC failure"
#define R_FORMAT   "format header not Apple's"
#define R_DISABLED "slot disabled"
#define R_BUSERR   "bus error"
#define R_SCSIGET  "SCSI bus busy"
#define R_SCSIIO   "SCSI command not completed"
#define R_STATUS   "SCSI status "
#define R_NOMEM    "no memory"
#define R_SLOTERR  "Slot Manager error "

#define LM8(a)  (*(volatile u8 *)(a))
#define LM16(a) (*(volatile u16 *)(a))
#define LM32(a) (*(volatile u32 *)(a))

extern long mac_gestalt(u32 sel, u32 *resp);
extern long mac_slot(u32 selector, void *spb);
extern long scsi_io(u32 id, const u8 *cdb, u32 cdblen, void *buf, u32 len, u32 write);
extern long mac_file(u32 op, void *pb);         /* stage2.S: 0 Open, 1 Close, 2 Write, 3 Create, 4 GetEOF, 5 FlushVol */
extern void s2_log(const char *s);                 /* stage2.c: the console (nothing in RELEASE); 68040 code */
int s2_console;              /* set by stage2.c stage2_main (a 68040 is there); here, within reach of this code's 16-bit PC offsets */
static void plog(const char *s) { if (s2_console) s2_log(s); }
extern long mac_readxpram(u32 cnt_start, void *buf);
extern long mac_initfs(u32 fcbs);
extern long mac_countadbs(void);
extern long mac_getindadb(u32 index, void *blk);

static char *T; static u32 tn, tmax;            /* profile text (Mac text, CR line ends) */
static u8 *D; static u32 dn, dmax;              /* dump records */

static void ps(const char *s) { while (*s && tn < tmax) T[tn++] = *s++; }
static void pc(char c) { if (tn < tmax) T[tn++] = c; }
static void nl(void) { pc('\r'); }
static void pd(u32 v) { char b[12]; int i = 0; do { b[i++] = (char)('0' + v % 10); v /= 10; } while (v); while (i--) pc(b[i]); }
static void pd2(u32 v) { if (v < 10) pc('0'); pd(v); }
static void psd(s32 v) { if (v < 0) { pc('-'); v = -v; } pd((u32)v); }
static void ph(u32 v, int n) { static const char h[] = "0123456789ABCDEF"; pc('$'); while (n--) pc(h[(v >> (4 * n)) & 15]); }
static void line(const char *s) { ps(s); nl(); }
static void head(const char *s) { plog(s); line(s); }   /* section header; on the console too, so a hang shows where */
static void pchars(const u8 *p, u32 n) { u32 i; for (i = 0; i < n; i++) pc(p[i] >= 32 && p[i] < 127 ? (char)p[i] : '.'); }
static void pos4(u32 v) { pc((char)(v >> 24)); pc((char)(v >> 16)); pc((char)(v >> 8)); pc((char)v); }
static void hexrow(const u8 *p, u32 n, u32 addr)
{
	u32 i;
	ps("  "); ph(addr, 4); ps(":");
	for (i = 0; i < n; i++) { static const char h[] = "0123456789ABCDEF"; pc(' '); pc(h[p[i] >> 4]); pc(h[p[i] & 15]); }
	nl();
}

/* dump record: tag, length, data padded to a long (docs/diagnostics.md "Machine reports") */
static void drec(u32 tag, const void *p, u32 n)
{
	const u8 *s = (const u8 *)p;
	u32 i, m = (n + 3) & ~3u;
	if (dn + 8 + m > dmax) return;
	for (i = 0; i < 4; i++) D[dn + i] = (u8)(tag >> (24 - 8 * i));
	for (i = 0; i < 4; i++) D[dn + 4 + i] = (u8)(n >> (24 - 8 * i));
	for (i = 0; i < m; i++) D[dn + 8 + i] = i < n ? s[i] : 0;
	dn += 8 + m;
}
static void drec3(u32 tag, u32 a, u32 b, u32 c) { u32 v[3]; v[0] = a; v[1] = b; v[2] = c; drec(tag, v, 12); }
static void notrap(const char *what) { ps(T_NOTREAD); ps(what); ps(" ("); ps(R_NOTRAP); ps(")"); nl(); nl(); }

static void reason_slot(s32 e)
{
	if (e == -300) ps(R_EMPTY); else if (e == -301) ps(R_CRC); else if (e == -302) ps(R_FORMAT);
	else if (e == -305) ps(R_DISABLED); else if (e == -308) ps(R_BUSERR); else { ps(R_SLOTERR); psd(e); }
}

/* ---- Gestalt ---- */
static const u32 gsel[] = { 0x6D616368, 0x726F6D76, 0x726F6D20, 0x70726F63, 0x63707574, 0x66707520, 0x6D6D7520,
	0x72616D20, 0x6C72616D, 0x6C6D656D, 0x7067737A, 0x61646472, 0x68647772, 0x6B626420, 0x736E6420, 0x73637369,
	0x73657220, 0x736C6F74, 0x736C7463, 0x736C7431, 0x69647370, 0x73797361, 0x76696131, 0x76696132, 0x73636372,
	0x73636377, 0x71642020, 0x746D6772, 0x6D697363, 0x70727479, 0x706F7772, 0x6F732020, 0x66732020, 0x766D2020,
	0x73797376, 0x76657273 };
static u32 gval(u32 sel) { return gate_gestalt(sel); }

static void gestalt(void)
{
	u32 i;
	head(T_H_GEST);
	if (!gate_trap(0xA1AD)) { notrap("Gestalt"); return; }
	for (i = 0; i < sizeof gsel / sizeof gsel[0]; i++) {
		u32 r = 0;
		long e = mac_gestalt(gsel[i], &r);
		pc('\''); pos4(gsel[i]); ps("': ");
		if (e) { ps(T_NOTREAD); ps("'"); pos4(gsel[i]); ps("' ("); if (e == -5551) ps(R_NODEF); else { ps(T_ERRWORD); psd((s32)e); } ps(")"); }
		else {
			ph(r, 8);
			if (gsel[i] == 0x68647772) {           /* 'hdwr' bits */
				static const u8 bit[] = { 0, 1, 3, 4, 7, 19, 21, 22, 24 };
				static const char nm[][16] = { "VIA1", "VIA2", "ASC", "SCC", "SCSI", "soft power off", "53C96 internal", "53C96 external", "Universal ROM" };
				u32 k, first = 1;
				ps(" (");
				for (k = 0; k < sizeof bit; k++) if (r & (1u << bit[k])) { if (!first) ps(", "); ps(nm[k]); first = 0; }
				ps(")");
			}
		}
		nl();
		drec3(0x47455354, gsel[i], (u32)e, r);    /* 'GEST' */
	}
	nl();
}

/* ---- Slot Manager ---- */
static u8 spb[64] AL;
#define SPL(o) (*(u32 *)(spb + (o)))
#define SPW(o) (*(u16 *)(spb + (o)))
static void spb_clear(void) { u32 i; for (i = 0; i < sizeof spb; i++) spb[i] = 0; }
static long slot(u32 sel) { return (s16)mac_slot(sel, spb); }
static int sread(u32 sp, u8 id, u32 sel, u32 *out)
{
	SPL(4) = sp; spb[0x32] = id;
	if (slot(sel)) return 0;
	*out = SPL(0);
	return 1;
}

static void slots(void)
{
	static const u8 sl[] = { 0, 9, 10, 11, 12, 13, 14 };
	u32 i;
	head(T_H_SLOTS);
	if (!gate_trap(0xA06E)) { notrap("Slot Manager"); return; }
	for (i = 0; i < sizeof sl; i++) {
		u8 info[32] AL, fh[20] AL;
		long e;
		u32 k;
		for (k = 0; k < sizeof info; k++) info[k] = 0;
		spb_clear(); spb[0x31] = sl[i]; SPL(0) = (u32)info;
		e = slot(0x10);                                    /* sReadInfo */
		ps(T_SLOT); pd(sl[i]);
		if (e) { ps(": "); ps(T_NOTREAD); ps("sInfo ("); reason_slot((s32)e); ps(")"); nl(); continue; }
		ps(T_SINFO); pd(info[8]); ps(T_INITST); psd(*(s16 *)(info + 4)); ps("/"); psd(*(s16 *)(info + 6));
		ps(T_LANES); ph(info[9], 2); ps(T_ROMADDR); ph(*(u32 *)(info + 16), 8); nl();
		{ u8 rec[28] AL; rec[0] = sl[i]; rec[1] = rec[2] = rec[3] = 0; for (k = 0; k < 24; k++) rec[4 + k] = info[k]; drec(0x53494E46, rec, 28); }   /* 'SINF' */
		if (*(s16 *)(info + 4)) { ps("  "); ps(T_NOTREAD); ps("format header ("); reason_slot(*(s16 *)(info + 4)); ps(")"); nl(); continue; }
		for (k = 0; k < sizeof fh; k++) fh[k] = 0;
		spb_clear(); spb[0x31] = sl[i]; SPL(0) = (u32)fh;
		e = slot(0x13);                                    /* sReadFHeader */
		if (e) { ps("  "); ps(T_NOTREAD); ps("format header ("); reason_slot((s32)e); ps(")"); nl(); continue; }
		ps(T_FHDR); ph(*(u32 *)fh, 8); ps(T_FHLEN); ph(*(u32 *)(fh + 4), 8); ps(T_FHCRC); ph(*(u32 *)(fh + 8), 8);
		ps(T_FHREV); pd(fh[12]); ps(T_FHFMT); pd(fh[13]); ps(T_FHPAT); ph(*(u32 *)(fh + 14), 8); ps(T_LANES); ph(fh[19], 2); nl();
		{ u8 rec[24] AL; rec[0] = sl[i]; rec[1] = rec[2] = rec[3] = 0; for (k = 0; k < 20; k++) rec[4 + k] = fh[k]; drec(0x46484452, rec, 24); }  /* 'FHDR' */
	}
	nl();
}

/* mode m ($80..) of video sResource rs in slot s: its VPBlock (46 bytes) and mDevType; -1 = no such
 * mode (the list ends), 1 = the mode without readable parameters, 0 = read */
static int vparams(u8 s, u32 rs, u32 m, u8 *vpb, u32 *dev)
{
	u32 k, ml;
	spb_clear(); spb[0x31] = s; SPL(4) = rs; spb[0x32] = (u8)m;
	if (slot(0x06)) return -1;                         /* sFindStruct: the mode list */
	ml = SPL(4);
	spb[0x32] = 3;
	*dev = 0;
	if (!slot(0x01)) *dev = SPL(0) & 0xFFFF;           /* sReadWord: mDevType */
	SPL(4) = ml; spb[0x32] = 1;
	if (slot(0x06)) return 1;                          /* sFindStruct: mVidParams */
	for (k = 0; k < 64; k++) vpb[k] = 0;
	SPL(0) = (u32)vpb; SPL(8) = 46;
	if (slot(0x07)) return 1;                          /* sReadStruct */
	return 0;
}

static void video_modes(u8 s, u8 id, u32 rs, u32 vram)
{
	u32 m;
	for (m = 0x80; m < 0x88; m++) {
		u8 vpb[64] AL, rec[52] AL;
		u32 k, w, h, d, row, off, dev = 0;
		int r = vparams(s, rs, m, vpb, &dev);
		if (r < 0) break;
		if (r) continue;
		off = *(u32 *)(vpb + 4); row = *(u16 *)(vpb + 8) & 0x3FFF;
		h = (u32)(*(s16 *)(vpb + 14) - *(s16 *)(vpb + 10)); w = (u32)(*(s16 *)(vpb + 16) - *(s16 *)(vpb + 12));
		d = *(u16 *)(vpb + 36);
		ps(T_SLOT); pd(s); ps(T_SR); ph(id, 2); ps(T_MODE); ph(m, 2); ps(": "); pd(w); ps("x"); pd(h); ps("x"); pd(d);
		ps(T_ROW); pd(row); ps(T_VRAMNEED); pd((off + row * h) >> 10); ps(T_KB);
		if (vram) { ps(" / "); pd(vram >> 10); ps(T_KB); }
		ps(", mDevType "); pd(dev); nl();
		rec[0] = s; rec[1] = id; rec[2] = (u8)m; rec[3] = (u8)dev;
		for (k = 0; k < 46; k++) rec[4 + k] = vpb[k];
		rec[50] = rec[51] = 0;
		drec(0x56504220, rec, 52);                         /* 'VPB ' */
	}
}

#define MAXSR 48
static struct { u8 slot, id, dis; u16 cat, ct, sw, hw; u32 sp; s16 ref; } sr[MAXSR];
static u32 nsr;

static void sr_scan(void)                              /* every sResource, disabled ones too, into sr[] */
{
	nsr = 0;
	if (!gate_trap(0xA06E)) return;                    /* no Slot Manager in this ROM: no sResources */
	spb_clear();
	while (nsr < MAXSR) {
		SPL(0x18) = 5;                                     /* fall | fnext: every slot, disabled ones too */
		if (slot(0x0B)) break;                             /* sGetsRsrc */
		sr[nsr].slot = spb[0x31]; sr[nsr].id = spb[0x32]; sr[nsr].dis = (u8)SPL(0x18);
		sr[nsr].cat = SPW(0x28); sr[nsr].ct = SPW(0x2A); sr[nsr].sw = SPW(0x2C); sr[nsr].hw = SPW(0x2E);
		sr[nsr].sp = SPL(4); sr[nsr].ref = (s16)SPW(0x26);
		nsr++;
	}
}

static void srsrc(void)
{
	u32 i;
	head(T_H_SRSRC);
	if (!gate_trap(0xA06E)) { notrap("Slot Manager"); return; }
	sr_scan();
	for (i = 0; i < nsr; i++) {
		u32 v, name = 0, k;
		u8 rec[20] AL;
		ps(T_SLOT); pd(sr[i].slot); ps(T_SR); ph(sr[i].id, 2); ps(T_SRTYPE);
		ph(sr[i].cat, 4); pc('/'); ph(sr[i].ct, 4); pc('/'); ph(sr[i].sw, 4); pc('/'); ph(sr[i].hw, 4);
		spb_clear(); spb[0x31] = sr[i].slot;
		if (sread(sr[i].sp, 2, 0x03, &name) && name) { ps(" \""); for (k = 0; k < 40 && LM8(name + k); k++) pc((char)LM8(name + k)); ps("\""); }
		if (sr[i].dis) ps(T_SRDIS);
		if (sr[i].ref) { ps(T_SRREF); psd(sr[i].ref); }
		if (sread(sr[i].sp, 6, 0x00, &v)) { ps(T_SRHW); pd(v & 0xFF); }
		if (sread(sr[i].sp, 7, 0x01, &v)) { ps(T_SRFLAGS); ph(v & 0xFFFF, 4); }
		nl();
		{
			u32 b = 0, l = 0;
			int hb = sread(sr[i].sp, 10, 0x02, &b), hl = sread(sr[i].sp, 11, 0x02, &l);
			if (hb || hl) { ps(T_MINOR); ph(b, 8); ps(T_LEN); ph(l, 8); nl(); }
			hb = sread(sr[i].sp, 12, 0x02, &b); hl = sread(sr[i].sp, 13, 0x02, &l);
			if (hb || hl) { ps(T_MAJOR); ph(b, 8); ps(T_LEN); ph(l, 8); nl(); }
		}
		rec[0] = sr[i].slot; rec[1] = sr[i].id; rec[2] = sr[i].dis; rec[3] = 0;
		*(u16 *)(rec + 4) = sr[i].cat; *(u16 *)(rec + 6) = sr[i].ct; *(u16 *)(rec + 8) = sr[i].sw; *(u16 *)(rec + 10) = sr[i].hw;
		*(u32 *)(rec + 12) = sr[i].sp; *(u16 *)(rec + 16) = (u16)sr[i].ref; rec[18] = rec[19] = 0;
		drec(0x53525343, rec, 20);                          /* 'SRSC' */
	}
	nl();
	head(T_H_VIDEO);
	for (i = 0; i < nsr; i++) {
		u32 vram = 0;
		if (sr[i].cat != 3 || sr[i].ct != 1) continue;     /* catDisplay / typVideo */
		spb_clear(); spb[0x31] = sr[i].slot;
		if (!sread(sr[i].sp, 11, 0x02, &vram)) vram = 0;
		video_modes(sr[i].slot, sr[i].id, sr[i].sp, vram);
	}
	nl();
}

/* ---- ROM, low memory, PRAM, ADB, SCSI ---- */
static void date(u32 s)
{
	/* seconds since 1 January 1904 (Inside Macintosh: Operating System Utilities, "Date and Time") */
	u32 days = s / 86400, r = s % 86400, y = 1904, m = 0;
	static const u8 ml[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
	for (;;) { u32 yl = (y % 4 == 0 && (y % 100 != 0 || y % 400 == 0)) ? 366 : 365; if (days < yl) break; days -= yl; y++; }
	for (m = 0; m < 12; m++) {
		u32 l = ml[m] + (m == 1 && (y % 4 == 0 && (y % 100 != 0 || y % 400 == 0)));
		if (days < l) break;
		days -= l;
	}
	pd(y); pc('-'); pd2(m + 1); pc('-'); pd2(days + 1); pc(' ');
	pd2(r / 3600); pc(':'); pd2(r / 60 % 60); pc(':'); pd2(r % 60);
}

static void machine(int always, u32 scsi_id)
{
	u32 m = gval(0x6D616368), p = gval(0x70726F63), f = gval(0x66707520), mm = gval(0x6D6D7520), g = gate_trap(0xA1AD);
	char model[64];
	/* char arrays, not pointer tables: stage 2 is position independent (no absolute data) */
	static const char pn[][8] = { "?", "68000", "68010", "68020", "68030", "68040" };
	static const char fn[][16] = { "none", "68881", "68882", "68040 built-in" };
	static const char mn[][16] = { "none", "Mac II AMU", "68851", "68030 built-in", "68040 built-in" };
	head(T_H_MACH);
	gate_model(model);
	ps(T_MACHINE); ps(model);
	if (g) { ps(" ("); ps(T_GESTALT); pd(m); ps(")"); }
	nl();
	if (g) { ps(T_CPU); ps(p < 6 ? pn[p] : T_UNKNOWN); ps(T_FPU); ps(f < 4 ? fn[f] : T_UNKNOWN); ps(T_MMU); ps(mm < 5 ? mn[mm] : T_UNKNOWN); nl(); }
	else { u32 c = LM8(0x12F); ps(T_CPU); ps(c < 5 ? pn[c + 1] : T_UNKNOWN); ps(T_CPUFLAG); nl(); }
	if (g) { ps(T_RAM); pd(gval(0x72616D20) >> 10); ps(T_LRAM); pd(gval(0x6C72616D) >> 10); ps(T_KB); nl(); }
	else { ps(T_RAM); pd(LM32(0x108) >> 10); ps(T_KB); ps(" (MemTop)"); nl(); }
	ps(T_LOADER); ps(gate_ok() ? T_SUPP : T_NOSUPP); nl();
	ps(T_CLOCK); date(LM32(0x20C)); nl();
	ps(T_BOOTID); pd(scsi_id); nl();
	ps(T_STARTKEY); ps(always ? T_ALWAYS : T_KEYP); nl();
	nl();
}

static void rom(void)
{
	u32 base = LM32(0x2AE), size = gate_romsize(), sum = 0, a;
	head(T_H_ROM);
	if (!size) size = 0x100000;
	ps(T_ROMBASE); ph(base, 8); ps(T_ROMVER); ph(LM16(base + 8), 4); ps(T_ROMSIZE); pd(size >> 10); ps(T_KB); nl();
	for (a = 4; a < size; a += 2) sum += LM16(base + a);
	ps(T_CKSTORED); ph(LM32(base), 8); ps(T_CKCALC); ph(sum, 8); ps(sum == LM32(base) ? T_CKOK : T_CKBAD); nl();
	drec(0x524F4D48, (const void *)base, 256);                 /* 'ROMH': the ROM header */
	drec3(0x524F4D43, LM32(base), sum, size);                  /* 'ROMC': stored, calculated, size */
	nl();
}

static void lowmem(void)
{
	static const struct { u16 a; u8 n; char name[13]; } lm[] = {
		{ 0x108, 4, "MemTop" }, { 0x10C, 4, "BufPtr" }, { 0x12F, 1, "CPUFlag" }, { 0x172, 1, "MBState" },
		{ 0x1D4, 4, "VIA" }, { 0x1D8, 4, "SCCRd" }, { 0x1DC, 4, "SCCWr" }, { 0x20C, 4, "Time" }, { 0x210, 2, "BootDrive" },
		{ 0x28E, 2, "ROM85" }, { 0x2A6, 4, "SysZone" }, { 0x2AA, 4, "ApplZone" }, { 0x2AE, 4, "ROMBase" },
		{ 0x824, 4, "ScrnBase" }, { 0x8A4, 4, "MainDevice" }, { 0xB22, 2, "HWCfgFlags" }, { 0xC00, 4, "SCSIBase" },
		{ 0xCB2, 1, "MMU32Bit" }, { 0xCEC, 4, "VIA2" } };
	u32 i;
	head(T_H_LOWM);
	for (i = 0; i < sizeof lm / sizeof lm[0]; i++) {
		u32 a = lm[i].a, v = lm[i].n == 4 ? LM32(a) : lm[i].n == 2 ? LM16(a) : LM8(a);
		ps(lm[i].name); ps(" ("); ph(lm[i].a, 3); ps("): "); ph(v, 2 * lm[i].n); nl();
	}
	ps("KeyMap ($174):"); for (i = 0; i < 16; i++) { pc(' '); ph(LM8(0x174 + i), 2); } nl();
	drec(0x4C4F574D, (const void *)0, 0x2000);                 /* 'LOWM': $0000-$1FFF */
	nl();
}

static void pram(void)
{
	u8 b[256] AL;
	u32 i;
	head(T_H_PRAM);
	if (!gate_trap(0xA051)) { notrap("PRAM"); return; }
	for (i = 0; i < 256; i++) b[i] = 0;
	if (mac_readxpram(256u << 16, b)) { ps(T_NOTREAD); line("PRAM"); nl(); return; }
	ps(T_PRAMAT); ph(*(u32 *)(b + 0x78), 8); ps(T_PRAM8A); ph(b[0x8A], 2); nl();
	for (i = 0; i < 256; i += 16) hexrow(b + i, 16, i);
	drec(0x5052414D, b, 256);                                  /* 'PRAM' */
	nl();
}

static void adb(void)
{
	long n, i;
	head(T_H_ADB);
	if (!gate_trap(0xA077)) { notrap("ADB devices"); return; }
	n = mac_countadbs();
	ps(T_ADBN); psd((s32)n); nl();
	for (i = 1; i <= n && i < 16; i++) {
		u8 blk[12] AL, rec[16] AL;
		long a;
		u32 k;
		for (k = 0; k < sizeof blk; k++) blk[k] = 0;
		a = mac_getindadb((u32)i, blk);
		if (a < 0) { ps(T_NOTREAD); ps("ADB device "); pd((u32)i); ps(" ("); ps(T_ERRWORD); psd((s32)a); ps(")"); nl(); continue; }
		ps(T_ADBDEV); pd((u32)a & 15); ps(T_ADBORIG); pd(blk[1]); ps(T_ADBHID); pd(blk[0]); nl();
		rec[0] = (u8)i; rec[1] = (u8)a; rec[2] = rec[3] = 0;
		for (k = 0; k < 10; k++) rec[4 + k] = blk[k];
		rec[14] = rec[15] = 0;
		drec(0x41444220, rec, 16);                         /* 'ADB ' */
	}
	nl();
}

static void scsi_reason(long e)
{
	if (e == -1) ps(R_SCSIGET); else if (e > 0) { ps(R_STATUS); ph((u32)e, 2); } else ps(R_SCSIIO);
}

static void scsi(u32 self_id)
{
	u32 id;
	head(T_H_SCSI);
	for (id = 0; id < 8; id++) {
		u8 cdb[10] AL, inq[36] AL, cap[8] AL, rec[48] AL;
		long e;
		u32 k;
		ps(T_ID); pd(id);
		if (id == 7) { line(T_SELF); continue; }
		/* outside the supported family only the boot disk, which stage 1 has read through the same calls:
		 * MAME's Quadra 900/950 stop with a bus error in the SCSI Manager on the other IDs in 24-bit mode */
		if (!gate_ok() && id != self_id) { ps(": "); ps(T_NOTREAD); line(R_NOSCAN); continue; }
		for (k = 0; k < 10; k++) cdb[k] = 0;
		for (k = 0; k < 36; k++) inq[k] = 0;
		cdb[0] = 0x12; cdb[4] = 36;                        /* INQUIRY */
		e = scsi_io(id, cdb, 6, inq, 36, 0);
		if (e == -2) { line(T_NODEV); continue; }
		if (e && e != -4) { ps(": "); ps(T_NOTREAD); ps("INQUIRY ("); scsi_reason(e); ps(")"); nl(); continue; }
		ps(T_TYPE); pd(inq[0] & 0x1F); if (inq[1] & 0x80) ps(T_RMB); ps(" \""); pchars(inq + 8, 28); ps("\"");
		if (id == self_id) ps(" (boot disk)");
		rec[0] = (u8)id; rec[1] = rec[2] = rec[3] = 0;
		for (k = 0; k < 36; k++) rec[4 + k] = inq[k];
		for (k = 0; k < 10; k++) cdb[k] = 0;
		e = scsi_io(id, cdb, 6, 0, 0, 0);                  /* TEST UNIT READY */
		ps(T_TUR); if (e) { ps(T_NOTREADY); if (e > 0) ph((u32)e, 2); else psd((s32)e); } else ps(T_READY);
		*(u32 *)(rec + 40) = 0; *(u32 *)(rec + 44) = 0;
		if ((inq[0] & 0x1F) == 0 || (inq[0] & 0x1F) == 5 || (inq[0] & 0x1F) == 7) {
			for (k = 0; k < 10; k++) cdb[k] = 0;
			for (k = 0; k < 8; k++) cap[k] = 0;
			cdb[0] = 0x25;                             /* READ CAPACITY(10) */
			if (!scsi_io(id, cdb, 10, cap, 8, 0)) {
				ps(T_BLOCKS); pd(*(u32 *)cap + 1); ps(T_BSIZE); pd(*(u32 *)(cap + 4));
				*(u32 *)(rec + 40) = *(u32 *)cap + 1; *(u32 *)(rec + 44) = *(u32 *)(cap + 4);
			}
		}
		nl();
		drec(0x494E5120, rec, 48);                         /* 'INQ ' */
	}
	nl();
}

/* ---- the files (ROM File Manager on the boot volume: ioVRefNum = BootDrive, a drive number) ---- */
static u8 fpb[80] AL;
static long fwrite_all(const char *pname, const void *buf, u32 n)
{
	long e;
	u32 i, eof, refnum;
	for (i = 0; i < sizeof fpb; i++) fpb[i] = 0;
	*(u32 *)(fpb + 18) = (u32)pname; *(s16 *)(fpb + 22) = (s16)LM16(0x210); fpb[27] = 3;    /* fsRdWrPerm */
	e = mac_file(0, fpb);                                       /* Open */
	if (e == -43) {                                             /* fnfErr: create it (no reserved file) */
		e = mac_file(3, fpb);
		if (!e) e = mac_file(0, fpb);
	}
	if (e) return e;
	refnum = *(u16 *)(fpb + 24);
	e = mac_file(4, fpb);                                       /* GetEOF: ioMisc */
	eof = e ? 0 : *(u32 *)(fpb + 28);
	if (eof < n) eof = n;
	*(u16 *)(fpb + 24) = (u16)refnum;
	*(u32 *)(fpb + 32) = (u32)buf; *(u32 *)(fpb + 36) = eof; *(u16 *)(fpb + 44) = 1; *(u32 *)(fpb + 46) = 0;   /* fsFromStart */
	e = mac_file(2, fpb);                                       /* Write: buffer padded by the caller to eof */
	*(u16 *)(fpb + 24) = (u16)refnum;
	{ long e2 = mac_file(1, fpb); if (!e) e = e2; }             /* Close */
	return e;
}

static u32 fsize(const char *pname)
{
	u32 i, eof = 0, refnum;
	for (i = 0; i < sizeof fpb; i++) fpb[i] = 0;
	*(u32 *)(fpb + 18) = (u32)pname; *(s16 *)(fpb + 22) = (s16)LM16(0x210); fpb[27] = 1;     /* fsRdPerm */
	if (mac_file(0, fpb)) return 0;
	refnum = *(u16 *)(fpb + 24);
	if (!mac_file(4, fpb)) eof = *(u32 *)(fpb + 28);
	*(u16 *)(fpb + 24) = (u16)refnum;
	mac_file(1, fpb);
	return eof;
}

static const char pn_txt[] = "\x0FMac profile.txt", pn_bin[] = "\x0FMac profile.bin";

/* a key held now: KeyMap ($174) bit of its ADB key code k (byte k >> 3, bit k & 7); P = $23 */
int key_down(u32 k) { return (LM8(0x174 + (k >> 3)) >> (k & 7)) & 1; }
int key_p(void) { return key_down(0x23); }

/* report table flags (report.h): the block before the settings block; 0 when absent. 68000 code (the
 * gate calls it on every Mac): its own READ CAPACITY(10) and READ(10), not bootcfg.c's. A drive with
 * larger logical blocks (a CD-ROM: 2048 bytes) is read a whole logical block at a time, and the
 * 512 bytes are taken from it. */
u32 rpt_flags(u32 scsi_id, u32 cfg_lba)
{
	static u32 b[512];
	u8 cdb[10] AL;
	u32 i, s = 0, lba = cfg_lba - 1, shift = 0, *r;
	if (!cfg_lba) return 0;
	for (i = 0; i < 10; i++) cdb[i] = 0;
	cdb[0] = 0x25;                                     /* READ CAPACITY(10): block length at +4 */
	if (!scsi_io(scsi_id, cdb, 10, b, 8, 0))
		for (i = b[1]; i > 512 && shift < 2; i >>= 1) shift++;
	cdb[0] = 0x28; cdb[2] = (u8)((lba >> shift) >> 24); cdb[3] = (u8)((lba >> shift) >> 16);
	cdb[4] = (u8)((lba >> shift) >> 8); cdb[5] = (u8)(lba >> shift); cdb[8] = 1;
	if (scsi_io(scsi_id, cdb, 10, b, 512u << shift, 0)) return 0;
	r = b + (lba & ((1u << shift) - 1)) * 128;
	if (r[0] != RPT_MAGIC) return 0;
	for (i = 0; i < 127; i++) s += r[i];
	return r[127] == ~s ? r[3] : 0;
}

/* clears flags of the report table (rewrites the block with its checksum); 0 = written */
long rpt_clear(u32 scsi_id, u32 cfg_lba, u32 mask)
{
	static u32 b[128];
	u8 cdb[10];
	u32 i, s = 0, lba = cfg_lba - 1;
	if (!cfg_lba) return -1;
	for (i = 0; i < 10; i++) cdb[i] = 0;
	cdb[0] = 0x28; cdb[2] = (u8)(lba >> 24); cdb[3] = (u8)(lba >> 16); cdb[4] = (u8)(lba >> 8); cdb[5] = (u8)lba; cdb[8] = 1;
	if (scsi_io(scsi_id, cdb, 10, b, 512, 0) || b[0] != RPT_MAGIC) return -1;
	b[3] &= ~mask;
	for (i = 0; i < 127; i++) s += b[i];
	b[127] = ~s;
	cdb[0] = 0x2A;
	return scsi_io(scsi_id, cdb, 10, b, 512, 1);
}

static void unmount(long mounted)
{
	u32 i;
	for (i = 0; i < sizeof fpb; i++) fpb[i] = 0;
	*(s16 *)(fpb + 22) = (s16)LM16(0x210);
	mac_file(5, fpb);                                           /* FlushVol */
	if (!mounted) mac_file(7, fpb);                             /* UnmountVol: the volume as the ROM left it */
}

/* returns 0 = written, else the File Manager error (negative) or 1 = buffer too small. buf, room: free
 * space of the payload buffer after the Kickstart image (mkimage.py reserves it; stage 1 allocates it
 * with the payload) */
long mac_profile(int always, u32 scsi_id, u32 *bytes, u8 *buf, u32 room)
{
	u32 tsz, dsz, i;
	long e, mounted;
	/* boot blocks run before the file system is set up: the ROM reads them through the driver
	 * (StartSearch.a GetStartupInfo), and the System's boot blocks do InitFS and MountVol themselves
	 * (Boot1.a InitializeFileSystem, MountStartupDisk). The same here; the volume is unmounted
	 * (flushed) after the writes. */
	e = mac_initfs(10);
	if (e) return e;
	for (i = 0; i < sizeof fpb; i++) fpb[i] = 0;
	*(s16 *)(fpb + 22) = (s16)LM16(0x210);
	mounted = mac_file(6, fpb);                                 /* MountVol; -55 volOnLinErr: already mounted */
	if (mounted && mounted != -55) return mounted;
	tsz = fsize(pn_txt);
	dsz = fsize(pn_bin);
	if (tsz < 16384) tsz = 65536;
	if (dsz < 16384) dsz = 32768;
	if (tsz + dsz > room) { unmount(mounted); return 1; }
	T = (char *)buf; D = buf + tsz;
	tn = 0; tmax = tsz - 1 - 64; dn = 16; dmax = dsz - 8;
	for (i = 0; i < 16; i++) D[i] = 0;
	*(u32 *)D = 0x4D505246; *(u32 *)(D + 4) = 1;               /* 'MPRF', version */
	line(T_TITLE); line(T_SUB); nl();
	machine(always, scsi_id);
	gestalt();
	rom();
	lowmem();
	slots();
	srsrc();
	pram();
	adb();
	scsi(scsi_id);
	if (tn >= tmax) { tmax += 64; nl(); line(T_TRUNC); }
	tmax += 64;
	line(T_H_END);
	*bytes = tn;
	while (tn < tsz - 1) T[tn++] = ' ';
	T[tn++] = '\r';
	drec(0x454E4420, 0, 0);                                    /* 'END ' */
	*(u32 *)(D + 8) = dn;
	for (i = dn; i < dsz; i++) D[i] = 0;
	plog(pn_txt + 1);
	e = fwrite_all(pn_txt, T, tsz);
	if (!e) e = fwrite_all(pn_bin, D, dsz);
	unmount(mounted);
	return e;
}

/* ---- capability table (caps.h): at every Mac startup, before the takeover ---- */
void caps_fill(u32 *c)
{
	u32 i, hdwr = gval(0x68647772), q;                         /* 'hdwr' */
	for (i = 0; i < CAPS_LONGS; i++) c[i] = 0;
	c[CAPS_ID] = CAPS_MAGIC; c[CAPS_VER] = CAPS_VERSION;
	c[CAPS_MACH] = gval(0x6D616368); c[CAPS_CPU] = gval(0x70726F63);       /* 'mach', 'proc' */
	c[CAPS_FPU] = gval(0x66707520); c[CAPS_MMU] = gval(0x6D6D7520);        /* 'fpu ', 'mmu ' */
	c[CAPS_RAM] = gval(0x72616D20); c[CAPS_HDWR] = hdwr;                   /* 'ram ' */
	c[CAPS_SNDATTR] = gval(0x736E6420);                                    /* 'snd ' */
	if (hdwr & (1u << 3)) {                                    /* gestaltHasASC: version register */
		c[CAPS_SND] = CAPS_SND_PRESENT | LM8(0x50F14800);
		c[CAPS_SNDBITS] = (c[CAPS_SNDATTR] & (1u << 7)) ? 16 : 8;     /* gestalt16BitSoundIO */
	}
	c[CAPS_SERIAL] = (hdwr & (1u << 4)) ? 2 : 0;               /* gestaltHasSCC: modem and printer port */
	for (q = LM32(0x30A), i = 0; q && i < 16; q = LM32(q), i++)  /* drive queue (DrvQHdr $308: qHead) */
		if ((s16)LM16(q + 8) == -5) c[CAPS_FLOPPY]++;          /* dQRefNum of .Sony */
	sr_scan();
	for (i = 0; i < nsr; i++) {
		if (sr[i].cat == 4) {                                  /* catNetwork */
			if (!(c[CAPS_NET] & 0xFF0000)) c[CAPS_NET] = sr[i].hw;
			c[CAPS_NET] += 0x10000;
		}
		if (sr[i].cat == 3 && sr[i].ct == 1) {                 /* catDisplay / typVideo: depths of every mode */
			u32 m, dev, w, h, d, n;
			for (m = 0x80; m < 0x88; m++) {
				u8 vpb[64] AL;
				int r = vparams(sr[i].slot, sr[i].sp, m, vpb, &dev);
				if (r < 0) break;
				if (r) continue;
				h = (u32)(*(s16 *)(vpb + 14) - *(s16 *)(vpb + 10)); w = (u32)(*(s16 *)(vpb + 16) - *(s16 *)(vpb + 12));
				d = *(u16 *)(vpb + 36);
				for (n = 0; n < 6 && (1u << n) != d; n++) ;
				if (n < 6) c[CAPS_DEPTHS] |= 1u << n;
				if (w * h > (c[CAPS_MAXMODE] >> 16) * (c[CAPS_MAXMODE] & 0xFFFF)) c[CAPS_MAXMODE] = w << 16 | h;
			}
			if (!sr[i].dis && !c[CAPS_VIDEO]) {
				u32 v = 0;
				c[CAPS_VIDEO] = (u32)sr[i].slot << 16 | sr[i].hw;
				c[CAPS_MONITOR] = sr[i].id;
				spb_clear(); spb[0x31] = sr[i].slot;
				if (sread(sr[i].sp, 11, 0x02, &v)) c[CAPS_VRAM] = v;   /* MinorLength */
			}
		}
	}
}
