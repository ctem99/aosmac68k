/* Hardware probe: SCSI set (and DAYNA set, dayna.c) through macscsi.device HD_SCSICMD (devices/
 * scsidisk.h struct SCSICmd: Data +0, Length +4, Actual +8, Command +12, CmdLength +16, CmdActual
 * +18, Flags +20 (SCSIF_READ 1, SCSIF_AUTOSENSE 2), Status +21, SenseData +22, SenseLength +26,
 * SenseActual +28). Commands: SCSI-2 (X3.131-1994) INQUIRY $12, TEST UNIT READY $00, REQUEST
 * SENSE $03, READ CAPACITY $25, MODE SENSE(6) $1A, READ(10) $28.
 * BlueSCSI v2 firmware v2026.08.17 (src/BlueSCSI_Toolbox.h, BlueSCSI_Toolbox.cpp,
 * lib/SCSI2SD/src/firmware/mode.c): vendor page $31 "BlueSCSI is the BEST..." when the Toolbox is on;
 * $D9 metadata (CDB[1] 0 list devices, 1 capabilities, 3 working drawer; CDB[8] allocation),
 * $D6 debug log (CDB[1] 1 = read, 0 = set CDB[2]), $DA count / $D7 list CD images, $D2 count /
 * $D0 list shared files (40-byte entries: index, type (0 = drawer), name[33], size 40 bits big
 * endian), $D8 next CD (CDB[1] index). $D2 and $D0 create the shared drawer on the SD card when it
 * is absent (doCountFiles, onListFiles), so they run only with the FILES switch. */
#include "hwp.h"

u32 scsi_port;
static u8 sense_buf[32];
static u32 sense_act;

/* one HD_SCSICMD with autosense; returns io_Error, the status and the data length */
s32 scmd(u32 io, const u8 *cdb, u32 clen, u8 *buf, u32 len, int rd, u32 *act, u8 *st)
{
	u8 sc[30];
	s32 e;
	mset(sc, 0, 30);
	*(u32 *)(sc + 0) = (u32)buf; *(u32 *)(sc + 4) = len; *(u32 *)(sc + 12) = (u32)cdb;
	*(u16 *)(sc + 16) = (u16)clen; sc[20] = (u8)((rd ? 1 : 0) | 2);
	*(u32 *)(sc + 22) = (u32)sense_buf; *(u16 *)(sc + 26) = 18;
	*(u16 *)(io + 28) = 28; *(u32 *)(io + 40) = (u32)sc; *(u32 *)(io + 36) = 30;
	mset(sense_buf, 0, sizeof sense_buf);
	e = DoIO(io);
	if (act) *act = *(u32 *)(sc + 8);
	if (st) *st = sc[21];
	sense_act = *(u16 *)(sc + 28);
	return e;
}

u32 scsi_open(u32 id, u32 io, s32 *err)
{
	mset((void *)io, 0, 48);
	if (!scsi_port) scsi_port = CreateMsgPort();
	((u8 *)io)[8] = 5; *(u32 *)(io + 14) = scsi_port; *(u16 *)(io + 18) = 48;
	*err = (s32)(s8)OpenDevice(T(S_DEV_SCSI), id, io, 0);
	return *err == 0;
}

