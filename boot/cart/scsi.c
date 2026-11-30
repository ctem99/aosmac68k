/* aos31mac68k: macscsi.device - Amiga exec device for the Macintosh Quadra 53C96 (ESP) SCSI bus.
 *
 * Hardware (polled, no interrupts, no pseudo-DMA yet):
 *  - Linux drivers/scsi/mac_esp.c: Quadra ESP registers at $50F10000, one register every 16 bytes,
 *    chip clock 16.5 MHz; PIO through the 16-byte FIFO as esp_scsi.c esp_send_pio_cmd():
 *    data in = one byte per Transfer Information command, data out = up to 16 FIFO bytes per TI.
 *  - Register and command values: Linux drivers/scsi/esp_scsi.h. Clock conversion factor
 *    ccf = (MHz + 4) / 5 = 4; selection timeout register = 250 ms * 16.5 MHz / (8192 * 4) = 126.
 *  - qemu hw/scsi/esp.c (non-DMA): one data-in byte per TI; the last byte may still be in the FIFO
 *    when the status phase starts, so the FIFO is drained after every interrupt in data-in.
 * Selection is "select without ATN" (no IDENTIFY), so targets never disconnect mid-command.
 *
 * Exec side: units 0-6 = SCSI IDs; CMD_READ/CMD_WRITE (+TD_READ64/TD_WRITE64 below 4 GB),
 * TD_GETGEOMETRY, HD_SCSICMD, and the usual no-op trackdisk commands. Commands run synchronously
 * in the device task under a SignalSemaphore.
 * HD_SCSICMD (devices/scsidisk.h, struct SCSICmd) is complete enough for SCSI-direct drivers such as
 * a DaynaPORT SANA-II driver: data direction from scsi_Flags (SCSIF_READ), variable-length transfers
 * (scsi_Actual = what the target sent or took), one attempt only (no retry: a network WRITE must not
 * be sent twice), SCSIF_AUTOSENSE (REQUEST SENSE into scsi_SenseData, scsi_SenseActual), errors
 * HFERR_SelTimeout (no target), HFERR_Phase (bus timeout / phase error), HFERR_BadStatus. Non-disk
 * devices (e.g. a DaynaPORT, type 3 processor) are probed with INQUIRY + TEST UNIT READY only and are
 * never mounted.
 *
 * Boot: a disk whose block 0 starts with "DOS" (a plain partition image, e.g. a WinUAE HDF) is
 * mounted whole as DHn with MakeDosNode and AddBootNode, the way Kickstart's own scsi.device does
 * for built-in controllers (scsidisk/init.asm, mountstuff.asm): a fake ConfigDev with
 * ERTF_DIAGVALID and a DiagArea (DAC_CONFIGTIME) whose BootPoint calls dos.library's init. */
#include "vecs.h"

#define ESP ((volatile u8 *)0x50F10000)
#define ER(r)    (ESP[(r) * 16])
#define EW(r, v) (ESP[(r) * 16] = (u8)(v))
enum { TCLOW = 0, TCMED = 1, FIFO = 2, CMD = 3, STATUS = 4, BUSID = 4, INTR = 5, TIMEO = 5,
       SSTEP = 6, STP = 6, FFLAGS = 7, SOFF = 7, CFG1 = 8, CFACT = 9, CFG2 = 11, CFG3 = 12 };
enum { C_NOP = 0x00, C_FLUSH = 0x01, C_RESET = 0x02, C_TI = 0x10, C_ICCS = 0x11, C_MOK = 0x12,
       C_SEL = 0x41 };
#define I_FDONE 0x08
#define I_BSERV 0x10
#define I_DC    0x20
#define PH_DO 0
#define PH_DI 1
#define PH_CMD 2
#define PH_ST 3
#define PH_MO 6
#define PH_MI 7

