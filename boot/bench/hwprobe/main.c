/* Hardware probe: command line, dispatch, script files. */
#include "hwp.h"

static const u16 kw_cmd[] = { K_RB, K_RW, K_RL, K_WB, K_WW, K_WL, K_DUMP, K_REGS, K_CPU, K_SCRIPT, K_HELP, K_FLOPPY,
	K_SOUND, K_SERIAL, K_TIMERS, K_ADB, K_SCSI, K_DAYNA, K_CACHE, K_CART, K_SYSTEM, K_TEST, K_BOOTLOG, K_ALL,
	K_SOFTWARE, K_REPORTS, K_SNAPSHOT, K_PROFILE, K_VALIDATE, K_SPEED, K_DAFB, K_DISP50, K_PDMA, K_EASC, K_NMI, K_COHER, K_FPU };

static int tokenize(char *s, char **tok, int max)
{
	int n = 0;
	while (*s && n < max) {
		while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r') s++;
		if (!*s) break;
		if (*s == '"') { tok[n++] = ++s; while (*s && *s != '"') s++; }
		else { tok[n++] = s; while (*s && *s != ' ' && *s != '\t' && *s != '\n' && *s != '\r') s++; }
		if (*s) *s++ = 0;
	}
	return n;
}

static int numopt(const char *v, u32 *out, const char *tok)
{
	if (!parse_num(v, out)) { P(S_BADNUM, tok); return -1; }
	return 0;
}

static void run_set(int cmd, void (*fn)(void), int setname)
{
	(void)cmd;
	if (rep_open(T(setname), 0)) return;
	fn();
	rep_close();
}

static void set_all(void)
{
	set_system(); if (brk()) return;
	set_cart(); if (brk()) return;
	set_cpu(); set_regs(T(K_ALL)); if (brk()) return;
	set_timers(); if (brk()) return;
	set_sound(); if (brk()) return;
	set_easc(); if (brk()) return;
	set_serial(); if (brk()) return;
	set_adb(); if (brk()) return;
	set_scsi(); if (brk()) return;
	set_pdma(); if (brk()) return;
	set_dayna(); if (brk()) return;
	set_floppy(); if (brk()) return;
	set_cache(); if (brk()) return;
	set_coher(); if (brk()) return;
	set_fpu(); if (brk()) return;
	set_dafb(); if (brk()) return;
	set_test();
}

static int run_line(char *line, int depth);

static void run_script(const char *path, int depth)
{
	u32 fh = dos_open(path, MODE_OLDFILE), n, i, s;
	char *buf;
	if (!fh) { notdone(S_NOT_OPENED, S_FMT_S, dos_reason(IoErr()), path); return; }
	buf = (char *)AllocMem(16384, MEMF_PUBLIC | MEMF_CLEAR);
	if (!buf) { dos_close(fh); notdone(S_NOT_READ, S_FMT_S, T(S_R_NOMEM), path); return; }
	n = (u32)dos_read(fh, buf, 16383);
	dos_close(fh);
	if ((s32)n < 0) { notdone(S_NOT_READ, S_FMT_S, dos_reason(IoErr()), path); FreeMem((u32)buf, 16384); return; }
	buf[n] = 0;
	for (i = 0, s = 0; i <= n; i++) {
		if (buf[i] == '\n' || buf[i] == 0) {
			buf[i] = 0;
			if (buf[s] && buf[s] != ';') run_line(buf + s, depth + 1);
			s = i + 1;
			if (brk()) break;
		}
	}
	FreeMem((u32)buf, 16384);
}

