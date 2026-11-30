/* cd.device (CD32 cd.device V40 commands, devices/cd.h) on a SCSI CD-ROM drive of macscsi.device.
 * Requests go to a device task (cd_task), which reads data with CMD_READ on macscsi.device unit 7 (the
 * first CD-ROM drive) and sends audio and TOC commands as HD_SCSICMD (SCSI-2, section 14: READ TOC
 * $43, READ SUB-CHANNEL $42, PLAY AUDIO(12) $A5, PAUSE/RESUME $4B).
 * Audio: PLAY goes to the drive (its analogue output). A drive that refuses it (qemu's scsi-cd has no
 * audio commands) gets a timed play instead: the request completes after the tracks' length and
 * CD_QCODE reports the position from the elapsed time, without sound.
 * CD_READXL: each CDXL node is filled in turn and its IntCode called (a1 = IntData, a2 = node),
 * paced at the CD_CONFIG XL speed (75 or 150 sectors per second, 2048 bytes each).
 * Offsets: exec/io.h (IOStdReq), exec/ports.h, exec/tasks.h, devices/scsidisk.h (SCSICmd),
 * devices/timer.h, devices/trackdisk.h (DriveGeometry). */
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef int s32;

extern u32 lvo_call(u32 base, s32 lvo, u32 *regs);
extern void int_call(u32 code, u32 data, u32 node);
extern void task_entry(void);
extern const char devname[];

#define SYSBASE (*(volatile u32 *)4)
#define B(p, o)  (*(volatile u8 *)((u32)(p) + (o)))
#define W(p, o)  (*(volatile u16 *)((u32)(p) + (o)))
#define L(p, o)  (*(volatile u32 *)((u32)(p) + (o)))

/* exec LVOs (exec/exec_lib.fd) */
#define LVO_Disable      (-120)
#define LVO_Enable       (-126)
#define LVO_Forbid       (-132)
#define LVO_Permit       (-138)
#define LVO_AllocMem     (-198)
#define LVO_Remove       (-252)
#define LVO_AddTask      (-282)
#define LVO_FindTask     (-294)
#define LVO_SetSignal    (-306)
#define LVO_Wait         (-318)
#define LVO_Signal       (-324)
#define LVO_GetMsg       (-372)
#define LVO_ReplyMsg     (-378)
#define LVO_OpenDevice   (-444)
#define LVO_DoIO         (-456)
#define LVO_SendIO       (-462)
#define LVO_CheckIO      (-468)
#define LVO_WaitIO       (-474)
#define LVO_AbortIO      (-480)
#define LVO_PutMsg       (-366)
#define LVO_CreateIORequest (-654)
#define LVO_CreateMsgPort   (-666)

/* IOStdReq */
#define IO_DEVICE  20
#define IO_UNIT    24
#define IO_COMMAND 28
#define IO_FLAGS   30
#define IO_ERROR   31
#define IO_ACTUAL  32
#define IO_LENGTH  36
#define IO_DATA    40
#define IO_OFFSET  44
#define MP_SIGBIT  15
#define MP_MSGLIST 20

#define CD_RESET 1
#define CD_READ 2
#define CD_MOTOR 9
#define CD_SEEK 10
#define CD_CHANGENUM 13
#define CD_CHANGESTATE 14
#define CD_PROTSTATUS 15
#define CD_GETDRIVETYPE 18
#define CD_GETNUMTRACKS 19
#define CD_ADDCHANGEINT 20
#define CD_REMCHANGEINT 21
#define CD_GETGEOMETRY 22
#define CD_EJECT 23
#define CD_INFO 32
#define CD_CONFIG 33
#define CD_TOCMSF 34
#define CD_TOCLSN 35
#define CD_READXL 36
#define CD_PLAYTRACK 37
#define CD_PLAYMSF 38
#define CD_PLAYLSN 39
#define CD_PAUSE 40
#define CD_SEARCH 41
#define CD_QCODEMSF 42
#define CD_QCODELSN 43
#define CD_ATTENUATE 44
#define CD_ADDFRAMEINT 45
#define CD_REMFRAMEINT 46