static const char *asc_text(u8 a)
{
	switch (a) {
	case 0x00: return T(S_ASC_00); case 0x04: return T(S_ASC_04); case 0x0C: return T(S_ASC_0C); case 0x10: return T(S_ASC_10);
	case 0x11: return T(S_ASC_11); case 0x20: return T(S_ASC_20); case 0x21: return T(S_ASC_21); case 0x24: return T(S_ASC_24);
	case 0x25: return T(S_ASC_25); case 0x26: return T(S_ASC_26); case 0x28: return T(S_ASC_28); case 0x29: return T(S_ASC_29);
	case 0x3A: return T(S_ASC_3A); case 0x47: return T(S_ASC_47);
	}
	return T(S_ASC_UNK);
}
static const u16 sk_t[16] = { S_SK0, S_SK1, S_SK2, S_SK3, S_SK4, S_SK5, S_SK6, S_SK7, S_SK8, S_SK9, S_SKA, S_SKB, S_SKC, S_SKD, S_SKE, S_SKF };
const char *ptype(u8 t)
{
	static const u16 pt[10] = { S_PT0, S_PT1, S_PT2, S_PT3, S_PT4, S_PT5, S_PT6, S_PT7, S_PT8, S_PT9 };
	t &= 0x1F;
	return T(t < 10 ? pt[t] : t == 0x1F ? S_PT1F : S_PTX);
}
/* reason text of a failed command: io_Error, or the status with the autosense data */
const char *cmd_reason(s32 e, u8 st)
{
	static char b[80];
	if (e && e != 45) return ioerr_text(e);
	if (st == 2 && sense_act >= 14) sfmt(b, sizeof b, S_SC_R_SENSE, st, sense_buf[2] & 15, sense_buf[12], sense_buf[13]);
	else sfmt(b, sizeof b, S_SC_R_STATUS, st);
	return b;
}
void trimcpy(char *d, const u8 *s, u32 n)            /* printable copy without leading and trailing blanks */
{
	u32 i, k = 0;
	while (k < n && s[k] == ' ') k++;
	for (i = 0; k < n; i++, k++) d[i] = (char)(s[k] >= 32 && s[k] < 127 ? s[k] : ' ');
	while (i && d[i - 1] == ' ') i--;
	d[i] = 0;
}

static void sense_report(u32 io)
{
	u8 cdb[6] = { 0x03, 0, 0, 0, 18, 0 }, b[18], st;
	u32 act;
	s32 e;
	mset(b, 0, 18);
	e = scmd(io, cdb, 6, b, 18, 1, &act, &st);
	if (e || st || act < 14) { notdone(S_NOT_READ, S_SC_O_SENSE, e || st ? cmd_reason(e, st) : T(S_SC_R_NODATA)); return; }
	P(S_SC_SENSE, b[2] & 15, T(sk_t[b[2] & 15]), b[12], b[13], asc_text(b[12]));
}

static void mode_pages(u32 io, u8 *b, int *has31, char *page31)
{
	u8 cdb[6] = { 0x1A, 0, 0x3F, 0, 255, 0 }, st;
	u32 act, p, len;
	s32 e = scmd(io, cdb, 6, b, 255, 1, &act, &st);
	*has31 = 0;
	if (e || st) notdone(S_NOT_READ, S_SC_O_MODE, cmd_reason(e, st));
	else if (act < 4) notdone(S_NOT_READ, S_SC_O_MODE, T(S_SC_R_NODATA));
	else {
		len = (u32)b[0] + 1; if (len > act) len = act;
		P(S_SC_MODEH, act, b[1], b[2], b[3]);
		for (p = 4 + b[3]; p + 2 <= len; p += 2u + b[p + 1]) {
			u8 code = b[p] & 0x3F, pl = b[p + 1];
			char ex[80];
			ex[0] = 0;
			if (code == 0x03 && pl >= 12) sfmt(ex, sizeof ex, S_SC_PG03, be16(b + p + 10), be16(b + p + 12));
			else if (code == 0x04 && pl >= 6) sfmt(ex, sizeof ex, S_SC_PG04, ((u32)b[p + 2] << 16) | be16(b + p + 3), b[p + 5]);
			else if (code == 0x08 && pl >= 1) sfmt(ex, sizeof ex, S_SC_PG08, T(b[p + 2] & 4 ? S_ON : S_OFF), T(b[p + 2] & 1 ? S_OFF : S_ON));
			else if (code == 0x30 || code == 0x31) {
				char t[48];
				trimcpy(t, b + p + 2, pl > 44 ? 44 : pl);
				sfmt(ex, sizeof ex, S_SC_PGTXT, t);
				if (code == 0x31) { *has31 = 1; scpy(page31, t, 48); }
			}
			P(S_SC_PAGE, code, pl, ex);
		}
	}
	if (!*has31) {                                    /* page $31 alone (hidden from $3F under the PC-98 quirk) */
		u8 c2[6] = { 0x1A, 0, 0x31, 0, 64, 0 };
		mset(b, 0, 64);
		e = scmd(io, c2, 6, b, 64, 1, &act, &st);
		if (!e && !st && act > 6 && b[3] + 6u < act && (b[4 + b[3]] & 0x3F) == 0x31) {
			*has31 = 1;
			trimcpy(page31, b + 6 + b[3], b[5 + b[3]] > 44 ? 44 : b[5 + b[3]]);
		}
	}
}

