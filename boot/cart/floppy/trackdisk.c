/* trackdisk.device for DF0:-DF3: on ADF images in RAM (cart/floppy/fd.h). Replaces Kickstart's
 * trackdisk.device (devices/romdev.c clears its RomTag); same name, unit numbers, commands, errors
 * and public unit structure (devices/trackdisk.h, trackdisk.doc; 3.1 source trackdisk/driver.asm,
 * io.asm, changed.asm). Kickstart's disk.resource stays: it reads the drive IDs from the emulated
 * lines (drive.c), strap mounts DFn: for each DRT_AMIGA unit (strap/config.asm RMInit), and a unit is
 * allocated with disk.resource AllocUnit at its first OpenDevice, as driver.asm InitUnit does, so a
 * program that allocated a drive first keeps it (TDERR_DriveInUse).
 *
 * Commands run at once in the caller's task: sector I/O is a copy from or to the image. The head
 * follows each access (TDU_PublicUnit tdu_CurrTrk and the hardware model), so a program that takes
 * the hardware over after trackdisk finds it where trackdisk left it.
 *   CMD_READ/WRITE, TD_FORMAT (and ETD_, TD_READ64/WRITE64/SEEK64/FORMAT64, NSCMD_TD_*64):
 *     offset and length in 512-byte sectors within the 880 KB, else IOERR_BADLENGTH; no disk:
 *     TDERR_DiskChanged; protected: TDERR_WriteProt. ETD_: TDERR_DiskChanged when the change counter
 *     is above iotd_Count (driver.asm PerformIO); ETD_READ fills sector labels with zeros.
 *   TD_RAWREAD/TD_RAWWRITE: io_Offset = track, io_Length bytes of MFM (mfm.c), IOTDF_INDEXSYNC
 *     and IOTDF_WORDSYNC as documented; a raw write is decoded into the image.
 *   TD_MOTOR, TD_SEEK, TD_CHANGENUM, TD_CHANGESTATE, TD_PROTSTATUS, TD_GETDRIVETYPE (DRIVE3_5),
 *   TD_GETNUMTRACKS (160), TD_GETGEOMETRY, TD_REMOVE, TD_ADDCHANGEINT/TD_REMCHANGEINT (the request
 *   on an exec List, as changed.asm keeps it), TD_EJECT, CMD_UPDATE/CLEAR/RESET/STOP/START/FLUSH,
 *   NSCMD_DEVICEQUERY.
 *   Private commands of the Floppy tool (amiga/floppy.c), in the free range below NSD's $C000:
 *     TDX_INSERT $B0F0: io_Data = image (io_Length = 901120 bytes, copied), io_Offset bit 0 =
 *       write protected, iotd_Count = source (FD_SRC_*), iotd_SecLabel = name (or 0);
 *     TDX_INFO $B0F1: io_Data = struct { flags, change counter, name[112] } (io_Length 120): flags
 *       bit 0 disk, 1 write protected, 3 modified, 8-11 source, 16-23 SCSI ID, 31 drive present;
 *     TDX_PROTECT $B0F2: io_Length = write protection, a disk change for the filesystem;
 *     TDX_SAVED $B0F3: the image was written to its file (modified flag cleared).
 * Disk changes (insert, eject, protection) count the change counter and Cause() the TD_REMOVE
 * interrupt and every TD_ADDCHANGEINT interrupt at once (changed.asm SendSoftInt). */
#include "fd.h"

#define TDX_INSERT  0xB0F0
#define TDX_INFO    0xB0F1
#define TDX_PROTECT 0xB0F2
#define TDX_SAVED   0xB0F3
#define TDERR_WriteProt   28
#define TDERR_DiskChanged 29
#define TDERR_BadUnitNum  32
#define TDERR_BadDriveType 33
#define TDERR_DriveInUse  34
#define IOERR_BADLENGTH  (-4)
#define MEMF_PUBLIC 1
#define MEMF_CHIP   2
#define MEMF_FAST   4
#define MEMF_CLEAR  0x10000