static int run_line(char *line, int depth)
{
	char *tok[24], *pos[8];
	int nt = tokenize(line, tok, 24), np = 0, i, cmd = -1;
	struct opt keep = O;
	if (!nt) { Pt(T(S_HELP)); return 0; }
	for (i = 0; i < (int)NEL(kw_cmd); i++) if (sieq(tok[0], T(kw_cmd[i]))) cmd = kw_cmd[i];
	if (cmd < 0) { P(S_BADARG, T(S_SET_MON), tok[0]); return 5; }
	for (i = 1; i < nt; i++) {
		const char *t = tok[i];
		if (sieq(t, T(K_WRITE))) O.write = 1;
		else if (sieq(t, T(K_FORCE))) O.force = 1;
		else if (sieq(t, T(K_MOTOR))) O.motor = 1;
		else if (sieq(t, T(K_TRACKS))) O.tracks = 1;
		else if (sieq(t, T(K_FLOPPY)) && cmd == K_ALL) O.floppy = O.motor = 1;
		else if (sieq(t, T(K_EXTLOOP))) O.extloop = 1;
		else if (sieq(t, T(K_SCAN))) O.scan = 1;
		else if (sieq(t, T(K_FILES))) O.files = 1;
		else if (sieq(t, T(K_QUIET))) quiet = 1;
		else if (sieq(t, T(K_POWEROFF))) O.poweroff = 1;
		else if (sieq(t, T(K_PENDING))) O.pending = 1;
		else if (sipre(t, T(K_KEYSK))) { if (numopt(t + slen(T(K_KEYSK)), &O.keys, t)) return 5; }
		else if (sipre(t, T(K_ICON))) {
			char *c = tok[i] + slen(T(K_ICON)), *s = c;
			while (*s && *s != ',') s++;
			if (!*s) { P(S_BADNUM, t); return 5; }
			*s = 0;
			if (numopt(c, &O.icon_x, t) || numopt(s + 1, &O.icon_y, t)) return 5;
			O.icon_set = 1;
		}
		else if (sipre(t, T(K_TO))) O.to = t + slen(T(K_TO));
		else if (sipre(t, T(K_WRITETEST))) O.wtest = t + slen(T(K_WRITETEST));
		else if (sipre(t, T(K_CYL))) { if (numopt(t + slen(T(K_CYL)), &O.cyl, t)) return 5; }
		else if (sipre(t, T(K_HEADK))) { if (numopt(t + slen(T(K_HEADK)), &O.head, t)) return 5; }
		else if (sipre(t, T(K_FMODE))) { if (numopt(t + slen(T(K_FMODE)), &O.fmode, t)) return 5; }
		else if (sipre(t, T(K_SECS))) { if (numopt(t + slen(T(K_SECS)), &O.secs, t)) return 5; }
		else if (sipre(t, T(K_SIZE))) { if (numopt(t + slen(T(K_SIZE)), &O.size, t)) return 5; }
		else if (sipre(t, T(K_UNIT))) { if (numopt(t + slen(T(K_UNIT)), &O.unit, t)) return 5; O.has_unit = 1; }
		else if (sipre(t, T(K_DEBUGLOG))) { if (numopt(t + slen(T(K_DEBUGLOG)), &O.debug_set, t)) return 5; O.has_debug = 1; }
		else if (sipre(t, T(K_NEXTCD))) { if (numopt(t + slen(T(K_NEXTCD)), &O.nextcd, t)) return 5; O.has_nextcd = 1; }
		else if (np < 8) pos[np++] = tok[i];
		else { P(S_BADARG, tok[0], t); return 5; }
	}
	switch (cmd) {
	case K_HELP: Pt(T(S_HELP)); break;
	case K_SCRIPT:
		if (!np || depth) { P(S_BADARG, tok[0], np ? pos[0] : T(S_EMPTY)); break; }
		if (O.to && rep_open(T(S_SET_MON), 0)) break;
		run_script(pos[0], depth);
		rep_close();
		break;
	case K_RB: case K_RW: case K_RL: case K_WB: case K_WW: case K_WL: case K_DUMP: case K_REGS: case K_CPU:
		if (O.to && !depth && rep_open(T(S_SET_MON), 0)) break;
		mon_cmd(cmd, pos, np);
		if (!depth) rep_close();
		break;
	case K_FLOPPY: run_set(cmd, set_floppy, S_SET_FLOPPY); break;
	case K_SOUND: run_set(cmd, set_sound, S_SET_SOUND); break;
	case K_SERIAL: run_set(cmd, set_serial, S_SET_SERIAL); break;
	case K_TIMERS: run_set(cmd, set_timers, S_SET_TIMERS); break;
	case K_ADB: run_set(cmd, set_adb, S_SET_ADB); break;
	case K_SCSI: run_set(cmd, set_scsi, S_SET_SCSI); break;
	case K_DAYNA: run_set(cmd, set_dayna, S_SET_DAYNA); break;
	case K_CACHE: run_set(cmd, set_cache, S_SET_CACHE); break;
	case K_DAFB: run_set(cmd, set_dafb, S_SET_DAFB); break;
	case K_DISP50: run_set(cmd, set_display50, S_SET_DISP50); break;
	case K_PDMA: run_set(cmd, set_pdma, S_SET_PDMA); break;
	case K_EASC: run_set(cmd, set_easc, S_SET_EASC); break;
	case K_NMI: run_set(cmd, set_nmi, S_SET_NMI); break;
	case K_COHER: run_set(cmd, set_coher, S_SET_COHER); break;
	case K_FPU: run_set(cmd, set_fpu, S_SET_FPU); break;
	case K_CART: run_set(cmd, set_cart, S_SET_CART); break;
	case K_SYSTEM: run_set(cmd, set_system, S_SET_SYSTEM); break;
	case K_TEST: run_set(cmd, set_test, S_SET_TEST); break;
	case K_BOOTLOG: set_bootlog(); break;
	case K_ALL: O.all = 1; run_set(cmd, set_all, S_SET_ALL); if (!brk()) set_bootlog(); break;
	case K_SOFTWARE: run_set(cmd, set_software, S_SET_SOFTWARE); break;
	case K_SPEED: {
		/* bit n: part n (speed.c set_speed) */
		static const u16 kp[11] = { K_SP_TICK, K_SP_WRITES, K_SP_RENDER, K_SP_MACCARD, K_SP_SCSI, K_SP_PAULA, K_SP_WB, K_SP_VBR0,
		                            K_SP_FORMS, K_SP_BLIT, K_SP_CPU };
		int j, k;
		for (j = 0; j < np; j++) {
			for (k = 0; k < 11 && !sieq(pos[j], T(kp[k])); k++) ;
			if (k == 11) { P(S_BADARG, tok[0], pos[j]); return 5; }
			O.speed_parts |= 1u << k;
		}
		/* the text held while the set measures (rt.c rep_hold); without memory for it, written as it comes */
		if (rep_hold(T(S_SET_SPEED))) { set_speed(); rep_release(); rep_close(); }
		else run_set(cmd, set_speed, S_SET_SPEED);
		break;
	}
	case K_REPORTS: run_set(cmd, set_reports, S_SET_REPORTS); break;
	case K_SNAPSHOT: run_set(cmd, set_snapshot, S_SET_SNAPSHOT); if (!brk() && !O.to) snap_to_hfs(rep_path); break;
	case K_PROFILE: cmd_profile(np ? pos[0] : 0); break;
	case K_VALIDATE:
		if (O.pending && !validate_pending()) break;    /* PENDING: only after the Mac part of this startup */
		if (rep_open(T(S_SET_VALIDATE), 0)) break;
		set_validate();
		rep_close();
		if (!brk() && !O.to) validate_finish(rep_path);
		break;
	}
	out_flush();
	O = keep;
	return 0;
}

