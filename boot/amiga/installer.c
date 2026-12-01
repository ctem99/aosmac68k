/* Install: the installer of the install CD (mkcd.py). It partitions a disk the way mkimage.py builds a boot disk
 * (the Mac part: driver descriptor map, partition map, driver, HFS boot volume, payload), adds one AOS31_FFS
 * partition per chosen system, formats each with FFS, copies the system from its partition on the CD with
 * Copy ALL CLONE QUIET (names, dates, protection bits, comments), and leaves the disk bootable: the Mac ROM
 * loads its driver and boot blocks, and the first AmigaDOS partition boots (macscsi.device, cart/scsi.c).
 *
 * Files (the install system, SYS:): Install/Mac Boot (the Mac part, mkcd.py), Install/Systems (one line per
 * system: first block on the CD, blocks, KB in files, volume name, TAB, title).
 * Workbench (or a Shell without arguments): a window with the disks, the systems and their sizes.
 * Shell: Install DISK=<SCSI ID> SYSTEMS=<n>[,<n>...] [SIZES=<MB>[,<MB>...]] [RESTART]
 *   SYSTEMS: line numbers of Install/Systems (1 = the first); SIZES: partition sizes in MB, in the same
 *   order (default as in the window); RESTART: ColdReboot when done.
 * Partitions: from the first 1 MB boundary after the Mac part, each a whole number of MB, all below 4 GB
 * (FFS of Kickstart 3.1 addresses bytes with 32 bits). The source partitions are found among the
 * macscsi.device DOS devices by their first block. The new ones are mounted as INST0: ... (MakeDosNode,
 * AddDosNode, the DosEnvec of cart/scsi.c mount_part1), formatted with dos.library Format() while inhibited.
 * Library calls: register arguments per the AmigaOS 3.1 autodocs (v40/fd), through lc(). */
#include <exec/types.h>
#include <exec/memory.h>
#include <exec/io.h>
#include <exec/execbase.h>
#include <devices/scsidisk.h>
#include <devices/trackdisk.h>
#include <dos/dos.h>
#include <dos/dosextens.h>
#include <dos/filehandler.h>
#include <dos/dostags.h>
#include <intuition/intuition.h>
#include <libraries/gadtools.h>
#include <workbench/startup.h>
#include <utility/tagitem.h>

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef int s32;
#define ADNF_STARTPROC 1        /* libraries/expansion.h */

/* ---- strings (LANGUAGE.md LR-10) ---- */
enum {
	S_TITLE, S_DISK, S_SIZE, S_FREE, S_STATUS, S_INSTALL, S_CANCEL, S_READY, S_PART, S_FORMAT, S_COPY, S_DONE,
	S_UNIT, S_FILES, S_MB, S_ERASE, S_GADS_ERASE, S_FINISHED, S_GADS_FINISHED, S_NOT, S_R_NODISK, S_R_NOSYS,
	S_R_TOOBIG, S_R_MACBOOT, S_R_SYSTEMS, S_R_WRITE, S_R_MOUNT, S_R_FORMAT, S_R_COPY, S_R_SOURCE, S_R_LIBS,
	S_R_ARGS, S_NODISKS, S_TEMPLATE, S_COPYCMD, S_NIL, S_MACBOOT, S_SYSTEMS, S_MACSCSI, S_INSTNAME, S_OK, S_DEVNAME,
	S_COUNT
};
static const char *const str[S_COUNT] = {
	[S_TITLE] = "Install",
	[S_DISK] = "Disk:",
	[S_SIZE] = "Size (MB):",
	[S_FREE] = "Free:",
	[S_STATUS] = "Status:",
	[S_INSTALL] = "Install...",
	[S_CANCEL] = "Cancel",
	[S_READY] = "Ready",
	[S_PART] = "Partitioning",
	[S_FORMAT] = "Formatting %s",
	[S_COPY] = "Copying %s",
	[S_DONE] = "Installed",
	[S_UNIT] = "SCSI ID %ld: %s, %ld MB",
	[S_FILES] = "%ld MB in files",
	[S_MB] = "%ld MB",
	[S_ERASE] = "All data on SCSI ID %ld (%s) is to be erased.",
	[S_GADS_ERASE] = "Install|Cancel",
	[S_FINISHED] = "Installed on SCSI ID %ld:\n%s\nThe disk boots once the CD is removed.",
	[S_GADS_FINISHED] = "Restart|Quit",
	[S_NOT] = "Not installed: %s (%s)",
	[S_R_NODISK] = "no disk chosen",
	[S_R_NOSYS] = "no system chosen",
	[S_R_TOOBIG] = "partitions larger than the disk or above 4 GB",
	[S_R_MACBOOT] = "Install/Mac Boot not read",
	[S_R_SYSTEMS] = "Install/Systems not read",
	[S_R_WRITE] = "disk not written",
	[S_R_MOUNT] = "partition not mounted",
	[S_R_FORMAT] = "partition not formatted",
	[S_R_COPY] = "Copy failed",
	[S_R_SOURCE] = "its partition on the CD not mounted",
	[S_R_LIBS] = "gadtools.library or intuition.library not opened",
	[S_R_ARGS] = "SYSTEMS or SIZES not understood",
	[S_NODISKS] = "Not found: a disk (macscsi.device units 0-6)",
	[S_TEMPLATE] = "DISK/N,SYSTEMS/K,SIZES/K,RESTART/S",
	[S_COPYCMD] = "C:Copy %s: TO %s: ALL CLONE QUIET",
	[S_NIL] = "NIL:",
	[S_MACBOOT] = "SYS:Install/Mac Boot",
	[S_SYSTEMS] = "SYS:Install/Systems",
	[S_MACSCSI] = "macscsi.device",
	[S_INSTNAME] = "INST%ld",
	[S_OK] = "Continue",
	[S_DEVNAME] = "AOS31_FFS",
};