/* exec / expansion calls (cart.S lvo_call: regs[] = d0, d1, a0, a1, a2, a3) */
extern u32 lvo_call(u32 base, s32 lvo, u32 *regs);
#define SYSBASE (*(volatile u32 *)4)
static u32 call6(u32 base, s32 lvo, u32 d0, u32 d1, u32 a0, u32 a1, u32 a2, u32 a3)
{
	u32 r[6];
	r[0] = d0; r[1] = d1; r[2] = a0; r[3] = a1; r[4] = a2; r[5] = a3;
	return lvo_call(base, lvo, r);
}
static u32 call(u32 base, s32 lvo, u32 d0, u32 d1, u32 a0, u32 a1, u32 a2)
{
	return call6(base, lvo, d0, d1, a0, a1, a2, 0);
}
#define AllocMem(sz, req)  call(SYSBASE, -198, (sz), (req), 0, 0, 0)
#define ReplyMsg(m)        call(SYSBASE, -378, 0, 0, 0, (u32)(m), 0)
#define ObtainSem(s)       call(SYSBASE, -564, 0, 0, (u32)(s), 0, 0)
#define ReleaseSem(s)      call(SYSBASE, -570, 0, 0, (u32)(s), 0, 0)
#define PutMsg(p, m)       call(SYSBASE, -366, 0, 0, (u32)(p), (u32)(m), 0)
#define GetMsg(p)          call(SYSBASE, -372, 0, 0, (u32)(p), 0, 0)
#define Wait(s)            call(SYSBASE, -318, (s), 0, 0, 0, 0)
#define MEMF_PUBLIC 1
#define MEMF_CLEAR 0x10000

#define B8(a)  (*(volatile u8 *)(a))
#define W16(a) (*(volatile u16 *)(a))
#define L32(a) (*(volatile u32 *)(a))

/* ---------------- 53C96 ---------------- */
static u32 esp_ok;

static int esp_wait(u8 *st, u8 *ir)
{
	u32 n = 4000000;
	while (n--) {
		u8 s = ER(STATUS);
		if (s & 0x80) { *st = s; (void)ER(SSTEP); *ir = ER(INTR); return 0; }
	}
	return -1;
}

static void esp_init(void)
{
	u8 st, ir;
	EW(CMD, C_RESET);
	EW(CMD, C_NOP);
	EW(CFG1, 0x07);            /* our ID 7, no parity */
	EW(CFACT, 4);
	EW(STP, 0); EW(SOFF, 0);   /* asynchronous */
	EW(TIMEO, 126);
	EW(CFG2, 0); EW(CFG3, 0);
	EW(TCLOW, 0); EW(TCMED, 0);
	EW(CMD, C_FLUSH);
	if (ER(STATUS) & 0x80) esp_wait(&st, &ir);   /* drop anything pending */
	esp_ok = 1;
}

#define E_NOTARGET  -1
#define E_TIMEOUT   -2
#define E_PHASE     -3

/* One command, polled. The data phase follows the target; dir limits what buf is used for:
 * DIR_ANY both ways (block I/O), DIR_IN data-out sends zeros, DIR_OUT data-in is discarded.
 * Returns 0 and the SCSI status byte, or E_*. *actual = bytes moved to/from buf. */
#define DIR_ANY 0
#define DIR_IN  1
#define DIR_OUT 2
static int esp_cmd_dir(int id, const u8 *cdb, int clen, u8 *buf, u32 len, u32 *actual, u8 *status, int dir)
{
	u8 st, ir;
	u32 done = 0;
	int i, guard = 0;
	*status = 0xff;
	EW(CMD, C_FLUSH);
	EW(BUSID, id & 7);
	EW(TIMEO, 126);
	EW(STP, 0); EW(SOFF, 0);
	for (i = 0; i < clen; i++) EW(FIFO, cdb[i]);
	EW(CMD, C_SEL);
	if (esp_wait(&st, &ir)) goto timeout;
	if (ir & I_DC) { *actual = 0; return E_NOTARGET; }
	for (;;) {
		u8 ph = st & 7;
		if (++guard > 2000000) goto timeout;
		if (ir & I_DC) break;                       /* target let go of the bus */
		if (ph == PH_DI) {
			u32 n;
			EW(CMD, C_TI);
			if (esp_wait(&st, &ir)) goto timeout;
			n = ER(FFLAGS) & 0x1f;
			while (n--) { u8 b = ER(FIFO); if (done < len && dir != DIR_OUT) buf[done] = b; done++; }
			continue;
		}
		if (ph == PH_DO) {
			u32 n = 0, left;
			EW(CMD, C_FLUSH);
			while (n < 16 && done + n < len) { EW(FIFO, dir == DIR_IN ? 0 : buf[done + n]); n++; }
			if (!n) EW(FIFO, 0);                    /* target wants more than we have: pad */
			EW(CMD, C_TI);
			if (esp_wait(&st, &ir)) goto timeout;
			left = ER(FFLAGS) & 0x1f;               /* bytes the target did not take */
			done += n > left ? n - left : 0;
			continue;
		}
		if (ph == PH_ST) {
			u32 n;
			n = ER(FFLAGS) & 0x1f;                  /* leftover data-in byte (qemu) */
			while (n--) { u8 b = ER(FIFO); if (done < len && dir != DIR_OUT) buf[done] = b; done++; }
			EW(CMD, C_ICCS);
			if (esp_wait(&st, &ir)) goto timeout;
			n = ER(FFLAGS) & 0x1f;
			if (n >= 1) *status = ER(FIFO);
			if (n >= 2) (void)ER(FIFO);             /* message: COMMAND COMPLETE */
			EW(CMD, C_MOK);
			if (esp_wait(&st, &ir)) goto timeout;
			break;
		}
		if (ph == PH_MI) {
			EW(CMD, C_TI);
			if (esp_wait(&st, &ir)) goto timeout;
			(void)ER(FIFO);
			EW(CMD, C_MOK);
			if (esp_wait(&st, &ir)) goto timeout;
			continue;
		}
		if (ph == PH_MO) {
			EW(CMD, C_FLUSH);
			EW(FIFO, 0x08);                          /* NO OPERATION */
			EW(CMD, C_TI);
			if (esp_wait(&st, &ir)) goto timeout;
			continue;
		}
		goto phase;
	}
	*actual = done > len ? len : done;
	return 0;
timeout:
	esp_init();
	*actual = done > len ? len : done;
	return E_TIMEOUT;
phase:
	esp_init();
	*actual = done > len ? len : done;
	return E_PHASE;
}