int hwp_main(char *arg, u32 len)
{
	static char line[512];
	u32 task, tio[10], tport, i;
	int rc;
	SysBase = *(volatile u32 *)4;
	DOSBase = OpenLibrary(T(S_LIB_DOS), 37);
	if (!DOSBase) return 20;
	GfxBase = OpenLibrary(T(S_LIB_GFX), 37);
	IntBase = OpenLibrary(T(S_LIB_INT), 37);
	for (i = 0; i < 10; i++) tio[i] = 0;
	tport = CreateMsgPort();
	if (tport) {
		((u8 *)tio)[8] = 5;
		*(u32 *)((u8 *)tio + 14) = tport;
		*(u16 *)((u8 *)tio + 18) = 40;
		if (OpenDevice(T(S_DEV_TIMER), 2, (u32)tio, 0) == 0) TimerBase = *(u32 *)((u8 *)tio + 20);   /* UNIT_ECLOCK */
	}
	task = FindTask(0);
	old_trap = *(volatile u32 *)(task + 50);           /* tc_TrapCode */
	*(volatile u32 *)(task + 50) = (u32)trap_code;
	if (len > sizeof line - 1) len = sizeof line - 1;
	for (i = 0; i < len; i++) line[i] = arg[i];
	line[len] = 0;
	rc = run_line(line, 0);
	out_flush();
	*(volatile u32 *)(task + 50) = old_trap;
	if (TimerBase) CloseDevice((u32)tio);
	DeleteMsgPort(tport);
	CloseLibrary(IntBase); CloseLibrary(GfxBase); CloseLibrary(DOSBase);
	return rc;
}