/* ---- entry and library calls ---- */
s32 inst_main(char *args, u32 len);
__asm__(
	"\t.section .text.entry,\"ax\"\n"
	"\t.globl\t_start\n"
	"_start:\n"
	"\tmovem.l\t%d2-%d7/%a2-%a6, -(%sp)\n"
	"\tmove.l\t%d0, -(%sp)\n"
	"\tmove.l\t%a0, -(%sp)\n"
	"\tjsr\tinst_main\n"
	"\taddq.l\t#8, %sp\n"
	"\tmovem.l\t(%sp)+, %d2-%d7/%a2-%a6\n"
	"\trts\n"
	"\t.text\n"
	/* u32 lc(base, lvo, d0, d1, d2, d3, d4, a0, a1, a2, a3) */
	"\t.globl\tlc\n"
	"lc:\n"
	"\tmovem.l\t%d2-%d7/%a2-%a6, -(%sp)\n"
	"\tmove.l\t48(%sp), %a6\n"
	"\tmove.l\t52(%sp), %d7\n"
	"\tmovem.l\t56(%sp), %d0-%d4/%a0-%a3\n"
	"\tjsr\t0(%a6, %d7.l)\n"
	"\tmovem.l\t(%sp)+, %d2-%d7/%a2-%a6\n"
	"\trts\n");
u32 lc(void *base, s32 lvo, u32 d0, u32 d1, u32 d2, u32 d3, u32 d4, u32 a0, u32 a1, u32 a2, u32 a3);
static void *SysBase, *DOSBase, *IntuitionBase, *GadToolsBase, *ExpansionBase;
#define EX(lvo, d0, d1, a0, a1)          lc(SysBase, lvo, (u32)(d0), (u32)(d1), 0, 0, 0, (u32)(a0), (u32)(a1), 0, 0)
#define DS(lvo, d1, d2, d3, d4)          lc(DOSBase, lvo, 0, (u32)(d1), (u32)(d2), (u32)(d3), (u32)(d4), 0, 0, 0, 0)
#define IN(lvo, d0, a0, a1, a2, a3)      lc(IntuitionBase, lvo, (u32)(d0), 0, 0, 0, 0, (u32)(a0), (u32)(a1), (u32)(a2), (u32)(a3))
#define GT(lvo, d0, a0, a1, a2, a3)      lc(GadToolsBase, lvo, (u32)(d0), 0, 0, 0, 0, (u32)(a0), (u32)(a1), (u32)(a2), (u32)(a3))
#define OpenLibrary(n, v)   (void *)EX(-552, v, 0, 0, n)
#define CloseLibrary(b)     EX(-414, 0, 0, 0, b)
#define AllocVec(n, f)      (void *)EX(-684, n, f, 0, 0)
#define FreeVec(p)          EX(-690, 0, 0, 0, p)
#define FindTask(n)         (void *)EX(-294, 0, 0, 0, n)
#define WaitPort(p)         EX(-384, 0, 0, p, 0)
#define GetMsg(p)           (void *)EX(-372, 0, 0, p, 0)
#define ReplyMsg(m)         EX(-378, 0, 0, 0, m)
#define Forbid()            EX(-132, 0, 0, 0, 0)
#define CreateMsgPort()     (void *)EX(-666, 0, 0, 0, 0)
#define DeleteMsgPort(p)    EX(-672, 0, 0, p, 0)
#define CreateIORequest(p, n) (void *)EX(-654, n, 0, p, 0)
#define DeleteIORequest(r)  EX(-660, 0, 0, r, 0)
#define OpenDevice(n, u, r, f) (s32)(signed char)EX(-444, u, f, n, r)
#define CloseDevice(r)      EX(-450, 0, 0, 0, r)
#define DoIO(r)             (s32)(signed char)EX(-456, 0, 0, 0, r)
#define ColdReboot()        EX(-726, 0, 0, 0, 0)
#define Open(n, m)          DS(-30, n, m, 0, 0)
#define Close(f)            DS(-36, f, 0, 0, 0)
#define Read(f, b, n)       (s32)DS(-42, f, b, n, 0)
#define Write(f, b, n)      (s32)DS(-48, f, b, n, 0)
#define Seek(f, p, m)       (s32)DS(-66, f, p, m, 0)
#define ReadArgs(t, a, r)   (void *)DS(-798, t, a, r, 0)
#define FreeArgs(r)         DS(-858, r, 0, 0, 0)
#define PutStr(s)           DS(-948, s, 0, 0, 0)
#define Output()            DS(-60, 0, 0, 0, 0)
#define LockDosList(f)      (void *)DS(-654, f, 0, 0, 0)
#define UnLockDosList(f)    DS(-660, f, 0, 0, 0)
#define NextDosEntry(d, f)  (void *)DS(-690, d, f, 0, 0)
#define SystemTagList(c, t) (s32)DS(-606, c, t, 0, 0)
#define Inhibit(n, o)       DS(-726, n, o, 0, 0)
#define Format(n, v, t)     DS(-714, n, v, t, 0)
#define Delay(t)            DS(-198, t, 0, 0, 0)
#define OpenWindowTagList(n, t) (struct Window *)IN(-606, 0, n, t, 0, 0)
#define CloseWindow(w)      IN(-72, 0, w, 0, 0, 0)
#define EasyRequestArgs(w, e, i, a) (s32)IN(-588, 0, w, e, i, a)
#define LockPubScreen(n)    (struct Screen *)IN(-510, 0, n, 0, 0, 0)
#define UnlockPubScreen(n, s) IN(-516, 0, n, s, 0, 0)
#define SetWindowPointerA(w, t) IN(-816, 0, w, t, 0, 0)
#define CreateContext(g)    (struct Gadget *)GT(-114, 0, g, 0, 0, 0)
#define CreateGadgetA(k, g, n, t) (struct Gadget *)GT(-30, k, g, n, t, 0)
#define FreeGadgets(g)      GT(-36, 0, g, 0, 0, 0)
#define GT_SetGadgetAttrsA(g, w, r, t) GT(-42, 0, g, w, r, t)
#define GT_GetIMsg(p)       (struct IntuiMessage *)GT(-72, 0, p, 0, 0, 0)
#define GT_ReplyIMsg(m)     GT(-78, 0, 0, m, 0, 0)
#define GT_RefreshWindow(w, r) GT(-84, 0, w, r, 0, 0)
#define GetVisualInfoA(s, t) (void *)GT(-126, 0, s, t, 0, 0)
#define FreeVisualInfo(v)   GT(-132, 0, v, 0, 0, 0)
#define GT_BeginRefresh(w)  GT(-90, 0, w, 0, 0, 0)
#define GT_EndRefresh(w, c) GT(-96, c, w, 0, 0, 0)
#define MakeDosNode(p)      (struct DeviceNode *)lc(ExpansionBase, -144, 0, 0, 0, 0, 0, (u32)(p), 0, 0, 0)
#define AddDosNode(pri, f, d) lc(ExpansionBase, -150, (u32)(pri), (u32)(f), 0, 0, 0, (u32)(d), 0, 0, 0)