static int esp_cmd(int id, const u8 *cdb, int clen, u8 *buf, u32 len, u32 *actual, u8 *status)
{
	return esp_cmd_dir(id, cdb, clen, buf, len, actual, status, DIR_ANY);
}

/* ---------------- units ---------------- */
struct unit {
	u8 msgport[34];            /* struct Unit: MsgPort, then flags/pad/opencnt */
	u8 flags, pad;
	u16 opencnt;
	u8 present, type;
	u32 blocks, bsize;
	char vendor[29];
};

struct dev {
	u8 lib[34];                /* struct Library */
	u8 sem[46];                /* struct SignalSemaphore */
	struct unit u[7];
	u8 port[34];               /* struct MsgPort of the device task */
	u8 task[92];               /* struct Task (exec/tasks.i) */
};
#define TASK_SIGBIT 16
#define TASK_STACK 8192
static struct dev *devb;
static const char devname[] = "macscsi.device";
static const char devid[] = "macscsi.device 40.1 (30.11.2026) Quadra 53C96 polled\r\n";

/* CHECK CONDITION (status 2): fetch the sense data (clears UNIT ATTENTION after reset or media
 * change) and retry, up to 3 times. */
static int do_scsi(int id, const u8 *cdb, int clen, u8 *buf, u32 len, u32 *act, u8 *stat)
{
	int r, tries = 0;
	ObtainSem(devb->sem);
	for (;;) {
		r = esp_cmd(id, cdb, clen, buf, len, act, stat);
		if (r || *stat != 2 || ++tries > 3) break;
		{
			static const u8 rs[6] = { 0x03, 0, 0, 0, 18, 0 };
			u8 sense[18], st2;
			u32 a2;
			esp_cmd(id, rs, 6, sense, 18, &a2, &st2);
		}
	}
	ReleaseSem(devb->sem);
	return r;
}

static void probe(int id)
{
	struct unit *u = &devb->u[id];
	u8 cdb[10], buf[36], st;
	u32 act, i;
	for (i = 0; i < 10; i++) cdb[i] = 0;
	cdb[0] = 0x12; cdb[4] = 36;                       /* INQUIRY */
	if (do_scsi(id, cdb, 6, buf, 36, &act, &st) || st != 0 || act < 5) return;
	u->type = buf[0] & 0x1f;
	for (i = 0; i < 28 && i + 8 < act; i++) u->vendor[i] = (char)((buf[8 + i] >= 32 && buf[8 + i] < 127) ? buf[8 + i] : ' ');
	u->vendor[i] = 0;
	for (i = 0; i < 10; i++) cdb[i] = 0;
	if (u->type != 0 && u->type != 5 && u->type != 7) {
		/* not a block device (DaynaPORT = 3, processor): TEST UNIT READY only, which also takes
		 * a pending UNIT ATTENTION (do_scsi fetches the sense), so the first command of a
		 * SCSI-direct driver is not answered with CHECK CONDITION */
		(void)do_scsi(id, cdb, 6, buf, 0, &act, &st);
		u->present = 1;
		return;
	}
	cdb[0] = 0x25;                                     /* READ CAPACITY(10) */
	if (do_scsi(id, cdb, 10, buf, 8, &act, &st) == 0 && st == 0 && act == 8) {
		u->blocks = (((u32)buf[0] << 24) | ((u32)buf[1] << 16) | ((u32)buf[2] << 8) | buf[3]) + 1;
		u->bsize = ((u32)buf[4] << 24) | ((u32)buf[5] << 16) | ((u32)buf[6] << 8) | buf[7];
	}
	u->present = 1;
}