struct tdunit {                   /* struct TDU_PublicUnit (devices/trackdisk.h), then private */
	u8  port[34]; u8 uflags, upad; u16 opencnt;          /* struct Unit */
	u16 comp01, comp10, comp11;
	u32 stepdelay, settledelay;
	u8  retrycnt, pubflags; u16 currtrk;
	u32 calibratedelay, counter, postwritedelay, sidedelay;
	u8  chglist[14];              /* struct List of TD_ADDCHANGEINT requests */
	u32 removeint;                /* TD_REMOVE interrupt */
	u8  num, alloc;
};
struct tdbase {
	u8  lib[34];
	u8  sem[46];                  /* struct SignalSemaphore: image buffers, inserts and ejects */
	u16 pad;
	u32 diskres;
	struct tdunit u[FD_UNITS];
};
static struct tdbase *tdb;
static u8 cold;                   /* this start found no FDINFO: SCSI images go into the drives */
static u8 scsi_pending;           /* units to reload from their SCSI source (bit n) */

#define L32(a) (*(volatile u32 *)(a))
#define W16(a) (*(volatile u16 *)(a))
#define B8(a)  (*(volatile u8 *)(a))
#define IO_DEVICE(io)  L32((u32)(io) + 20)
#define IO_UNIT(io)    L32((u32)(io) + 24)
#define IO_COMMAND(io) W16((u32)(io) + 28)
#define IO_FLAGS(io)   B8((u32)(io) + 30)
#define IO_ERROR(io)   (*(volatile s8 *)((u32)(io) + 31))
#define IO_ACTUAL(io)  L32((u32)(io) + 32)
#define IO_LENGTH(io)  L32((u32)(io) + 36)
#define IO_DATA(io)    L32((u32)(io) + 40)
#define IO_OFFSET(io)  L32((u32)(io) + 44)
#define IOTD_COUNT(io) L32((u32)(io) + 48)
#define IOTD_LABEL(io) L32((u32)(io) + 52)

static u32 call6(u32 base, s32 lvo, u32 d0, u32 d1, u32 a0, u32 a1)
{
	u32 r[6] = { d0, d1, a0, a1, 0, 0 };
	return lvo_call(base, lvo, r);
}
static void forbid(void) { ex(-132, 0, 0, 0, 0); }
static void permit(void) { ex(-138, 0, 0, 0, 0); }
static void obtain(void) { ex(-564, 0, 0, (u32)tdb->sem, 0); }
static void release(void) { ex(-570, 0, 0, (u32)tdb->sem, 0); }
static void copy(void *d, const void *s, u32 n)
{
	u32 *dl = d; const u32 *sl = s; u8 *db; const u8 *sb;
	/* the empty asm keeps each load apart from its store: GCC fuses the plain loop into
	 * "move.l (a0)+,(0,a0,d1.l)", whose destination the 68k computes from the incremented a0
	 * (vecs.c out_line) */
	if (!(((u32)d | (u32)s) & 3)) { for (; n >= 4; n -= 4) { u32 v = *sl++; __asm__("" : "+d"(v)); *dl++ = v; } }
	db = (u8 *)dl; sb = (const u8 *)sl;
	while (n--) *db++ = *sb++;
}

/* ---------------- change notification ---------------- */
void fd_notify(int u)
{
	struct tdunit *t;
	u32 n;
	if (!tdb) return;
	t = &tdb->u[u];
	t->counter = fd[u].counter;
	forbid();
	if (t->removeint) ex(-180, 0, 0, 0, t->removeint);                       /* Cause */
	for (n = L32((u32)t->chglist); n && L32(n); n = L32(n))                  /* lh_Head .. ln_Succ */
		if (IO_DATA(n)) ex(-180, 0, 0, 0, IO_DATA(n));
	permit();
}