/* exec's RawDoFmt (-522) into a buffer: %ld %s as in the autodoc; the arguments are longs */
void putch_fn(void);
__asm__("\t.globl\tputch_fn\nputch_fn:\n\tmove.b\t%d0, (%a3)+\n\trts\n");
static void fmt(char *buf, const char *f, const u32 *args)
{
	lc(SysBase, -522, 0, 0, 0, 0, 0, (u32)f, (u32)args, (u32)putch_fn, (u32)buf);
}
static u32 slen(const char *s) { u32 n = 0; while (s[n]) n++; return n; }
static void scpy(char *d, const char *s, u32 max) { u32 i = 0; while (s[i] && i + 1 < max) { d[i] = s[i]; i++; } d[i] = 0; }
static void zero(void *p, u32 n) { u8 *b = p; while (n--) *b++ = 0; }

/* ---- systems (Install/Systems) ---- */
#define MAXSYS 6
struct sys { u32 start, blocks, kb, size_mb, on; char vol[32], title[48], dev[8]; };
static struct sys sy[MAXSYS];
static int nsys;
static u8 filebuf[4096];

static u32 num(const char **p)
{
	u32 v = 0;
	while (**p == ' ') (*p)++;
	while (**p >= '0' && **p <= '9') { v = v * 10 + (u32)(**p - '0'); (*p)++; }
	return v;
}

static int read_systems(void)
{
	u32 fh = Open(str[S_SYSTEMS], MODE_OLDFILE);
	s32 n;
	const char *p, *e;
	if (!fh) return -1;
	n = Read(fh, filebuf, sizeof filebuf - 1);
	Close(fh);
	if (n <= 0) return -1;
	filebuf[n] = 0;
	p = (const char *)filebuf; e = p + n;
	while (p < e && nsys < MAXSYS) {
		struct sys *s = &sy[nsys];
		u32 i = 0;
		s->start = num(&p); s->blocks = num(&p); s->kb = num(&p);
		while (*p == ' ') p++;
		while (*p && *p != '\t' && *p != '\n' && i < sizeof s->vol - 1) s->vol[i++] = *p++;
		s->vol[i] = 0; i = 0;
		if (*p == '\t') p++;
		while (*p && *p != '\n' && i < sizeof s->title - 1) s->title[i++] = *p++;
		s->title[i] = 0;
		while (*p && *p != '\n') p++;
		if (*p == '\n') p++;
		if (s->blocks && s->vol[0]) nsys++;
	}
	return nsys ? 0 : -1;
}

/* the DOS device on a macscsi.device unit of mask whose partition starts at block start (DosEnvec: LowCyl
 * x Surfaces x BlocksPerTrack, 512-byte blocks); name into out (without the colon) */
static int bstr_eq(BSTR b, const char *s)
{
	const u8 *p = (const u8 *)BADDR(b);
	u32 i, n = p[0];
	if (n == slen(s) + 1 && !p[n]) n--;     /* expansion.library MakeDosNode counts the NUL */
	if (n != slen(s)) return 0;
	for (i = 0; i < n; i++) if (p[1 + i] != (u8)s[i]) return 0;
	return 1;
}
static int find_dev(u32 start, u32 mask, char *out)
{
	struct DosList *dl = LockDosList(LDF_DEVICES | LDF_READ);
	int found = 0;
	while ((dl = NextDosEntry(dl, LDF_DEVICES)) != 0) {
		struct FileSysStartupMsg *fs = (struct FileSysStartupMsg *)BADDR(dl->dol_misc.dol_handler.dol_Startup);
		struct DosEnvec *de;
		if ((u32)fs < 0x400 || !fs->fssm_Device || !bstr_eq(fs->fssm_Device, str[S_MACSCSI])) continue;
		de = (struct DosEnvec *)BADDR(fs->fssm_Environ);
		if (!de || de->de_TableSize < 10) continue;
		if (fs->fssm_Unit > 31 || !(mask & (1u << fs->fssm_Unit))) continue;
		if (de->de_LowCyl * de->de_Surfaces * de->de_BlocksPerTrack != start) continue;
		if (out) {
			const u8 *p = (const u8 *)BADDR(dl->dol_Name);
			u32 i, n = p[0] < 7 ? p[0] : 7;
			for (i = 0; i < n; i++) out[i] = (char)p[1 + i];
			out[n] = 0;
		}
		found = 1;
		break;
	}
	UnLockDosList(LDF_DEVICES | LDF_READ);
	return found;
}

