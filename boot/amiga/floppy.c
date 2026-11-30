/* Floppy: disk images (ADF, 901120 bytes) into the floppy drives DF0:-DF3: and out again
 * (C:Floppy; Workbench tool "Floppy", amiga/install.py). The drives are trackdisk.device units
 * on images in RAM (cart/floppy/trackdisk.c); this program talks to it through its private
 * commands TDX_INSERT, TDX_INFO, TDX_PROTECT and TDX_SAVED.
 *
 * Shell: Floppy [DRIVE] [IMAGE] [EJECT] [SAVE] [NOSAVE] [PROTECT] [UNPROTECT] [BOOT]
 *   Floppy                      lists the drives and their disks
 *   Floppy DF0: Work:game.adf   inserts a copy of the file into DF0: (PROTECT: write protected)
 *   Floppy DF0: EJECT           ejects the disk
 *   Floppy DF0: SAVE [file]     writes the disk to its file (or to the file named)
 *   Floppy DF0: PROTECT|UNPROTECT  sets the write protection of the disk in the drive
 *   ... BOOT                    restarts the machine afterwards (ColdReboot); the disks stay in
 *                               the drives, and a bootable disk in DF0: boots (Kickstart strap)
 * A disk that was written to since it came from a file is written back to that file before it
 * leaves the drive (EJECT, or another IMAGE), unless NOSAVE. The drive's filesystem is flushed
 * first (ACTION_FLUSH), so what DOS holds is on the disk.
 * Workbench: icons selected with the tool (or a project whose default tool is Floppy) go into
 * DF0:, DF1:, ... in order; started alone, a file requester chooses the image for DF0:. The disk's
 * icon on Workbench shows the result; a failure is shown in a requester.
 * Position independent, one hunk, no relocations (bench/mkhunk.py): the strings are arrays in
 * one structure, pointers are made at run time. */
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef int s32;

#define ADF_SIZE   901120
#define NAME_LEN   112
#define TDX_INSERT  0xB0F0
#define TDX_INFO    0xB0F1
#define TDX_PROTECT 0xB0F2
#define TDX_SAVED   0xB0F3
#define TD_EJECT    23
#define CMD_READ    2
#define FD_SRC_FILE 1
#define FD_SRC_SCSI 2
#define FD_SRC_FFS  3                   /* a file in the boot partition's Floppies drawer: its name is a DOS path */
static int is_dos_src(u32 flags) { u32 s = (flags >> 8) & 15; return s == FD_SRC_FILE || s == FD_SRC_FFS; }

static const struct {
	char dos[12], intuition[18], asl[12], td[17], tmpl[65], prog[7], nodrive[11], nodisk[10];
	char wprot[18], modified[11], scsi[11], nl[2], colon[3], inserted[11], ejected[10], saved[9];
	char to[5], protected_[18], unprotected[22], not_inserted[15], not_ejected[14], not_saved[12];
	char not_protected[16], not_opened[13], lp[3], rp[3], badsize[25], nofile[38], nomem[18];
	char nodriveerr[9], noimage[9], nodisk2[8], title[7], gadget[9], fmt[3], reqtitle[18], pattern[7];
} S = {
	"dos.library", "intuition.library", "asl.library", "trackdisk.device",
	"DRIVE,IMAGE,EJECT/S,SAVE/S,NOSAVE/S,PROTECT/S,UNPROTECT/S,BOOT/S", "Floppy",
	" no drive\n", " no disk\n", ", write protected", ", modified", " (SCSI ID ", "\n", ": ",
	" inserted ", " ejected\n", " written", " to ", " write protected\n", " not write protected\n",
	"Not inserted: ", "Not ejected: ", "Not saved: ", "Not protected: ", "Not opened: ", " (", ")\n",
	"not an 880 KB disk image", "no file of its own; SAVE names a file", "not enough memory", "no drive", "no image", "no disk",
	"Floppy", "Continue", "%s", "Insert Disk Image", "#?.adf",
};

