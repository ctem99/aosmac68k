/* daynaport.device - SANA-II (rev. 2) driver for the DaynaPORT SCSI/Link network adapter as emulated by
 * BlueSCSI v2 (Wi-Fi bridge on a Pico W), through macscsi.device HD_SCSICMD (aos31mac68k).
 *
 * Unit number = SCSI ID of the DaynaPORT (BlueSCSI: an empty file NE<id>.hda on the SD card). AmiTCP:
 * db/interfaces "dayna dev=DEVS:Networks/daynaport.device", interface dayna<id>.
 *
 * DaynaPORT protocol (BlueSCSI-v2 lib/SCSI2SD/src/firmware/network.c, scsiNetworkCommand):
 *   12 INQUIRY        vendor "Dayna", product "SCSI/Link" (src/BlueSCSI_config.h DRIVEINFO_NETWORK)
 *   09                MAC address + 3 counters (18 bytes)
 *   0E                cdb[5] bit 7: enable (queue cleared) / disable reception
 *   08 READ(6)        cdb[3..4] allocation, cdb[5] = C0 (bit 6: several frames per command); per frame
 *                     6-byte header (length BE incl. 4-byte CRC, 0, 0, 0, 0x10 = more follow), frame
 *                     padded to 60 bytes, CRC32; nothing queued = 6 zero bytes
 *   0A WRITE(6)       cdb[3..4] = frame length, cdb[5] = 0: one frame without preamble
 *   0D                add multicast address (6 bytes out)
 * Frames are polled: after every command, at once again while frames arrive (up to 8 READs), else every
 * timer.device UNIT_VBLANK tick of 20 ms. Not used: the Wi-Fi commands (1C); BlueSCSI joins the network
 * from bluescsi.ini (WiFiSSID/WiFiPassword).
 *
 * SANA-II (sana2.h, SANA-II spec rev. 2): CMD_READ, CMD_WRITE, CMD_FLUSH, S2_DEVICEQUERY,
 * S2_GETSTATIONADDRESS, S2_CONFIGINTERFACE, S2_ADD/DELMULTICASTADDRESS, S2_MULTICAST, S2_BROADCAST,
 * S2_TRACKTYPE/UNTRACKTYPE (accepted, no per-type statistics), S2_GETGLOBALSTATS, S2_GETSPECIALSTATS
 * (none), S2_ONEVENT (ONLINE/OFFLINE), S2_READORPHAN, S2_ONLINE, S2_OFFLINE, NSCMD_DEVICEQUERY.
 * Buffer management: S2_CopyToBuff / S2_CopyFromBuff (required); no packet filter hook, no promiscuous
 * mode. Station address = the adapter's (BlueSCSI uses it as the Wi-Fi MAC); CONFIGINTERFACE does not
 * change it. Requests that touch the bus run in the unit task; the others complete in BeginIO. */
typedef unsigned int u32;
typedef int s32;
typedef unsigned short u16;
typedef unsigned char u8;

struct regs { u32 d0, d1, d2, d3, d4, a0, a1, a2, a3; };
extern u32 lcall(void *base, s32 lvo, struct regs *r);
extern u32 bmcall(u32 fn, void *to, const void *from, u32 n);
extern void task_entry(void);
extern char devname[], idstring[];

static void *SysBase;
static u32 X(s32 lvo, u32 d0, u32 d1, u32 a0, u32 a1, u32 a2)
{
	struct regs r;
	r.d0 = d0; r.d1 = d1; r.d2 = 0; r.d3 = 0; r.d4 = 0; r.a0 = a0; r.a1 = a1; r.a2 = a2; r.a3 = 0;
	return lcall(SysBase, lvo, &r);
}
/* exec.library LVOs */
#define Forbid()               X(-132, 0, 0, 0, 0, 0)
#define Permit()               X(-138, 0, 0, 0, 0, 0)
#define AllocMem(n, f)         X(-198, (n), (f), 0, 0, 0)
#define FreeMem(p, n)          X(-210, (n), 0, 0, (u32)(p), 0)
#define RemoveNode(n)          X(-252, 0, 0, 0, (u32)(n), 0)
#define AddTask(t, pc)         X(-282, 0, 0, 0, (u32)(t), (u32)(pc))
#define FindTask(n)            X(-294, 0, 0, 0, (u32)(n), 0)
#define SetSignal(v, m)        X(-306, (v), (m), 0, 0, 0)
#define Wait(m)                X(-318, (m), 0, 0, 0, 0)
#define Signal(t, m)           X(-324, (m), 0, 0, (u32)(t), 0)
#define AllocSignal(n)         X(-330, (u32)(n), 0, 0, 0, 0)
#define FreeSignal(n)          X(-336, (u32)(n), 0, 0, 0, 0)
#define PutMsg(p, m)           X(-366, 0, 0, (u32)(p), (u32)(m), 0)
#define GetMsg(p)              X(-372, 0, 0, (u32)(p), 0, 0)
#define ReplyMsg(m)            X(-378, 0, 0, 0, (u32)(m), 0)
#define OpenDevice(n, u, io)   X(-444, (u), 0, (u32)(n), (u32)(io), 0)
#define CloseDevice(io)        X(-450, 0, 0, 0, (u32)(io), 0)
#define DoIO(io)               X(-456, 0, 0, 0, (u32)(io), 0)
#define SendIO(io)             X(-462, 0, 0, 0, (u32)(io), 0)
#define WaitIO(io)             X(-474, 0, 0, 0, (u32)(io), 0)
#define AbortIO(io)            X(-480, 0, 0, 0, (u32)(io), 0)
#define CreateIORequest(p, n)  X(-654, (n), 0, (u32)(p), 0, 0)
#define DeleteIORequest(io)    X(-660, 0, 0, (u32)(io), 0, 0)
#define CreateMsgPort()        X(-666, 0, 0, 0, 0, 0)
#define DeleteMsgPort(p)       X(-672, 0, 0, (u32)(p), 0, 0)
#define MEMF_PUBLIC 1
#define MEMF_CLEAR 0x10000
#define SIGF_SINGLE 0x10