/* ---- disks (macscsi.device units 0-6) ---- */
#define MAXDISK 7
struct disk { s32 id; u32 blocks; char name[40]; char line[80]; };
static struct disk dk[MAXDISK];
static int ndisk;
static u32 cdmask;                       /* units of CD-ROM drives: the sources */
static struct MsgPort *port;
static struct IOStdReq *io;

static int dev_open(s32 unit)
{
	if (!port && !(port = CreateMsgPort())) return -1;
	if (!io && !(io = CreateIORequest(port, sizeof(struct IOStdReq)))) return -1;
	return OpenDevice(str[S_MACSCSI], unit, io, 0) ? -1 : 0;
}

static void scan_disks(void)
{
	s32 u;
	for (u = 0; u < 7; u++) {
		struct DriveGeometry g;
		struct SCSICmd sc;
		u8 cdb[6] = { 0x12, 0, 0, 0, 36, 0 }, inq[36];
		struct disk *d = &dk[ndisk];
		u32 i, n;
		if (dev_open(u)) continue;
		zero(&g, sizeof g);
		io->io_Command = TD_GETGEOMETRY; io->io_Data = &g; io->io_Length = sizeof g;
		if (DoIO(io) || g.dg_DeviceType != 0 || g.dg_SectorSize != 512 || g.dg_TotalSectors < 65536) {
			if (g.dg_DeviceType == 5) cdmask |= 1u << u;
			CloseDevice(io);
			continue;
		}
		zero(&sc, sizeof sc); zero(inq, sizeof inq);
		sc.scsi_Data = (UWORD *)inq; sc.scsi_Length = 36; sc.scsi_Command = cdb; sc.scsi_CmdLength = 6; sc.scsi_Flags = SCSIF_READ;
		io->io_Command = HD_SCSICMD; io->io_Data = &sc; io->io_Length = sizeof sc;
		(void)DoIO(io);
		CloseDevice(io);
		for (i = 0, n = 0; i < 24 && i + 8 < 36; i++) {
			char c = (char)inq[8 + i];
			if (c < 32 || c > 126) c = ' ';
			if (c == ' ' && (n == 0 || d->name[n - 1] == ' ')) continue;
			d->name[n++] = c;
		}
		while (n && d->name[n - 1] == ' ') n--;
		d->name[n] = 0;
		d->id = u; d->blocks = g.dg_TotalSectors;
		{ u32 a[3] = { (u32)u, (u32)d->name, d->blocks / 2048 }; fmt(d->line, str[S_UNIT], a); }
		ndisk++;
	}
}

/* ---- the installation ---- */
static u32 be32(const u8 *p) { return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3]; }
static void pbe32(u8 *p, u32 v) { p[0] = (u8)(v >> 24); p[1] = (u8)(v >> 16); p[2] = (u8)(v >> 8); p[3] = (u8)v; }
static u8 *macboot;
static u32 macboot_len, macboot_nmap;    /* the file's map entries; the installer adds its own after them */
static char status[96];
static void (*show_status)(void);

static void set_status(int id, const char *arg)
{
	u32 a[1] = { (u32)arg };
	fmt(status, str[id], a);
	if (show_status) show_status();
}

static int read_macboot(void)
{
	u32 fh = Open(str[S_MACBOOT], MODE_OLDFILE);
	s32 n;
	if (!fh) return -1;
	Seek(fh, 0, OFFSET_END);
	n = Seek(fh, 0, OFFSET_BEGINNING);
	if (n <= 0 || (n & 511)) { Close(fh); return -1; }
	macboot = AllocVec((u32)n, MEMF_PUBLIC);
	if (!macboot) { Close(fh); return -1; }
	macboot_len = (u32)n;
	n = Read(fh, macboot, macboot_len);
	Close(fh);
	if ((u32)n != macboot_len || macboot_len < 64 * 512) return -1;
	macboot_nmap = be32(macboot + 512 + 4);
	return macboot_nmap >= 1 && macboot_nmap < 63 ? 0 : -1;
}


/* first block of the AmigaDOS partitions: the first 2048-block (1 MB) boundary after the Mac part */
static u32 first_block(void) { return (macboot_len / 512 + 2047) / 2048 * 2048; }

static int write_blocks(u32 lba, const u8 *buf, u32 bytes)
{
	while (bytes) {
		u32 n = bytes > 65536 ? 65536 : bytes;
		io->io_Command = CMD_WRITE; io->io_Data = (APTR)buf; io->io_Length = n; io->io_Offset = lba * 512;
		if (DoIO(io)) return -1;
		buf += n; bytes -= n; lba += n / 512;
	}
	io->io_Command = CMD_UPDATE; io->io_Length = 0; (void)DoIO(io);
	return 0;
}

/* the Mac part with the partition map grown by one AOS31_FFS entry per system (Inside Macintosh: Devices,
 * "Partition Map Entry": pmSig 'PM', pmMapBlkCnt +4, pmPyPartStart +8, pmPartBlkCnt +12, pmPartName +16,
 * pmParType +48, pmDataCnt +84, pmPartStatus +88); the driver descriptor map's sbBlkCount (+4) = the disk */
static int partition(struct disk *d)
{
	u32 nmap = macboot_nmap, k, at = first_block(), i;
	int n = 0;
	for (k = 0; k < (u32)nsys; k++) if (sy[k].on) n++;
	if (nmap + n > 63) return -1;
	zero(macboot + 512 * (1 + nmap), 512 * (63 - nmap));
	pbe32(macboot + 4, d->blocks);
	for (k = 0; k < (u32)nsys; k++) {
		u8 *e;
		if (!sy[k].on) continue;
		e = macboot + 512 * (1 + nmap);
		zero(e, 512);
		e[0] = 'P'; e[1] = 'M';
		pbe32(e + 8, at); pbe32(e + 12, sy[k].size_mb * 2048); pbe32(e + 84, sy[k].size_mb * 2048);
		scpy((char *)e + 16, sy[k].title, 32);
		scpy((char *)e + 48, str[S_DEVNAME], 32);
		e[91] = 0x33;
		at += sy[k].size_mb * 2048;
		nmap++;
	}
	for (i = 1; i <= nmap; i++) pbe32(macboot + 512 * i + 4, nmap);
	return write_blocks(0, macboot, macboot_len);
}