/* ---------------- images ---------------- */
static u8 *alloc_image(int *kept)
{
	u8 *b;
	u32 n;
	*kept = 0;
	if (fd_spare) { b = fd_spare; *kept = fd_spare_kept; fd_spare = 0; fd_spare_kept = 0; return b; }
	/* from a memory header of the Mac's fast RAM first (vecs.c add_fast_ram), where an image can
	 * stay across a ColdReboot: exec's own $C00000 memory has the same attributes and may come
	 * first in the list. Allocate (LVO -186) on that MemHeader; FreeMem returns it as usual. */
	forbid();
	for (b = 0, n = L32(SYSBASE + 322); !b && n && L32(n); n = L32(n))   /* MemList */
		if (fd_keepable(L32(n + 20))) b = (u8 *)ex(-186, FD_ADF_SIZE, 0, n, 0);   /* Allocate(mh, size) */
	permit();
	if (b) return b;
	b = (u8 *)ex(-198, FD_ADF_SIZE, MEMF_PUBLIC | MEMF_FAST, 0, 0);          /* AllocMem */
	if (!b) b = (u8 *)ex(-198, FD_ADF_SIZE, MEMF_PUBLIC, 0, 0);
	return b;
}
/* a kept buffer is not exec memory: it is never freed, it waits as fd_spare for the next image */
static void free_image(u8 *b, int kept)
{
	if (!b) return;
	if (kept) { if (!fd_spare) { fd_spare = b; fd_spare_kept = 1; } return; }
	ex(-210, FD_ADF_SIZE, 0, 0, (u32)b);                                     /* FreeMem */
}

static void eject_locked(int u)
{
	int kept;
	u8 *b;
	if (!fd[u].inserted) return;
	fdf_writeback(u);                                    /* a disk from a Floppies drawer: back into its file */
	b = fd_eject(u, &kept);
	free_image(b, kept);
	fd_notify(u);
	puts_("[fd] DF"); dec_((u32)u); puts_(": ejected\n");
}

/* insert a copy of img (FD_ADF_SIZE bytes); 0 = done */
static int insert_locked(int u, const u8 *img, int wp, int src, int srcid, const char *name)
{
	int kept;
	u8 *b;
	eject_locked(u);
	b = alloc_image(&kept);
	if (!b) { puts_("[fd] DF"); dec_((u32)u); puts_(": no memory for the image\n"); return 31; }   /* TDERR_NoMem */
	if (img) copy(b, img, FD_ADF_SIZE);
	fd_insert(u, b, wp, src, srcid, name, kept);
	fd_notify(u);
	puts_("[fd] DF"); dec_((u32)u); puts_(": inserted "); puts_(fd[u].name); puts_(" at $"); hex((u32)b, 8); puts_(wp ? " (write protected)\n" : "\n");
	return 0;
}

/* ---------------- device entry points (fd_tag.S) ---------------- */
void td_open(u32 base, u32 io, u32 unit, u32 flags)
{
	struct tdunit *t;
	(void)flags;
	IO_ERROR(io) = 0;
	if (unit >= FD_UNITS) { IO_ERROR(io) = TDERR_BadUnitNum; IO_DEVICE(io) = 0; return; }
	t = &tdb->u[unit];
	if (!t->alloc) {
		u32 id = tdb->diskres ? call6(tdb->diskres, -30, unit, 0, 0, 0) : 0xFFFFFFFF;   /* GetUnitID */
		if (!fd[unit].present || id != 0) { IO_ERROR(io) = TDERR_BadDriveType; IO_DEVICE(io) = 0; return; }
		if (!call6(tdb->diskres, -6, unit, 0, 0, 0)) { IO_ERROR(io) = TDERR_DriveInUse; IO_DEVICE(io) = 0; return; }   /* AllocUnit */
		t->alloc = 1;
	}
	IO_UNIT(io) = (u32)t;
	IO_DEVICE(io) = base;
	t->opencnt++;
	W16(base + 32) = (u16)(W16(base + 32) + 1);       /* lib_OpenCnt */
	B8(base + 14) &= (u8)~8;                           /* LIBF_DELEXP */
}

void td_close(u32 base, u32 io)
{
	struct tdunit *t = (struct tdunit *)IO_UNIT(io);
	if (t) t->opencnt--;
	IO_UNIT(io) = (u32)-1; IO_DEVICE(io) = (u32)-1;
	W16(base + 32) = (u16)(W16(base + 32) - 1);
}

void td_abort(u32 base, u32 io)
{
	struct tdunit *t = (struct tdunit *)IO_UNIT(io);
	u32 n;
	(void)base;
	if (!t) return;
	forbid();
	for (n = L32((u32)t->chglist); n && L32(n); n = L32(n))
		if (n == io) {
			ex(-252, 0, 0, 0, io);                     /* Remove */
			IO_ERROR(io) = IOERR_ABORTED;
			dev_reply((void *)io);
			break;
		}
	permit();
}