#define B8(a)  (*(volatile u8 *)(a))
#define W16(a) (*(volatile u16 *)(a))
#define L32(a) (*(volatile u32 *)(a))
/* struct IORequest (exec/io.h) and IOSana2Req (devices/sana2.h) */
#define IO_DEVICE 20
#define IO_UNIT 24
#define IO_COMMAND 28
#define IO_FLAGS 30
#define IO_ERROR 31
#define IO_ACTUAL 32      /* IOStdReq */
#define IO_LENGTH 36
#define IO_DATA 40
#define S2_WIRE 32
#define S2_TYPE 36
#define S2_SRC 40
#define S2_DST 56
#define S2_LEN 72
#define S2_DATA 76
#define S2_STAT 80
#define S2_BM 84
#define IOF_QUICK 1
#define SANA2IOF_RAW 0x80
#define SANA2IOF_BCAST 0x40
#define SANA2IOF_MCAST 0x20
#define SANA2OPF_MINE 1
#define SANA2OPF_PROM 2
#define IOERR_OPENFAIL (-1)
#define IOERR_ABORTED (-2)
#define IOERR_NOCMD (-3)
#define IOERR_BADLENGTH (-4)
enum { S2ERR_NO_RESOURCES = 1, S2ERR_BAD_ARGUMENT = 3, S2ERR_BAD_STATE = 4, S2ERR_BAD_ADDRESS = 5,
       S2ERR_MTU_EXCEEDED = 6, S2ERR_NOT_SUPPORTED = 8, S2ERR_OUTOFSERVICE = 10, S2ERR_TX_FAILURE = 11 };
enum { S2WERR_GENERIC_ERROR = 0, S2WERR_NOT_CONFIGURED = 1, S2WERR_UNIT_OFFLINE = 3, S2WERR_NOT_TRACKED = 5,
       S2WERR_BUFF_ERROR = 6, S2WERR_BAD_MULTICAST = 10, S2WERR_BAD_EVENT = 12, S2WERR_IS_CONFIGURED = 15,
       S2WERR_NULL_POINTER = 16 };
#define S2EVENT_ONLINE 8
#define S2EVENT_OFFLINE 16
enum { CMD_READ = 2, CMD_WRITE = 3, CMD_FLUSH = 8, S2_DEVICEQUERY = 9, S2_GETSTATIONADDRESS, S2_CONFIGINTERFACE,
       S2_ADDMULTICASTADDRESS = 14, S2_DELMULTICASTADDRESS, S2_MULTICAST, S2_BROADCAST, S2_TRACKTYPE,
       S2_UNTRACKTYPE, S2_GETTYPESTATS, S2_GETSPECIALSTATS, S2_GETGLOBALSTATS, S2_ONEVENT, S2_READORPHAN,
       S2_ONLINE, S2_OFFLINE, NSCMD_DEVICEQUERY = 0x4000 };

/* exec-compatible lists (exec/lists.h) */
struct node { struct node *succ, *pred; };
struct list { struct node *head, *tail, *tailpred; };
static void nlist(struct list *l) { l->head = (struct node *)&l->tail; l->tail = 0; l->tailpred = (struct node *)&l->head; }
static void addtail(struct list *l, void *p)
{
	struct node *n = p;
	n->succ = (struct node *)&l->tail; n->pred = l->tailpred;
	l->tailpred->succ = n; l->tailpred = n;
}
static void rem(void *p) { struct node *n = p; n->pred->succ = n->succ; n->succ->pred = n->pred; }
static void *remhead(struct list *l) { struct node *n = l->head; if (!n->succ) return 0; rem(n); return n; }
#define FOR(n, l) for (n = (__typeof__(n))(l)->head; ((struct node *)n)->succ; n = (__typeof__(n))((struct node *)n)->succ)