static int rw_blocks(int id, int write, u32 lba, u32 count, u8 *buf, u32 *act)
{
	u32 done = 0;
	while (done < count) {
		u32 n = count - done, a = 0;
		u8 cdb[10], st;
		int r;
		if (n > 128) n = 128;
		cdb[0] = write ? 0x2A : 0x28; cdb[1] = 0;
		cdb[2] = (u8)((lba + done) >> 24); cdb[3] = (u8)((lba + done) >> 16);
		cdb[4] = (u8)((lba + done) >> 8); cdb[5] = (u8)(lba + done);
		cdb[6] = 0; cdb[7] = (u8)(n >> 8); cdb[8] = (u8)n; cdb[9] = 0;
		r = do_scsi(id, cdb, 10, buf + done * 512, n * 512, &a, &st);
		*act += a;
		if (r || st != 0) return r ? (r == E_NOTARGET ? -1 /* IOERR_OPENFAIL */ : 45 /* HFERR_BadStatus */) : 45;
		done += n;
	}
	return 0;
}

/* ---------------- exec device entry points (called from cart.S stubs) ---------------- */
#define IO_UNIT(io)    L32((io) + 24)
#define IO_COMMAND(io) W16((io) + 28)
#define IO_FLAGS(io)   B8((io) + 30)
#define IO_ERROR(io)   B8((io) + 31)
#define IO_ACTUAL(io)  L32((io) + 32)
#define IO_LENGTH(io)  L32((io) + 36)
#define IO_DATA(io)    L32((io) + 40)
#define IO_OFFSET(io)  L32((io) + 44)

void dev_open_c(u32 base, u32 io, u32 unit, u32 flags)
{
	(void)flags;
#ifdef SCSI_TRACE
	puts_("[scsi] open unit "); hex(unit, 2); puts_("\n");
#endif
	if (unit > 6 || !devb->u[unit].present) { IO_ERROR(io) = (u8)-1; L32(io + 20) = 0; return; }
	IO_UNIT(io) = (u32)&devb->u[unit];
	L32(io + 20) = base;                             /* io_Device */
	IO_ERROR(io) = 0;
	devb->u[unit].opencnt++;
	W16(base + 32) = (u16)(W16(base + 32) + 1);      /* lib_OpenCnt */
	B8(base + 14) &= (u8)~8;                          /* clear LIBF_DELEXP */
}

u32 dev_close_c(u32 base, u32 io)
{
	struct unit *u = (struct unit *)IO_UNIT(io);
	if (u) u->opencnt--;
	IO_UNIT(io) = (u32)-1; L32(io + 20) = (u32)-1;
	W16(base + 32) = (u16)(W16(base + 32) - 1);
	return 0;
}

/* Requests that touch the bus run in the device task (own 8 KB stack): BeginIO is called on the
 * caller's stack, and a filesystem handler gets only dn_StackSize = 600 bytes from MakeDosNode
 * (expansion/disks.asm). Kickstart's scsi.device works the same way (scsidisk/iotask.asm). */
static void perform(u32 io);

void dev_beginio_c(u32 base, u32 io)
{
	u16 cmd = IO_COMMAND(io);
	(void)base;
	B8(io + 8) = 5;                                   /* NT_MESSAGE */
	if (cmd == 2 || cmd == 3 || cmd == 24 || cmd == 25 || cmd == 28) {
		IO_FLAGS(io) &= (u8)~1;                       /* not quick: replied by the task */
		PutMsg(devb->port, io);
		return;
	}
	perform(io);
}

void scsi_task(void)
{
	for (;;) {
		u32 io;
		Wait(1u << TASK_SIGBIT);
		while ((io = GetMsg(devb->port)) != 0)
			perform(io);
	}
}

