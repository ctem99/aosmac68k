/* Hardware probe: machine reports (level 3; docs/diagnostics.md "Machine reports"): SOFTWARE (software state for
 * troubleshooting), REPORTS (the level 1 and 2 files of the boot disk into S:Probe), SNAPSHOT (the
 * complete machine profile: levels 1 and 2 as recorded, then the read-only probe sets, to
 * S:Probe/Snapshot.txt and to Snapshot.txt on the HFS partition of the boot disk) and PROFILE (the
 * report table's Mac profile setting). The reserved files and their table: ../../report.h; they are
 * read and written through macscsi.device (CMD_READ 2, CMD_WRITE 3; io_Offset in bytes) on the unit
 * of the boot disk's SCSI ID (HWINFO[16]); the table is the block before the settings block
 * (HWINFO[23] - 1). Structures: exec/execbase.i (ResModules $12C, MemList 322, TaskReady 406, TaskWait
 * 420, TaskTrapCode $130), exec/tasks.i (tc_TrapCode 50, tc_ExceptCode 42, tc_SigAlloc 18),
 * exec/memory.i (mh_First 16, mc_Next 0, mc_Bytes 4), exec/resident.i (rt_Flags 10, rt_Version 11,
 * rt_Type 12, rt_Pri 13, rt_Name 14, rt_IdString 18); the Kickstart extension's vector layer:
 * cart/vbr.c and cart/cart.S vbr_stubs ("move.l #4n,-(sp); bra.w vbr_common", 10 bytes a slot;
 * vbr_common "move.l a0,-(sp); move.l 4(sp),a0; add.l vbr_amiga,a0": the Amiga table's address is
 * read from that instruction, after checking the opcodes). */
#include "hwp.h"
#include "../../report.h"