/* u32 lvocall(base, lvo, regs[12] = d0-d7, a0-a3) */
u32 lvocall(void *base, s32 lvo, u32 *r);
__asm__(
	"	.globl	lvocall\n"
	"lvocall:\n"
	"	movem.l	%d2-%d7/%a2-%a6, -(%sp)\n"
	"	move.l	48(%sp), %a6\n"
	"	move.l	52(%sp), %d0\n"
	"	move.l	56(%sp), %a5\n"
	"	pea	1f(%pc)\n"
	"	pea	0(%a6, %d0.l)\n"
	"	movem.l	(%a5), %d0-%d7/%a0-%a3\n"
	"	rts\n"
	"1:	movem.l	(%sp)+, %d2-%d7/%a2-%a6\n"
	"	rts\n");

static void *exec, *dos;
static u32 ca(void *b, s32 lvo, u32 d0, u32 d1, u32 a0, u32 a1)
{ u32 r[12] = { d0, d1, 0, 0, 0, 0, 0, 0, a0, a1 }; return lvocall(b, lvo, r); }

/* dos.library: arguments from d1 on */
static u32 dc(s32 lvo, u32 d1, u32 d2, u32 d3, u32 d4)
{ u32 r[12] = { 0, d1, d2, d3, d4 }; return lvocall(dos, lvo, r); }

static int wb;                          /* started from Workbench: failures in a requester */
static int failed;
static char msg[400];
static u32 mlen;
static void put(const char *s) { while (*s && mlen < sizeof msg - 1) msg[mlen++] = *s++; msg[mlen] = 0; }
static void put_dec(u32 v) { char b[12]; int i = 0; do b[i++] = (char)('0' + v % 10); while (v /= 10); while (i--) { char c[2] = { b[i], 0 }; put(c); } }
static void flush_msg(void)
{
	if (!mlen) return;
	if (!wb) dc(-948, (u32)msg, 0, 0, 0);                         /* PutStr */
	else if (failed) {
		void *ib = (void *)ca(exec, -552, 37, 0, 0, (u32)S.intuition);
		if (ib) {
			u32 es[5] = { 20, 0, (u32)S.title, (u32)S.fmt, (u32)S.gadget }, args[1] = { (u32)msg }, r[12] = { 0 };
			r[8] = 0; r[9] = (u32)es; r[10] = 0; r[11] = (u32)args;
			if (mlen && msg[mlen - 1] == '\n') msg[mlen - 1] = 0;
			lvocall(ib, -588, r);                                      /* EasyRequestArgs */
			ca(exec, -414, 0, 0, 0, (u32)ib);
		}
	}
	mlen = 0; msg[0] = 0; failed = 0;
}
static void put_drive(int u) { char d[5] = { 'D', 'F', (char)('0' + u), ':', 0 }; put(d); }
static void put_ioerr(void)
{
	char b[80];
	u32 e = dc(-132, 0, 0, 0, 0);                                 /* IoErr */
	dc(-468, e, 0, (u32)b, sizeof b);                             /* Fault(e, NULL, b, len) */
	put(b);
}

/* ---- trackdisk.device ---- */
struct td { u32 port; u8 *io; };
static int td_open(struct td *t, int u)
{
	t->port = ca(exec, -666, 0, 0, 0, 0);                              /* CreateMsgPort */
	if (!t->port) return -1;
	t->io = (u8 *)ca(exec, -654, 56, 0, t->port, 0);                    /* CreateIORequest(port, sizeof IOExtTD) */
	if (!t->io) { ca(exec, -672, 0, 0, t->port, 0); return -1; }
	if (ca(exec, -444, (u32)u, 0, (u32)S.td, (u32)t->io)) {            /* OpenDevice */
		ca(exec, -660, 0, 0, (u32)t->io, 0); ca(exec, -672, 0, 0, t->port, 0);
		return -1;
	}
	return 0;
}
static void td_close(struct td *t)
{
	ca(exec, -450, 0, 0, 0, (u32)t->io);
	ca(exec, -660, 0, 0, (u32)t->io, 0); ca(exec, -672, 0, 0, t->port, 0);
}
static int td_do(struct td *t, u16 cmd, u32 data, u32 len, u32 off, u32 count, u32 label)
{
	u8 *io = t->io;
	*(u16 *)(io + 28) = cmd; io[30] = 0;
	*(u32 *)(io + 36) = len; *(u32 *)(io + 40) = data; *(u32 *)(io + 44) = off;
	*(u32 *)(io + 48) = count; *(u32 *)(io + 52) = label;
	ca(exec, -456, 0, 0, 0, (u32)io);                                  /* DoIO */
	return (int)(signed char)io[31];
}
struct info { u32 flags, counter; char name[NAME_LEN]; };