#ifdef DAYNA_TRACE
/* cartridge console print hook (bench/reboot.c: RTGINFO[8] at $F7F120) */
static void say(const char *s) { u32 f = *(volatile u32 *)0x00F7F120; if (f) ((void (*)(const char *))f)(s); }
static void sayx(const char *s, u32 v)
{
	char b[48]; int i = 0, k;
	while (*s && i < 36) b[i++] = *s++;
	for (k = 28; k >= 0; k -= 4) b[i++] = "0123456789abcdef"[(v >> k) & 15];
	b[i++] = '\n'; b[i] = 0; say(b);
}
#define TRACE(s, v) sayx(s, (u32)(v))
#else
#define TRACE(s, v)
#endif
static void mcpy(void *d, const void *s, u32 n) { u8 *a = d; const u8 *b = s; while (n--) *a++ = *b++; }
static void mset(void *d, int v, u32 n) { u8 *a = d; while (n--) *a++ = (u8)v; }

struct opener {
	struct node node;
	struct list reads, orphans, events;
	u32 copyto, copyfrom;
};

#define RXSIZE 3060           /* two frames of DAYNAPORT_SCSI_PACKET_MAX + 6 (network.h) */
struct unit {
	int id;
	u32 opencnt;
	int exclusive, initok, configured, online, quit;
	struct list openers;
	u8 task[92];               /* struct Task (exec/tasks.i) */
	u8 *stack;
	u32 waiter;                /* task waiting for SIGF_SINGLE (open / close) */
	u32 cmdport, scsiport, timeport, scsiio, timeio, quitsig;
	int timerpending;
	u8 mac[6];
	u32 stats[9];              /* struct Sana2DeviceStats */
	u8 scsicmd[32], cdb[12], sense[20];
	u8 rx[RXSIZE + 12], tx[1536];
};
#define STACKSIZE 6144
static struct unit *units[7];
static u32 seglist;
static const u16 nscmds[] = { CMD_READ, CMD_WRITE, CMD_FLUSH, S2_DEVICEQUERY, S2_GETSTATIONADDRESS,
	S2_CONFIGINTERFACE, S2_ADDMULTICASTADDRESS, S2_DELMULTICASTADDRESS, S2_MULTICAST, S2_BROADCAST,
	S2_TRACKTYPE, S2_UNTRACKTYPE, S2_GETTYPESTATS, S2_GETSPECIALSTATS, S2_GETGLOBALSTATS, S2_ONEVENT,
	S2_READORPHAN, S2_ONLINE, S2_OFFLINE, NSCMD_DEVICEQUERY, 0 };

u32 c_init(u32 base, u32 seg)
{
	SysBase = *(void **)4;
	B8(base + 8) = 3;                         /* NT_DEVICE */
	L32(base + 10) = (u32)devname;
	B8(base + 14) = 6;                        /* LIBF_SUMUSED | LIBF_CHANGED */
	W16(base + 20) = 1; W16(base + 22) = 0;
	L32(base + 24) = (u32)idstring;
	seglist = seg;
	return base;
}

/* ---------------- unit task: the bus ---------------- */
/* one HD_SCSICMD (devices/scsidisk.h struct SCSICmd); 0 = GOOD, *act = bytes moved */
static int scsi(struct unit *u, int clen, u8 *buf, u32 len, int in, u32 *act)
{
	u32 sc = (u32)u->scsicmd, io = u->scsiio;
	L32(sc + 0) = (u32)buf; L32(sc + 4) = len; L32(sc + 8) = 0;
	L32(sc + 12) = (u32)u->cdb; W16(sc + 16) = (u16)clen; W16(sc + 18) = 0;
	B8(sc + 20) = (u8)((in ? 1 : 0) | 2);     /* SCSIF_READ/WRITE | SCSIF_AUTOSENSE */
	B8(sc + 21) = 0;
	L32(sc + 22) = (u32)u->sense; W16(sc + 26) = 18; W16(sc + 28) = 0;
	W16(io + IO_COMMAND) = 28;                /* HD_SCSICMD */
	L32(io + IO_DATA) = sc; L32(io + IO_LENGTH) = 30;
	DoIO(io);
	if (act) *act = L32(sc + 8);
	return B8(io + IO_ERROR) || B8(sc + 21);
}
static void cdb6(struct unit *u, u8 op, u32 len, u8 c5)
{
	mset(u->cdb, 0, sizeof u->cdb);
	u->cdb[0] = op; u->cdb[3] = (u8)(len >> 8); u->cdb[4] = (u8)len; u->cdb[5] = c5;
}
static int enable(struct unit *u, int on)
{
	cdb6(u, 0x0E, 0, on ? 0x80 : 0);
	return scsi(u, 6, 0, 0, 0, 0);
}