/* ---- boot disk I/O ---- */
static u32 bport, bio[16];
static int bopen;
static s32 bd_open(void)
{
	s32 e;
	if (bopen) return 0;
	if (HWINFO[0] != HW_MAGIC || HWINFO[1] < 3 || !HWINFO[23]) return -100;
	bport = CreateMsgPort();
	if (!bport) return -101;
	mset(bio, 0, sizeof bio);
	((u8 *)bio)[8] = 5; *(u32 *)((u8 *)bio + 14) = bport; *(u16 *)((u8 *)bio + 18) = 48;
	e = (s32)(s8)OpenDevice(T(S_DEV_SCSI), HWINFO[16], (u32)bio, 0);
	if (e) { DeleteMsgPort(bport); return e; }
	bopen = 1;
	return 0;
}
static void bd_close(void) { if (bopen) { CloseDevice((u32)bio); DeleteMsgPort(bport); bopen = 0; } }
static s32 bd_io(int cmd, u32 lba, u32 n, void *buf)
{
	u8 *io = (u8 *)bio;
	*(u16 *)(io + 28) = (u16)cmd; *(u32 *)(io + 40) = (u32)buf; *(u32 *)(io + 36) = n * 512; *(u32 *)(io + 44) = lba * 512;
	return DoIO((u32)bio);
}
static u32 tab[128];
static const char *tab_reason;
static int tab_load(void)
{
	s32 e = bd_open();
	u32 i, s = 0;
	if (e) { tab_reason = e == -100 ? T(S_RP_R_NOHW) : ioerr_text(e); return -1; }
	if ((e = bd_io(2, HWINFO[23] - 1, 1, tab)) != 0) { tab_reason = ioerr_text(e); return -1; }
	for (i = 0; i < 127; i++) s += tab[i];
	if (tab[0] != RPT_MAGIC || tab[127] != ~s) { tab_reason = T(S_RP_R_NOTAB); return -1; }
	return 0;
}
static struct rpt_ent *ent(u32 kind)
{
	u32 i;
	for (i = 0; i < tab[2] && i < RPT_MAXF; i++) if (RPT_ENT(tab, i)->kind == kind) return RPT_ENT(tab, i);
	return 0;
}
/* a reserved file into a new buffer (AllocMem); *n = its bytes */
static u8 *file_read(struct rpt_ent *e, u32 *n, s32 *err)
{
	u8 *b;
	*n = 0; *err = 0;
	if (!e) return 0;
	b = (u8 *)AllocMem(e->blocks * 512 + 1, MEMF_PUBLIC);
	if (!b) { *err = -102; return 0; }
	if ((*err = bd_io(2, e->lba, e->blocks, b)) != 0) { FreeMem((u32)b, e->blocks * 512 + 1); return 0; }
	*n = e->blocks * 512;
	return b;
}
/* Mac text (CR line ends, space padding) as LF text, n trimmed: returns the new length */
static u32 mac_to_lf(u8 *b, u32 n)
{
	u32 i, o = 0, last = 0;
	for (i = 0; i < n; i++) {
		u8 c = b[i] == '\r' ? '\n' : b[i];
		b[o++] = c;
		if (c != ' ' && c != '\n') last = o;
	}
	if (last < o && last) { b[last] = '\n'; last++; }
	return last;
}
/* the text of a slotted file: the slots with an entry (first line "Crash report NNNNNN"), oldest first */
static u32 slots_text(struct rpt_ent *e, u8 *b, u32 n, u8 *out)
{
	u32 sz = n / e->slots, k, o = 0, done[RPT_CRASH_SLOTS * 2], nd = 0;
	for (;;) {
		u32 best = 0, bk = 0, i;
		for (k = 0; k < e->slots; k++) {
			u8 *p = b + k * sz;
			u32 num = 0;
			int seen = 0;
			if (mcmp(p, "Crash report ", 13)) continue;
			for (i = 13; i < 19 && p[i] >= '0' && p[i] <= '9'; i++) num = num * 10 + (u32)(p[i] - '0');
			for (i = 0; i < nd; i++) if (done[i] == num) seen = 1;
			if (!seen && (!best || num < best)) { best = num; bk = k; }
		}
		if (!best || nd >= NEL(done)) break;
		done[nd++] = best;
		mcpy(out + o, b + bk * sz, sz);
		o += mac_to_lf(out + o, sz);
		out[o++] = '\n';
	}
	return o;
}

/* ---- REPORTS ---- */
static void reports_set(int to_probe)
{
	static const u32 kinds[6] = { RK_PROFILE, RK_PROFILE_BIN, RK_DIAG, RK_DIAG_BIN, RK_CRASH, RK_CRASH_BIN };
	u32 i;
	head(S_H_RPT);
	if (tab_load()) { notdone(S_NOT_READ, S_RP_O_TAB, tab_reason); return; }
	P(S_RP_TAB, HWINFO[16], HWINFO[23] - 1, tab[2], T(tab[3] & RPT_F_PROFILE_ALWAYS ? S_RP_ALWAYS : S_RP_KEY));
	for (i = 0; i < tab[2] && i < RPT_MAXF; i++) {
		struct rpt_ent *e = RPT_ENT(tab, i);
		char nm[33];
		scpy(nm, e->name, sizeof nm);
		P(S_RP_FILE, nm, e->lba, e->blocks, e->slots, plural(e->slots, S_RP_SLOT1, S_RP_SLOTN));
	}
	if (!to_probe) return;
	ensure_dir();
	for (i = 0; i < 6; i++) {
		struct rpt_ent *e = ent(kinds[i]);
		char nm[33], path[64];
		u32 n, w;
		s32 err;
		u8 *b;
		if (!e) continue;
		scpy(nm, e->name, sizeof nm);
		b = file_read(e, &n, &err);
		if (!b) { notdone(S_NOT_READ, S_FMT_S, err == -102 ? T(S_R_NOMEM) : ioerr_text(err), nm); continue; }
		w = n;
		if (e->kind == RK_CRASH) {
			u8 *t = (u8 *)AllocMem(n + 64, MEMF_PUBLIC);
			if (t) { w = slots_text(e, b, n, t); mcpy(b, t, w); FreeMem((u32)t, n + 64); }
			if (!w) { P(S_RP_NOCRASH); }
		} else if (e->kind == RK_PROFILE || e->kind == RK_DIAG) w = mac_to_lf(b, n);
		sfmt(path, sizeof path, S_RP_PATH, nm);
		if (w && (err = (s32)save_file(path, b, w)) != 0) notdone(S_NOT_WRITTEN, S_FMT_S, dos_reason((u32)err), path);
		else if (w) P(S_RP_SAVED, path, w);
		FreeMem((u32)b, n + 1);
	}
}