/* ACTION_FLUSH (27) to the filesystem of DFu: (dos/dosextens.h): what DOS holds goes on the disk */
static void fs_flush(int u)
{
	char n[4] = { 'D', 'F', (char)('0' + u), 0 };
	u32 dl, port = 0;
	dl = dc(-654, 5, 0, 0, 0);                                    /* LockDosList(LDF_DEVICES | LDF_READ) */
	dl = dc(-684, dl, (u32)n, 4, 0);                              /* FindDosEntry(dl, "DFn", LDF_DEVICES): no requester */
	if (dl) port = *(volatile u32 *)(dl + 8);                     /* dol_Task: the handler, 0 while not started */
	dc(-660, 5, 0, 0, 0);                                         /* UnLockDosList */
	if (port) { u32 r[12] = { 0, port, 27 }; lvocall(dos, -240, r); }  /* DoPkt(port, ACTION_FLUSH) */
}

/* the disk of drive u into file (0: its own file); 0 = written */
static int save(struct td *t, int u, const struct info *in, const char *file)
{
	u8 *b;
	u32 fh, n;
	if (!file) {
		if (!is_dos_src(in->flags)) { put(S.not_saved); put_drive(u); put(S.lp); put(S.nofile); put(S.rp); return -1; }
		file = in->name;
	}
	b = (u8 *)ca(exec, -198, ADF_SIZE, 1, 0, 0);                        /* AllocMem(MEMF_PUBLIC) */
	if (!b) { put(S.not_saved); put_drive(u); put(S.lp); put(S.nomem); put(S.rp); return -1; }
	if (td_do(t, CMD_READ, (u32)b, ADF_SIZE, 0, 0, 0)) { ca(exec, -210, ADF_SIZE, 0, 0, (u32)b); put(S.not_saved); put_drive(u); put(S.lp); put(S.noimage); put(S.rp); return -1; }
	fh = dc(-30, (u32)file, 1006, 0, 0);                          /* Open(MODE_NEWFILE) */
	n = fh ? dc(-48, fh, (u32)b, ADF_SIZE, 0) : 0;                 /* Write */
	if (!fh || n != ADF_SIZE) {
		put(S.not_saved); put_drive(u); put(S.lp); put(file); put(S.colon); put_ioerr(); put(S.rp);
		if (fh) dc(-36, fh, 0, 0, 0);
		ca(exec, -210, ADF_SIZE, 0, 0, (u32)b);
		return -1;
	}
	dc(-36, fh, 0, 0, 0);
	ca(exec, -210, ADF_SIZE, 0, 0, (u32)b);
	if (file == in->name) td_do(t, TDX_SAVED, 0, 0, 0, 0, 0);
	put_drive(u); put(S.saved); put(S.to); put(file); put(S.nl);
	return 0;
}

/* before a disk leaves drive u: the filesystem flushed, a modified disk back into its file */
static int before_out(struct td *t, int u, int nosave)
{
	struct info in;
	fs_flush(u);
	if (td_do(t, TDX_INFO, (u32)&in, sizeof in, 0, 0, 0)) return 0;
	if (!(in.flags & 1) || !(in.flags & 8) || nosave || !is_dos_src(in.flags)) return 0;
	return save(t, u, &in, 0);
}