static void perform(u32 io)
{
	struct unit *u = (struct unit *)IO_UNIT(io);
	int id = (int)(u - devb->u), err = 0;
	u32 act = 0;
	u16 cmd = IO_COMMAND(io);
	switch (cmd) {
	case 2: case 3:                                   /* CMD_READ, CMD_WRITE */
	case 24: case 25:                                 /* TD_READ64, TD_WRITE64 (high word in io_Actual) */
		if ((cmd >= 24 && IO_ACTUAL(io)) || (IO_OFFSET(io) & 511) || (IO_LENGTH(io) & 511)) { err = 26 /* TDERR_SeekError */; break; }
		err = rw_blocks(id, cmd == 3 || cmd == 25, IO_OFFSET(io) >> 9, IO_LENGTH(io) >> 9, (u8 *)IO_DATA(io), &act);
		break;
	case 22: {                                        /* TD_GETGEOMETRY */
		u32 g = IO_DATA(io), bpt = 32, n = u->blocks;
		while (bpt > 1 && n % bpt) bpt >>= 1;
		L32(g + 0) = 512; L32(g + 4) = n; L32(g + 8) = n / bpt; L32(g + 12) = bpt;
		L32(g + 16) = 1; L32(g + 20) = bpt; L32(g + 24) = MEMF_PUBLIC;
		B8(g + 28) = u->type; B8(g + 29) = 0; W16(g + 30) = 0;
		act = 32;
		break;
	}
	case 28: {                                        /* HD_SCSICMD: struct SCSICmd */
		/* scsi_Data +0, scsi_Length +4, scsi_Actual +8, scsi_Command +12, scsi_CmdLength +16,
		 * scsi_CmdActual +18, scsi_Flags +20, scsi_Status +21, scsi_SenseData +22,
		 * scsi_SenseLength +26, scsi_SenseActual +28 (devices/scsidisk.h) */
		u32 sc = IO_DATA(io), a = 0;
		u16 clen;
		u8 st = 0xff, fl;
		int r;
		if (!sc || IO_LENGTH(io) < 30 || (clen = W16(sc + 16)) == 0 || clen > 16) { err = -4 /* IOERR_BADLENGTH */; break; }
		fl = B8(sc + 20);
		W16(sc + 28) = 0;
		ObtainSem(devb->sem);
		r = esp_cmd_dir(id, (const u8 *)L32(sc + 12), clen, (u8 *)L32(sc + 0), L32(sc + 4), &a, &st,
		                (fl & 1) ? DIR_IN : DIR_OUT);          /* SCSIF_READ : SCSIF_WRITE */
		if (!r && st == 2 && (fl & 2) && L32(sc + 22) && W16(sc + 26)) {   /* SCSIF_AUTOSENSE */
			u8 rs[6] = { 0x03, 0, 0, 0, 0, 0 }, st2;
			u32 n = W16(sc + 26), a2 = 0;
			rs[4] = (u8)(n > 255 ? 255 : n);
			if (esp_cmd_dir(id, rs, 6, (u8 *)L32(sc + 22), n, &a2, &st2, DIR_IN) == 0 && st2 == 0)
				W16(sc + 28) = (u16)a2;
		}
		ReleaseSem(devb->sem);
#ifdef SCSI_TRACE
		{
			const u8 *c = (const u8 *)L32(sc + 12);
			u32 k;
			puts_("[scsi] HD_SCSICMD id "); hex((u32)id, 1); puts_(" cdb");
			for (k = 0; k < clen; k++) { puts_(" "); hex(c[k], 2); }
			puts_(" fl "); hex(fl, 2); puts_(" len "); hex(L32(sc + 4), 4); puts_(" act "); hex(a, 4);
			puts_(" st "); hex(st, 2); puts_(" r "); hex((u32)r & 0xff, 2); puts_("\n");
		}
#endif
		L32(sc + 8) = a; W16(sc + 18) = clen; B8(sc + 21) = st;
		err = r == E_NOTARGET ? 44 /* HFERR_SelTimeout */ : r ? 42 /* HFERR_Phase */ : st ? 45 /* HFERR_BadStatus */ : 0;
		act = 30;                                 /* sizeof(struct SCSICmd) */
		break;
	}
	case 20:                                          /* TD_ADDCHANGEINT: kept, never replied */
		return;
	case 0: case 4: case 5: case 9: case 10: case 11: case 12: case 21: break;
	case 13: act = 0; break;                          /* TD_CHANGENUM */
	case 14: act = 0; break;                          /* TD_CHANGESTATE: disk present */
	case 15: act = 0; break;                          /* TD_PROTSTATUS: writable */
	default: err = -3;                                /* IOERR_NOCMD */
	}
	IO_ERROR(io) = (u8)err;
	IO_ACTUAL(io) = act;
	if (!(IO_FLAGS(io) & 1)) ReplyMsg(io);
}