static void reply(u32 io) { if (!(B8(io + IO_FLAGS) & IOF_QUICK)) ReplyMsg(io); }

/* ONLINE / OFFLINE events of every opener (S2_ONEVENT) */
static void event(struct unit *u, u32 ev)
{
	struct opener *o;
	u32 io, nx;
	Forbid();
	FOR(o, &u->openers) {
		for (io = (u32)o->events.head; ((struct node *)io)->succ; io = nx) {
			nx = (u32)((struct node *)io)->succ;
			if (L32(io + S2_WIRE) & ev) { rem((void *)io); L32(io + S2_WIRE) = ev; B8(io + IO_ERROR) = 0; ReplyMsg(io); }
		}
	}
	Permit();
}

/* one received frame to the first matching CMD_READ of every opener, else to S2_READORPHAN */
static void deliver(struct unit *u, u8 *f, u32 flen)
{
	u32 got[16];
	struct opener *og[16];
	int n = 0, k, orphan = 0;
	u32 type = ((u32)f[12] << 8) | f[13];
	struct opener *o;
	u8 fl = 0;
	if (f[0] & 1) fl = (f[0] & f[1] & f[2] & f[3] & f[4] & f[5]) == 0xff ? SANA2IOF_BCAST : SANA2IOF_MCAST;
	Forbid();
	FOR(o, &u->openers) {
		u32 io;
		FOR(io, &o->reads) if (L32(io + S2_TYPE) == type) break;
		if (((struct node *)io)->succ && n < 16) { rem((void *)io); got[n] = io; og[n++] = o; }
	}
	if (!n) {
		orphan = 1;
		FOR(o, &u->openers) {
			u32 io = (u32)remhead(&o->orphans);
			if (io && n < 16) { got[n] = io; og[n++] = o; }
		}
	}
	Permit();
	u->stats[0]++;                            /* PacketsReceived */
	if (orphan) u->stats[5]++;                /* UnknownTypesReceived */
	for (k = 0; k < n; k++) {
		u32 io = got[k];
		int raw = B8(io + IO_FLAGS) & SANA2IOF_RAW;
		u32 dl = raw ? flen : flen - 14;
		mset((void *)(io + S2_SRC), 0, 32);
		mcpy((void *)(io + S2_SRC), f + 6, 6);
		mcpy((void *)(io + S2_DST), f, 6);
		L32(io + S2_TYPE) = type;
		L32(io + S2_LEN) = dl;
		B8(io + IO_FLAGS) = (u8)((B8(io + IO_FLAGS) & ~(SANA2IOF_BCAST | SANA2IOF_MCAST)) | fl);
		if (bmcall(og[k]->copyto, (void *)L32(io + S2_DATA), raw ? f : f + 14, dl) & 0xffff) B8(io + IO_ERROR) = 0;
		else { B8(io + IO_ERROR) = S2ERR_NO_RESOURCES; L32(io + S2_WIRE) = S2WERR_BUFF_ERROR; u->stats[2]++; }
		ReplyMsg(io);
	}
}

/* one READ(6); 1 = frames came (poll again at once) */
static int poll(struct unit *u)
{
	u32 act = 0, p = 0;
	int got = 0;
	cdb6(u, 0x08, RXSIZE, 0xC0);
	if (scsi(u, 6, u->rx, RXSIZE, 1, &act)) return 0;
	while (p + 6 <= act) {
		u8 *h = u->rx + p;
		u32 len = ((u32)h[0] << 8) | h[1];
		if (!len || p + 6 + len > act) break;
		if (len >= 64 && len <= 1518) { deliver(u, h + 6, len - 4); got = 1; }   /* minus the CRC */
		else u->stats[2]++;                   /* BadData */
		p += 6 + len;
		if (!(h[5] & 0x10)) break;
	}
	return got;
}