#define IOERR_OPENFAIL (-1)
#define CDERR_ABORTED (-2)
#define CDERR_NOCMD (-3)
#define CDERR_BADLENGTH (-4)
#define CDERR_NotSpecified 20
#define CDERR_NoDisk 29
#define CDERR_BadUnitNum 32
#define CDERR_InvalidState 37

#define CDSTSF_CLOSED 0x0001
#define CDSTSF_DISK 0x0002
#define CDSTSF_SPIN 0x0004
#define CDSTSF_TOC 0x0008
#define CDSTSF_CDROM 0x0010
#define CDSTSF_PLAYING 0x0020
#define CDSTSF_PAUSED 0x0040

#define HD_SCSICMD 28
#define TD_CHANGENUM 13
#define TD_CHANGESTATE 14
#define TR_ADDREQUEST 9
#define TR_GETSYSTIME 10
#define SCSI_UNIT 7                 /* macscsi.device: the first CD-ROM drive on the bus */
#define SIGF_SINGLE 0x10

static u32 E4(s32 lvo, u32 d0, u32 d1, u32 a0, u32 a1)
{
	u32 r[6];
	r[0] = d0; r[1] = d1; r[2] = a0; r[3] = a1; r[4] = 0; r[5] = 0;
	return lvo_call(SYSBASE, lvo, r);
}
#define Disable()  E4(LVO_Disable, 0, 0, 0, 0)
#define Enable()   E4(LVO_Enable, 0, 0, 0, 0)
#define ReplyMsg(m) E4(LVO_ReplyMsg, 0, 0, 0, (u32)(m))
#define DoIO(io)   E4(LVO_DoIO, 0, 0, 0, (u32)(io))

/* ---- state shared with the caller side (cd_beginio, cd_abortio) ---- */
static volatile u32 cd_port, cd_task_p, opener;
static volatile u8 task_up;
static u32 unit_dummy[4];           /* io_Unit for the callers: a non-zero unit pointer */

/* ---- device task state ---- */
static u32 scsi_io, scsi_port, tmr_io, tmr_port, clk_io;
static u8 cmd_buf[12], sense[32];
static u8 toc_raw[808];
static u8 first_track, last_track, toc_ok;
static u8 trk_ctl[100];             /* CtlAdr in cd.device order: control high nibble, ADR low */
static u32 trk_lsn[101];            /* [last + 1] = lead-out */
static u32 toc_change = 0xFFFFFFFF;
static u16 play_speed = 75, read_speed = 150, xl_speed = 75, sector_size = 2048, xl_ecc = 1, eject_reset = 0;
static volatile u32 play_req, xl_req;
static volatile u8 play_abort, xl_abort;
static u8 play_sim, paused;
static u32 play_start, play_end, play_base_fr, play_t0;  /* timed play: start/end LSN, frames before t0, t0 in frames */
#define NPEND 8
static volatile u32 chg_req[NPEND], frm_req[NPEND];
static u8 *cache;                   /* 16 sectors read ahead for byte-addressed reads */
static u32 cache_lsn = 0xFFFFFFFF;
#define CACHE_SECS 16

static void put_pend(volatile u32 *a, u32 io)
{
	int i;
	for (i = 0; i < NPEND; i++) if (!a[i]) { a[i] = io; return; }
	B(io, IO_ERROR) = (u8)CDERR_NotSpecified;
	ReplyMsg(io);
}
static void rem_pend(volatile u32 *a, u32 io)
{
	int i;
	u32 d = L(io, IO_DATA);
	Disable();
	for (i = 0; i < NPEND; i++)
		if (a[i] && L(a[i], IO_DATA) == d) { u32 p = a[i]; a[i] = 0; ReplyMsg(p); }
	Enable();
}