/* INSTn: on blocks [start, start + count) of unit id; DosEnvec as cart/scsi.c mount_part1: cylinders of
 * 2048 blocks (both are whole MB), 64 surfaces of 32 blocks; FFS of Kickstart 3.1 takes at most 65535
 * cylinders (fs/init.asm, MULU.W) */
static int mount(s32 id, u32 start, u32 count, int n, char *name)
{
	static u32 pkt[4 + 20];
	static char dosname[8];
	u32 cyl = 2048, i;
	struct DeviceNode *dn;
	{ u32 a[1] = { (u32)n }; fmt(dosname, str[S_INSTNAME], a); }
	scpy(name, dosname, 8);
	for (i = 0; i < 24; i++) pkt[i] = 0;
	pkt[0] = (u32)dosname; pkt[1] = (u32)str[S_MACSCSI]; pkt[2] = (u32)id; pkt[3] = 0;
	pkt[4 + DE_TABLESIZE] = 16; pkt[4 + DE_SIZEBLOCK] = 128; pkt[4 + DE_NUMHEADS] = cyl / 32; pkt[4 + DE_SECSPERBLK] = 1;
	pkt[4 + DE_BLKSPERTRACK] = 32; pkt[4 + DE_RESERVEDBLKS] = 2;
	pkt[4 + DE_LOWCYL] = start / cyl; pkt[4 + DE_UPPERCYL] = (start + count) / cyl - 1;
	pkt[4 + DE_NUMBUFFERS] = 30; pkt[4 + DE_MEMBUFTYPE] = MEMF_PUBLIC; pkt[4 + DE_MAXTRANSFER] = 0xFE00;
	pkt[4 + DE_MASK] = 0x7FFFFFFE; pkt[4 + DE_BOOTPRI] = (u32)-128; pkt[4 + DE_DOSTYPE] = ID_FFS_DISK;
	if (!ExpansionBase && !(ExpansionBase = OpenLibrary("expansion.library", 37))) return -1;
	if (!(dn = MakeDosNode(pkt))) return -1;
	return AddDosNode(-128, ADNF_STARTPROC, dn) ? 0 : -1;
}

/* the AmigaDOS devices of a disk as it was: inhibited, since their blocks are overwritten */
static void inhibit_unit(s32 unit)
{
	static char names[8][10];
	struct DosList *dl = LockDosList(LDF_DEVICES | LDF_READ);
	int n = 0, k;
	while (n < 8 && (dl = NextDosEntry(dl, LDF_DEVICES)) != 0) {
		struct FileSysStartupMsg *fs = (struct FileSysStartupMsg *)BADDR(dl->dol_misc.dol_handler.dol_Startup);
		const u8 *p;
		u32 i, l;
		if ((u32)fs < 0x400 || !fs->fssm_Device || !bstr_eq(fs->fssm_Device, str[S_MACSCSI]) || (s32)fs->fssm_Unit != unit) continue;
		p = (const u8 *)BADDR(dl->dol_Name);
		l = p[0] < 8 ? p[0] : 8;
		for (i = 0; i < l; i++) names[n][i] = (char)p[1 + i];
		names[n][l] = ':'; names[n][l + 1] = 0;
		n++;
	}
	UnLockDosList(LDF_DEVICES | LDF_READ);
	for (k = 0; k < n; k++) Inhibit(names[k], DOSTRUE);
}

static char reason[96];
static int fail(int sysi, int rid)
{
	u32 a[2] = { (u32)(sysi >= 0 ? sy[sysi].title : str[S_TITLE]), (u32)str[rid] };
	fmt(reason, str[S_NOT], a);
	return -1;
}

static int mounted;                         /* INSTn: names used so far */

static int install(struct disk *d)
{
	u32 at, k, end;
	int n = 0;
	char name[8], colon[12], cmd[80];
	for (k = 0, end = first_block(); k < (u32)nsys; k++) if (sy[k].on) { end += sy[k].size_mb * 2048; n++; }
	if (!n) return fail(-1, S_R_NOSYS);
	if (end > d->blocks || end > 0x7FFFFF) return fail(-1, S_R_TOOBIG);
	for (k = 0; k < (u32)nsys; k++) if (sy[k].on && !find_dev(sy[k].start, cdmask, sy[k].dev)) return fail((int)k, S_R_SOURCE);
	set_status(S_PART, 0);
	if (dev_open(d->id)) return fail(-1, S_R_WRITE);
	inhibit_unit(d->id);
	if (partition(d)) { CloseDevice(io); return fail(-1, S_R_WRITE); }
	CloseDevice(io);
	for (k = 0, at = first_block(), n = 0; k < (u32)nsys; k++) {
		u32 a[2];
		s32 rc;
		u32 nil_in, nil_out;
		struct TagItem t[4];
		if (!sy[k].on) continue;
		if (mount(d->id, at, sy[k].size_mb * 2048, mounted++, name)) return fail((int)k, S_R_MOUNT);
		scpy(colon, name, 10); colon[slen(colon) + 1] = 0; colon[slen(colon)] = ':';
		set_status(S_FORMAT, sy[k].title);
		Delay(50);                               /* the handler process starts */
		Inhibit(colon, DOSTRUE);
		rc = (s32)Format(colon, sy[k].vol, ID_FFS_DISK);
		Inhibit(colon, DOSFALSE);
		if (!rc) return fail((int)k, S_R_FORMAT);
		set_status(S_COPY, sy[k].title);
		a[0] = (u32)sy[k].dev; a[1] = (u32)name;
		fmt(cmd, str[S_COPYCMD], a);
		nil_in = Open(str[S_NIL], MODE_OLDFILE); nil_out = Open(str[S_NIL], MODE_NEWFILE);
		t[0].ti_Tag = SYS_Input; t[0].ti_Data = nil_in; t[1].ti_Tag = SYS_Output; t[1].ti_Data = nil_out;
		t[2].ti_Tag = TAG_END;
		rc = SystemTagList(cmd, t);
		Close(nil_in); Close(nil_out);
		if (rc > 5) return fail((int)k, S_R_COPY);
		at += sy[k].size_mb * 2048; n++;
	}
	set_status(S_DONE, 0);
	return 0;
}