static void dowrite(struct unit *u, u32 io)
{
	u16 cmd = W16(io + IO_COMMAND);
	struct opener *o = (struct opener *)L32(io + S2_BM);
	int raw = B8(io + IO_FLAGS) & SANA2IOF_RAW;
	u32 len = L32(io + S2_LEN), flen;
	u8 *t = u->tx;
	B8(io + IO_ERROR) = 0;
	if (!u->configured) { B8(io + IO_ERROR) = S2ERR_BAD_STATE; L32(io + S2_WIRE) = S2WERR_NOT_CONFIGURED; return; }
	if (!u->online) { B8(io + IO_ERROR) = S2ERR_OUTOFSERVICE; L32(io + S2_WIRE) = S2WERR_UNIT_OFFLINE; return; }
	if (raw ? (len < 14 || len > 1514) : len > 1500) { B8(io + IO_ERROR) = S2ERR_MTU_EXCEEDED; return; }
	if (cmd == S2_MULTICAST && !(B8(io + S2_DST) & 1)) { B8(io + IO_ERROR) = S2ERR_BAD_ADDRESS; L32(io + S2_WIRE) = S2WERR_BAD_MULTICAST; return; }
	if (raw) {
		if (!(bmcall(o->copyfrom, t, (void *)L32(io + S2_DATA), len) & 0xffff)) goto bufferr;
		flen = len;
	} else {
		if (cmd == S2_BROADCAST) mset(t, 0xff, 6); else mcpy(t, (void *)(io + S2_DST), 6);
		mcpy(t + 6, u->mac, 6);
		t[12] = (u8)(L32(io + S2_TYPE) >> 8); t[13] = (u8)L32(io + S2_TYPE);
		if (!(bmcall(o->copyfrom, t + 14, (void *)L32(io + S2_DATA), len) & 0xffff)) goto bufferr;
		flen = len + 14;
	}
	if (raw && cmd == S2_BROADCAST) mset(t, 0xff, 6);
	while (flen < 60) t[flen++] = 0;
	cdb6(u, 0x0A, flen, 0);
	if (scsi(u, 6, t, flen, 0, 0)) { B8(io + IO_ERROR) = S2ERR_TX_FAILURE; L32(io + S2_WIRE) = S2WERR_GENERIC_ERROR; return; }
	u->stats[1]++;                            /* PacketsSent */
	return;
bufferr:
	B8(io + IO_ERROR) = S2ERR_NO_RESOURCES; L32(io + S2_WIRE) = S2WERR_BUFF_ERROR;
}

static void docmd(struct unit *u, u32 io)
{
	u16 cmd = W16(io + IO_COMMAND);
	B8(io + IO_ERROR) = 0;
	TRACE("[dayna] task cmd ", cmd);
	switch (cmd) {
	case CMD_WRITE: case S2_MULTICAST: case S2_BROADCAST:
		dowrite(u, io);
		break;
	case S2_CONFIGINTERFACE:
		if (u->configured) { B8(io + IO_ERROR) = S2ERR_BAD_STATE; L32(io + S2_WIRE) = S2WERR_IS_CONFIGURED; break; }
		/* fall through */
	case S2_ONLINE:
		if (!u->configured && cmd == S2_ONLINE) { B8(io + IO_ERROR) = S2ERR_BAD_STATE; L32(io + S2_WIRE) = S2WERR_NOT_CONFIGURED; break; }
		if (!u->online) {
			if (enable(u, 1)) { B8(io + IO_ERROR) = S2ERR_TX_FAILURE; break; }
			u->configured = 1; u->online = 1;
			u->stats[6]++;                    /* Reconfigurations */
			event(u, S2EVENT_ONLINE);
		}
		u->configured = 1;
		break;
	case S2_OFFLINE:
		if (u->online) { enable(u, 0); u->online = 0; event(u, S2EVENT_OFFLINE); }
		break;
	case S2_ADDMULTICASTADDRESS:
		mcpy(u->tx, (void *)(io + S2_SRC), 6);
		cdb6(u, 0x0D, 6, 0);
		if (scsi(u, 6, u->tx, 6, 0, 0)) B8(io + IO_ERROR) = S2ERR_TX_FAILURE;
		break;
	}
	ReplyMsg(io);
}

static int inquiry_ok(struct unit *u)
{
	static const char v[] = "Dayna", p[] = "SCSI/Link";
	u32 act = 0, i;
	u8 *b = u->rx;
	cdb6(u, 0x12, 0, 0); u->cdb[4] = 36;
	mset(b, 0, 36);
	if (scsi(u, 6, b, 36, 1, &act) || act < 25) return 0;
	for (i = 0; i < 5; i++) if (b[8 + i] != (u8)v[i]) return 0;
	for (i = 0; i < 9; i++) if (b[16 + i] != (u8)p[i]) return 0;
	cdb6(u, 0x09, 18, 0);                     /* MAC address and statistics */
	if (scsi(u, 6, b, 18, 1, &act) || act < 6) return 0;
	mcpy(u->mac, b, 6);
	return 1;
}