/* ---- SCSI ---- */
/* one HD_SCSICMD to the drive; 0 = good status */
static int scsi(const u8 *cdb, int n, void *data, u32 len, int rd)
{
	static u8 sc[30];
	int i;
	for (i = 0; i < n; i++) cmd_buf[i] = cdb[i];
	L(sc, 0) = (u32)data; L(sc, 4) = len; L(sc, 8) = 0;
	L(sc, 12) = (u32)cmd_buf; W(sc, 16) = (u16)n; W(sc, 18) = 0;
	B(sc, 20) = (u8)((rd ? 1 : 0) | 2);           /* SCSIF_READ, SCSIF_AUTOSENSE */
	B(sc, 21) = 0;
	L(sc, 22) = (u32)sense; W(sc, 26) = sizeof sense; W(sc, 28) = 0;
	W(scsi_io, IO_COMMAND) = HD_SCSICMD;
	L(scsi_io, IO_DATA) = (u32)sc; L(scsi_io, IO_LENGTH) = 30;
	DoIO(scsi_io);
	return B(scsi_io, IO_ERROR) || B(sc, 21);
}
static u32 td_cmd(int cmd)
{
	W(scsi_io, IO_COMMAND) = (u16)cmd;
	L(scsi_io, IO_LENGTH) = 0; L(scsi_io, IO_DATA) = 0;
	DoIO(scsi_io);
	return L(scsi_io, IO_ACTUAL);
}
/* sectors [lsn, lsn + n) into dst; 0 = read */
static int read_secs(u32 lsn, u32 n, void *dst)
{
	W(scsi_io, IO_COMMAND) = 2;                  /* CMD_READ */
	L(scsi_io, IO_DATA) = (u32)dst; L(scsi_io, IO_LENGTH) = n * 2048; L(scsi_io, IO_OFFSET) = lsn * 2048;
	DoIO(scsi_io);
	return B(scsi_io, IO_ERROR);
}
/* len bytes from byte offset off into dst (any alignment): whole sectors straight into dst, the rest
 * through the read-ahead cache */
static int read_bytes(u32 off, u8 *dst, u32 len)
{
	while (len) {
		u32 lsn = off >> 11, in = off & 2047, n;
		if (!in && len >= 2048 && !((u32)dst & 1)) {
			n = len >> 11;
			if (lsn >= cache_lsn && lsn < cache_lsn + CACHE_SECS) n = 1;   /* from the cache below */
			else {
				if (n > 64) n = 64;
				if (read_secs(lsn, n, dst)) return CDERR_NotSpecified;
				off += n << 11; dst += n << 11; len -= n << 11;
				continue;
			}
		}
		if (!(lsn >= cache_lsn && lsn < cache_lsn + CACHE_SECS)) {
			if (read_secs(lsn, CACHE_SECS, cache)) { cache_lsn = 0xFFFFFFFF; return CDERR_NotSpecified; }
			cache_lsn = lsn;
		}
		n = ((cache_lsn + CACHE_SECS) << 11) - off;
		if (n > len) n = len;
		{
			const u8 *s = cache + (off - (cache_lsn << 11));
			u32 i;
			for (i = 0; i < n; i++) dst[i] = s[i];
		}
		off += n; dst += n; len -= n;
	}
	return 0;
}

/* ---- table of contents (READ TOC, format 0, LBA addresses) ---- */
static int toc_read(void)
{
	static const u8 cdb[10] = { 0x43, 0, 0, 0, 0, 0, 0, (u8)(sizeof toc_raw >> 8), (u8)(sizeof toc_raw & 0xFF), 0 };
	u32 cn = td_cmd(TD_CHANGENUM), n, i;
	if (toc_ok && cn == toc_change) return 0;
	toc_ok = 0;
	if (td_cmd(TD_CHANGESTATE)) return CDERR_NoDisk;
	if (scsi(cdb, 10, toc_raw, sizeof toc_raw, 1)) return CDERR_NotSpecified;
	n = ((u32)toc_raw[0] << 8 | toc_raw[1]) + 2;
	if (n > sizeof toc_raw) n = sizeof toc_raw;
	first_track = toc_raw[2]; last_track = toc_raw[3];
	if (!first_track || last_track < first_track || last_track > 99) return CDERR_NotSpecified;
	for (i = 4; i + 8 <= n; i += 8) {
		u8 t = toc_raw[i + 2];
		u32 a = (u32)toc_raw[i + 4] << 24 | (u32)toc_raw[i + 5] << 16 | (u32)toc_raw[i + 6] << 8 | toc_raw[i + 7];
		u8 ca = (u8)((toc_raw[i + 1] << 4) | (toc_raw[i + 1] >> 4));   /* SCSI: ADR high, CONTROL low */
		if (t == 0xAA) { trk_lsn[last_track + 1] = a; continue; }
		if (t >= 1 && t <= 99) { trk_lsn[t] = a; trk_ctl[t] = ca; }
	}
	toc_change = cn; toc_ok = 1;
	return 0;
}
static u32 msf0(u32 f)              /* RMSF of a frame count */
{
	return (f / 4500) << 16 | ((f / 75) % 60) << 8 | f % 75;
}
static u32 msf(u32 lsn)             /* RMSF of an LSN: LSN 0 is 00:02:00 */
{
	return msf0(lsn + 150);
}
static u32 lsn_of(u32 m)            /* LSN of an RMSF */
{
	u32 f = ((m >> 16) & 0xFF) * 4500 + ((m >> 8) & 0xFF) * 75 + (m & 0xFF);
	return f >= 150 ? f - 150 : 0;
}