/* ---------------- init: device, bus scan, boot nodes ---------------- */
extern u32 dev_vectors[];
extern u8 diag_area[];

static u8 blk[512];

/* Mount blocks [start, start+count) of unit id as DHn. Geometry: 1 surface, bpt blocks per
 * "track" with bpt dividing both start and count, so LowCyl/HighCyl land exactly on the partition. */
/* Boot priority: the partitions on the SCSI disk the Mac booted from (loader handoff HWINFO[16] at
 * $F7F000, magic 'AOSH') boot first (0); partitions on other disks stay mounted and bootable at -10
 * (fallback / Early Startup menu). With Cmd-Opt-Shift-Delete the Mac boots the next SCSI disk, and the
 * Amiga then boots that disk's system too. The qemu -kernel bench has no handoff: all 0. */
static s32 boot_pri_for(int id)
{
	volatile u32 *hw = (volatile u32 *)0x00F7F000;
	if (hw[0] != 0x414F5348) return 0;
	return (u32)id == hw[16] ? 0 : -10;
}

/* Duplicate volumes: AmigaOS tells volumes apart by name + creation date (root block: BCPL name at
 * +432, c_days/c_mins/c_ticks at +484, AmigaDOS root block layout). Two identical copies of a system
 * (same name and date) on the bus make DOS ask to "replace volume". So the root blocks of the boot
 * disk's partitions are remembered, and a partition on another disk that matches one is not mounted.
 * Root block = (Reserved 2 + last block) / 2 within the partition. */
#define MAXBOOTVOL 8
static u8 bootvol[MAXBOOTVOL][44];
static int nbootvol;
static int read_volkey(int id, u32 start, u32 count, u8 *key)
{
	static u8 rb[512];
	u32 act = 0, i;
	if (rw_blocks(id, 0, start + (count + 1) / 2, 1, rb, &act)) return 0;
	if (rb[3] != 2 || rb[511] != 1) return 0;                      /* T_HEADER / ST_ROOT */
	for (i = 0; i < 32; i++) key[i] = rb[432 + i];
	for (i = 0; i < 12; i++) key[32 + i] = rb[484 + i];
	return 1;
}

static int mount_part1(int id, u32 start, u32 count, u32 dostype, int n);
/* returns 1 when a DHn: was added */
static int mount_part(int id, u32 start, u32 count, u32 dostype, int n)
{
	u8 key[44];
	int k, i;
	if (read_volkey(id, start, count, key)) {
		if (boot_pri_for(id) == 0) {
			if (nbootvol < MAXBOOTVOL) { for (i = 0; i < 44; i++) bootvol[nbootvol][i] = key[i]; nbootvol++; }
		} else {
			for (k = 0; k < nbootvol; k++) {
				for (i = 0; i < 44 && bootvol[k][i] == key[i]; i++) ;
				if (i == 44) {
					puts_("[scsi] id "); hex((u32)id, 1); puts_(" start "); hex(start, 8);
					puts_(": same volume (name and date) as one on the boot disk, not mounted\n");
					return 0;
				}
			}
		}
	}
	return mount_part1(id, start, count, dostype, n);
}