/* sequential READ(10) through HD_SCSICMD at 1, 16 and 128 blocks per command; an error fetches the
 * sense data (autosense) and the command is sent once more */
static void read_rate(u32 io, u32 blocks, u8 *buf)
{
	static const u32 per[3] = { 1, 16, 128 };
	u32 total = O.size ? O.size * 2 : 2048, k, fq, ms, act;
	u64 e0;
	for (k = 0; k < 3; k++) {
		u32 lba = 0, done = 0, errs = 0, rec = 0, n = total;
		if (n > blocks) n = blocks;
		e0 = eclock(&fq);
		while (done < n) {
			u32 c = per[k] < n - done ? per[k] : n - done;
			u8 cdb[10] = { 0x28, 0, (u8)(lba >> 24), (u8)(lba >> 16), (u8)(lba >> 8), (u8)lba, 0, (u8)(c >> 8), (u8)c, 0 }, st;
			s32 e = scmd(io, cdb, 10, buf, c * 512, 1, &act, &st);
			if (e || st || act != c * 512) {
				errs++;
				P(S_SC_RERR, lba, cmd_reason(e, st));
				e = scmd(io, cdb, 10, buf, c * 512, 1, &act, &st);
				if (!e && !st && act == c * 512) rec++;
			}
			lba += c; done += c;
			if (brk()) return;
		}
		ms = ms_since(e0, fq);
		P(S_SC_RATE, per[k] * 512, n / 2, ms, ms ? (n / 2) * 1000u / ms : 0, errs, rec);
	}
	{
		u32 n = total > blocks ? blocks : total, off;
		e0 = eclock(&fq);
		for (off = 0; off + 128 <= n; off += 128) {
			*(u16 *)(io + 28) = 2; *(u32 *)(io + 40) = (u32)buf; *(u32 *)(io + 36) = 65536; *(u32 *)(io + 44) = off * 512;
			if (DoIO(io)) break;
		}
		ms = ms_since(e0, fq);
		P(S_SC_RATEDEV, off / 2, ms, ms ? (off / 2) * 1000u / ms : 0);
	}
}

static const char *tbtype(u8 t)
{
	static char b[12];
	static const u16 tt[10] = { S_TBT0, S_TBT1, S_TBT2, S_TBT3, S_TBT4, S_TBT5, S_TBT6, S_TBT7, 0, S_TBT9 };
	if (t == 0xFF) return T(S_TBTF);
	if (t < 10 && tt[t]) return T(tt[t]);
	sfmt(b, sizeof b, S_TBTX, t);
	return b;
}

void tb_entries(const u8 *buf, u32 act)
{
	u32 i;
	for (i = 0; i + 40 <= act; i += 40) {
		char nm[34];
		u64 sz = ((u64)buf[i + 35] << 32) | be32(buf + i + 36);
		trimcpy(nm, buf + i + 2, 33);
		P(S_TB_ENT, buf[i], T(buf[i + 1] ? S_TB_FILE : S_TB_DIRE), nm, (u32)sz);
	}
}

static void tb_list(u32 io, u8 op, u8 *buf, int obj)
{
	u8 cdb[10] = { op, 0, 0, 0, 0, 0, 0, 0x0F, 0xA0, 0 }, st;
	u32 act;
	s32 e = scmd(io, cdb, 10, buf, 4000, 1, &act, &st);
	if (e || st) { notdone(S_NOT_READ, obj, cmd_reason(e, st)); return; }
	tb_entries(buf, act);
}