/* ---- SOFTWARE ---- */
static const char *owner(u32 a)
{
	if (a >= 0x00F80000 && a < 0x01000000) return T(S_SW_ROM);
	if (a >= 0x00F00000 && a < 0x00F80000) return T(S_SW_EXT);
	return T(S_SW_RAM);
}
static void sstr(char *d, u32 s, u32 n)
{
	u32 i;
	for (i = 0; i + 1 < n; i++) { u8 c = (u8)safe_rd(s + i, 1); if (safe_fault || !c || c == 10 || c == 13) break; d[i] = (char)c; }
	d[i] = 0;
}
static void residents(void)
{
	u32 a = R32(SysBase + 0x12C), k, n = 0;
	head(S_H_SW_RES);
	for (k = 0; a && k < 512; k++, a += 4) {
		u32 rt = R32(a);
		char nm[40], id[48];
		if (!rt) break;
		if (rt & 0x80000000) { a = (rt & 0x7FFFFFFF) - 4; continue; }
		sstr(nm, R32(rt + 14), sizeof nm); sstr(id, R32(rt + 18), sizeof id);
		P(S_SW_RT, rt, nm, R8(rt + 11), (s32)(s8)R8(rt + 13), R8(rt + 10), R8(rt + 12), owner(rt), id);
		n++;
	}
	P(S_SW_RTN, n, plural(n, S_SW_RT1, S_SW_RTS));
}
static void traps(void)
{
	u32 lists[3] = { SysBase + 406, SysBase + 420, 0 }, l, n = 0, def = R32(SysBase + 0x130);
	head(S_H_SW_TRAP);
	Forbid();
	for (l = 0; l < 3; l++) {
		u32 nd = l == 2 ? R32(SysBase + 276) : R32(lists[l]);
		while (nd && n < 96) {
			char nm[32];
			u32 tc;
			if (l < 2 && !R32(nd)) break;
			sstr(nm, R32(nd + 10), sizeof nm);
			tc = R32(nd + 50);
			P(S_SW_TASK, nm, tc, tc == def ? T(S_SW_TDEF) : owner(tc), R32(nd + 42), R32(nd + 18));
			n++;
			if (l == 2) break;
			nd = R32(nd);
		}
	}
	Permit();
}
static void vectors(void)
{
	static const u16 vn[] = { 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 14, 15, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38,
		39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58 };
	u32 r[16], vbr, amiga = 0, i;
	head(S_H_SW_VEC);
	sv(cpu_regs, (u32)r);
	vbr = r[8];
	/* the Amiga table: through a stub slot of the CPU's table, if this is the extension's table */
	for (i = 1; i < 64 && !amiga; i++) {
		u32 s = safe_rd(vbr + 4 * i, 4), stubs, common;
		if (safe_fault || R16(s) != 0x2F3C || safe_rd(s + 2, 4) != 4 * i) continue;
		stubs = s - 10 * i; common = stubs + 2560;
		if (safe_rd(common, 2) == 0x2F08 && safe_rd(common + 6, 2) == 0xD1F9) amiga = safe_rd(safe_rd(common + 8, 4), 4);
	}
	P(S_SW_VBR, vbr, owner(vbr));
	if (amiga || vbr < 0x00F00000) P(S_SW_AMIGA, amiga); else notdone(S_NOT_FOUND, S_SW_O_AMIGA, T(S_SW_R_STUB));
	for (i = 0; i < NEL(vn); i++) {
		u32 c = safe_rd(vbr + 4 * vn[i], 4), a = amiga || vbr >= 0x00F00000 ? safe_rd(amiga + 4 * vn[i], 4) : 0;
		int stub = R16(c) == 0x2F3C && safe_rd(c + 2, 4) == 4u * vn[i];
		P(S_SW_VEC, vn[i], vn[i] * 4, c, stub ? T(S_SW_STUB) : owner(c), a, owner(a));
	}
}
static void fragmentation(void)
{
	u32 nd, nm = 0;
	head(S_H_SW_FRAG);
	Forbid();
	for (nd = R32(SysBase + 322); nd && R32(nd) && nm < 16; nd = R32(nd), nm++) {
		u32 c, n = 0, big = 0, h[5] = { 0, 0, 0, 0, 0 };
		char name[32];
		for (c = R32(nd + 16); c && n < 200000; c = R32(c), n++) {
			u32 b = R32(c + 4);
			if (b > big) big = b;
			h[b < 64 ? 0 : b < 1024 ? 1 : b < 16384 ? 2 : b < 262144 ? 3 : 4]++;
		}
		sstr(name, R32(nd + 10), sizeof name);
		Permit();
		P(S_SW_FRAG, name, R32(nd + 28), big, n, h[0], h[1], h[2], h[3], h[4]);
		Forbid();
	}
	Permit();
}
static void crashlog(void)
{
	struct rpt_ent *e;
	u32 n, k, cnt = 0;
	s32 err;
	u8 *b;
	head(S_H_SW_CRASH);
	if (tab_load()) { notdone(S_NOT_READ, S_RP_O_TAB, tab_reason); return; }
	e = ent(RK_CRASH);
	b = file_read(e, &n, &err);
	if (!b) { notdone(S_NOT_READ, S_RP_O_CRASH, err == -102 ? T(S_R_NOMEM) : ioerr_text(err)); return; }
	for (k = 0; k < e->slots; k++) {
		u8 *p = b + k * (n / e->slots);
		u32 i;
		if (mcmp(p, "Crash report ", 13)) continue;
		for (i = 0; i < 400 && p[i]; i++) {                  /* the title and the event section */
			if (p[i] == '\r') { if (i > 4 && p[i - 1] == '\r') break; Pt("\n"); }
			else Ptn((const char *)p + i, 1);
		}
		Pt("\n");
		cnt++;
	}
	if (!cnt) P(S_RP_NOCRASH);
	FreeMem((u32)b, n + 1);
}
void set_software(void)
{
	residents(); if (brk()) return;
	traps(); if (brk()) return;
	vectors(); if (brk()) return;
	fragmentation(); if (brk()) return;
	crashlog();
	bd_close();
}