static int mount_part1(int id, u32 start, u32 count, u32 dostype, int n)
{
	static u32 pkt[4 + 20];
	static char dosname[8];
	u32 exp, dn, cd, bpt = 32, blocks = count, i;
	exp = call(SYSBASE, -552, 0, 0, 0, (u32)"expansion.library", 0);
	if (!exp) return 0;
	while (bpt > 1 && ((blocks % bpt) || (start % bpt))) bpt >>= 1;
	dosname[0] = 'D'; dosname[1] = 'H'; dosname[2] = (char)('0' + n); dosname[3] = 0;
	for (i = 0; i < 24; i++) pkt[i] = 0;
	pkt[0] = (u32)dosname; pkt[1] = (u32)devname; pkt[2] = (u32)id; pkt[3] = 0;
	pkt[4 + 0] = 16;              /* de_TableSize: through de_DosType (BootPoint boot, not BootBlocks) */
	pkt[4 + 1] = 128;             /* de_SizeBlock (longs) */
	pkt[4 + 3] = 1;               /* de_Surfaces */
	pkt[4 + 4] = 1;               /* de_SectorPerBlock */
	pkt[4 + 5] = bpt;             /* de_BlocksPerTrack */
	pkt[4 + 6] = 2;               /* de_Reserved */
	pkt[4 + 9] = start / bpt;     /* de_LowCyl */
	pkt[4 + 10] = (start + blocks) / bpt - 1;
	pkt[4 + 11] = 30;             /* de_NumBuffers */
	pkt[4 + 12] = MEMF_PUBLIC;    /* de_BufMemType */
	pkt[4 + 13] = 0x00FE00;       /* de_MaxTransfer */
	pkt[4 + 14] = 0x7FFFFFFE;     /* de_Mask */
	pkt[4 + 15] = (u32)boot_pri_for(id);   /* de_BootPri */
	pkt[4 + 16] = dostype;        /* de_DosType */
	dn = call(exp, -144, 0, 0, (u32)pkt, 0, 0);                  /* MakeDosNode */
	cd = call(exp, -48, 0, 0, 0, 0, 0);                           /* AllocConfigDev */
	if (dn && cd) {
		B8(cd + 16) = 0x10;                                   /* cd_Rom.er_Type = ERTF_DIAGVALID */
		L32(cd + 28) = (u32)diag_area;                        /* cd_Rom.er_Reserved0c: DiagArea */
		call(exp, -36, (u32)boot_pri_for(id), 1, dn, cd, 0);  /* AddBootNode(pri, ADNF_STARTPROC, dn, cd) */
		puts_("[scsi] "); puts_(dosname); puts_(": unit "); hex((u32)id, 1); puts_(" start "); hex(start, 8); puts_(" ");
		hex(blocks, 8); puts_(" blocks, dostype "); hex(dostype, 8); puts_(", boot pri "); hex((u32)boot_pri_for(id) & 0xff, 2); puts_("\n");
	}
	call(SYSBASE, -414, 0, 0, 0, exp, 0);                         /* CloseLibrary */
	return dn && cd;
}