static const u16 nsd_cmds[] = { 2, 3, 4, 5, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27,
	0x8002, 0x8003, 0x8004, 0x8005, 0x8009, 0x800A, 0x800B, 0x8010, 0x8011,
	0x4000, 0xC000, 0xC001, 0xC002, 0xC003, 0 };

/* sector transfer: 0 or an io_Error value */
static int rw(struct tdunit *t, u32 io, int cmd, int ext)
{
	struct fdrive *f = &fd[t->num];
	u32 off = IO_OFFSET(io), len = IO_LENGTH(io), i;
	int write = cmd != 2;
	if ((off | len) & 511 || off > FD_ADF_SIZE || len > FD_ADF_SIZE - off) return IOERR_BADLENGTH;
	if (cmd == 11 && ((off | len) % FD_TRACK_SIZE)) return IOERR_BADLENGTH;
	obtain();
	if (!f->inserted || !f->adf) { release(); return TDERR_DiskChanged; }
	if (write && f->wprot) { release(); return TDERR_WriteProt; }
	if (write) {
		copy(f->adf + off, (const void *)IO_DATA(io), len);
		for (i = off / FD_TRACK_SIZE; len && i <= (off + len - 1) / FD_TRACK_SIZE; i++) fd_invalidate(t->num, (int)i);
		if (!f->modified) { f->modified = 1; fd_handoff_write(t->num); }
	} else {
		copy((void *)IO_DATA(io), f->adf + off, len);
		if (ext && IOTD_LABEL(io)) for (i = 0; i < len / 512 * 16; i++) B8(IOTD_LABEL(io) + i) = 0;
	}
	if (len) fd_set_track(t->num, (int)((off + len - 1) / FD_TRACK_SIZE));
	f->motor = 1;
	release();
	IO_ACTUAL(io) = len;
	return 0;
}