/* default sizes: twice the files plus 100 MB, in 10 MB steps; the first systems first while they fit */
static void default_sizes(struct disk *d)
{
	u32 k, left = d ? d->blocks / 2048 : 0, fb;
	fb = macboot ? first_block() / 2048 : 8;
	left = left > fb ? left - fb : 0;
	if (left > 4095 - fb) left = 4095 - fb;
	for (k = 0; k < (u32)nsys; k++) {
		u32 used = (sy[k].blocks + 2047) / 2048, want = (2 * used + 100 + 9) / 10 * 10, min = used + used / 10 + 4;
		if (want > left && left >= min) want = left;
		sy[k].size_mb = want;
		sy[k].on = want <= left;
		if (sy[k].on) left -= want;
	}
}

/* ---- window ---- */
enum { G_DISK = 1, G_SYS = 10, G_SIZE = 20, G_FILES = 30, G_FREE = 40, G_STATUS = 41, G_GO = 42, G_CANCEL = 43 };
static struct Window *win;
static struct Gadget *glist, *g_free, *g_status, *g_size[MAXSYS], *g_on[MAXSYS];
static void *vi;
static struct TextAttr topaz8 = { (STRPTR)"topaz.font", 8, 0, 0 };
static struct List dlist;
static struct Node dnode[MAXDISK];
static int cur = -1;
static char freetext[32], filestext[MAXSYS][24];

static void set_text(struct Gadget *g, const char *t)
{
	struct TagItem tg[2] = { { GTTX_Text, (u32)t }, { TAG_END, 0 } };
	if (win && g) GT_SetGadgetAttrsA(g, win, 0, tg);
}
static void show_free(void)
{
	u32 k, used = 0, tot = cur >= 0 ? dk[cur].blocks / 2048 : 0;
	s32 left;
	for (k = 0; k < (u32)nsys; k++) if (sy[k].on) used += sy[k].size_mb;
	left = (s32)tot - (s32)(macboot ? first_block() / 2048 : 0) - (s32)used;
	{ u32 a[1] = { (u32)left }; fmt(freetext, str[S_MB], a); }
	set_text(g_free, freetext);
}
static void show_status_win(void) { set_text(g_status, status); }

static struct Gadget *mk(u32 kind, struct Gadget *prev, struct NewGadget *ng, u32 tag1, u32 val1, u32 tag2, u32 val2)
{
	struct TagItem t[3] = { { tag1, val1 }, { tag2, val2 }, { TAG_END, 0 } };
	return CreateGadgetA(kind, prev, ng, t);
}

static void sync_sys(void)
{
	u32 k;
	for (k = 0; k < (u32)nsys; k++) {
		struct TagItem t1[2] = { { GTCB_Checked, sy[k].on }, { TAG_END, 0 } };
		struct TagItem t2[2] = { { GTIN_Number, sy[k].size_mb }, { TAG_END, 0 } };
		GT_SetGadgetAttrsA(g_on[k], win, 0, t1);
		GT_SetGadgetAttrsA(g_size[k], win, 0, t2);
	}
	show_free();
}

static struct Gadget *g_disk;

static void close_window(void)
{
	show_status = 0;
	if (win) CloseWindow(win);
	win = 0;
	FreeGadgets(glist); glist = 0;
	if (vi) FreeVisualInfo(vi);
	vi = 0;
}

static s32 request(const char *text, const char *gads, const u32 *args)
{
	struct EasyStruct es = { sizeof(struct EasyStruct), 0, (UBYTE *)str[S_TITLE], (UBYTE *)text, (UBYTE *)gads };
	return EasyRequestArgs(win, &es, 0, (APTR)args);
}

static void busy(int on)
{
	struct TagItem t[2] = { { WA_BusyPointer, (u32)on }, { TAG_END, 0 } };
	if (win) SetWindowPointerA(win, t);
}