void c_task(struct unit *u)
{
	u32 cmdsig, timesig, qsig;
	int dev = 0, tdev = 0;
	u->cmdport = CreateMsgPort(); u->scsiport = CreateMsgPort(); u->timeport = CreateMsgPort();
	u->quitsig = AllocSignal(-1);
	if (u->cmdport && u->scsiport && u->timeport && (s32)u->quitsig >= 0) {
		u->scsiio = CreateIORequest(u->scsiport, 48);
		u->timeio = CreateIORequest(u->timeport, 40);
	}
	if (u->scsiio && u->timeio) {
		dev = OpenDevice("macscsi.device", (u32)u->id, u->scsiio) == 0;
		tdev = OpenDevice("timer.device", 1 /* UNIT_VBLANK */, u->timeio) == 0;
	}
	u->initok = dev && tdev && inquiry_ok(u);
	if (u->initok) {
		enable(u, 0);                         /* reception off until CONFIGINTERFACE */
		Signal(u->waiter, SIGF_SINGLE);
		cmdsig = 1u << B8(u->cmdport + 15); timesig = 1u << B8(u->timeport + 15); qsig = 1u << u->quitsig;
		for (;;) {
			u32 s, m;
			int k;
			if (!u->timerpending && u->online) {
				W16(u->timeio + IO_COMMAND) = 9;  /* TR_ADDREQUEST */
				L32(u->timeio + 32) = 0; L32(u->timeio + 36) = 20000;
				SendIO(u->timeio);
				u->timerpending = 1;
			}
			s = Wait(cmdsig | timesig | qsig);
			if (s & qsig) break;
			while ((m = GetMsg(u->timeport)) != 0) u->timerpending = 0;
			while ((m = GetMsg(u->cmdport)) != 0) docmd(u, m);
			if (u->online) for (k = 0; k < 8 && poll(u); k++) ;
		}
		if (u->online) enable(u, 0);
		u->online = 0;
		{
			u32 m;
			while ((m = GetMsg(u->cmdport)) != 0) { B8(m + IO_ERROR) = (u8)IOERR_ABORTED; ReplyMsg(m); }
		}
		if (u->timerpending) { AbortIO(u->timeio); WaitIO(u->timeio); }
	}
	if (tdev) CloseDevice(u->timeio);
	if (dev) CloseDevice(u->scsiio);
	if (u->timeio) DeleteIORequest(u->timeio);
	if (u->scsiio) DeleteIORequest(u->scsiio);
	if (u->timeport) DeleteMsgPort(u->timeport);
	if (u->scsiport) DeleteMsgPort(u->scsiport);
	if (u->cmdport) DeleteMsgPort(u->cmdport);
	if ((s32)u->quitsig >= 0) FreeSignal(u->quitsig);
	Forbid();                                 /* the task ends (RemTask by the default finalPC) before the waiter runs */
	Signal(u->waiter, SIGF_SINGLE);
}

/* ---------------- device vectors ---------------- */
static struct unit *unit_start(int id)
{
	struct unit *u = (struct unit *)AllocMem(sizeof(struct unit), MEMF_PUBLIC | MEMF_CLEAR);
	u32 t;
	if (!u) return 0;
	u->stack = (u8 *)AllocMem(STACKSIZE, MEMF_PUBLIC | MEMF_CLEAR);
	if (!u->stack) { FreeMem(u, sizeof(struct unit)); return 0; }
	u->id = id;
	u->quitsig = (u32)-1;
	nlist(&u->openers);
	t = (u32)u->task;
	B8(t + 8) = 1;                            /* NT_TASK */
	B8(t + 9) = 0;                            /* priority */
	L32(t + 10) = (u32)devname;
	L32(t + 58) = (u32)u->stack; L32(t + 62) = (u32)u->stack + STACKSIZE; L32(t + 54) = (u32)u->stack + STACKSIZE;
	nlist((struct list *)(t + 74)); B8(t + 86) = 10;   /* tc_MemEntry, NT_MEMORY */
	L32(t + 88) = (u32)u;                     /* tc_UserData */
	u->waiter = FindTask(0);
	SetSignal(0, SIGF_SINGLE);
	AddTask(t, task_entry);
	Wait(SIGF_SINGLE);
	if (!u->initok) { FreeMem(u->stack, STACKSIZE); FreeMem(u, sizeof(struct unit)); return 0; }
	return u;
}

static void unit_stop(struct unit *u)
{
	u->waiter = FindTask(0);
	SetSignal(0, SIGF_SINGLE);
	Signal((u32)u->task, 1u << u->quitsig);
	Wait(SIGF_SINGLE);
	FreeMem(u->stack, STACKSIZE);
	FreeMem(u, sizeof(struct unit));
}

u32 c_expunge(u32 base);