void td_begin(u32 base, u32 io)
{
	struct tdunit *t = (struct tdunit *)IO_UNIT(io);
	struct fdrive *f = &fd[t->num];
	u16 cmd = IO_COMMAND(io);
	int err = 0, ext = 0;
	(void)base;
	B8(io + 8) = 5;                                    /* NT_MESSAGE */
	IO_ERROR(io) = 0;
	if (cmd >= 0xC000 && cmd <= 0xC003) cmd = (u16)(cmd - 0xC000 + 24);   /* NSCMD_TD_READ64 .. FORMAT64 */
	else if (cmd & 0x8000 && cmd < 0xB0F0) {
		ext = 1;
		cmd &= 0x7FFF;
		if (f->counter > IOTD_COUNT(io)) { err = TDERR_DiskChanged; goto done; }
	}
	switch (cmd) {
	case 1: case 4: case 5: case 6: case 7: case 8: break;   /* RESET UPDATE CLEAR STOP START FLUSH */
	case 24: case 25: case 26: case 27:                      /* TD_*64: io_Actual = high offset */
		if (IO_ACTUAL(io)) { err = IOERR_BADLENGTH; break; }
		cmd = cmd == 24 ? 2 : cmd == 25 ? 3 : cmd == 26 ? 10 : 11;
		/* fall through */
	case 2: case 3: case 11:
		if (cmd == 10) goto seek;
		err = rw(t, io, cmd, ext);
		break;
	case 9:                                                  /* TD_MOTOR */
		IO_ACTUAL(io) = f->motor;
		f->motor = IO_LENGTH(io) != 0;
		break;
	case 10:                                                 /* TD_SEEK */
	seek:
		if (IO_OFFSET(io) >= FD_ADF_SIZE) { err = IOERR_BADLENGTH; break; }
		fd_set_track(t->num, (int)(IO_OFFSET(io) / FD_TRACK_SIZE));
		break;
	case 12: t->removeint = IO_DATA(io); break;              /* TD_REMOVE */
	case 13: IO_ACTUAL(io) = f->counter; break;              /* TD_CHANGENUM */
	case 14: IO_ACTUAL(io) = f->inserted ? 0 : 0xFF; break;  /* TD_CHANGESTATE */
	case 15:                                                 /* TD_PROTSTATUS */
		if (!f->inserted) err = TDERR_DiskChanged;
		else IO_ACTUAL(io) = f->wprot ? 0xFF : 0;
		break;
	case 16: case 17: {                                      /* TD_RAWREAD, TD_RAWWRITE */
		u32 trk = IO_OFFSET(io), len = IO_LENGTH(io);
		if (trk >= FD_TRACKS || len > 32768 || (len & 1)) { err = IOERR_BADLENGTH; break; }
		obtain();
		if (!f->inserted) err = TDERR_DiskChanged;
		else if (cmd == 17 && f->wprot) err = TDERR_WriteProt;
		else if (cmd == 16) fd_raw_read(t->num, (int)trk, (u16 *)IO_DATA(io), len / 2, IO_FLAGS(io));
		else { fd_raw_write(t->num, (int)trk, (const u16 *)IO_DATA(io), len / 2, IO_FLAGS(io)); if (f->modified) fd_handoff_write(t->num); }
		f->motor = 1;
		release();
		if (!err) IO_ACTUAL(io) = len;
		break;
	}
	case 18: IO_ACTUAL(io) = 1; break;                       /* TD_GETDRIVETYPE: DRIVE3_5 */
	case 19: IO_ACTUAL(io) = FD_TRACKS; break;               /* TD_GETNUMTRACKS */
	case 20:                                                 /* TD_ADDCHANGEINT: kept until TD_REMCHANGEINT */
		IO_FLAGS(io) &= (u8)~IOF_QUICK;
		forbid();
		ex(-246, 0, 0, (u32)t->chglist, io);              /* AddTail */
		permit();
		return;
	case 21:                                                 /* TD_REMCHANGEINT */
		forbid();
		ex(-252, 0, 0, 0, io);                             /* Remove */
		permit();
		break;
	case 22: {                                               /* TD_GETGEOMETRY: struct DriveGeometry */
		u32 g = IO_DATA(io);
		if (IO_LENGTH(io) < 32) { err = IOERR_BADLENGTH; break; }
		L32(g + 0) = 512; L32(g + 4) = FD_TRACKS * FD_SECS; L32(g + 8) = FD_CYLS; L32(g + 12) = 2 * FD_SECS;
		L32(g + 16) = 2; L32(g + 20) = FD_SECS; L32(g + 24) = MEMF_PUBLIC;
		B8(g + 28) = 0; B8(g + 29) = 1; W16(g + 30) = 0;  /* DG_DIRECT_ACCESS, DGF_REMOVABLE */
		IO_ACTUAL(io) = 32;
		break;
	}
	case 23:                                                 /* TD_EJECT */
		obtain(); eject_locked(t->num); release();
		break;
	case 0x4000: {                                           /* NSCMD_DEVICEQUERY (NSD 1.0) */
		u32 q = IO_DATA(io);
		if (IO_LENGTH(io) < 16) { err = IOERR_BADLENGTH; break; }
		L32(q + 0) = 0; L32(q + 4) = 16; W16(q + 8) = 5; W16(q + 10) = 0;   /* NSDEVTYPE_TRACKDISK */
		L32(q + 12) = (u32)nsd_cmds;
		IO_ACTUAL(io) = 16;
		break;
	}
	case TDX_INSERT: {
		u32 c = IOTD_COUNT(io);
		if (IO_LENGTH(io) != FD_ADF_SIZE || !IO_DATA(io)) { err = IOERR_BADLENGTH; break; }
		obtain();
		err = insert_locked(t->num, (const u8 *)IO_DATA(io), (int)(IO_OFFSET(io) & 1), (int)(c & 15), (int)((c >> 8) & 0xFF),
		                    (const char *)IOTD_LABEL(io));
		release();
		break;
	}
	case TDX_INFO: {
		u32 d = IO_DATA(io), i;
		if (IO_LENGTH(io) < 8 + FD_NAME_LEN) { err = IOERR_BADLENGTH; break; }
		obtain();
		L32(d) = (f->present ? 0x80000000u : 0) | (f->inserted ? 1 : 0) | (f->wprot ? 2 : 0) | (f->modified ? 8 : 0) |
		         ((u32)f->src << 8) | ((u32)f->srcid << 16);
		L32(d + 4) = f->counter;
		for (i = 0; i < FD_NAME_LEN; i++) B8(d + 8 + i) = (u8)f->name[i];
		release();
		IO_ACTUAL(io) = 8 + FD_NAME_LEN;
		break;
	}
	case TDX_PROTECT:
		obtain();
		if (!f->inserted) err = TDERR_DiskChanged;
		else if ((IO_LENGTH(io) != 0) != f->wprot) {
			f->wprot = IO_LENGTH(io) != 0;
			f->counter += 2;                               /* out and in again, as a real disk would go */
			fd_handoff_write(t->num);
			fd_notify(t->num);
		}
		release();
		break;
	case TDX_SAVED:
		obtain(); f->modified = 0; fd_handoff_write(t->num); release();
		break;
	default:
		err = IOERR_NOCMD;
	}
done:
#ifdef FD_TRACE
	puts_("[fd] cmd "); hex(IO_COMMAND(io), 4); puts_(" unit "); dec_(t->num); puts_(" off "); hex(IO_OFFSET(io), 8);
	puts_(" len "); hex(IO_LENGTH(io), 8); puts_(" err "); dec_((u32)err & 0xFF); puts_("\n");
#endif
	t->currtrk = (u16)(f->cyl * 2 + f->side);
	t->counter = f->counter;
	IO_ERROR(io) = (s8)err;
	dev_finish((struct ioreq *)io);
}