static int open_window(void)
{
	struct Screen *scr = LockPubScreen(0);
	struct NewGadget ng;
	struct Gadget *g;
	u32 k, bt, wh, ww = 520;
	if (!scr) return -1;
	vi = GetVisualInfoA(scr, 0);
	bt = scr->WBorTop + scr->Font->ta_YSize + 1;
	dlist.lh_Head = (struct Node *)&dlist.lh_Tail; dlist.lh_Tail = 0; dlist.lh_TailPred = (struct Node *)&dlist.lh_Head;
	for (k = 0; k < (u32)ndisk; k++) {
		dnode[k].ln_Name = dk[k].line;
		dnode[k].ln_Succ = (struct Node *)&dlist.lh_Tail; dnode[k].ln_Pred = dlist.lh_TailPred;
		dlist.lh_TailPred->ln_Succ = &dnode[k]; dlist.lh_TailPred = &dnode[k];
	}
	g = CreateContext(&glist);
	zero(&ng, sizeof ng);
	ng.ng_TextAttr = &topaz8; ng.ng_VisualInfo = vi;
	ng.ng_LeftEdge = 96; ng.ng_TopEdge = bt + 6; ng.ng_Width = ww - 96 - 12; ng.ng_Height = 44;
	ng.ng_GadgetText = (UBYTE *)str[S_DISK]; ng.ng_Flags = PLACETEXT_LEFT; ng.ng_GadgetID = G_DISK;
	g = g_disk = mk(LISTVIEW_KIND, g, &ng, GTLV_Labels, (u32)&dlist, GTLV_ShowSelected, 0);
	for (k = 0; k < (u32)nsys; k++) {
		u32 y = bt + 58 + 16 * k;
		ng.ng_LeftEdge = 12; ng.ng_TopEdge = y; ng.ng_Width = 26; ng.ng_Height = 11;
		ng.ng_GadgetText = (UBYTE *)sy[k].title; ng.ng_Flags = PLACETEXT_RIGHT; ng.ng_GadgetID = G_SYS + k;
		g = g_on[k] = mk(CHECKBOX_KIND, g, &ng, GTCB_Checked, sy[k].on, TAG_IGNORE, 0);
		ng.ng_LeftEdge = 300; ng.ng_Width = 64; ng.ng_Height = 14; ng.ng_TopEdge = y - 1;
		ng.ng_GadgetText = (UBYTE *)str[S_SIZE]; ng.ng_Flags = PLACETEXT_LEFT; ng.ng_GadgetID = G_SIZE + k;
		g = g_size[k] = mk(INTEGER_KIND, g, &ng, GTIN_Number, sy[k].size_mb, GTIN_MaxChars, 5);
		{ u32 a[1] = { (sy[k].kb + 1023) / 1024 }; fmt(filestext[k], str[S_FILES], a); }
		ng.ng_LeftEdge = 372; ng.ng_Width = ww - 372 - 12; ng.ng_TopEdge = y; ng.ng_Height = 12;
		ng.ng_GadgetText = 0; ng.ng_GadgetID = G_FILES + k;
		g = mk(TEXT_KIND, g, &ng, GTTX_Text, (u32)filestext[k], TAG_IGNORE, 0);
	}
	{
		u32 y = bt + 62 + 16 * nsys;
		ng.ng_LeftEdge = 96; ng.ng_TopEdge = y; ng.ng_Width = 120; ng.ng_Height = 12;
		ng.ng_GadgetText = (UBYTE *)str[S_FREE]; ng.ng_Flags = PLACETEXT_LEFT; ng.ng_GadgetID = G_FREE;
		g = g_free = mk(TEXT_KIND, g, &ng, GTTX_Text, (u32)freetext, GTTX_Border, 1);
		ng.ng_TopEdge = y + 16; ng.ng_Width = ww - 96 - 12;
		ng.ng_GadgetText = (UBYTE *)str[S_STATUS]; ng.ng_GadgetID = G_STATUS;
		g = g_status = mk(TEXT_KIND, g, &ng, GTTX_Text, (u32)status, GTTX_Border, 1);
		ng.ng_TopEdge = y + 38; ng.ng_LeftEdge = 12; ng.ng_Width = 110; ng.ng_Height = 14;
		ng.ng_GadgetText = (UBYTE *)str[S_INSTALL]; ng.ng_Flags = PLACETEXT_IN; ng.ng_GadgetID = G_GO;
		g = mk(BUTTON_KIND, g, &ng, TAG_IGNORE, 0, TAG_IGNORE, 0);
		ng.ng_LeftEdge = ww - 12 - 110; ng.ng_GadgetText = (UBYTE *)str[S_CANCEL]; ng.ng_GadgetID = G_CANCEL;
		g = mk(BUTTON_KIND, g, &ng, TAG_IGNORE, 0, TAG_IGNORE, 0);
		wh = y + 38 + 14 + 6 + scr->WBorBottom;
	}
	if (g) {
		struct TagItem wt[] = {
			{ WA_Title, (u32)str[S_TITLE] }, { WA_Gadgets, (u32)glist }, { WA_InnerWidth, ww },
			{ WA_Height, wh }, { WA_Left, (scr->Width - ww - 8) / 2 }, { WA_Top, (scr->Height - wh) / 2 },
			{ WA_DragBar, 1 }, { WA_DepthGadget, 1 }, { WA_CloseGadget, 1 }, { WA_Activate, 1 },
			{ WA_PubScreen, (u32)scr }, { WA_SimpleRefresh, 1 },
			{ WA_IDCMP, IDCMP_CLOSEWINDOW | IDCMP_REFRESHWINDOW | LISTVIEWIDCMP | CHECKBOXIDCMP | INTEGERIDCMP | BUTTONIDCMP },
			{ TAG_END, 0 } };
		win = OpenWindowTagList(0, wt);
	}
	UnlockPubScreen(0, scr);
	if (!win) { close_window(); return -1; }
	GT_RefreshWindow(win, 0);
	show_status = show_status_win;
	if (ndisk) {
		struct TagItem t[2] = { { GTLV_Selected, 0 }, { TAG_END, 0 } };
		GT_SetGadgetAttrsA(g_disk, win, 0, t);
		cur = 0;
		default_sizes(&dk[0]);
		sync_sys();
	}
	set_status(S_READY, 0);
	return 0;
}

