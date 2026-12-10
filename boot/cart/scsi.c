/* aosmac68k: macscsi.device - Amiga exec device for the Macintosh Quadra 53C96 (ESP) SCSI bus.
 *
 * Hardware (no interrupts; block data by blind transfer through the pseudo-DMA port, esp_blind):
 *  - Linux drivers/scsi/mac_esp.c: Quadra ESP registers at $50F10000, one register every 16 bytes,
 *    chip clock 16.5 MHz; PIO through the 16-byte FIFO as esp_scsi.c esp_send_pio_cmd():
 *    data in = one byte per Transfer Information command, data out = up to 16 FIFO bytes per TI.
 *  - Register and command values: Linux drivers/scsi/esp_scsi.h. Clock conversion factor
 *    ccf = (MHz + 4) / 5 = 4; selection timeout register = 250 ms * 16.5 MHz / (8192 * 4) = 126.
 *  - qemu hw/scsi/esp.c (non-DMA): one data-in byte per TI; the last byte may still be in the FIFO
 *    when the status phase starts, so the FIFO is drained after every interrupt in data-in.
 * Selection is "select without ATN" (no IDENTIFY), so targets never disconnect mid-command.
 *
 * Exec side: units 0-6 = SCSI IDs, unit 7 = first CD-ROM drive, units 8-15 = Mac HFS and HFS+ volumes
 * (partition views, see make_pm; writes only inside the volume); CMD_READ/CMD_WRITE and TD_READ64/
 * TD_WRITE64 (high part of the byte offset in io_Actual, up to 2 TB) in units of the drive's logical
 * block size, TD_GETGEOMETRY, HD_SCSICMD,
 * TD_CHANGENUM/TD_CHANGESTATE/TD_PROTSTATUS/TD_EJECT, TD_ADDCHANGEINT/
 * TD_REMCHANGEINT, and the usual no-op trackdisk commands. Requests run in the device task, one bus
 * command at a time under a SignalSemaphore. CD-ROM units are never mounted as AmigaDOS volumes.
 * HD_SCSICMD (devices/scsidisk.h, struct SCSICmd) is complete enough for SCSI-direct drivers such as
 * a DaynaPORT SANA-II driver: data direction from scsi_Flags (SCSIF_READ), variable-length transfers
 * (scsi_Actual = what the target sent or took), one attempt only (no retry: a network WRITE must not
 * be sent twice), SCSIF_AUTOSENSE (REQUEST SENSE into scsi_SenseData, scsi_SenseActual), errors
 * HFERR_SelTimeout (no target), HFERR_Phase (bus timeout / phase error), HFERR_BadStatus. Non-block
 * devices (peripheral device type other than 0, 5, 7; e.g. a DaynaPORT, type 3 processor) are probed
 * with INQUIRY + TEST UNIT READY only and are never mounted.
 *
 * Boot: a disk whose block 0 starts with "DOS" (a plain partition image, e.g. a WinUAE HDF) is
 * mounted whole as DHn with MakeDosNode and AddBootNode, the way Kickstart's own scsi.device does
 * for built-in controllers (scsidisk/init.asm, mountstuff.asm): a fake ConfigDev with
 * ERTF_DIAGVALID and a DiagArea (DAC_CONFIGTIME) whose BootPoint calls dos.library's init. */
#include "vecs.h"
#include "../caps.h"

typedef signed char s8;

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

/* Blind transfer: the data phase of a block command through the 53C96's pseudo-DMA port, 512 bytes
 * at a time (Linux drivers/scsi/mac_esp.c mac_esp_send_pdma_cmd: Quadra 800 class, MAC_SCSI_QUADRA,
 * port at the chip's base + $100; qemu hw/m68k/q800.c ESP_PDMA): long moves into a long-aligned buffer,
 * as the Quadra 800 ROM's SCSI Manager makes them ($408D1FB6 "move.l (a1),(a2)+", $408D20CA
 * "move.l (a2)+,(a1)", a1 = the chip's base + $100), word moves otherwise (cart.S pdma_in_l, pdma_in_w,
 * pdma_out_l, pdma_out_w). Transfer Information with the DMA bit and the transfer counter set; before each
 * 512-byte block the FIFO shows the target's data (data in: a move's worth, 4 or 2 bytes) or has been
 * emptied (data out), the same wait at every block boundary as the Mac's SCSIRBlind/SCSIWBlind with one
 * scInc per block (macdrv/macdrv.S); inside a block the port's handshake paces the moves.
 * A target that pauses inside a block longer than the port waits makes the move a bus error (analysis/
 * pitfalls.md H1, 4.2): cart.S fix_tab resumes after the move loop (chip.c fix_fault, counted in fix_tea_c).
 * The bytes moved are then those before the faulted read (data in: the loop's end address), or what the chip
 * took by its transfer counter once its FIFO has emptied (data out, as Linux mac_esp.c does after its loop);
 * the wait for the FIFO follows as at a block boundary, and the block goes on from there (16 bus errors in a
 * row that move nothing end the transfer as a bus timeout).
 * An interrupt before the counter runs out (phase change, error) ends the blind part: the bytes the chip
 * took or received are counted from the transfer counter and the FIFO, and the command goes on in the
 * polled phase loop. Returns 0 (*st, *ir: the interrupt that ended the transfer; *moved: bytes moved to or
 * from p) or -1 (no interrupt: bus timeout). */
extern u8 *pdma_in_l(u8 *p, u32 n), *pdma_in_w(u8 *p, u32 n);
extern void pdma_out_l(const u8 *p, u32 n), pdma_out_w(const u8 *p, u32 n);
extern u32 fix_tea_c;
#define BLIND_MAX 0x8000u            /* bytes per Transfer Information: the 16-bit transfer counter */
static int esp_wait_fifo(int write, u32 need)
{
	u32 t = 4000000, ff;
	for (;;) {
		if (ER(STATUS) & 0x80) return 1;
		ff = ER(FFLAGS) & 0x1f;
		if (write ? ff == 0 : ff >= need) return 0;
		if (!--t) return -1;
	}
}
static int esp_blind(int write, u8 *p, u32 n, u32 *moved, u8 *st, u8 *ir)
{
	u32 pos = 0, end, tc, ff, k, c, last = ~0u, same = 0;
	int r;
	if (n > BLIND_MAX) n = BLIND_MAX;
	*moved = 0;
	if (!write) EW(CMD, C_FLUSH);
	EW(TCLOW, n); EW(TCMED, n >> 8);
	EW(CMD, C_TI | 0x80);
	while (pos < n) {
		/* long moves for a long-aligned buffer, word moves otherwise and for the rest of a block that a
		 * bus error left at 2 mod 4 (data out: the counter's count) */
		int lm = !((u32)p & 3) && !(pos & 3);
		if ((r = esp_wait_fifo(write, lm ? 4 : 2)) < 0) return -1;
		if (r) goto early;
		end = (pos + 512) & ~511u;
		c = fix_tea_c;
		if (!write) pos = (u32)((lm ? pdma_in_l : pdma_in_w)(p + pos, end - pos) - p);
		else {
			(lm ? pdma_out_l : pdma_out_w)(p + pos, end - pos);
			if (fix_tea_c == c) pos = end;
			else {
				if ((r = esp_wait_fifo(1, 0)) < 0) return -1;   /* a bus error: what the chip took */
				if (r) goto early;
				pos = n - (ER(TCLOW) | ((u32)ER(TCMED) << 8));
				if (pos & 1) return -1;                         /* a byte of a word taken: polled from here on */
			}
		}
		if (fix_tea_c == c) continue;
		if (pos != last) { last = pos; same = 0; }
		else if (++same >= 16) return -1;               /* bus errors with the FIFO ready and nothing moved */
	}
	if (esp_wait(st, ir)) return -1;
	*moved = n;
	return 0;
early:
	if (esp_wait(st, ir)) return -1;
	tc = ER(TCLOW) | ((u32)ER(TCMED) << 8);
	ff = ER(FFLAGS) & 0x1f;
	if (write) {
		k = n - tc;                                  /* bytes pushed into the chip */
		*moved = k > ff ? k - ff : 0;                /* minus those still in the FIFO */
		EW(CMD, C_FLUSH);
	} else {
		k = pos;                                     /* bytes read through the port */
		while (ff-- && k < n) p[k++] = ER(FIFO);     /* the rest of what the chip received */
		*moved = k;
	}
	return 0;
}