static int insert(int u, const char *file, int prot, int nosave)
{
	struct td t;
	u8 *b = 0;
	u32 lock, fh = 0, ok = 0;
	static u32 fib[65];                                                /* FileInfoBlock, 260 bytes, longword aligned */
	static char path[NAME_LEN];
	if (td_open(&t, u)) { put(S.not_inserted); put_drive(u); put(S.lp); put(S.nodriveerr); put(S.rp); return -1; }
	lock = dc(-84, (u32)file, (u32)-2, 0, 0);                     /* Lock(ACCESS_READ) */
	if (!lock || !dc(-102, lock, (u32)fib, 0, 0)) goto ioerr;    /* Examine */
	if (fib[31] != ADF_SIZE) {                                         /* fib_Size at +124 */
		put(S.not_inserted); put_drive(u); put(S.lp); put(file); put(S.colon); put(S.badsize); put(S.rp);
		goto out;
	}
	if (!dc(-402, lock, (u32)path, NAME_LEN, 0)) { u32 i; for (i = 0; i < NAME_LEN - 1 && file[i]; i++) path[i] = file[i]; path[i] = 0; }   /* NameFromLock */
	b = (u8 *)ca(exec, -198, ADF_SIZE, 1, 0, 0);
	if (!b) { put(S.not_inserted); put_drive(u); put(S.lp); put(S.nomem); put(S.rp); goto out; }
	fh = dc(-30, (u32)file, 1005, 0, 0);                          /* Open(MODE_OLDFILE) */
	if (!fh || dc(-42, fh, (u32)b, ADF_SIZE, 0) != ADF_SIZE) goto ioerr;   /* Read */
	if (before_out(&t, u, nosave) == 0) {
		int e = td_do(&t, TDX_INSERT, (u32)b, ADF_SIZE, prot ? 1 : 0, FD_SRC_FILE, (u32)path);
		if (e) { put(S.not_inserted); put_drive(u); put(S.lp); put(S.nomem); put(S.rp); }
		else { put_drive(u); put(S.inserted); put(path); put(prot ? S.wprot : ""); put(S.nl); ok = 1; }
	}
	goto out;
ioerr:
	put(S.not_inserted); put_drive(u); put(S.lp); put(file); put(S.colon); put_ioerr(); put(S.rp);
out:
	if (fh) dc(-36, fh, 0, 0, 0);
	if (lock) dc(-90, lock, 0, 0, 0);
	if (b) ca(exec, -210, ADF_SIZE, 0, 0, (u32)b);
	td_close(&t);
	if (!ok) failed = 1;
	return ok ? 0 : -1;
}

static void list(void)
{
	int u;
	for (u = 0; u < 4; u++) {
		struct td t;
		struct info in;
		put_drive(u);
		if (td_open(&t, u)) { put(S.nodrive); continue; }
		if (td_do(&t, TDX_INFO, (u32)&in, sizeof in, 0, 0, 0) || !(in.flags & 1)) put(S.nodisk);
		else {
			put(" "); put(in.name);
			if (((in.flags >> 8) & 15) == FD_SRC_SCSI && in.name[0] != 'S') { put(S.scsi); put_dec((in.flags >> 16) & 0xFF); put(")"); }
			if (in.flags & 2) put(S.wprot);
			if (in.flags & 8) put(S.modified);
			put(S.nl);
		}
		td_close(&t);
	}
}

static int drive_arg(const char *s)
{
	if ((s[0] == 'D' || s[0] == 'd') && (s[1] == 'F' || s[1] == 'f')) s += 2;
	if (s[0] >= '0' && s[0] <= '3' && (!s[1] || (s[1] == ':' && !s[2]))) return s[0] - '0';
	return -1;
}

static void wb_main(u32 wbmsg)
{
	u32 n = *(u32 *)(wbmsg + 28), args = *(u32 *)(wbmsg + 36), i, old;
	if (n > 1) {
		for (i = 1; i < n && i <= 4; i++) {
			old = dc(-126, *(u32 *)(args + 8 * i), 0, 0, 0);       /* CurrentDir(wa_Lock) */
			insert((int)i - 1, (const char *)*(u32 *)(args + 8 * i + 4), 0, 0);
			dc(-126, old, 0, 0, 0);
		}
		flush_msg();
		return;
	}
	{
		void *asl = (void *)ca(exec, -552, 37, 0, 0, (u32)S.asl);
		u32 tags[] = { 0x80080001, (u32)S.reqtitle, 0x8008000A, (u32)S.pattern, 0x8008002E, 1, 0x8008003C, 1, 0 };
		u32 fr;
		if (!asl) return;
		fr = ca(asl, -48, 0, 0, (u32)tags, 0);                          /* AllocAslRequest(ASL_FileRequest) */
		if (fr && ca(asl, -60, 0, 0, fr, 0)) {                         /* AslRequest */
			static char p[256];
			u32 i2 = 0;
			const char *d = (const char *)*(u32 *)(fr + 8), *f = (const char *)*(u32 *)(fr + 4);
			while (d[i2] && i2 < 200) { p[i2] = d[i2]; i2++; }
			p[i2] = 0;
			dc(-882, (u32)p, (u32)f, sizeof p, 0);                 /* AddPart */
			insert(0, p, 0, 0);
			flush_msg();
		}
		if (fr) ca(asl, -54, 0, 0, fr, 0);
		ca(exec, -414, 0, 0, 0, (u32)asl);
	}
}