/* the window: returns 0 when installed (and not restarted), 1 cancelled, -1 failed */
static int run_window(void)
{
	int rc = 1, done = 0;
	if (open_window()) { fail(-1, S_R_LIBS); return -1; }
	while (!done) {
		struct IntuiMessage *m;
		WaitPort(win->UserPort);
		while (!done && (m = GT_GetIMsg(win->UserPort)) != 0) {
			u32 cl = m->Class, code = m->Code;
			struct Gadget *gad = (struct Gadget *)m->IAddress;
			GT_ReplyIMsg(m);
			if (cl == IDCMP_CLOSEWINDOW) done = 1;
			else if (cl == IDCMP_REFRESHWINDOW) { GT_BeginRefresh(win); GT_EndRefresh(win, 1); }
			else if (cl == IDCMP_GADGETUP) {
				u32 id = gad->GadgetID;
				if (id == G_DISK) { cur = (int)code; default_sizes(&dk[cur]); sync_sys(); }
				else if (id >= G_SYS && id < G_SYS + MAXSYS) { sy[id - G_SYS].on = (gad->Flags & GFLG_SELECTED) ? 1 : 0; show_free(); }
				else if (id >= G_SIZE && id < G_SIZE + MAXSYS) { sy[id - G_SIZE].size_mb = (u32)((struct StringInfo *)gad->SpecialInfo)->LongInt; show_free(); }
				else if (id == G_CANCEL) done = 1;
				else if (id == G_GO) {
					u32 a[2];
					if (cur < 0) { fail(-1, S_R_NODISK); request(reason, str[S_OK], 0); continue; }
					a[0] = (u32)dk[cur].id; a[1] = (u32)dk[cur].name;
					if (request(str[S_ERASE], str[S_GADS_ERASE], a) != 1) continue;
					busy(1);
					rc = install(&dk[cur]);
					busy(0);
					if (rc) { set_status(S_READY, 0); request(reason, str[S_OK], 0); rc = -1; continue; }
					{
						static char list[200];
						u32 k, n = 0;
						for (k = 0; k < (u32)nsys; k++) if (sy[k].on) {
							u32 l = slen(sy[k].title);
							if (n + l + 2 >= sizeof list) break;
							if (n) list[n++] = '\n';
							scpy(list + n, sy[k].title, sizeof list - n); n += l;
						}
						a[1] = (u32)list;
						if (request(str[S_FINISHED], str[S_GADS_FINISHED], a) == 1) ColdReboot();
					}
					done = 1; rc = 0;
				}
			}
		}
	}
	close_window();
	return rc;
}

/* SYSTEMS=1,3 SIZES=200,800: numbers separated by commas into v[0..n) */
static int numlist(const char *s, u32 *v, int max)
{
	int n = 0;
	while (s && *s) {
		const char *p = s;
		u32 x = num(&p);
		if (p == s || n >= max) return -1;
		v[n++] = x;
		s = *p == ',' ? p + 1 : p;
		if (*p && *p != ',') return -1;
	}
	return n;
}

static void say(const char *s) { if (Output()) { PutStr(s); PutStr("\n"); } }
static void say_status(void) { say(status); }

s32 inst_main(char *args, u32 len)
{
	struct Process *me;
	struct WBStartup *wbm = 0;
	s32 rc = 20;
	(void)args; (void)len;
	SysBase = *(void **)4;
	me = FindTask(0);
	if (!me->pr_CLI) { WaitPort(&me->pr_MsgPort); wbm = GetMsg(&me->pr_MsgPort); }
	DOSBase = OpenLibrary("dos.library", 37);
	IntuitionBase = OpenLibrary("intuition.library", 39);
	GadToolsBase = OpenLibrary("gadtools.library", 39);
	if (!DOSBase) goto out;
	if (read_systems()) { fail(-1, S_R_SYSTEMS); goto report; }
	if (read_macboot()) { fail(-1, S_R_MACBOOT); goto report; }
	scan_disks();
	if (!wbm) {
		u32 av[4] = { 0, 0, 0, 0 };
		void *ra = ReadArgs(str[S_TEMPLATE], av, 0);
		if (ra && av[0]) {
			s32 id = *(s32 *)av[0], k, i, n;
			u32 v[MAXSYS], sz[MAXSYS];
			struct disk *d = 0;
			for (k = 0; k < ndisk; k++) if (dk[k].id == id) d = &dk[k];
			show_status = say_status;
			if (!d) { FreeArgs(ra); fail(-1, S_R_NODISK); goto report; }
			default_sizes(d);
			for (k = 0; k < nsys; k++) sy[k].on = 0;
			n = numlist((const char *)av[1], v, MAXSYS);
			i = av[2] ? numlist((const char *)av[2], sz, MAXSYS) : 0;
			if (n <= 0 || (av[2] && i != n)) { FreeArgs(ra); fail(-1, S_R_ARGS); goto report; }
			for (k = 0; k < n; k++) {
				if (v[k] < 1 || v[k] > (u32)nsys) { FreeArgs(ra); fail(-1, S_R_ARGS); goto report; }
				sy[v[k] - 1].on = 1;
				if (av[2]) sy[v[k] - 1].size_mb = sz[k];
			}
			FreeArgs(ra);
			if (install(d)) goto report;
			rc = 0;
			if (av[3]) { Delay(100); ColdReboot(); }
			goto out;
		}
		if (ra) FreeArgs(ra);
	}
	if (!IntuitionBase || !GadToolsBase) { fail(-1, S_R_LIBS); goto report; }
	if (!ndisk) { scpy(reason, str[S_NODISKS], sizeof reason); request(reason, str[S_OK], 0); goto out; }
	{
		int r = run_window();
		rc = r < 0 ? 20 : 0;
		goto out;
	}
report:
	if (wbm && IntuitionBase) request(reason, str[S_OK], 0);
	else say(reason);
out:
	if (macboot) FreeVec(macboot);
	if (io) DeleteIORequest(io);
	if (port) DeleteMsgPort(port);
	if (ExpansionBase) CloseLibrary(ExpansionBase);
	if (GadToolsBase) CloseLibrary(GadToolsBase);
	if (IntuitionBase) CloseLibrary(IntuitionBase);
	if (DOSBase) CloseLibrary(DOSBase);
	if (wbm) { Forbid(); ReplyMsg(wbm); }
	return rc;
}