/* ---- SNAPSHOT ---- */
static void level_text(u32 kind, int obj)
{
	struct rpt_ent *e = ent(kind);
	u32 n, w;
	s32 err;
	u8 *b = file_read(e, &n, &err);
	if (!b) { notdone(S_NOT_READ, obj, !e ? T(S_RP_R_NOENT) : err == -102 ? T(S_R_NOMEM) : ioerr_text(err)); return; }
	if (kind == RK_CRASH) {
		u8 *t = (u8 *)AllocMem(n + 64, MEMF_PUBLIC);
		w = 0;
		if (t) { w = slots_text(e, b, n, t); mcpy(b, t, w); FreeMem((u32)t, n + 64); }
		if (!w) P(S_RP_NOCRASH);
	} else w = mac_to_lf(b, n);
	b[w] = 0;
	Pt((const char *)b);
	FreeMem((u32)b, n + 1);
}
void set_snapshot(void)
{
	head(S_H_SNAP);
	P(S_SN_ABOUT);
	if (tab_load()) notdone(S_NOT_READ, S_RP_O_TAB, tab_reason);
	else {
		head(S_H_SN_L1); level_text(RK_PROFILE, S_RP_O_PROF);
		head(S_H_SN_L2D); level_text(RK_DIAG, S_RP_O_DIAG);
		head(S_H_SN_L2C); level_text(RK_CRASH, S_RP_O_CRASH);
	}
	if (brk()) return;
	head(S_H_SN_L3);
	set_system(); if (brk()) return;
	set_software(); if (brk()) return;
	set_cart(); if (brk()) return;
	set_cpu(); set_regs(T(K_ALL)); if (brk()) return;
	set_timers(); if (brk()) return;
	set_adb(); if (brk()) return;
	set_scsi(); if (brk()) return;
	set_dayna(); if (brk()) return;
	set_floppy();
}
/* S:Probe/Snapshot.txt (the report just closed) to Snapshot.txt on the HFS partition: CR line ends,
 * padded with spaces to the file's size; what does not fit is cut, with a closing line */