void scsi_init(void)
{
	u32 base, i;
	int ndh = 0, pass;
	base = call(SYSBASE, -84, sizeof(struct dev), 0, (u32)dev_vectors, 0, 0);   /* MakeLibrary */
	if (!base) { puts_("[scsi] MakeLibrary failed\n"); return; }
	devb = (struct dev *)base;
	B8(base + 8) = 3;                                     /* NT_DEVICE */
	L32(base + 10) = (u32)devname;
	B8(base + 14) = 6;                                    /* LIBF_SUMUSED | LIBF_CHANGED */
	W16(base + 20) = 40; W16(base + 22) = 1;
	L32(base + 24) = (u32)devid;
	call(SYSBASE, -558, 0, 0, (u32)devb->sem, 0, 0);      /* InitSemaphore */
	esp_init();
	for (i = 0; i < 7; i++) {
		probe((int)i);
		if (devb->u[i].present) {
			puts_("[scsi] id "); hex(i, 1); puts_(" type "); hex(devb->u[i].type, 2); puts_(" '"); puts_(devb->u[i].vendor);
			puts_("' "); hex(devb->u[i].blocks, 8); puts_(" x "); hex(devb->u[i].bsize, 4); puts_("\n");
		}
	}
	{
		/* device task: struct Task + MsgPort (exec/tasks.i, ports.i), started with AddTask */
		u32 t = (u32)devb->task, p = (u32)devb->port, stk = AllocMem(TASK_STACK, MEMF_PUBLIC | MEMF_CLEAR);
		extern void scsi_task_entry(void);
		B8(t + 8) = 1;                                /* NT_TASK */
		B8(t + 9) = 10;                               /* priority */
		L32(t + 10) = (u32)devname;
		L32(t + 18) = 0x0000FFFF | (1u << TASK_SIGBIT);   /* tc_SigAlloc */
		W16(t + 34) = 0x8000;                         /* tc_TrapAlloc */
		L32(t + 58) = stk; L32(t + 62) = stk + TASK_SIGBIT * 0 + TASK_STACK; L32(t + 54) = stk + TASK_STACK;
		L32(t + 74) = t + 78; L32(t + 78) = 0; L32(t + 82) = t + 74; B8(t + 86) = 10;  /* tc_MemEntry NewList */
		B8(p + 8) = 4;                                /* NT_MSGPORT */
		L32(p + 10) = (u32)devname;
		B8(p + 14) = 0;                               /* PA_SIGNAL */
		B8(p + 15) = TASK_SIGBIT;
		L32(p + 16) = t;
		L32(p + 20) = p + 24; L32(p + 24) = 0; L32(p + 28) = p + 20; B8(p + 32) = 5;    /* mp_MsgList NewList */
		if (stk) call6(SYSBASE, -282, 0, 0, 0, t, (u32)scsi_task_entry, 0);         /* AddTask */
		else puts_("[scsi] no memory for the device task\n");
	}
	call(SYSBASE, -432, 0, 0, 0, base, 0);                /* AddDevice */
	/* Every disk on the bus is mounted. The disk the Mac booted from goes first (its partitions become
	 * DH0.. and boot, pri 0); other disks follow at boot pri -10 (see boot_pri_for). */
	for (pass = 0; pass < 2; pass++) for (i = 0; i < 7; i++) {
		struct unit *u = &devb->u[i];
		u32 act = 0;
		if ((boot_pri_for((int)i) == 0) != (pass == 0)) continue;
		if (!u->present || u->type != 0 || u->bsize != 512) continue;
		if (rw_blocks((int)i, 0, 0, 1, blk, &act)) continue;
		if (blk[0] == 'D' && blk[1] == 'O' && blk[2] == 'S') {
			ndh += mount_part((int)i, 0, u->blocks, ((u32)blk[0] << 24) | ((u32)blk[1] << 16) | ((u32)blk[2] << 8) | blk[3], ndh);
		} else if (blk[0] == 'E' && blk[1] == 'R') {
			/* Apple Partition Map (Inside Macintosh: Devices): entries from block 1, pmSig "PM",
			 * pmMapBlkCnt +4, pmPyPartStart +8, pmPartBlkCnt +12, pmParType +48. Mount every
			 * "AOS31_FFS" partition whose first block is an AmigaDOS boot block. */
			u32 nmap = 1, k;
			for (k = 1; k <= nmap && k < 64; k++) {
				static const char want[] = "AOS31_FFS";
				u32 a2 = 0, st, cnt, j;
				int match = 1;
				if (rw_blocks((int)i, 0, k, 1, blk, &a2) || blk[0] != 'P' || blk[1] != 'M') break;
				nmap = ((u32)blk[4] << 24) | ((u32)blk[5] << 16) | ((u32)blk[6] << 8) | blk[7];
				st = ((u32)blk[8] << 24) | ((u32)blk[9] << 16) | ((u32)blk[10] << 8) | blk[11];
				cnt = ((u32)blk[12] << 24) | ((u32)blk[13] << 16) | ((u32)blk[14] << 8) | blk[15];
				for (j = 0; j < sizeof want; j++) if (blk[48 + j] != (u8)want[j]) { match = 0; break; }
				if (!match) continue;
				a2 = 0;
				if (rw_blocks((int)i, 0, st, 1, blk, &a2)) continue;
				if (blk[0] == 'D' && blk[1] == 'O' && blk[2] == 'S')
					ndh += mount_part((int)i, st, cnt, ((u32)blk[0] << 24) | ((u32)blk[1] << 16) | ((u32)blk[2] << 8) | blk[3], ndh);
				else { puts_("[scsi] id "); hex(i, 1); puts_(": AOS31_FFS partition without a DOS boot block\n"); }
			}
		} else {
			puts_("[scsi] id "); hex(i, 1); puts_(": block 0 '"); 
			{ char t[5]; u32 k; for (k = 0; k < 4; k++) t[k] = (char)((blk[k] >= 32 && blk[k] < 127) ? blk[k] : '.'); t[4] = 0; puts_(t); }
			puts_("' not an AmigaDOS volume (RDB/APM not handled yet)\n");
		}
	}
}
/* diagnostic table part (diag.h) */
#include "diag.h"
static const struct dx_ent dx_scsi[] = { DX_V(D_ESP_OK, esp_ok, DG_SCSI), DX_V(D_NBOOTVOL, nbootvol, DG_SCSI) };
const struct dx_part dx_part_scsi = { dx_scsi, DX_N(dx_scsi) };