/* ---------------- SCSI images ----------------
 * A SCSI disk of exactly 1760 blocks of 512 bytes is an ADF image (on a BlueSCSI: an image file of
 * 901120 bytes). macscsi.device leaves such disks unmounted (scsi.c); here they are read whole
 * through macscsi.device (TD_GETGEOMETRY, CMD_READ). */
static const char scsiname[] = "macscsi.device";

int scsi_open(struct scsireq *r, int id)
{
	u32 p = (u32)r->port, io = (u32)r->io, i;
	s32 sig = (s32)ex(-330, (u32)-1, 0, 0, 0);          /* AllocSignal */
	for (i = 0; i < sizeof *r; i++) ((u8 *)r)[i] = 0;
	if (sig < 0) return -1;
	B8(p + 8) = 4; B8(p + 15) = (u8)sig; L32(p + 16) = ex(-294, 0, 0, 0, 0);   /* NT_MSGPORT, SigBit, FindTask(0) */
	L32(p + 20) = p + 24; L32(p + 28) = p + 20; B8(p + 32) = 5;           /* mp_MsgList NewList */
	B8(io + 8) = 5; L32(io + 14) = p; W16(io + 18) = 48;                 /* NT_MESSAGE, mn_ReplyPort, mn_Length */
	if (ex(-444, (u32)id, 0, (u32)scsiname, io)) { ex(-336, (u32)sig, 0, 0, 0); return -1; }   /* OpenDevice */
	return 0;
}
void scsi_close(struct scsireq *r)
{
	ex(-450, 0, 0, 0, (u32)r->io);                       /* CloseDevice */
	ex(-336, B8((u32)r->port + 15), 0, 0, 0);            /* FreeSignal */
}
int scsi_doio(struct scsireq *r, u16 cmd, u32 data, u32 len, u32 off)
{
	u32 io = (u32)r->io;
	IO_COMMAND(io) = cmd; IO_FLAGS(io) = 0; IO_DATA(io) = data; IO_LENGTH(io) = len; IO_OFFSET(io) = off;
	return (int)(s8)ex(-456, 0, 0, 0, io);               /* DoIO */
}
static int scsi_is_adf(struct scsireq *r)
{
	u32 g = (u32)r->geo;
	return !scsi_doio(r, 22, g, 32, 0) && L32(g) == 512 && L32(g + 4) == FD_TRACKS * FD_SECS && B8(g + 28) == 0;
}

/* SCSI IDs (0-6) with an ADF image, as a bit mask */
u32 fd_scsi_images(void)
{
	struct scsireq r;
	u32 m = 0;
	int id;
	for (id = 0; id < 7; id++) {
		if (scsi_open(&r, id)) continue;
		if (scsi_is_adf(&r)) m |= 1u << id;
		scsi_close(&r);
	}
	return m;
}