__attribute__((section(".text.entry"))) int _start(void)
{
	u32 proc, wbmsg = 0, rda, a[8] = { 0 };
	int rc = 0;
	exec = *(void **)4;
	proc = ca(exec, -294, 0, 0, 0, 0);                                  /* FindTask(NULL) */
	if (!*(volatile u32 *)(proc + 172)) {                              /* pr_CLI 0: Workbench start */
		ca(exec, -384, 0, 0, proc + 92, 0);                             /* WaitPort(&pr_MsgPort) */
		wbmsg = ca(exec, -372, 0, 0, proc + 92, 0);                     /* GetMsg: the WBStartup */
		wb = 1;
	}
	dos = (void *)ca(exec, -552, 37, 0, 0, (u32)S.dos);
	if (!dos) rc = 20;
	else if (wb) wb_main(wbmsg);
	else if (!(rda = dc(-798, (u32)S.tmpl, (u32)a, 0, 0))) {     /* ReadArgs */
		dc(-474, dc(-132, 0, 0, 0, 0), (u32)S.prog, 0, 0);    /* PrintFault(IoErr()) */
		rc = 10;
	} else {
		int u = a[0] ? drive_arg((const char *)a[0]) : -1;
		if (a[0] && u < 0) { put(S.not_opened); put((const char *)a[0]); put(S.lp); put(S.nodriveerr); put(S.rp); rc = 10; }
		else if (u < 0) { if (!a[7]) list(); }
		else if (a[1] && !a[3]) { if (insert(u, (const char *)a[1], a[5] != 0, a[4] != 0)) rc = 10; }
		else {
			struct td t;
			if (td_open(&t, u)) { put(S.not_opened); put_drive(u); put(S.lp); put(S.nodriveerr); put(S.rp); rc = 10; }
			else {
				struct info in;
				td_do(&t, TDX_INFO, (u32)&in, sizeof in, 0, 0, 0);
				if (a[3]) { fs_flush(u); if (save(&t, u, &in, (const char *)a[1])) rc = 10; }
				if ((a[5] || a[6]) && !rc) {
					if (td_do(&t, TDX_PROTECT, 0, a[5] ? 1 : 0, 0, 0, 0)) { put(S.not_protected); put_drive(u); put(S.lp); put(S.nodisk2); put(S.rp); rc = 10; }
					else { put_drive(u); put(a[5] ? S.protected_ : S.unprotected); }
				}
				if (a[2] && !rc) {
					if (before_out(&t, u, a[4] != 0)) rc = 10;
					else if (td_do(&t, TD_EJECT, 0, 1, 0, 0, 0)) { put(S.not_ejected); put_drive(u); put(S.lp); put(S.nodisk2); put(S.rp); rc = 10; }
					else { put_drive(u); put(S.ejected); }
				}
				if (!a[2] && !a[3] && !a[5] && !a[6]) list();
				td_close(&t);
			}
		}
		flush_msg();
		dc(-858, rda, 0, 0, 0);                                   /* FreeArgs */
		if (a[7] && !rc) {
			int u2;
			for (u2 = 0; u2 < 4; u2++) fs_flush(u2);
			dc(-198, 25, 0, 0, 0);                                /* Delay(0.5 s): disk writes end */
			ca(exec, -726, 0, 0, 0, 0);                                 /* ColdReboot */
		}
	}
	if (dos) ca(exec, -414, 0, 0, 0, (u32)dos);
	if (wbmsg) { ca(exec, -132, 0, 0, 0, 0); ca(exec, -378, 0, 0, 0, wbmsg); }   /* Forbid, ReplyMsg */
	return rc;
}