static u8 tb_one(u32 io, u8 op, u8 c1, int *ok, s32 *e, u8 *st)
{
	u8 cdb[10] = { op, c1, 0, 0, 0, 0, 0, 0, 0, 0 }, b[4];
	u32 act;
	b[0] = 0;
	*e = scmd(io, cdb, 10, b, 1, 1, &act, st);
	*ok = !*e && !*st && act >= 1;
	if (!*e && !*st && !act) *e = -1000;
	return b[0];
}
static const char *tb_reason(s32 e, u8 st) { return e == -1000 ? T(S_SC_R_NODATA) : cmd_reason(e, st); }

/* Toolbox commands of one target, after the vendor page $31 reported the Toolbox (or with FORCE) */
void toolbox(u32 id, u32 io, int has31, const char *page31, u8 *buf)
{
	u8 cdb[10], st, types[8];
	u32 act, i;
	s32 e;
	int ok, ntypes = 0;
	head(S_H_TOOLBOX, id);
	if (!has31 && !O.force) { notdone(S_NOT_SUPPORTED, S_TB_O, T(S_TB_R_NOPAGE)); return; }
	if (has31) P(S_TB_PAGE, page31);
	mset(cdb, 0, 10); cdb[0] = 0xD9; cdb[1] = 1; cdb[8] = 8;
	e = scmd(io, cdb, 10, buf, 8, 1, &act, &st);
	if (e || st) notdone(S_NOT_SUPPORTED, S_TB_O_CAPS, cmd_reason(e, st));
	else if (!act) notdone(S_NOT_READ, S_TB_O_CAPS, T(S_SC_R_NODATA));
	else P(S_TB_CAP, buf[0], act > 1 ? buf[1] : 0, act > 1 && (buf[1] & 1) ? T(S_TB_C1) : T(S_EMPTY),
	       act > 1 && (buf[1] & 2) ? T(S_TB_C2) : T(S_EMPTY), act > 1 && (buf[1] & 4) ? T(S_TB_C4) : T(S_EMPTY));
	mset(cdb, 0, 10); cdb[0] = 0xD9; cdb[1] = 0; cdb[8] = 8;
	e = scmd(io, cdb, 10, buf, 8, 1, &act, &st);
	if (e || st) notdone(S_NOT_READ, S_TB_O_DEVS, cmd_reason(e, st));
	else if (!act) notdone(S_NOT_READ, S_TB_O_DEVS, T(S_SC_R_NODATA));
	else {
		char l[160];
		u32 n = 0;
		l[0] = 0;
		for (i = 0; i < act && i < 8; i++) { types[i] = buf[i]; sfmt(l + n, sizeof l - n, S_TB_DEV, i, tbtype(buf[i])); n = slen(l); }
		ntypes = (int)i;
		P(S_TB_DEVS, l);
	}
	mset(cdb, 0, 10); cdb[0] = 0xD9; cdb[1] = 3; cdb[8] = 64;
	mset(buf, 0, 65);
	e = scmd(io, cdb, 10, buf, 64, 1, &act, &st);
	if (e || st) notdone(S_NOT_READ, S_TB_O_DIR, cmd_reason(e, st));
	else if (!act) notdone(S_NOT_READ, S_TB_O_DIR, T(S_SC_R_NODATA));
	else { char t[66]; trimcpy(t, buf, act > 64 ? 64 : act); P(S_TB_DIR, t); }
	i = tb_one(io, 0xD6, 1, &ok, &e, &st);
	if (ok) P(S_TB_DBG, T(i ? S_ON : S_OFF)); else notdone(S_NOT_READ, S_TB_O_DBG, tb_reason(e, st));
	if ((int)id < ntypes && types[id] == 2) {
		i = tb_one(io, 0xDA, 0, &ok, &e, &st);
		if (ok) { P(S_TB_NCD, i); if (i) tb_list(io, 0xD7, buf, S_TB_O_CD); }
		else notdone(S_NOT_READ, S_TB_O_CD, tb_reason(e, st));
	}
	if (O.files) {
		i = tb_one(io, 0xD2, 0, &ok, &e, &st);
		if (ok) { P(S_TB_NF, i); if (i) tb_list(io, 0xD0, buf, S_TB_O_FILES); }
		else notdone(S_NOT_READ, S_TB_O_FILES, tb_reason(e, st));
	} else P(S_TB_FILESOFF);
	if (O.has_unit && O.unit == id && (O.has_debug || O.has_nextcd)) {
		if (!O.write) { notdone(S_NOT_SENT, S_TB_O_SET, T(S_NEEDWRITE)); return; }
		if (O.has_debug) {
			mset(cdb, 0, 10); cdb[0] = 0xD6; cdb[1] = 0; cdb[2] = (u8)(O.debug_set ? 1 : 0);
			e = scmd(io, cdb, 10, buf, 0, 0, &act, &st);
			if (e || st) notdone(S_NOT_SENT, S_TB_O_SET, cmd_reason(e, st)); else P(S_TB_SETDBG, O.debug_set ? 1u : 0u);
		}
		if (O.has_nextcd) {
			mset(cdb, 0, 10); cdb[0] = 0xD8; cdb[1] = (u8)O.nextcd;
			e = scmd(io, cdb, 10, buf, 0, 0, &act, &st);
			if (e || st) notdone(S_NOT_SENT, S_TB_O_SET, cmd_reason(e, st)); else P(S_TB_SETCD, O.nextcd);
		}
	}
}