/* volume name of an AmigaDOS image (root block 880: BCPL name at +432, ST_ROOT), else "SCSI ID n" */
static void image_name(const u8 *img, int id, char *out)
{
	const u8 *rb = img + 880 * 512;
	int i, n = rb[432];
	if (img[0] == 'D' && img[1] == 'O' && img[2] == 'S' && rb[3] == 2 && rb[511] == 1 && n > 0 && n < 31) {
		for (i = 0; i < n; i++) out[i] = (char)rb[433 + i];
		out[n] = 0;
		return;
	}
	for (i = 0; "SCSI ID "[i]; i++) out[i] = "SCSI ID "[i];
	out[i++] = (char)('0' + id); out[i] = 0;
}

/* a new disk for unit u: the old one out (written back to its file by fdf_writeback when it came
 * from one), an image buffer filled by fill(buf, arg), name from name(buf, arg, out); 0 = done */
int fd_insert_from(int u, int (*fill)(u8 *buf, void *arg), void (*name)(const u8 *buf, void *arg, char *out),
                   void *arg, int wp, int src, int srcid)
{
	char nm[FD_NAME_LEN];
	int kept;
	u8 *b;
	if (!tdb || !fd[u].present) return -1;
	obtain();
	eject_locked(u);
	b = alloc_image(&kept);
	if (!b || fill(b, arg)) { free_image(b, kept); release(); return -1; }
	name(b, arg, nm);
	fd_insert(u, b, wp, src, srcid, nm, kept);
	fd_notify(u);
	release();
	puts_("[fd] DF"); dec_((u32)u); puts_(": "); puts_(nm); puts_(" at $"); hex((u32)b, 8); puts_("\n");
	return 0;
}

static int scsi_fill(u8 *b, void *arg)
{
	struct scsireq *r = arg;
	return scsi_doio(r, 2, (u32)b, FD_ADF_SIZE, 0);
}
static void scsi_name_id(const u8 *b, void *arg, char *out) { image_name(b, ((struct scsireq *)arg)->id, out); }

/* read the image of SCSI ID id into unit u; 0 = done */
int fd_load_scsi(int u, int id, int wp)
{
	struct scsireq r;
	int e;
	if (!tdb || !fd[u].present) return -1;
	if (scsi_open(&r, id)) return -1;
	if (!scsi_is_adf(&r)) { scsi_close(&r); return -1; }
	r.id = id;
	e = fd_insert_from(u, scsi_fill, scsi_name_id, &r, wp, FD_SRC_SCSI, id);
	scsi_close(&r);
	if (e) { puts_("[fd] SCSI ID "); dec_((u32)id); puts_(": image not read\n"); }
	return e;
}

/* Early Startup Control (cart/bootmenu/, the Floppy page): the disk of unit u; flags bit 0 drive
 * present, bit 1 disk inserted, bit 2 write protected, name: up to len - 1 characters */
int fd_menu_info(int u, char *name, int len)
{
	int i;
	struct fdrive *f = &fd[u];
	for (i = 0; i < len - 1 && f->inserted && f->name[i]; i++) name[i] = f->name[i];
	name[i] = 0;
	return (f->present ? 1 : 0) | (f->inserted ? 2 : 0) | (f->wprot ? 4 : 0);
}

void fd_menu_eject(int u) { if (tdb) { obtain(); eject_locked(u); release(); } }
void fd_menu_protect(int u, int wp)
{
	if (!tdb || !fd[u].inserted || fd[u].wprot == (wp != 0)) return;
	obtain();
	fd[u].wprot = wp != 0; fd[u].counter += 2;
	fd_handoff_write(u);
	fd_notify(u);
	release();
}

/* ---------------- resident init ---------------- */
extern const u32 td_vectors[];
extern const char td_name[], td_id[];