void snap_to_hfs(const char *path)
{
	struct rpt_ent *e;
	u32 fh, size, n, i;
	s32 r;
	u8 *b;
	if (tab_load()) { notdone(S_NOT_WRITTEN, S_RP_O_HFS, tab_reason); return; }
	if (!(e = ent(RK_SNAPSHOT))) { notdone(S_NOT_WRITTEN, S_RP_O_HFS, T(S_RP_R_NOENT)); bd_close(); return; }
	size = e->blocks * 512;
	b = (u8 *)AllocMem(size, MEMF_PUBLIC);
	if (!b) { notdone(S_NOT_WRITTEN, S_RP_O_HFS, T(S_R_NOMEM)); bd_close(); return; }
	fh = dos_open(path, MODE_OLDFILE);
	r = fh ? dos_read(fh, b, size - 80) : -1;
	if (fh) dos_close(fh);
	if (r < 0) { notdone(S_NOT_WRITTEN, S_RP_O_HFS, dos_reason(IoErr())); FreeMem((u32)b, size); bd_close(); return; }
	n = (u32)r;
	if (n == size - 80) { const char *c = T(S_SN_CUT); u32 l = slen(c); mcpy(b + n, c, l); n += l; }
	for (i = 0; i < n; i++) if (b[i] == '\n') b[i] = '\r';
	for (i = n; i < size - 1; i++) b[i] = ' ';
	b[size - 1] = '\r';
	r = bd_io(3, e->lba, e->blocks, b);
	if (r) notdone(S_NOT_WRITTEN, S_RP_O_HFS, ioerr_text(r));
	else P(S_SN_HFS, n, e->lba);
	FreeMem((u32)b, size);
	bd_close();
}

/* ---- VALIDATE (validate.c): the AmigaOS part into slot 1 of Full check.txt, the Mac part from slot 0 ----
 * path: the AmigaOS part as written to S:Probe (LF text); *mac: a new buffer (AllocMem, *mac_size
 * bytes) with the Mac part as LF text (*mac_n bytes), or 0. Returns 0 = slot 1 written, else -1 (reason shown). */