/* INQUIRY of one target; returns the peripheral type ($1F = none) and the identification strings */
int inquiry(u32 io, u8 *b, char *ven, char *prod, char *rev, int show)
{
	u8 cdb[6] = { 0x12, 0, 0, 0, 96, 0 }, st;
	u32 act, i;
	s32 e;
	mset(b, 0, 96);
	ven[0] = prod[0] = rev[0] = 0;
	e = scmd(io, cdb, 6, b, 96, 1, &act, &st);
	if (e || st || act < 5) { if (show) notdone(S_NOT_READ, S_SC_O_INQ, e || st ? cmd_reason(e, st) : T(S_SC_R_NODATA)); return 0x1F; }
	trimcpy(ven, b + 8, 8); trimcpy(prod, b + 16, 16); trimcpy(rev, b + 32, 4);
	if (show) {
		P(S_SC_INQ, b[0], ptype(b[0]), b[1] & 0x80 ? T(S_SC_REMOV) : T(S_EMPTY), b[2] & 7, b[3] & 15, b[4]);
		P(S_SC_VPR, ven, prod, rev);
		for (i = 36; i < 56 && i < act; i++) if (b[i]) break;
		if (i < 56 && i < act) {
			char t[64];
			u32 n = 0;
			t[0] = 0;
			for (i = 36; i < 56 && i < act; i++) { sfmt(t + n, sizeof t - n, S_F_HEXB, b[i]); n = slen(t); }
			P(S_SC_VSPEC, t);
		}
	}
	return b[0] & 0x1F;
}

static void wtest(void)
{
	char path[160];
	u32 kb = O.size ? O.size : 1024, i, fh, fq, wms, rms, bad = 0, n, del;
	u8 *b;
	u64 e0;
	head(S_H_WTEST, O.wtest);
	if (!O.write) { notdone(S_NOT_RUN, S_WT_O, T(S_WT_R_NOWRITE)); return; }
	kb = (kb + 63) & ~63u;
	n = slen(O.wtest);
	scpy(path, O.wtest, sizeof path - 16);
	if (n && n < sizeof path - 16 && path[n - 1] != ':' && path[n - 1] != '/') { path[n] = '/'; path[n + 1] = 0; }
	scpy(path + slen(path), T(S_WT_FILE), 16);
	b = (u8 *)AllocMem(65536, MEMF_PUBLIC);
	if (!b) { notdone(S_NOT_RUN, S_WT_O, T(S_R_NOMEM)); return; }
	fh = dos_open(path, MODE_NEWFILE);
	if (!fh) { notdone(S_NOT_OPENED, S_FMT_S, dos_reason(IoErr()), path); FreeMem((u32)b, 65536); return; }
	e0 = eclock(&fq);
	for (i = 0; i < kb; i += 64) {
		u32 j;
		for (j = 0; j < 65536; j += 4) *(u32 *)(b + j) = (i * 1024 + j) ^ 0xA5C3F00Fu;
		if (dos_write(fh, b, 65536) != 65536) {
			u32 er = IoErr();
			dos_close(fh); DOS(-72, [RD1] = (u32)path);
			notdone(S_NOT_WRITTEN, S_FMT_S, dos_reason(er), path); FreeMem((u32)b, 65536); return;
		}
	}
	dos_close(fh);
	wms = ms_since(e0, fq);
	fh = dos_open(path, MODE_OLDFILE);
	e0 = eclock(&fq);
	for (i = 0; fh && i < kb; i += 64) {
		u32 j;
		if (dos_read(fh, b, 65536) != 65536) { bad += 65536; break; }
		for (j = 0; j < 65536; j += 4) if (*(u32 *)(b + j) != ((i * 1024 + j) ^ 0xA5C3F00Fu)) bad += 4;
	}
	rms = ms_since(e0, fq);
	dos_close(fh);
	del = DOS(-72, [RD1] = (u32)path);                   /* DeleteFile */
	P(S_WT_RES, kb, wms, wms ? kb * 1000u / wms : 0, rms, rms ? kb * 1000u / rms : 0, bad, T(del ? S_YES : S_NO));
	FreeMem((u32)b, 65536);
}