void td_init(void)
{
	u32 base;
	int u, n = 0;
	base = dev_add(td_vectors, td_name, td_id, sizeof(struct tdbase));
	if (!base) return;
	tdb = (struct tdbase *)base;
	W16(base + 22) = 2;                                 /* lib_Revision: 40.2, above Kickstart's 40.1 */
	ex(-558, 0, 0, (u32)tdb->sem, 0);                   /* InitSemaphore */
	tdb->diskres = ex(-498, 0, 0, 0, (u32)"disk.resource");   /* OpenResource */
	for (u = 0; u < FD_UNITS; u++) {
		struct tdunit *t = &tdb->u[u];
		t->num = (u8)u;
		t->comp01 = 80; t->comp10 = 0xFFFF; t->comp11 = 0xFFFF;     /* driver.asm drive3_5StructInit */
		t->stepdelay = 3000; t->settledelay = 15000; t->retrycnt = 10; t->currtrk = 0;
		t->calibratedelay = 4000; t->postwritedelay = 3000; t->sidedelay = 1500;
		L32((u32)t->chglist) = (u32)t->chglist + 4; L32((u32)t->chglist + 4) = 0; L32((u32)t->chglist + 8) = (u32)t->chglist;
		B8((u32)t->chglist + 12) = 5;                     /* NT_MESSAGE */
		B8((u32)t->port + 8) = 4;                         /* NT_MSGPORT, PA_IGNORE */
		L32((u32)t->port + 20) = (u32)t->port + 24; L32((u32)t->port + 28) = (u32)t->port + 20;
		if (!fd[u].present) continue;
		n++;
		fd[u].mfm = (u16 *)ex(-198, FD_TRACK_WORDS * 2, MEMF_PUBLIC, 0, 0);
	}
	cold = !fd_handoff_valid();
	for (u = 0; u < FD_UNITS && !cold; u++) {
		u32 fl = fd_handoff_flags(u);
		char name[FD_NAME_LEN];
		int i;
		if (!(fl & 1) || !fd[u].present) { if (fl & 4) { fd_spare = fd_handoff_buf(u); fd_spare_kept = 1; } fd_handoff_write(u); continue; }
		for (i = 0; i < FD_NAME_LEN - 1 && fd_handoff_name(u)[i]; i++) name[i] = fd_handoff_name(u)[i];
		name[i] = 0;
		if (fl & 4) {
			u32 pl[3] = { fd_handoff_place(u)[0], fd_handoff_place(u)[1], fd_handoff_place(u)[2] };
			fd_insert(u, fd_handoff_buf(u), (fl >> 1) & 1, (int)((fl >> 8) & 15), (int)((fl >> 16) & 0xFF), name, 1);
			fd_set_place(u, pl);
			if (fl & 8) { fd[u].modified = 1; fd_handoff_write(u); }
			puts_("[fd] DF"); dec_((u32)u); puts_(": kept image "); puts_(name); puts_("\n");
		} else if (((fl >> 8) & 15) == FD_SRC_SCSI) {
			scsi_pending |= (u8)(1u << u);
		} else {
			fd_handoff_write(u);                           /* read from a file into memory that was not kept */
			puts_("[fd] DF"); dec_((u32)u); puts_(": image "); puts_(name); puts_(" not kept (its memory was not in fast RAM of the Mac)\n");
		}
	}
	puts_("[fd] trackdisk.device: "); dec_((u32)n); puts_(n == 1 ? " drive" : " drives"); puts_(cold ? ", cold start\n" : "\n");
}

/* RomTag after macscsi.device (10) and before strap's floppy mounting (romboot, -40): images of
 * SCSI disks go into the drives. At a cold start (no FDINFO) every ADF image disk, in SCSI ID order,
 * into the drives from DF0:; after a ColdReboot the disks the drives held come back from their
 * SCSI source when their buffer was not kept. */
void tdl_init(void)
{
	int u, id;
	u32 m;
	if (!tdb) return;
	for (u = 0; u < FD_UNITS; u++) if (fd[u].inserted && fd[u].modified) fdf_writeback(u);   /* DOS does not run yet */
	if (cold) {
		m = fd_scsi_images();
		for (u = 0, id = 0; u < FD_UNITS && id < 7; id++) {
			if (!((m >> id) & 1)) continue;
			while (u < FD_UNITS && (!fd[u].present || fd[u].inserted)) u++;
			if (u < FD_UNITS) fd_load_scsi(u++, id, 0);
		}
		return;
	}
	for (u = 0; u < FD_UNITS; u++)
		if ((scsi_pending >> u) & 1) {
			u32 fl = fd_handoff_flags(u);
			if (fd_load_scsi(u, (int)((fl >> 16) & 0xFF), (fl >> 1) & 1)) fd_handoff_write(u);
		}
}