/* One command. The data phase follows the target; dir limits what buf is used for:
 * DIR_ANY both ways (block I/O), DIR_IN data-out sends zeros, DIR_OUT data-in is discarded.
 * DIR_BLIND (with any of them; data in the direction dir allows): data of whole 512-byte blocks moves by blind transfer (esp_blind), the
 * rest of it, a phase the target changes to and every other phase polled.
 * Returns 0 and the SCSI status byte, or E_*. *actual = bytes moved to/from buf. */
#define DIR_ANY 0
#define DIR_IN  1
#define DIR_OUT 2
#define DIR_BLIND 4
volatile u32 scsi_act;                /* bus commands started << 3 | the last one's target ID (vecs.c ovl_draw) */
static int esp_cmd_dir(int id, const u8 *cdb, int clen, u8 *buf, u32 len, u32 *actual, u8 *status, int dir)
{
	u8 st, ir;
	u32 done = 0;
	int i, guard = 0, blind = dir & DIR_BLIND;
	scsi_act = ((scsi_act + 8) & ~7u) | (u32)(id & 7);
	dir &= 3;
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
		if (blind && ((ph == PH_DI && dir != DIR_OUT) || (ph == PH_DO && dir != DIR_IN)) && done < len && len - done >= 512) {
			u32 m;
			if (esp_blind(ph == PH_DO, buf + done, (len - done) & ~511u, &m, &st, &ir)) goto timeout;
			done += m;
			if (!m) blind = 0;                      /* nothing moved: polled from here on */
			continue;
		}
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

/* ---------------- units ---------------- */
/* Unit numbers: 0-6 = SCSI IDs. Unit 7 (the host adapter's own ID, never a target) = the first CD-ROM
 * drive on the bus (lowest ID with peripheral device type 5), so one DOSDriver entry (CD0: Unit = 7)
 * fits every machine; without a CD-ROM drive unit 7 opens as an empty drive with no medium, so a
 * mounted CD filesystem stays idle instead of failing with a requester.
 * Removable units (INQUIRY RMB bit, or type 5): logical block size from READ CAPACITY (2048 for CD-ROM;
 * other values reported by some drives for CD-ROM, e.g. 2340/2352 or 0 without a disc, count as 2048,
 * as Linux drivers/scsi/sr.c get_sectorsize does); medium state from TEST UNIT READY and the sense
 * data (SPC: key 2 NOT READY + ASC 3A = no medium, key 6 UNIT ATTENTION = medium may have changed /
 * reset), counted in changenum for TD_CHANGENUM like trackdisk.device does for floppies. */
#define NCHGINT 4
struct unit {
	u8 msgport[34];            /* struct Unit: MsgPort, then flags/pad/opencnt */
	u8 flags, pad;
	u16 opencnt;
	u8 present, type, removable, media;
	s8 id;                     /* SCSI ID; -1: no drive behind this unit */
	u8 bshift;                 /* log2(bsize) */
	u16 pad2;
	u32 blocks, bsize;
	u32 start;                 /* first block on the drive (partition units), 0 = whole drive */
	u32 changenum, notified;
	u32 chgint[NCHGINT];       /* pending TD_ADDCHANGEINT requests */
	u32 hstart, hcount;        /* Mac partition unit: the Apple_HFS partition shown in its map */
	u8 macpart, polled, pad3[2];   /* polled: a blind transfer failed on this drive (rw_unit) */
	char vendor[29];
};

/* A read window of rw512: logical blocks [lba, lba + n) of u as read at change count chg (n 0: nothing
 * held), filled with fill blocks, last used at tick */
#define WIN_N 2
#define WIN_BYTES 0x10000u
struct win { struct unit *u; u32 lba, n, fill, chg, tick; };

#define NUNITS 16              /* 0-6 = IDs, 7 = no-drive stand-in, 8-15 = Mac partition units */
#define NMACPART 8
struct dev {
	u8 lib[34];                /* struct Library */
	u8 sem[46];                /* struct SignalSemaphore */
	struct unit u[NUNITS];
	u8 port[34];               /* struct MsgPort of the device task */
	u8 task[92];               /* struct Task (exec/tasks.i) */
	u8 tport[34];              /* timer.device reply port (change interrupt polling) */
	u8 treq[40];               /* struct timerequest (devices/timer.h) */
	s8 cdunit;                 /* unit 7 maps to u[cdunit] */
	u8 timer_open, timer_busy, nmac;
	u8 nchg;                   /* pending TD_ADDCHANGEINT requests of all units */
	u8 *win;                   /* memory of the read windows of rw512: WIN_N x wcap bytes, 0 until the first use */
	u32 wcap, wtick;
	struct win w[WIN_N];
};
#define TASK_SIGBIT 16
#define TIMER_SIGBIT 17
#define TASK_STACK 8192
#define CHG_POLL_SECS 2
static struct dev *devb;
static const char devname[] = "macscsi.device";
static const char devid[] = "macscsi.device 40.3 (4.12.2026) Quadra 53C96\r\n";

static void set_media(struct unit *u, int m)
{
	if (u->media != m) { u->media = (u8)m; u->changenum++; }
}

/* sense data (fixed format): key byte 2 bits 0-3, ASC byte 12 */
static void note_sense(struct unit *u, const u8 *sense, u32 n)
{
	if (!u->removable || n < 3) return;
	if ((sense[2] & 15) == 6) { u->media = 0; u->changenum++; }             /* UNIT ATTENTION */
	else if ((sense[2] & 15) == 2 && n >= 13 && sense[12] == 0x3A) set_media(u, 0);   /* no medium */
}

/* One command under the semaphore, no retry; dir as for esp_cmd_dir. On CHECK CONDITION (status 2)
 * the sense data is fetched with REQUEST SENSE into sense[0..slen) when sense != 0 (slen 1..255, the
 * one-byte allocation length) and *sact holds its length. */
static int scsi_once(struct unit *u, const u8 *cdb, int clen, u8 *buf, u32 len, u32 *act, u8 *st, u8 *sense, u32 slen, u32 *sact, int dir)
{
	int r;
	*sact = 0;
	if (u->id < 0) { *act = 0; *st = 0xff; return E_NOTARGET; }
	ObtainSem(devb->sem);
	r = esp_cmd_dir(u->id, cdb, clen, buf, len, act, st, dir);
	if (r == 0 && *st == 2 && sense) {
		u8 rs[6] = { 0x03, 0, 0, 0, 0, 0 }, st2;
		u32 i;
		rs[4] = (u8)slen;
		for (i = 0; i < slen; i++) sense[i] = 0;
		if (esp_cmd_dir(u->id, rs, 6, sense, slen, sact, &st2, DIR_IN) || st2) *sact = 0;
	}
	ReleaseSem(devb->sem);
	return r;
}

/* CHECK CONDITION: fetch the sense data (clears UNIT ATTENTION after reset or media change; a media
 * change on a removable unit is counted) and retry, up to 3 times. */
static int do_scsi_ud(struct unit *u, const u8 *cdb, int clen, u8 *buf, u32 len, u32 *act, u8 *stat, int dir)
{
	int r, tries = 0;
	for (;;) {
		u8 sense[18];
		u32 sa;
		r = scsi_once(u, cdb, clen, buf, len, act, stat, sense, 18, &sa, dir);
		if (r || *stat != 2) break;
		note_sense(u, sense, sa);
		if ((sense[2] & 15) == 2 && u->removable) break;  /* NOT READY: no medium, retry is useless */
		if (++tries > 3) break;
	}
	return r;
}
static int do_scsi_u(struct unit *u, const u8 *cdb, int clen, u8 *buf, u32 len, u32 *act, u8 *stat)
{
	return do_scsi_ud(u, cdb, clen, buf, len, act, stat, DIR_ANY);
}
static int do_scsi(int id, const u8 *cdb, int clen, u8 *buf, u32 len, u32 *act, u8 *stat)
{
	return do_scsi_u(&devb->u[id], cdb, clen, buf, len, act, stat);
}

static void read_capacity(struct unit *u)
{
	u8 cdb[10], buf[8], st;
	u32 act, i, bs;
	for (i = 0; i < 10; i++) cdb[i] = 0;
	cdb[0] = 0x25;                                     /* READ CAPACITY(10) */
	u->blocks = 0;
	bs = u->type == 5 ? 2048 : 512;
	if (do_scsi_u(u, cdb, 10, buf, 8, &act, &st) == 0 && st == 0 && act == 8) {
		u->blocks = (((u32)buf[0] << 24) | ((u32)buf[1] << 16) | ((u32)buf[2] << 8) | buf[3]) + 1;
		bs = ((u32)buf[4] << 24) | ((u32)buf[5] << 16) | ((u32)buf[6] << 8) | buf[7];
	}
	if (bs != 512 && bs != 1024 && bs != 2048 && bs != 4096) bs = u->type == 5 ? 2048 : 512;
	u->bsize = bs;
	for (u->bshift = 9; (1u << u->bshift) < bs; u->bshift++) ;
}

/* Medium state of a removable unit: TEST UNIT READY until it answers without UNIT ATTENTION. */
static void check_media(struct unit *u)
{
	int tries;
	if (!u->removable) return;
	if (u->id < 0) { u->media = 0; return; }
	for (tries = 0; tries < 4; tries++) {
		u8 cdb[6] = { 0, 0, 0, 0, 0, 0 }, st, sense[18];
		u32 act, sa;
		if (scsi_once(u, cdb, 6, 0, 0, &act, &st, sense, 18, &sa, DIR_ANY)) { set_media(u, 0); return; }
		if (st == 0) {
			if (!u->media) { read_capacity(u); set_media(u, 1); }
			return;
		}
		if (st != 2 || sa < 3) return;                       /* BUSY etc.: state unchanged */
		if ((sense[2] & 15) == 6) { u->media = 0; u->changenum++; continue; }
		if ((sense[2] & 15) == 2 && sa >= 13 && sense[12] == 0x3A) { set_media(u, 0); return; }
		return;                                               /* becoming ready: state unchanged */
	}
}

static void probe(int id)
{
	struct unit *u = &devb->u[id];
	u8 cdb[10], buf[36], st;
	u32 act, i;
	u->id = (s8)id;
	for (i = 0; i < 10; i++) cdb[i] = 0;
	cdb[0] = 0x12; cdb[4] = 36;                       /* INQUIRY */
	if (do_scsi(id, cdb, 6, buf, 36, &act, &st) || st != 0 || act < 5) return;
	u->type = buf[0] & 0x1f;
	u->removable = (buf[1] & 0x80) || u->type == 5;
	for (i = 0; i < 28 && i + 8 < act; i++) u->vendor[i] = (char)((buf[8 + i] >= 32 && buf[8 + i] < 127) ? buf[8 + i] : ' ');
	u->vendor[i] = 0;
	u->present = 1;
	if (u->type != 0 && u->type != 5 && u->type != 7) {
		/* not a block device (DaynaPORT = 3, processor): TEST UNIT READY only, which also takes
		 * a pending UNIT ATTENTION (do_scsi fetches the sense), so the first command of a
		 * SCSI-direct driver is not answered with CHECK CONDITION; no READ CAPACITY, no medium
		 * state, never mounted (bsize 0) */
		u->removable = 0;
		for (i = 0; i < 10; i++) cdb[i] = 0;
		(void)do_scsi(id, cdb, 6, buf, 0, &act, &st);
		return;
	}
	if (u->removable) check_media(u);
	else read_capacity(u);
}

static int rw_unit(struct unit *u, int write, u32 lba, u32 count, u8 *buf, u32 *act)
{
	u32 done = 0, bs = u->bsize;
	while (done < count) {
		u32 n = count - done, a = 0, l = u->start + lba + done;
		u8 cdb[10], st;
		int r;
		if (n > 128) n = 128;
		cdb[0] = write ? 0x2A : 0x28; cdb[1] = 0;
		cdb[2] = (u8)(l >> 24); cdb[3] = (u8)(l >> 16); cdb[4] = (u8)(l >> 8); cdb[5] = (u8)l;
		cdb[6] = 0; cdb[7] = (u8)(n >> 8); cdb[8] = (u8)n; cdb[9] = 0;
		/* blind transfer of the blocks (esp_blind); a command that fails with it is sent again polled,
		 * and the drive stays polled, as macdrv does with SCSIRBlind/SCSIWBlind */
		r = do_scsi_ud(u, cdb, 10, buf + done * bs, n * bs, &a, &st, u->polled ? DIR_ANY : DIR_ANY | DIR_BLIND);
		if (!u->polled && (r == E_TIMEOUT || r == E_PHASE || (r == 0 && st == 0 && a != n * bs))) {
			u->polled = 1;
			puts_("[scsi] id "); hex((u32)u->id & 7, 1); puts_(": blind transfer failed, polled from now on\n");
			a = 0;
			r = do_scsi_u(u, cdb, 10, buf + done * bs, n * bs, &a, &st);
		}
		*act += a;
		if (r == E_NOTARGET) return u->removable ? 29 /* TDERR_DiskChanged */ : -1 /* IOERR_OPENFAIL */;
		if (r || st != 0) return (u->removable && !u->media) ? 29 : 45 /* HFERR_BadStatus */;
		done += n;
	}
	return 0;
}
static int rw_blocks(int id, int write, u32 lba, u32 count, u8 *buf, u32 *act)
{
	return rw_unit(&devb->u[id], write, lba, count, buf, act);
}

/* 512-byte blocks on a drive with larger logical blocks (CD-ROM 2048, magneto-optical 1024/2048/4096).
 * AmigaDOS partitions on such a drive (the install CD) have 512-byte blocks in their DosEnvec. The
 * FastFileSystem of Kickstart 3.1 reads them mostly a block at a time and in runs of up to 72 blocks (the
 * data blocks one file header or extension block lists), which start at any 512-byte block
 * (docs/devices.md "512-byte blocks on drives with larger blocks": the requests and commands of an install).
 * Reads go through WIN_N windows of up to WIN_BYTES. A part of a logical block that no window holds fills
 * a window from that logical block on, in one command, and the 512-byte blocks are copied out of it. The
 * fill is one logical block (or what the request needs, up to the window) where no window ends, and twice
 * the last fill where one does, so the windows follow the places read in order (a file's data, the headers
 * of a directory) with fills up to WIN_BYTES and take little from a place read once. The window used
 * longest ago is filled. Whole logical blocks that no window holds go straight into buf; the ones that
 * follow a part served from a window fill it again unless they are as many as a window holds.
 * A window holds what one unit showed at one change count: a write to the unit, an HD_SCSICMD and a medium
 * change drop it. A fill that fails (the unreadable run-out blocks at the end of a recorded track) is read
 * again with the blocks the request needs only.
 * Writes: whole logical blocks straight from buf, the parts of a logical block read into the first
 * window's memory, changed and written back. *act counts the bytes of buf moved. */
typedef u32 __attribute__((may_alias)) u32a;

/* n 512-byte blocks by long moves; a 68040 takes a long at any address */
static void copy512(u8 *d, const u8 *s, u32 n)
{
	u32a *dl = (u32a *)d;
	const u32a *sl = (const u32a *)s;
	for (n <<= 4; n; n--) {
		dl[0] = sl[0]; dl[1] = sl[1]; dl[2] = sl[2]; dl[3] = sl[3];
		dl[4] = sl[4]; dl[5] = sl[5]; dl[6] = sl[6]; dl[7] = sl[7];
		dl += 8; sl += 8;
	}
}

/* the windows' memory, taken at the first use: WIN_BYTES each, or one logical block each (4096 bytes at
 * most) when that much is not free */
static int win_mem(void)
{
	if (devb->win) return 1;
	devb->wcap = WIN_BYTES;
	if (!(devb->win = (u8 *)AllocMem(WIN_N * devb->wcap, MEMF_PUBLIC))) {
		devb->wcap = 4096;
		devb->win = (u8 *)AllocMem(WIN_N * devb->wcap, MEMF_PUBLIC);
	}
	return devb->win != 0;
}

static void win_drop(struct unit *u)
{
	int k;
	for (k = 0; k < WIN_N; k++) if (devb->w[k].u == u) devb->w[k].n = 0;
}

static int rw512(struct unit *u, int write, u32 lba, u32 count, u8 *buf, u32 *act)
{
	u32 s = u->bshift - 9, mask = (1u << s) - 1, used = 0;
	int r, k;
	if (!s) return rw_unit(u, write, lba, count, buf, act);
	if (write) win_drop(u);
	while (count) {
		u32 off = lba & mask, lb = lba >> s, a = 0, n, need;
		struct win *w = 0, *v = &devb->w[0], *e = 0;
		/* w: the window that holds lb; e: one that ends at lb; v: the one to fill, e or the one used longest ago */
		for (k = 0; k < WIN_N && !write; k++) {
			struct win *x = &devb->w[k];
			if (x->n && x->chg != x->u->changenum) x->n = 0;
			if (!x->n) x->tick = 0;
			else if (x->u == u) {
				if (lb - x->lba < x->n) { w = x; break; }
				if (x->lba + x->n == lb) e = x;
			}
			if (x->tick < v->tick) v = x;
		}
		if (e) v = e;
		if (w) {
			u32 m = ((w->lba + w->n - lb) << s) - off;
			if (m > count) m = count;
			copy512(buf, devb->win + (u32)(w - devb->w) * devb->wcap + ((lb - w->lba) << u->bshift) + (off << 9), m);
			w->tick = ++devb->wtick;
			*act += m << 9;
			lba += m; count -= m; buf += m << 9;
			used = 1;
			continue;
		}
		n = count >> s;
		if (!off && n && (write || !used || n >= (devb->wcap >> u->bshift))) {   /* wcap: set once a window was used */
			r = rw_unit(u, write, lb, n, buf, act);
			if (r) return r;
			n <<= s;
			lba += n; count -= n; buf += n << 9;
			continue;
		}
		if (!win_mem()) return 45 /* HFERR_BadStatus */;
		if (write) {
			u32 m = mask + 1 - off;
			if (m > count) m = count;
			devb->w[0].n = 0;
			if ((r = rw_unit(u, 0, lb, 1, devb->win, &a)) != 0) return r;
			copy512(devb->win + (off << 9), buf, m);
			if ((r = rw_unit(u, 1, lb, 1, devb->win, &a)) != 0) return r;
			*act += m << 9;
			lba += m; count -= m; buf += m << 9;
			continue;
		}
		/* fill v from lb: twice its last fill when it ends at lb, else one logical block; the blocks the
		 * request needs at least; up to the window's size and to the end of the medium */
		need = (off + count + mask) >> s;
		n = e ? e->fill << 1 : 1;
		if (n < need) n = need;
		if (n > (devb->wcap >> u->bshift)) n = devb->wcap >> u->bshift;
		if (u->blocks && lb < u->blocks && n > u->blocks - lb) n = u->blocks - lb;
		v->n = 0;
		r = rw_unit(u, 0, lb, n, devb->win + (u32)(v - devb->w) * devb->wcap, &a);
		if (r) {
			if (need >= n) return r;
			n = need; a = 0;
			if ((r = rw_unit(u, 0, lb, n, devb->win + (u32)(v - devb->w) * devb->wcap, &a)) != 0) return r;
		}
		v->u = u; v->lba = lb; v->n = v->fill = n; v->chg = u->changenum; v->tick = ++devb->wtick;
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
#define Forbid()       call(SYSBASE, -132, 0, 0, 0, 0, 0)
#define Permit()       call(SYSBASE, -138, 0, 0, 0, 0, 0)
#define Cause(i)       call(SYSBASE, -180, 0, 0, 0, (u32)(i), 0)

static struct unit *unit_for(u32 unit)
{
	if (unit < 7) return devb->u[unit].present ? &devb->u[unit] : 0;
	if (unit == 7) return &devb->u[(int)devb->cdunit];
	if (unit < 8 + NMACPART) return unit - 8 < devb->nmac ? &devb->u[unit] : &devb->u[7];
	return 0;
}

/* Partition map view (Inside Macintosh: Devices, "Partition Map Entry"): HFS filesystem handlers find
 * the volume through the map (CDVDFS 1.10 hfs.c HFS_Find_Master_Directory_Block: entry at block 1,
 * first "Apple_HFS" entry, master directory block 'BD' at its start + 2). A Mac partition unit shows its
 * drive with block 1 replaced by a one-entry map for its partition, so every Apple_HFS partition (not
 * only the first one of a disk) and a bare HFS volume (no map) can be mounted. On a CD-ROM without a
 * map whose block 2 holds an HFS master directory block (a bare HFS disc) block 1 is replaced the same
 * way. Fields: pmSig 0, pmMapBlkCnt 4, pmPyPartStart 8, pmPartBlkCnt 12, pmPartName 16, pmParType 48,
 * pmDataCnt 84, pmPartStatus 88 (valid, allocated, in use, readable). */
static void make_pm(u8 *p, u32 start, u32 count)
{
	static const char type[] = "Apple_HFS", name[] = "MacHFS";
	u32 i;
	for (i = 0; i < 512; i++) p[i] = 0;
	p[0] = 'P'; p[1] = 'M';
	p[7] = 1;
	for (i = 0; i < 4; i++) { p[8 + i] = (u8)(start >> (24 - 8 * i)); p[12 + i] = (u8)(count >> (24 - 8 * i)); p[84 + i] = p[12 + i]; }
	for (i = 0; name[i]; i++) p[16 + i] = (u8)name[i];
	for (i = 0; type[i]; i++) p[48 + i] = (u8)type[i];
	p[91] = 0x37;
}

static void patch_map(struct unit *u, u32 off, u32 len, u8 *buf)
{
	u8 *p, *q;
	if (off > 512 || off + len < 1026) return;
	p = buf + (512 - off);
	q = buf + (1024 - off);
	if (u->macpart) make_pm(p, u->hstart, u->hcount);
	else if (u->type == 5 && !(p[0] == 'P' && p[1] == 'M') && q[0] == 'B' && q[1] == 'D')
		make_pm(p, 0, u->blocks << (u->bshift - 9));
}

void dev_open_c(u32 base, u32 io, u32 unit, u32 flags)
{
	struct unit *u = unit_for(unit);
	(void)flags;
#ifdef SCSI_TRACE
	puts_("[scsi] open unit "); hex(unit, 2); puts_("\n");
#endif
	if (!u) { IO_ERROR(io) = (u8)-1; L32(io + 20) = 0; return; }
	IO_UNIT(io) = (u32)u;
	L32(io + 20) = base;                             /* io_Device */
	IO_ERROR(io) = 0;
	u->opencnt++;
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

/* Every request runs in the device task (own 8 KB stack): BeginIO is called on the caller's stack,
 * and a filesystem handler gets only dn_StackSize = 600 bytes from MakeDosNode (expansion/disks.asm).
 * Kickstart's scsi.device works the same way (scsidisk/iotask.asm). */
static void perform(u32 io);

void dev_beginio_c(u32 base, u32 io)
{
	(void)base;
	B8(io + 8) = 5;                                   /* NT_MESSAGE */
	IO_FLAGS(io) &= (u8)~1;                           /* not quick: replied by the task */
	PutMsg(devb->port, io);
}

/* AbortIO: only pending TD_ADDCHANGEINT requests wait in the device; they are replied with
 * IOERR_ABORTED. Everything else completes in the device task without waiting. */
u32 dev_abortio_c(u32 base, u32 io)
{
	int k, j;
	(void)base;
	Forbid();
	for (k = 0; k < NUNITS; k++) for (j = 0; j < NCHGINT; j++)
		if (devb->u[k].chgint[j] == io) {
			devb->u[k].chgint[j] = 0;
			devb->nchg--;
			IO_ERROR(io) = (u8)-2;
			Permit();
			ReplyMsg(io);
			return 0;
		}
	Permit();
	return 0;
}

#define OpenDevice(n, un, req, fl) call(SYSBASE, -444, (un), (fl), (u32)(n), (u32)(req), 0)
#define SendIO(req)                call(SYSBASE, -462, 0, 0, 0, (u32)(req), 0)


/* Change interrupts: every CHG_POLL_SECS while any TD_ADDCHANGEINT request is pending, the medium of
 * its unit is checked, and each interrupt of a unit whose change count moved is Cause()d. */
static void poll_changes(void)
{
	int k, j;
	for (k = 0; k < NUNITS; k++) {
		struct unit *u = &devb->u[k];
		u32 ints[NCHGINT];
		int n = 0;
		for (j = 0; j < NCHGINT; j++) if (u->chgint[j]) n++;
		if (!n) continue;
		check_media(u);
		if (u->changenum == u->notified) continue;
		u->notified = u->changenum;
		Forbid();
		for (j = 0; j < NCHGINT; j++) ints[j] = u->chgint[j] ? IO_DATA(u->chgint[j]) : 0;
		Permit();
		for (j = 0; j < NCHGINT; j++) if (ints[j]) Cause(ints[j]);
	}
}

void scsi_task(void)
{
	u32 tr = (u32)devb->treq;
	if (!devb->timer_open)
		devb->timer_open = OpenDevice("timer.device", 1 /* UNIT_VBLANK */, tr, 0) == 0 ? 1 : 2;
	for (;;) {
		u32 io, sigs = Wait((1u << TASK_SIGBIT) | (1u << TIMER_SIGBIT));
		if ((sigs & (1u << TIMER_SIGBIT)) && GetMsg(devb->tport)) {
			devb->timer_busy = 0;
			poll_changes();
		}
		while ((io = GetMsg(devb->port)) != 0)
			perform(io);
		if (devb->timer_open == 1 && !devb->timer_busy && devb->nchg) {
			W16(tr + 28) = 9;                         /* TR_ADDREQUEST */
			L32(tr + 32) = CHG_POLL_SECS; L32(tr + 36) = 0;   /* tr_time */
			devb->timer_busy = 1;
			SendIO(tr);
		}
	}
}

/* HD_SCSICMD with blind transfer: a READ or WRITE (6), (10) or (12) to a block device (peripheral type 0,
 * 5 or 7) whose scsi_Length is exactly the blocks the command names. Anything else, a DaynaPORT (type 3)
 * among them, moves polled, so the target's own length decides (scsi_Actual). Sent once either way. */
static int blind_cdb(struct unit *u, const u8 *c, u32 clen, u32 len)
{
	u32 n;
	if (u->polled || (u->type != 0 && u->type != 5 && u->type != 7) || !u->bsize) return 0;
	if ((c[0] == 0x08 || c[0] == 0x0A) && clen >= 6) n = c[4] ? c[4] : 256;
	else if ((c[0] == 0x28 || c[0] == 0x2A) && clen >= 10) n = ((u32)c[7] << 8) | c[8];
	else if ((c[0] == 0xA8 || c[0] == 0xAA) && clen >= 12) n = ((u32)c[6] << 24) | ((u32)c[7] << 16) | ((u32)c[8] << 8) | c[9];
	else return 0;
	return n && n <= (0xFFFFFFFFu >> u->bshift) && n << u->bshift == len;
}

static void perform(u32 io)
{
	struct unit *u = (struct unit *)IO_UNIT(io);
	int err = 0;
	u32 act = 0;
	u16 cmd = IO_COMMAND(io);
	switch (cmd) {
	case 2: case 3:                                   /* CMD_READ, CMD_WRITE */
	case 24: case 25: {                               /* TD_READ64, TD_WRITE64 (high word in io_Actual) */
		u32 m = u->bsize - 1, hi = cmd >= 24 ? IO_ACTUAL(io) : 0, b512 = (IO_OFFSET(io) >> 9) | (hi << 23), wr = cmd == 3 || cmd == 25;
		if ((hi >> 9) || ((IO_OFFSET(io) | IO_LENGTH(io)) & 511)) { err = 26 /* TDERR_SeekError */; break; }
		/* a Mac partition unit takes writes inside its volume only, and never to block 1, which it shows
		 * as a partition map (make_pm) */
		if (wr && (u->type == 5 || (u->macpart && (b512 < 2 || b512 < u->hstart || (IO_LENGTH(io) >> 9) > u->hcount ||
		    b512 - u->hstart > u->hcount - (IO_LENGTH(io) >> 9))))) { err = 28 /* TDERR_WriteProt */; break; }
		if (u->removable && !u->media) check_media(u);
		if (u->removable && !u->media) { err = 29 /* TDERR_DiskChanged */; break; }
		if ((IO_OFFSET(io) | IO_LENGTH(io)) & m) {
			/* 512-byte blocks on a drive with larger blocks: an AmigaDOS partition there */
			err = rw512(u, (int)wr, b512, IO_LENGTH(io) >> 9, (u8 *)IO_DATA(io), &act);
			break;
		}
		{
			u32 lba = b512 >> (u->bshift - 9), n = IO_LENGTH(io) >> u->bshift, have = n;
			/* CD-ROM: blocks past the end of the disc read as zeros. CD filesystems read ahead in
			 * fixed chunks (CDVDFS 1.10 cdrom.c Read_Chunk: 16 blocks = 32 KB at a time) and fail
			 * the whole chunk when the drive rejects a READ that runs past the last block (sense
			 * ILLEGAL REQUEST, LBA out of range), e.g. on a disc smaller than 32 blocks or for the
			 * last chunk of a disc. */
			if (u->type == 5 && u->blocks && lba + n > u->blocks) {
				u8 *z;
				u32 i;
				have = lba < u->blocks ? u->blocks - lba : 0;
				z = (u8 *)IO_DATA(io) + (have << u->bshift);
				for (i = 0; i < ((n - have) << u->bshift); i++) z[i] = 0;
				act = (n - have) << u->bshift;
			}
			/* whole logical blocks: a read of a drive with larger blocks takes what the window of rw512
			 * holds from there; a write drops the window (in rw512) */
			if (have) err = rw512(u, (int)wr, lba << (u->bshift - 9), have << (u->bshift - 9), (u8 *)IO_DATA(io), &act);
			if (!err && !wr && !hi) patch_map(u, IO_OFFSET(io), IO_LENGTH(io), (u8 *)IO_DATA(io));
		}
		break;
	}
	case 22: {                                        /* TD_GETGEOMETRY (devices/trackdisk.h DriveGeometry) */
		u32 g = IO_DATA(io), bpt = 32, n;
		if (u->removable) check_media(u);
		n = (u->removable && !u->media) ? 0 : u->blocks;
		while (bpt > 1 && n % bpt) bpt >>= 1;
		L32(g + 0) = u->bsize; L32(g + 4) = n; L32(g + 8) = n / bpt; L32(g + 12) = bpt;
		L32(g + 16) = 1; L32(g + 20) = bpt; L32(g + 24) = MEMF_PUBLIC;
		B8(g + 28) = u->type; B8(g + 29) = u->removable ? 1 : 0;   /* DGF_REMOVABLE */
		W16(g + 30) = 0;
		act = 32;
		break;
	}
	case 28: {                                        /* HD_SCSICMD: struct SCSICmd */
		/* scsi_Data +0, scsi_Length +4, scsi_Actual +8, scsi_Command +12, scsi_CmdLength +16,
		 * scsi_CmdActual +18, scsi_Flags +20, scsi_Status +21, scsi_SenseData +22,
		 * scsi_SenseLength +26, scsi_SenseActual +28 (devices/scsidisk.h). One attempt only
		 * (scsi_once, no retry). With SCSIF_AUTOSENSE the sense data goes straight into
		 * scsi_SenseData; a scsi_SenseLength below 18 reads the 18 bytes of fixed-format sense
		 * into a local buffer first, so note_sense sees key and ASC and a CD-ROM medium change
		 * reported to a SCSI-direct caller is counted for TD_CHANGENUM as well. */
		u32 sc = IO_DATA(io), a = 0, sa = 0, slen, i;
		u16 clen;
		u8 st = 0xff, fl, sense[18], *sb = 0;
		int r;
		if (!sc || IO_LENGTH(io) < 30 || (clen = W16(sc + 16)) == 0 || clen > 16) { err = -4 /* IOERR_BADLENGTH */; break; }
		if (u->macpart) { err = -3 /* IOERR_NOCMD */; break; }   /* the view of one volume of a disk: no raw commands */
		win_drop(u);                                             /* the command may write or change the medium */
		fl = B8(sc + 20);
		slen = W16(sc + 26);
		if (slen > 255) slen = 255;
		W16(sc + 28) = 0;
		if ((fl & 2) && L32(sc + 22) && slen)                     /* SCSIF_AUTOSENSE */
			sb = slen < 18 ? sense : (u8 *)L32(sc + 22);
		r = scsi_once(u, (const u8 *)L32(sc + 12), clen, (u8 *)L32(sc + 0), L32(sc + 4), &a, &st,
		              sb, sb == sense ? 18 : slen, &sa, ((fl & 1) ? DIR_IN : DIR_OUT) |   /* SCSIF_READ : SCSIF_WRITE */
		              (blind_cdb(u, (const u8 *)L32(sc + 12), clen, L32(sc + 4)) ? DIR_BLIND : 0));
		if (sa) {
			note_sense(u, sb, sa);
			if (sa > slen) sa = slen;
			if (sb == sense) for (i = 0; i < sa; i++) B8(L32(sc + 22) + i) = sense[i];
			W16(sc + 28) = (u16)sa;
		}
#ifdef SCSI_TRACE
		{
			const u8 *c = (const u8 *)L32(sc + 12);
			u32 k;
			puts_("[scsi] HD_SCSICMD id "); hex((u32)u->id & 0xff, 2); puts_(" cdb");
			for (k = 0; k < clen; k++) { puts_(" "); hex(c[k], 2); }
			puts_(" fl "); hex(fl, 2); puts_(" len "); hex(L32(sc + 4), 4); puts_(" act "); hex(a, 4);
			puts_(" st "); hex(st, 2); puts_(" r "); hex((u32)r & 0xff, 2); puts_(" sense "); hex(sa, 2); puts_("\n");
		}
#endif
		L32(sc + 8) = a; W16(sc + 18) = clen; B8(sc + 21) = st;
		err = r == E_NOTARGET ? 44 /* HFERR_SelTimeout */ : r ? 42 /* HFERR_Phase */ : st ? 45 /* HFERR_BadStatus */ : 0;
		act = 30;                                 /* sizeof(struct SCSICmd) */
		break;
	}
	case 20: {                                        /* TD_ADDCHANGEINT: kept until TD_REMCHANGEINT/AbortIO */
		int j;
		Forbid();
		for (j = 0; j < NCHGINT && u->chgint[j]; j++) ;
		if (j < NCHGINT) { u->chgint[j] = io; u->notified = u->changenum; devb->nchg++; }
		Permit();
		if (j < NCHGINT) return;
		err = -3;
		break;
	}
	case 21: {                                        /* TD_REMCHANGEINT: the request given to TD_ADDCHANGEINT */
		int j;
		Forbid();
		for (j = 0; j < NCHGINT; j++) if (u->chgint[j] == io) { u->chgint[j] = 0; devb->nchg--; }
		Permit();
		break;
	}
	case 13:                                          /* TD_CHANGENUM */
		check_media(u);
		act = u->changenum;
		break;
	case 14:                                          /* TD_CHANGESTATE: 0 = medium present */
		check_media(u);
		act = (u->removable && !u->media) ? 1 : 0;
		break;
	case 15: act = u->type == 5 ? 1 : 0; break;       /* TD_PROTSTATUS: a CD-ROM is write protected */
	case 17:                                          /* TD_EJECT: io_Length != 0 eject, 0 load (START STOP UNIT LoEj) */
		if (u->removable) {
			u8 cdb[6] = { 0x1B, 0, 0, 0, 0, 0 }, st;
			u32 a;
			cdb[4] = IO_LENGTH(io) ? 0x02 : 0x03;
			if (do_scsi_u(u, cdb, 6, 0, 0, &a, &st) || st) err = 45;
			check_media(u);
		}
		break;
	case 0: case 4: case 5: case 9: case 10: case 11: case 12: break;
	default: err = -3;                                /* IOERR_NOCMD */
	}
	IO_ERROR(io) = (u8)err;
	IO_ACTUAL(io) = act;
	ReplyMsg(io);
}

/* ---------------- init: device, bus scan, boot nodes ---------------- */
extern u32 dev_vectors[];
extern u8 diag_area[];

static u8 blk[512];

/* Mount blocks [start, start+count) of unit id as DHn. Geometry: cylinders of a power of two blocks that
 * divides both start and count (tracks of up to 32 blocks), so LowCyl/HighCyl land exactly on the
 * partition. */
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
	if (rw512(&devb->u[id], 0, start + (count + 1) / 2, 1, rb, &act)) return 0;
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
	u32 exp, dn, cd, cyl = 2048, bpt, blocks = count, i;
	exp = call(SYSBASE, -552, 0, 0, 0, (u32)"expansion.library", 0);
	if (!exp) return 0;
	/* blocks per cylinder: the largest power of two up to 2048 that divides start and count; FFS of
	 * Kickstart 3.1 multiplies the cylinder count with MULU.W (fs/init.asm: (UpperCyl - LowerCyl + 1)
	 * * secspercyl), so a partition has at most 65535 cylinders (64 GB at 2048 blocks a cylinder) */
	while (cyl > 1 && ((blocks % cyl) || (start % cyl))) cyl >>= 1;
	bpt = cyl > 32 ? 32 : cyl;
	dosname[0] = 'D'; dosname[1] = 'H'; dosname[2] = (char)('0' + n); dosname[3] = 0;
	for (i = 0; i < 24; i++) pkt[i] = 0;
	pkt[0] = (u32)dosname; pkt[1] = (u32)devname; pkt[2] = (u32)id; pkt[3] = 0;
	pkt[4 + 0] = 16;              /* de_TableSize: through de_DosType (BootPoint boot, not BootBlocks) */
	pkt[4 + 1] = 128;             /* de_SizeBlock (longs) */
	pkt[4 + 3] = cyl / bpt;       /* de_Surfaces */
	pkt[4 + 4] = 1;               /* de_SectorPerBlock */
	pkt[4 + 5] = bpt;             /* de_BlocksPerTrack */
	pkt[4 + 6] = 2;               /* de_Reserved */
	pkt[4 + 9] = start / cyl;     /* de_LowCyl */
	pkt[4 + 10] = (start + blocks) / cyl - 1;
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

/* Mac partition unit 8 + k for the k-th Mac volume found at boot: an Apple_HFS or Apple_HFSX partition of
 * a disk's partition map, or a disk that is one bare volume. Block 2 of the volume holds the HFS master
 * directory block ('BD') or the HFS+ volume header ('H+', 'HX': Apple TN1150). */
static void add_macpart(int id, u32 start, u32 count)
{
	struct unit *p, *d = &devb->u[id];
	u32 i;
	u8 mdb[512];
	u32 a = 0;
	if (devb->nmac >= NMACPART) return;
	if (rw_blocks(id, 0, start + 2, 1, mdb, &a) || !((mdb[0] == 'B' && mdb[1] == 'D') || (mdb[0] == 'H' && (mdb[1] == '+' || mdb[1] == 'X')))) return;
	p = &devb->u[8 + devb->nmac];
	p->id = (s8)id; p->present = 1; p->type = 0; p->removable = 0; p->media = 1;
	p->bsize = 512; p->bshift = 9; p->blocks = d->blocks; p->start = 0;
	p->hstart = start; p->hcount = count; p->macpart = 1;
	for (i = 0; mdb[0] == 'B' && i < 27 && mdb[36 + 1 + i] && i < mdb[36]; i++)   /* drVN: Pascal string at +36 */
		p->vendor[i] = (char)((mdb[37 + i] >= 32 && mdb[37 + i] < 127) ? mdb[37 + i] : '?');
	p->vendor[i] = 0;
	puts_("[scsi] unit "); hex(8 + devb->nmac, 2); puts_(mdb[0] == 'B' ? " = HFS volume '" : " = HFS+ volume '"); puts_(p->vendor); puts_("' on id ");
	hex((u32)id, 1); puts_(" start "); hex(start, 8); puts_(" "); hex(count, 8); puts_(" blocks\n");
	devb->nmac++;
}

/* the SCSI part of the capability table (caps.h), when stage 2 handed one over: the IDs with a device,
 * their peripheral types, and the DaynaPORT network devices (INQUIRY type 3, vendor "Dayna") */
static void caps_scsi(void)
{
	volatile u32 *c = (volatile u32 *)CAPS_ADDR;
	u32 i, ids = 0, types = 0xFFFFFFFF, net = 0;
	if (c[CAPS_ID] != CAPS_MAGIC) return;
	for (i = 0; i < 7; i++) {
		struct unit *u = &devb->u[i];
		const char *v = u->vendor;
		if (!u->present) continue;
		ids |= 1u << i;
		types = (types & ~(15u << (4 * i))) | ((u32)(u->type & 15) << (4 * i));
		while (*v == ' ') v++;
		if (u->type == 3 && v[0] == 'D' && v[1] == 'a' && v[2] == 'y' && v[3] == 'n' && v[4] == 'a') net |= 1u << i;
	}
	c[CAPS_SCSI] = CAPS_SCSI_FILLED | ids; c[CAPS_SCSITYPES] = types; c[CAPS_SCSINET] = net;
}

COLD void scsi_init(void)
{
	u32 base, i;
	int ndh = 0, pass;
	base = call(SYSBASE, -84, sizeof(struct dev), 0, (u32)dev_vectors, 0, 0);   /* MakeLibrary */
	if (!base) { puts_("[scsi] MakeLibrary failed\n"); return; }
	devb = (struct dev *)base;
	B8(base + 8) = 3;                                     /* NT_DEVICE */
	L32(base + 10) = (u32)devname;
	B8(base + 14) = 6;                                    /* LIBF_SUMUSED | LIBF_CHANGED */
	W16(base + 20) = 40; W16(base + 22) = 3;
	L32(base + 24) = (u32)devid;
	call(SYSBASE, -558, 0, 0, (u32)devb->sem, 0, 0);      /* InitSemaphore */
	esp_init();
	{
		struct unit *s = &devb->u[7];             /* no-drive stand-in for unit 7 */
		s->id = -1; s->present = 1; s->type = 5; s->removable = 1; s->bsize = 2048; s->bshift = 11;
		devb->cdunit = 7;
	}
	for (i = 0; i < 7; i++) {
		probe((int)i);
		if (devb->u[i].present) {
			puts_("[scsi] id "); hex(i, 1); puts_(" type "); hex(devb->u[i].type, 2); puts_(" '"); puts_(devb->u[i].vendor);
			puts_("' "); hex(devb->u[i].blocks, 8); puts_(" x "); hex(devb->u[i].bsize, 4);
			if (devb->u[i].removable) puts_(devb->u[i].media ? " removable, medium present" : " removable, no medium");
			puts_("\n");
			if (devb->u[i].type == 5 && devb->cdunit == 7) {
				devb->cdunit = (s8)i;
				puts_("[scsi] unit 7 = CD-ROM drive at id "); hex(i, 1); puts_("\n");
			}
		}
	}
	caps_scsi();
	{
		/* device task: struct Task + MsgPort (exec/tasks.i, ports.i), started with AddTask */
		u32 t = (u32)devb->task, p = (u32)devb->port, stk = AllocMem(TASK_STACK, MEMF_PUBLIC | MEMF_CLEAR);
		extern void scsi_task_entry(void);
		B8(t + 8) = 1;                                /* NT_TASK */
		B8(t + 9) = 10;                               /* priority */
		L32(t + 10) = (u32)devname;
		L32(t + 18) = 0x0000FFFF | (1u << TASK_SIGBIT) | (1u << TIMER_SIGBIT);   /* tc_SigAlloc */
		W16(t + 34) = 0x8000;                         /* tc_TrapAlloc */
		L32(t + 58) = stk; L32(t + 62) = stk + TASK_SIGBIT * 0 + TASK_STACK; L32(t + 54) = stk + TASK_STACK;
		L32(t + 74) = t + 78; L32(t + 78) = 0; L32(t + 82) = t + 74; B8(t + 86) = 10;  /* tc_MemEntry NewList */
		B8(p + 8) = 4;                                /* NT_MSGPORT */
		L32(p + 10) = (u32)devname;
		B8(p + 14) = 0;                               /* PA_SIGNAL */
		B8(p + 15) = TASK_SIGBIT;
		L32(p + 16) = t;
		L32(p + 20) = p + 24; L32(p + 24) = 0; L32(p + 28) = p + 20; B8(p + 32) = 5;    /* mp_MsgList NewList */
		p = (u32)devb->tport;
		B8(p + 8) = 4; L32(p + 10) = (u32)devname; B8(p + 14) = 0; B8(p + 15) = TIMER_SIGBIT; L32(p + 16) = t;
		L32(p + 20) = p + 24; L32(p + 24) = 0; L32(p + 28) = p + 20; B8(p + 32) = 5;
		B8((u32)devb->treq + 8) = 5;                  /* NT_MESSAGE */
		L32((u32)devb->treq + 14) = p;                /* mn_ReplyPort */
		W16((u32)devb->treq + 18) = 40;               /* mn_Length: sizeof(struct timerequest) */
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
		if (!u->present || (u->type != 0 && u->type != 5) || !u->bsize) continue;
		if (u->type == 5 && !u->media) continue;
		if (u->blocks == 1760 && u->bsize == 512) continue;   /* an ADF image: a floppy disk (cart/floppy/trackdisk.c) */
		if (rw512(u, 0, 0, 1, blk, &act)) continue;
		if (blk[0] == 'D' && blk[1] == 'O' && blk[2] == 'S') {
			ndh += mount_part((int)i, 0, u->blocks << (u->bshift - 9), ((u32)blk[0] << 24) | ((u32)blk[1] << 16) | ((u32)blk[2] << 8) | blk[3], ndh);
		} else if (blk[0] == 'E' && blk[1] == 'R') {
			/* Apple Partition Map (Inside Macintosh: Devices): entries from block 1, pmSig "PM",
			 * pmMapBlkCnt +4, pmPyPartStart +8, pmPartBlkCnt +12, pmParType +48, in the drive's
			 * logical blocks; on a CD-ROM the map of 2048-byte blocks (entry k at byte 2048 k, as Mac OS
			 * CDs and the install CD (mkcd.py) have it), whatever block size the drive is set to. mu =
			 * 512-byte blocks per map block. Mount every "AOS31_FFS" partition whose first block is
			 * an AmigaDOS boot block. */
			u32 nmap = 1, k, mu = u->type == 5 ? 4 : 1u << (u->bshift - 9);
			for (k = 1; k <= nmap && k < 64; k++) {
				static const char want[] = "AOS31_FFS";
				u32 a2 = 0, st, cnt, j;
				int match = 1;
				if (rw512(u, 0, k * mu, 1, blk, &a2) || blk[0] != 'P' || blk[1] != 'M') break;
				nmap = ((u32)blk[4] << 24) | ((u32)blk[5] << 16) | ((u32)blk[6] << 8) | blk[7];
				st = (((u32)blk[8] << 24) | ((u32)blk[9] << 16) | ((u32)blk[10] << 8) | blk[11]) * mu;
				cnt = (((u32)blk[12] << 24) | ((u32)blk[13] << 16) | ((u32)blk[14] << 8) | blk[15]) * mu;
				for (j = 0; j < sizeof want; j++) if (blk[48 + j] != (u8)want[j]) { match = 0; break; }
				if (!match) {
					static const char hfs[] = "Apple_HFS";
					for (j = 0; j < sizeof hfs - 1; j++) if (blk[48 + j] != (u8)hfs[j]) break;
					if (j == sizeof hfs - 1 && (!blk[57] || (blk[57] == 'X' && !blk[58])) && u->type == 0 && u->bsize == 512) add_macpart((int)i, st, cnt);
					continue;
				}
				a2 = 0;
				if (rw512(u, 0, st, 1, blk, &a2)) continue;
				if (blk[0] == 'D' && blk[1] == 'O' && blk[2] == 'S')
					ndh += mount_part((int)i, st, cnt, ((u32)blk[0] << 24) | ((u32)blk[1] << 16) | ((u32)blk[2] << 8) | blk[3], ndh);
				else { puts_("[scsi] id "); hex(i, 1); puts_(": AOS31_FFS partition without a DOS boot block\n"); }
			}
		} else if (u->type == 5) {
			continue;                                     /* a CD for a CD filesystem (unit 7) */
		} else if (rw_blocks((int)i, 0, 2, 1, blk, &act) == 0 && ((blk[0] == 'B' && blk[1] == 'D') || (blk[0] == 'H' && (blk[1] == '+' || blk[1] == 'X')))) {
			add_macpart((int)i, 0, u->blocks);
		} else {
			rw_blocks((int)i, 0, 0, 1, blk, &act);
			puts_("[scsi] id "); hex(i, 1); puts_(": block 0 '"); 
			{ char t[5]; u32 k; for (k = 0; k < 4; k++) t[k] = (char)((blk[k] >= 32 && blk[k] < 127) ? blk[k] : '.'); t[4] = 0; puts_(t); }
			puts_("' not an AmigaDOS volume (RDB/APM not handled yet)\n");
		}
	}
}
/* Block I/O for the machine reports (crash.c, diagrun.c): straight to the 53C96, not through the device
 * task, so it works while DOS or the system is dead. The bus is free when no request holds the
 * device's semaphore (exec/semaphores.i: ss_QueueCount at +44 is -1 when nobody holds or waits for it):
 * every 53C96 command of this file runs under it (scsi_once). Otherwise -1, unless force (the holder is
 * taken as dead: the chip is reset first). Callers run at IPL 7 or in the VIA1 tick, so no task
 * starts a command in between. A CHECK CONDITION (unit attention) is cleared with REQUEST SENSE and
 * the command sent again. Returns 0, -1 bus in use, -2 SCSI error. */
int scsi_raw(int id, int write, u32 lba, u32 n, u8 *buf, int force)
{
	u8 cdb[10], st, sense[18];
	u32 act, t;
	if (devb && !force && (s16)W16((u32)devb->sem + 44) >= 0) return -1;
	if (!esp_ok || force) esp_init();
	for (t = 0; t < 3; t++) {
		u32 i;
		for (i = 0; i < 10; i++) cdb[i] = 0;
		cdb[0] = write ? 0x2A : 0x28;
		cdb[2] = (u8)(lba >> 24); cdb[3] = (u8)(lba >> 16); cdb[4] = (u8)(lba >> 8); cdb[5] = (u8)lba;
		cdb[7] = (u8)(n >> 8); cdb[8] = (u8)n;
		if (esp_cmd_dir(id, cdb, 10, buf, n * 512, &act, &st, DIR_ANY)) return -2;
		if (st == 0) return 0;
		if (st != 2) return -2;
		{ u8 rs[6] = { 0x03, 0, 0, 0, 18, 0 }, st2; (void)esp_cmd_dir(id, rs, 6, sense, 18, &act, &st2, DIR_IN); }
	}
	return -2;
}

/* One command for the diagnostic run (diagrun.c, from the Early Startup Control: a task, DOS not
 * started): under the device's semaphore when the device exists, straight to the chip before. A CHECK
 * CONDITION is answered with REQUEST SENSE and the command sent once more. Returns 0 and the status
 * byte in *st, or E_*. */
int scsi_diag(int id, const u8 *cdb, int clen, u8 *buf, u32 len, u8 *st)
{
	u32 act;
	int r, t;
	if (!devb) { if (!esp_ok) esp_init(); return esp_cmd_dir(id, cdb, clen, buf, len, &act, st, DIR_ANY); }
	for (t = 0; t < 2; t++) {
		u8 sense[18];
		u32 sa;
		r = scsi_once(&devb->u[id & 7], cdb, clen, buf, len, &act, st, sense, 18, &sa, DIR_ANY);
		if (r || *st != 2) break;
	}
	return r;
}

/* diagnostic table part (diag.h) */
#include "diag.h"
static const struct dx_ent dx_scsi[] = { DX_V(D_ESP_OK, esp_ok, DG_SCSI), DX_V(D_NBOOTVOL, nbootvol, DG_SCSI) };
const struct dx_part dx_part_scsi = { dx_scsi, DX_N(dx_scsi) };