void set_scsi(void)
{
	u32 id, io[12], blocks, bsz, act;
	u8 *buf = (u8 *)AllocMem(65536 + 512, MEMF_PUBLIC | MEMF_CLEAR), st;
	char ven[10], prod[18], rev[6], p31[48];
	s32 e;
	head(S_H_SCSI);
	if (!buf) { notdone(S_NOT_RUN, S_SC_O_INQ, T(S_R_NOMEM)); return; }
	for (id = 0; id < 7 && !brk(); id++) {
		int t, has31 = 0;
		if (!scsi_open(id, (u32)io, &e)) { P(S_SC_NODEV, id, ioerr_text(e)); continue; }
		head(S_H_SCSIID, id);
		t = inquiry((u32)io, buf, ven, prod, rev, 1);
		{
			u8 c[6] = { 0x12, 1, 0x80, 0, 64, 0 };
			e = scmd((u32)io, c, 6, buf, 64, 1, &act, &st);
			if (e || st || act < 4) notdone(S_NOT_READ, S_SC_O_VPD, e || st ? cmd_reason(e, st) : T(S_SC_R_NODATA));
			else { char s[64]; trimcpy(s, buf + 4, buf[3] > 59 ? 59 : buf[3]); P(S_SC_SERIAL, s); }
		}
		{
			u8 c[6] = { 0, 0, 0, 0, 0, 0 };
			e = scmd((u32)io, c, 6, buf, 0, 1, &act, &st);
			P(S_SC_TUR, st, T(st == 0 && !e ? S_SC_GOOD : st == 2 ? S_SC_CHECK : S_EMPTY));
			if (e && e != 45) notdone(S_NOT_SENT, S_SC_O_INQ, ioerr_text(e));
		}
		sense_report((u32)io);
		if (t == 0 || t == 5 || t == 7) {
			u8 c[10] = { 0x25, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
			bsz = 0;
			e = scmd((u32)io, c, 10, buf, 8, 1, &act, &st);
			if (e || st || act < 8) { notdone(S_NOT_READ, S_SC_O_CAP, e || st ? cmd_reason(e, st) : T(S_SC_R_NODATA)); blocks = 0; }
			else {
				blocks = be32(buf) + 1; bsz = be32(buf + 4);
				P(S_SC_CAP, blocks, bsz, (u32)(((u64)blocks * bsz) >> 20));
			}
			mode_pages((u32)io, buf, &has31, p31);
			if (t == 0 && blocks && bsz == 512) read_rate((u32)io, blocks, buf);
			else notdone(S_NOT_RUN, S_SC_O_RATE, T(S_SC_R_NOTDISK));
			toolbox(id, (u32)io, has31, p31, buf);
		}
		CloseDevice((u32)io);
	}
	FreeMem((u32)buf, 65536 + 512);
	if (O.wtest) wtest();
}