void c_open(u32 base, u32 io, u32 unit, u32 flags)
{
	struct unit *u;
	struct opener *o;
	u32 tag, to = 0, from = 0;
	B8(io + IO_ERROR) = (u8)IOERR_OPENFAIL;
	W16(base + 32) = (u16)(W16(base + 32) + 1);      /* lib_OpenCnt: no expunge while opening */
	TRACE("[dayna] open unit ", unit);
	TRACE("[dayna] open bm ", L32(io + S2_BM));
	if (unit > 6 || (flags & SANA2OPF_PROM)) goto fail;
	/* buffer management tags (utility/tagitem.h: TAG_DONE 0, TAG_IGNORE 1, TAG_MORE 2, TAG_SKIP 3) */
	for (tag = L32(io + S2_BM); tag; ) {
		u32 id = L32(tag), d = L32(tag + 4);
		if (id == 0) break;
		if (id == 2) { tag = d; continue; }
		if (id == 3) { tag += 8 * (d + 1); continue; }
		if (id == 0x800B0001) to = d;         /* S2_CopyToBuff */
		if (id == 0x800B0002) from = d;       /* S2_CopyFromBuff */
		tag += 8;
	}
	if (!to || !from) goto fail;
	o = (struct opener *)AllocMem(sizeof *o, MEMF_PUBLIC | MEMF_CLEAR);
	if (!o) goto fail;
	nlist(&o->reads); nlist(&o->orphans); nlist(&o->events);
	o->copyto = to; o->copyfrom = from;
	u = units[unit];
	if (u && (u->exclusive || (flags & SANA2OPF_MINE))) { FreeMem(o, sizeof *o); goto fail; }
	if (!u) {
		u = unit_start((int)unit);
		if (!u) { FreeMem(o, sizeof *o); goto fail; }
		units[unit] = u;
	}
	if (flags & SANA2OPF_MINE) u->exclusive = 1;
	addtail(&u->openers, o);
	u->opencnt++;
	L32(io + IO_UNIT) = (u32)u;
	L32(io + S2_BM) = (u32)o;
	L32(io + IO_DEVICE) = base;
	B8(io + IO_ERROR) = 0;
	B8(base + 14) &= (u8)~8;                          /* LIBF_DELEXP */
	TRACE("[dayna] open ok ", (u32)o);
	return;
fail:
	W16(base + 32) = (u16)(W16(base + 32) - 1);
}

static void abort_list(struct list *l)
{
	u32 io;
	while ((io = (u32)remhead(l)) != 0) { B8(io + IO_ERROR) = (u8)IOERR_ABORTED; ReplyMsg(io); }
}

u32 c_close(u32 base, u32 io)
{
	struct unit *u = (struct unit *)L32(io + IO_UNIT);
	struct opener *o = (struct opener *)L32(io + S2_BM);
	Forbid();
	abort_list(&o->reads); abort_list(&o->orphans); abort_list(&o->events);
	rem(o);
	Permit();
	FreeMem(o, sizeof *o);
	L32(io + IO_UNIT) = (u32)-1; L32(io + IO_DEVICE) = (u32)-1;
	if (--u->opencnt == 0) { units[u->id] = 0; unit_stop(u); }
	else u->exclusive = 0;
	W16(base + 32) = (u16)(W16(base + 32) - 1);
	if (W16(base + 32) == 0 && (B8(base + 14) & 8)) return c_expunge(base);
	return 0;
}

u32 c_expunge(u32 base)
{
	u32 seg = seglist;
	if (W16(base + 32)) { B8(base + 14) |= 8; return 0; }
	RemoveNode(base);
	FreeMem(base - W16(base + 16), W16(base + 16) + W16(base + 18));   /* lib_NegSize, lib_PosSize */
	return seg;
}