/* ---- time (timer.device UNIT_MICROHZ), in CD frames of 1/75 s ---- */
static u32 now_fr(void)
{
	W(clk_io, IO_COMMAND) = TR_GETSYSTIME;
	DoIO(clk_io);
	return L(clk_io, 32) * 75 + L(clk_io, 36) / 13334;
}
static void tmr_start(u32 us)
{
	W(tmr_io, IO_COMMAND) = TR_ADDREQUEST;
	L(tmr_io, 32) = us / 1000000; L(tmr_io, 36) = us % 1000000;
	E4(LVO_SendIO, 0, 0, 0, tmr_io);
}
static u8 tmr_busy;
static void sleep_us(u32 us)
{
	if (tmr_busy) { E4(LVO_AbortIO, 0, 0, 0, tmr_io); E4(LVO_WaitIO, 0, 0, 0, tmr_io); tmr_busy = 0; }
	tmr_start(us);
	E4(LVO_WaitIO, 0, 0, 0, tmr_io);
}

/* ---- audio ---- */
static u32 play_pos(void)           /* current LSN of the play (timed play: from the elapsed time) */
{
	u32 f = play_base_fr + (paused ? 0 : now_fr() - play_t0);
	return play_start + f;
}
static void play_done(int err)
{
	u32 io = play_req;
	play_req = 0;
	if (!io) return;
	B(io, IO_ERROR) = (u8)err;
	ReplyMsg(io);
}
static void play_stop_drive(void)
{
	static const u8 pause[10] = { 0x4B, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
	if (!play_sim) scsi(pause, 10, 0, 0, 1);
}
static void play_begin(u32 io, u32 s, u32 e)
{
	u8 cdb[12];
	u32 n = e > s ? e - s : 0;
	if (play_req) { play_stop_drive(); play_done(CDERR_ABORTED); }
	if (!n) { B(io, IO_ERROR) = (u8)CDERR_BADLENGTH; ReplyMsg(io); return; }
	cdb[0] = 0xA5; cdb[1] = 0;
	cdb[2] = (u8)(s >> 24); cdb[3] = (u8)(s >> 16); cdb[4] = (u8)(s >> 8); cdb[5] = (u8)s;
	cdb[6] = (u8)(n >> 24); cdb[7] = (u8)(n >> 16); cdb[8] = (u8)(n >> 8); cdb[9] = (u8)n;
	cdb[10] = 0; cdb[11] = 0;
	play_sim = scsi(cdb, 12, 0, 0, 1) != 0;
	play_start = s; play_end = e; play_base_fr = 0; play_t0 = now_fr(); paused = 0;
	play_abort = 0;
	play_req = io;
}
/* the drive's audio status (READ SUB-CHANNEL, current position); fills q (QCode, LSN form) */
static int subq(u8 *st, u8 *q)
{
	static const u8 cdb[10] = { 0x42, 0, 0x40, 1, 0, 0, 0, 0, 16, 0 };
	static u8 r[16];
	if (scsi(cdb, 10, r, 16, 1)) return -1;
	*st = r[1];
	if (q) {
		q[0] = (u8)((r[5] << 4) | (r[5] >> 4)); q[1] = r[6]; q[2] = r[7]; q[3] = 0;
		L(q, 8) = (u32)r[8] << 24 | (u32)r[9] << 16 | (u32)r[10] << 8 | r[11];
		L(q, 4) = (u32)r[12] << 24 | (u32)r[13] << 16 | (u32)r[14] << 8 | r[15];
	}
	return 0;
}
static void play_service(void)
{
	u8 st;
	if (!play_req) return;
	if (play_abort) { play_stop_drive(); play_done(CDERR_ABORTED); return; }
	if (paused) return;
	if (play_sim) { if (play_pos() >= play_end) play_done(0); return; }
	if (subq(&st, 0) || (st != 0x11 && st != 0x12)) play_done(0);   /* $11 playing, $12 paused */
}
static int track_of(u32 lsn)
{
	int t;
	for (t = last_track; t > first_track; t--) if (lsn >= trk_lsn[t]) return t;
	return first_track;
}

/* ---- CD_READXL ---- */
static void do_readxl(u32 io)
{
	u32 list = L(io, IO_DATA), n, off = L(io, IO_OFFSET), max = L(io, IO_LENGTH), total = 0;
	u32 t0 = now_fr(), sp = xl_speed ? xl_speed : 75;
	int err = 0;
	xl_abort = 0;
	xl_req = io;
	for (n = L(list, 0); n && L(n, 0); n = L(n, 0)) {       /* lh_Head; the tail node has no successor */
		u32 len = L(n, 12);
		if (xl_abort) { err = CDERR_ABORTED; break; }
		if (max && max != 0xFFFFFFFF && total + len > max) len = max - total;
		if ((err = read_bytes(off, (u8 *)L(n, 8), len)) != 0) break;
		L(n, 16) = len;
		off += len; total += len;
		{
			/* pace: total bytes at sp sectors of 2048 bytes per second, in frames of 1/75 s */
			u32 due = t0 + total / ((u32)sp * 2048u / 75u);
			u32 t = now_fr();
			if (due > t) sleep_us((due - t) * 13333);
		}
		if (L(n, 24)) int_call(L(n, 24), L(n, 20), n);
		if (max && max != 0xFFFFFFFF && total >= max) break;
	}
	xl_req = 0;
	L(io, IO_ACTUAL) = total;
	B(io, IO_ERROR) = (u8)err;
	ReplyMsg(io);
}

#ifdef CDDEBUG
/* test builds (make -C cd32 CDDEBUG=1): every command but the 17th and later CD_READs on the
 * cartridge's serial console (handoff page RTGINFO[8] puts_, RTGINFO[9] hex; cart/vecs.c) */
#define RTGINFO ((volatile u32 *)0x00F7F100)
static void say(const char *s) { if (RTGINFO[8]) ((void (*)(const char *))RTGINFO[8])(s); }
static void hx(u32 v, int n) { if (RTGINFO[9]) ((void (*)(u32, int))RTGINFO[9])(v, n); }
static u32 reads_c;
static void log_cmd(u32 io)
{
	u16 cmd = W(io, IO_COMMAND);
	if (cmd == CD_READ && ++reads_c > 16) return;
	say("[cd] cmd "); hx(cmd, 2); say(" offset "); hx(L(io, IO_OFFSET), 8); say(" length "); hx(L(io, IO_LENGTH), 8);
	say(" task "); say(*(const char **)(L(L(io, 14), 16) + 10)); say("\n");
}
#endif

/* ---- the commands ---- */
static void dispatch(u32 io)
{
	u16 cmd = W(io, IO_COMMAND);
	u32 data = L(io, IO_DATA), len = L(io, IO_LENGTH), off = L(io, IO_OFFSET);
	int err = 0;
#ifdef CDDEBUG
	log_cmd(io);
#endif
	L(io, IO_ACTUAL) = 0;
	switch (cmd) {
	case CD_READ:
		if ((err = read_bytes(off, (u8 *)data, len)) == 0) L(io, IO_ACTUAL) = len;
		break;
	case CD_READXL:
		do_readxl(io);
		return;
	case CD_INFO: {
		u8 inf[34];
		u32 i, st = CDSTSF_CLOSED;
		for (i = 0; i < 34; i++) inf[i] = 0;
		if (!toc_read()) {
			st |= CDSTSF_DISK | CDSTSF_SPIN | CDSTSF_TOC;
			if (trk_ctl[first_track] & 0x40) st |= CDSTSF_CDROM;
		}
		if (play_req) st |= paused ? CDSTSF_PAUSED : CDSTSF_PLAYING;
		W(inf, 0) = play_speed; W(inf, 2) = read_speed; W(inf, 4) = xl_speed; W(inf, 6) = sector_size;
		W(inf, 8) = xl_ecc; W(inf, 10) = eject_reset; W(inf, 20) = 150; W(inf, 22) = 0; W(inf, 24) = (u16)st;
		if (len > 34) len = 34;
		for (i = 0; i < len; i++) B(data, i) = inf[i];
		L(io, IO_ACTUAL) = len;
		break;
	}
	case CD_CONFIG: {
		u32 t = data;
		while (t) {
			u32 tag = L(t, 0), v = L(t, 4);
			if (tag == 0) break;                                 /* TAG_DONE */
			if (tag == 2) { t = v; continue; }                  /* TAG_MORE */
			if (tag == 3) { t += 8 * (v + 1); continue; }       /* TAG_SKIP */
			if (tag == 0x0001) play_speed = (u16)v;
			else if (tag == 0x0002) read_speed = (u16)v;
			else if (tag == 0x0003) xl_speed = (u16)v;
			else if (tag == 0x0004) sector_size = (u16)v;
			else if (tag == 0x0005) xl_ecc = (u16)v;
			else if (tag == 0x0006) eject_reset = (u16)v;
			t += 8;
		}
		break;
	}
	case CD_TOCMSF: case CD_TOCLSN: {
		u32 e = off, i = 0;
		if ((err = toc_read()) != 0) break;
		for (; i < len && e <= last_track; i++, e++) {
			u8 *p = (u8 *)(data + 6 * i);
			u32 pos;
			if (e == 0) { p[0] = first_track; p[1] = last_track; pos = trk_lsn[last_track + 1]; }
			else { p[0] = trk_ctl[e]; p[1] = (u8)e; pos = trk_lsn[e]; }
			if (e != 0 && e < first_track) { p[0] = 0; p[1] = (u8)e; pos = 0; }
			if (cmd == CD_TOCMSF) pos = msf(pos);
			p[2] = (u8)(pos >> 24); p[3] = (u8)(pos >> 16); p[4] = (u8)(pos >> 8); p[5] = (u8)pos;
		}
		L(io, IO_ACTUAL) = i;
		break;
	}
	case CD_PLAYTRACK:
		if ((err = toc_read()) != 0) break;
		if (off < first_track || off > last_track) { err = CDERR_BADLENGTH; break; }
		{
			u32 e = off + (len ? len : 1);
			if (e > (u32)last_track + 1) e = last_track + 1;
			play_begin(io, trk_lsn[off], trk_lsn[e]);
		}
		return;
	case CD_PLAYMSF:
		if ((err = toc_read()) != 0) break;
		play_begin(io, lsn_of(off), lsn_of(off) + lsn_of(len) + 150);
		return;
	case CD_PLAYLSN:
		if ((err = toc_read()) != 0) break;
		play_begin(io, off, off + len);
		return;
	case CD_PAUSE: {
		static u8 cdb[10] = { 0x4B, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
		L(io, IO_ACTUAL) = paused;
		if (len && !paused) {
			if (play_req) { play_base_fr = play_pos() - play_start; cdb[8] = 0; if (!play_sim) scsi(cdb, 10, 0, 0, 1); }
			paused = 1;
		} else if (!len && paused) {
			paused = 0;
			if (play_req) { play_t0 = now_fr(); cdb[8] = 1; if (!play_sim) scsi(cdb, 10, 0, 0, 1); }
		}
		break;
	}
	case CD_QCODEMSF: case CD_QCODELSN: {
		u8 q[12], st;
		u32 i;
		if (!play_req) { err = CDERR_InvalidState; break; }
		if (play_sim) {
			u32 p = play_pos();
			int t;
			if (p >= play_end) p = play_end - 1;
			t = track_of(p);
			q[0] = trk_ctl[t]; q[1] = (u8)t; q[2] = 1; q[3] = 0;
			L(q, 4) = p - trk_lsn[t]; L(q, 8) = p;
		} else if (subq(&st, q)) { err = CDERR_NotSpecified; break; }
		if (cmd == CD_QCODEMSF) { L(q, 4) = msf0(L(q, 4)); L(q, 8) = msf(L(q, 8)); }
		for (i = 0; i < 12 && i < (len ? len : 12); i++) B(data, i) = q[i];
		L(io, IO_ACTUAL) = 12;
		break;
	}
	case CD_ATTENUATE:
		L(io, IO_ACTUAL) = 0x7FFF;
		break;
	case CD_CHANGENUM:
		L(io, IO_ACTUAL) = td_cmd(TD_CHANGENUM);
		break;
	case CD_CHANGESTATE:
		L(io, IO_ACTUAL) = td_cmd(TD_CHANGESTATE);
		break;
	case CD_PROTSTATUS:
		L(io, IO_ACTUAL) = 1;
		break;
	case CD_GETNUMTRACKS:
		if ((err = toc_read()) == 0) L(io, IO_ACTUAL) = last_track;
		break;
	case CD_GETGEOMETRY: {
		u32 n = 0, i;
		if (!toc_read()) n = trk_lsn[last_track + 1];
		for (i = 0; i < 32 && i < len; i++) B(data, i) = 0;
		if (len >= 32) {
			L(data, 0) = 2048; L(data, 4) = n; L(data, 8) = n; L(data, 12) = 1; L(data, 16) = 1; L(data, 20) = 1;
			L(data, 24) = 1; B(data, 28) = 5; B(data, 29) = 1;   /* DG_CDROM, DGF_REMOVABLE */
			L(io, IO_ACTUAL) = 32;
		}
		break;
	}
	case CD_MOTOR:
		L(io, IO_ACTUAL) = 1;
		break;
	case CD_ADDCHANGEINT:
		put_pend(chg_req, io);
		return;
	case CD_REMCHANGEINT:
		rem_pend(chg_req, io);
		break;
	case CD_ADDFRAMEINT:
		put_pend(frm_req, io);
		return;
	case CD_REMFRAMEINT:
		rem_pend(frm_req, io);
		break;
	case CD_GETDRIVETYPE:
		L(io, IO_ACTUAL) = 5;       /* a CD-ROM drive (DG_CDROM) */
		break;
	case CD_RESET: case 3: case 4: case 5: case 6: case 7: case 8: case CD_SEEK: case CD_EJECT: case CD_SEARCH:
		break;
	default:
		err = CDERR_NOCMD;
	}
	B(io, IO_ERROR) = (u8)err;
	ReplyMsg(io);
}

/* ---- device task ---- */
void cd_task(void)
{
	static const char scsi_name[] = "macscsi.device", tmr_name[] = "timer.device";
	u32 port, psig, tsig;
	port = E4(LVO_CreateMsgPort, 0, 0, 0, 0);
	scsi_port = E4(LVO_CreateMsgPort, 0, 0, 0, 0);
	tmr_port = E4(LVO_CreateMsgPort, 0, 0, 0, 0);
	scsi_io = E4(LVO_CreateIORequest, 48, 0, scsi_port, 0);
	tmr_io = E4(LVO_CreateIORequest, 40, 0, tmr_port, 0);
	clk_io = E4(LVO_CreateIORequest, 40, 0, tmr_port, 0);
	cache = (u8 *)E4(LVO_AllocMem, CACHE_SECS * 2048, 0x10001, 0, 0);
	if (!port || !scsi_io || !tmr_io || !clk_io || !cache
	    || E4(LVO_OpenDevice, SCSI_UNIT, 0, (u32)scsi_name, scsi_io)
	    || E4(LVO_OpenDevice, 0, 0, (u32)tmr_name, tmr_io)) {
		task_up = 2;
		E4(LVO_Signal, SIGF_SINGLE, 0, 0, opener);
		E4(LVO_Wait, 0, 0, 0, 0);
	}
	{
		/* clk_io: a copy of the opened timer request (TR_GETSYSTIME, sync) */
		u32 i;
		for (i = 20; i < 32; i++) B(clk_io, i) = B(tmr_io, i);
	}
	cd_port = port;
	task_up = 1;
	E4(LVO_Signal, SIGF_SINGLE, 0, 0, opener);
	psig = 1u << B(port, MP_SIGBIT); tsig = 1u << B(tmr_port, MP_SIGBIT);
	for (;;) {
		u32 io;
		E4(LVO_Wait, psig | tsig, 0, 0, 0);
		if (tmr_busy && E4(LVO_CheckIO, 0, 0, 0, tmr_io)) { E4(LVO_WaitIO, 0, 0, 0, tmr_io); tmr_busy = 0; }
		while ((io = E4(LVO_GetMsg, 0, 0, port, 0)) != 0) dispatch(io);
		play_service();
		if (play_req && !tmr_busy) { tmr_start(200000); tmr_busy = 1; }
	}
}

/* ---- caller side ---- */
void cd_open(u32 dev, u32 io, u32 unit, u32 flags)
{
	(void)flags;
	if (unit != 0) { B(io, IO_ERROR) = (u8)IOERR_OPENFAIL; return; }
	if (!task_up) {
		u32 t = E4(LVO_AllocMem, 92, 0x10001, 0, 0), stk = E4(LVO_AllocMem, 8192, 0x10001, 0, 0);
		if (!t || !stk) { B(io, IO_ERROR) = (u8)IOERR_OPENFAIL; return; }
		B(t, 8) = 1; B(t, 9) = 10;                       /* NT_TASK, priority 10 */
		L(t, 10) = (u32)devname;
		L(t, 58) = stk; L(t, 62) = stk + 8192; L(t, 54) = stk + 8192;   /* tc_SPLower, tc_SPUpper, tc_SPReg */
		L(t, 74) = t + 78; L(t, 78) = 0; L(t, 82) = t + 74;   /* tc_MemEntry: empty list */
		opener = E4(LVO_FindTask, 0, 0, 0, 0);
		E4(LVO_SetSignal, 0, SIGF_SINGLE, 0, 0);
		cd_task_p = t;
		{
			u32 r[6];                                      /* AddTask: a1 task, a2 initial PC, a3 final PC (0: exec's) */
			r[0] = 0; r[1] = 0; r[2] = 0; r[3] = t; r[4] = (u32)task_entry; r[5] = 0;
			lvo_call(SYSBASE, LVO_AddTask, r);
		}
		while (!task_up) E4(LVO_Wait, SIGF_SINGLE, 0, 0, 0);
	}
	if (task_up != 1) { B(io, IO_ERROR) = (u8)IOERR_OPENFAIL; return; }
	L(io, IO_UNIT) = (u32)unit_dummy;
	B(io, IO_ERROR) = 0;
	W(dev, 32)++;                                         /* lib_OpenCnt */
	B(dev, 14) &= (u8)~8;                                 /* LIBF_DELEXP */
}
void cd_close(u32 dev, u32 io)
{
	L(io, IO_UNIT) = 0xFFFFFFFF; L(io, IO_DEVICE) = 0xFFFFFFFF;
	W(dev, 32)--;
}
void cd_beginio(u32 io)
{
	B(io, IO_FLAGS) &= (u8)~1;                            /* IOF_QUICK off: replied by the task */
	B(io, IO_ERROR) = 0;
	E4(LVO_PutMsg, 0, 0, cd_port, io);
}
u32 cd_abortio(u32 io)
{
	u32 n, found = 0;
	int i;
	Disable();
	if (io == play_req) { play_abort = 1; found = 1; }
	else if (io == xl_req) { xl_abort = 1; found = 1; }
	for (i = 0; i < NPEND && !found; i++) {
		if (chg_req[i] == io) { chg_req[i] = 0; found = 2; }
		else if (frm_req[i] == io) { frm_req[i] = 0; found = 2; }
	}
	if (!found)
		for (n = L(cd_port, MP_MSGLIST); L(n, 0); n = L(n, 0))
			if (n == io) { E4(LVO_Remove, 0, 0, 0, io); found = 2; break; }
	if (found == 2) { B(io, IO_ERROR) = (u8)CDERR_ABORTED; ReplyMsg(io); }
	if (found == 1) E4(LVO_Signal, 1u << B(cd_port, MP_SIGBIT), 0, 0, cd_task_p);
	Enable();
	return found ? 0 : 1;
}