int check_hfs(const char *path, u8 **mac, u32 *mac_n, u32 *mac_size)
{
	struct rpt_ent *e;
	u32 fh, size, n, i;
	s32 r;
	u8 *b;
	*mac = 0; *mac_n = 0; *mac_size = 0;
	if (tab_load()) { notdone(S_NOT_WRITTEN, S_VA_O_HFS, tab_reason); bd_close(); return -1; }
	if (!(e = ent(RK_CHECK)) || e->slots != RPT_CHECK_SLOTS) { notdone(S_NOT_WRITTEN, S_VA_O_HFS, T(S_RP_R_NOENT)); bd_close(); return -1; }
	size = e->blocks * 512 / RPT_CHECK_SLOTS;
	b = (u8 *)AllocMem(size + 1, MEMF_PUBLIC);
	if (!b) { notdone(S_NOT_WRITTEN, S_VA_O_HFS, T(S_R_NOMEM)); bd_close(); return -1; }
	if (bd_io(2, e->lba, size / 512, b) == 0) {
		n = mac_to_lf(b, size);
		b[n] = 0;
		*mac = b; *mac_n = n; *mac_size = size + 1;
		b = (u8 *)AllocMem(size + 1, MEMF_PUBLIC);
		if (!b) { bd_close(); return -1; }
	}
	fh = dos_open(path, MODE_OLDFILE);
	r = fh ? dos_read(fh, b, size - 80) : -1;
	if (fh) dos_close(fh);
	if (r < 0) { notdone(S_NOT_WRITTEN, S_VA_O_HFS, dos_reason(IoErr())); FreeMem((u32)b, size + 1); bd_close(); return -1; }
	n = (u32)r;
	if (n == size - 80) { const char *c = T(S_SN_CUT); u32 l = slen(c); mcpy(b + n, c, l); n += l; }
	for (i = 0; i < n; i++) if (b[i] == '\n') b[i] = '\r';
	for (i = n; i < size - 1; i++) b[i] = ' ';
	b[size - 1] = '\r';
	r = bd_io(3, e->lba + size / 512, size / 512, b);
	FreeMem((u32)b, size + 1);
	bd_close();
	if (r) { notdone(S_NOT_WRITTEN, S_VA_O_HFS, ioerr_text(r)); return -1; }
	return 0;
}

/* n blocks of the scratch area (report table [6], [7]; report.h): the only blocks a write test of
 * VALIDATE writes. Returns 0 or the error; *lba = its first block */
s32 scratch_rw(int write, u32 n, u8 *buf, u32 *lba)
{
	s32 r;
	*lba = 0;
	if (tab_load()) { bd_close(); return -100; }
	if (!tab[6] || tab[7] < n) { bd_close(); return -103; }
	*lba = tab[6];
	r = bd_io(write ? 3 : 2, tab[6], n, buf);
	bd_close();
	return r;
}

/* the scratch area (report table [6], [7]) on the boot disk (HWINFO[16]): 0, or the reason it is not known */
const char *scratch_area(u32 *lba, u32 *n)
{
	*lba = *n = 0;
	if (tab_load()) { bd_close(); return tab_reason; }
	*lba = tab[6]; *n = tab[7];
	bd_close();
	return *lba && *n ? 0 : T(S_PD_R_NOSCR);
}

/* ---- PROFILE ALWAYS|KEY: the report table's flag (stage 2 s2prof.c) ---- */
void cmd_profile(const char *arg)
{
	u32 i, s = 0, want;
	s32 r;
	head(S_H_PROF);
	if (tab_load()) { notdone(S_NOT_READ, S_RP_O_TAB, tab_reason); bd_close(); return; }
	P(S_PR_NOW, T(tab[3] & RPT_F_PROFILE_ALWAYS ? S_RP_ALWAYS : S_RP_KEY));
	if (!arg) { bd_close(); return; }
	if (sieq(arg, T(K_ALWAYS))) want = RPT_F_PROFILE_ALWAYS;
	else if (sieq(arg, T(K_KEY))) want = 0;
	else { P(S_BADARG, T(K_PROFILE), arg); bd_close(); return; }
	if (!O.write) { notdone(S_NOT_WRITTEN, S_RP_O_TAB, T(S_NEEDWRITE)); bd_close(); return; }
	tab[3] = (tab[3] & ~RPT_F_PROFILE_ALWAYS) | want;
	for (i = 0; i < 127; i++) s += tab[i];
	tab[127] = ~s;
	r = bd_io(3, HWINFO[23] - 1, 1, tab);
	if (r) notdone(S_NOT_WRITTEN, S_RP_O_TAB, ioerr_text(r));
	else P(S_PR_SET, T(want ? S_RP_ALWAYS : S_RP_KEY));
	bd_close();
}

void set_reports(void) { reports_set(1); bd_close(); }