void c_beginio(u32 base, u32 io)
{
	struct unit *u = (struct unit *)L32(io + IO_UNIT);
	struct opener *o = (struct opener *)L32(io + S2_BM);
	u16 cmd = W16(io + IO_COMMAND);
	(void)base;
	B8(io + 8) = 5;                                   /* NT_MESSAGE */
	B8(io + IO_ERROR) = 0;
	TRACE("[dayna] beginio ", ((u32)cmd << 16) | B8(io + IO_FLAGS));
	switch (cmd) {
	case CMD_READ: case S2_READORPHAN:
		B8(io + IO_FLAGS) &= (u8)~IOF_QUICK;
		Forbid();
		addtail(cmd == CMD_READ ? &o->reads : &o->orphans, (void *)io);
		Permit();
		return;
	case S2_ONEVENT: {
		u32 ev = L32(io + S2_WIRE);
		if (!(ev & (S2EVENT_ONLINE | S2EVENT_OFFLINE))) { B8(io + IO_ERROR) = S2ERR_NOT_SUPPORTED; L32(io + S2_WIRE) = S2WERR_BAD_EVENT; break; }
		Forbid();
		if ((ev & S2EVENT_ONLINE) && u->online) { L32(io + S2_WIRE) = S2EVENT_ONLINE; Permit(); break; }
		if ((ev & S2EVENT_OFFLINE) && !u->online) { L32(io + S2_WIRE) = S2EVENT_OFFLINE; Permit(); break; }
		B8(io + IO_FLAGS) &= (u8)~IOF_QUICK;
		addtail(&o->events, (void *)io);
		Permit();
		return;
	}
	case CMD_WRITE: case S2_MULTICAST: case S2_BROADCAST: case S2_CONFIGINTERFACE:
	case S2_ONLINE: case S2_OFFLINE: case S2_ADDMULTICASTADDRESS:
		B8(io + IO_FLAGS) &= (u8)~IOF_QUICK;
		PutMsg(u->cmdport, io);
		return;
	case CMD_FLUSH: {
		struct opener *p;
		Forbid();
		FOR(p, &u->openers) { abort_list(&p->reads); abort_list(&p->orphans); abort_list(&p->events); }
		Permit();
		break;
	}
	case S2_DEVICEQUERY: {
		u32 q = L32(io + S2_STAT);
		u8 d[34];
		u32 n;
		if (!q) { B8(io + IO_ERROR) = S2ERR_BAD_ARGUMENT; L32(io + S2_WIRE) = S2WERR_NULL_POINTER; break; }
		n = L32(q);
		TRACE("[dayna] devquery size ", n);
		if (n > 34) n = 34;
		mset(d, 0, sizeof d);
		L32(d + 4) = n;                               /* SizeSupplied */
		W16(d + 16) = 48;                             /* AddrFieldSize */
		L32(d + 18) = 1500;                           /* MTU */
		L32(d + 22) = 10000000;                       /* BPS */
		L32(d + 26) = 1;                              /* S2WireType_Ethernet */
		L32(d + 30) = 1514;                           /* RawMTU */
		if (n > 4) mcpy((void *)(q + 4), d + 4, n - 4);
		break;
	}
	case S2_GETSTATIONADDRESS:
		mset((void *)(io + S2_SRC), 0, 32);
		mcpy((void *)(io + S2_SRC), u->mac, 6);
		mcpy((void *)(io + S2_DST), u->mac, 6);
		break;
	case S2_GETGLOBALSTATS:
		if (!L32(io + S2_STAT)) { B8(io + IO_ERROR) = S2ERR_BAD_ARGUMENT; L32(io + S2_WIRE) = S2WERR_NULL_POINTER; break; }
		mcpy((void *)L32(io + S2_STAT), u->stats, 36);
		break;
	case S2_GETSPECIALSTATS:                          /* struct Sana2SpecialStatHeader: none supplied */
		if (!L32(io + S2_STAT)) { B8(io + IO_ERROR) = S2ERR_BAD_ARGUMENT; L32(io + S2_WIRE) = S2WERR_NULL_POINTER; break; }
		L32(L32(io + S2_STAT) + 4) = 0;
		break;
	case S2_GETTYPESTATS:
		B8(io + IO_ERROR) = S2ERR_BAD_STATE; L32(io + S2_WIRE) = S2WERR_NOT_TRACKED;
		break;
	case S2_TRACKTYPE: case S2_UNTRACKTYPE: case S2_DELMULTICASTADDRESS:
		break;
	case NSCMD_DEVICEQUERY: {                         /* devices/newstyle.h NSDeviceQueryResult (IOStdReq) */
		u32 r = L32(io + IO_DATA);
		if (!r || L32(io + IO_LENGTH) < 16) { B8(io + IO_ERROR) = (u8)IOERR_BADLENGTH; break; }
		L32(r + 0) = 0; L32(r + 4) = 16;
		W16(r + 8) = 7;                               /* NSDEVTYPE_SANA2 */
		W16(r + 10) = 0;
		L32(r + 12) = (u32)nscmds;
		L32(io + IO_ACTUAL) = 16;
		break;
	}
	default:
		B8(io + IO_ERROR) = (u8)IOERR_NOCMD;
	}
	TRACE("[dayna] done ", ((u32)cmd << 16) | B8(io + IO_ERROR));
	reply(io);
}

u32 c_abortio(u32 base, u32 io)
{
	struct unit *u = (struct unit *)L32(io + IO_UNIT);
	struct opener *o;
	u32 n, found = 0;
	(void)base;
	Forbid();
	FOR(o, &u->openers) {
		struct list *ls[3];
		int k;
		ls[0] = &o->reads; ls[1] = &o->orphans; ls[2] = &o->events;
		for (k = 0; k < 3 && !found; k++) FOR(n, ls[k]) if (n == io) { found = 1; break; }
		if (found) break;
	}
	if (!found && u->cmdport) {                       /* still in the task's port (mp_MsgList +20) */
		FOR(n, (struct list *)(u->cmdport + 20)) if (n == io) { found = 1; break; }
	}
	if (found) { rem((void *)io); B8(io + IO_ERROR) = (u8)IOERR_ABORTED; ReplyMsg(io); }
	Permit();
	return found ? 0 : (u32)-1;
}
