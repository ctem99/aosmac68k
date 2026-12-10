/* Floppy drive model and the disk hardware a program sees (cart/floppy/fd.h).
 *
 * Lines (HRM "Disk Subsystem", 8520 port bits; WinUAE disk.cpp for the drive behaviour):
 *  CIA-B PRB (outputs): bit 7 /MTR, 6-3 /SEL3-/SEL0, 2 /SIDE, 1 DIR, 0 /STEP.
 *    The motor state is latched by a drive at the falling edge of its /SELn. A step pulse moves the
 *    heads of the selected drives one cylinder on its rising edge, outward (towards cylinder 0) with
 *    DIR = 1, and resets the /CHNG latch of a drive that holds a disk. /SIDE low = upper head (1).
 *  CIA-A PRA (inputs): bit 5 /RDY, 4 /TK0, 3 /WPRO, 2 /CHNG, active low, driven by the selected
 *    drives only (wired OR of the active levels). With the motor off, /RDY carries the drive ID one
 *    bit per selection (disk.resource readID); a 3.5" DD drive answers all ones (DRT_AMIGA), so /RDY
 *    is low for every bit. With the motor on, /RDY is low while a disk spins. /WPRO is low for a
 *    protected disk and with no disk; /CHNG is low from the removal of a disk until a step pulse
 *    with a disk in the drive.
 *  CIA-B ICR FLG: the index pulse of a selected drive with motor and disk, once a revolution
 *    (200 ms, 300 rpm).
 * Paula disk DMA (HRM "Disk Subsystem": DSKLEN, DSKSYNC, ADKCON, DSKBYTR):
 *  DSKLEN: bit 15 DMAEN, 14 WRITE, 13-0 length in words. DMA starts on the second consecutive write
 *    with DMAEN set; a write with DMAEN clear stops it. It runs while DMACON DMAEN and DSKEN are set.
 *  ADKCON WORDSYNC (bit 10): a read starts after the next DSKSYNC word; the sync word itself is not
 *    stored. Every DSKSYNC word that passes raises INTREQ DSKSYN (bit 12); the end of the block
 *    raises DSKBLK (bit 1). DSKPT advances with the transfer. FAST, MSBSYNC and the precompensation
 *    bits have no effect on these tracks (always 2 us MFM cells).
 *  DSKBYTR: BYTEREADY, DMAON, DISKWRITE, WORDEQUAL and the byte under the head, set every tick.
 * Rotation: one position for all drives, advancing in real time (FD_TRACK_WORDS words per 200 ms).
 * A DMA transfer runs FD_BURST words per VIA tick (255 us), about 60 times the speed of a real
 * drive: a full track (7680 words) takes 4 ticks. Trackloaders time out on CPU-speed loops tuned for
 * a 7 MHz 68000 (Laser Squad's boot block: 393216 polls of INTREQR, about 45 ms on a 68040, where a
 * real drive needs about 450 ms for the sync and the track), so real-time DMA would never finish
 * in time on this CPU. A sync search ends within the tick. The disk under the head moves on with the
 * transfer. Writes land in the track's MFM buffer; at the end of the block the track is decoded
 * (mfm.c), and every sector with a correct header and sum goes into the image. */
#include "fd.h"

#define FD_BURST 2048                   /* DMA words per VIA tick */
/* rotation in words, 16.16 fixed point: 6250 words per 156672 VIA clocks (783360 Hz x 0.2 s) */
#define ROT_PER_CLOCK 2615u             /* 6250 * 65536 / 156672 = 2614.6 */
#define ROT_END ((u32)FD_TRACK_WORDS << 16)

struct fdrive fd[FD_UNITS];
u8 *fd_spare;
u8 fd_spare_kept;
volatile u32 fd_dma_c, fd_wdma_c, fd_steps_c;

static u8 sel_mask;                     /* drives selected now (bit n = DFn) */
static u8 prb_last = 0xFF;
static u8 side_line;                    /* 1 = upper head */
static u32 rot_fx;
static u16 dsklen_prev;
static struct {
	u8 on, write, waitsync, unit;
	u32 ptr, left, pos;
} dma;

extern void pra_apply(void);            /* vecs.c: CIA-A PRA input bits from the pins */

/* ---------------- tracks ---------------- */
static int head_track(const struct fdrive *f) { return f->cyl * 2 + f->side; }

static u8 dirty_m;                     /* units with mfm_dirty set: fd_tick looks at none while it is 0 */
static void commit(struct fdrive *f)    /* decode a written track into the image */
{
	u16 found[FD_SECS];
	int t = f->mfm_track, n;
	f->mfm_dirty = 0;
	dirty_m &= (u8)~(1u << (f - fd));
	if (t < 0 || t >= FD_TRACKS || !f->inserted || !f->adf || f->wprot) return;
	n = mfm_decode_track(f->mfm, f->adf + t * FD_TRACK_SIZE, t, found);
	if (n && !f->modified) { f->modified = 1; fd_handoff_write((int)(f - fd)); }   /* kept as modified across a ColdReboot */
	if (n != FD_SECS) { puts_("[fd] track "); dec_((u32)t); puts_(": "); dec_((u32)n); puts_(" of 11 sectors written to the image\n"); }
}

static u16 *track_of(struct fdrive *f)  /* the MFM of the track under the head */
{
	int t = head_track(f);
	if (!f->mfm) return 0;
	if (f->mfm_track != t) {
		if (f->mfm_dirty) commit(f);
		if (t < FD_TRACKS && f->inserted && f->adf) mfm_encode_track(f->mfm, f->adf + t * FD_TRACK_SIZE, t);
		else mfm_unformatted(f->mfm, t);
		f->mfm_track = (s16)t;
	}
	return f->mfm;
}

void fd_invalidate(int u, int track)
{
	if (fd[u].mfm_track == track && !fd[u].mfm_dirty) fd[u].mfm_track = -1;
}

void fd_set_track(int u, int track)
{
	fd[u].cyl = (u8)(track >> 1);
	fd[u].side = (u8)(track & 1);
}

u32 fd_rot_pos(void) { return rot_fx >> 16; }

/* TD_RAWREAD / TD_RAWWRITE (trackdisk.c), task context. flags: IOTDF_INDEXSYNC (bit 4) starts at
 * the index, IOTDF_WORDSYNC (bit 5) after the next $4489 (devices/trackdisk.h), else where the
 * disk is. */
static u32 raw_start(const u16 *t, int flags)
{
	int p;
	if (flags & 0x20) { p = mfm_find_sync(t, fd_rot_pos(), 0x4489); return p < 0 ? fd_rot_pos() : (u32)p; }
	if (flags & 0x10) return 0;
	return fd_rot_pos();
}
void fd_raw_read(int u, int track, u16 *dst, u32 words, int flags)
{
	struct fdrive *f = &fd[u];
	const u16 *t;
	u32 p, i;
	dev_enter();
	fd_set_track(u, track);
	t = track_of(f);
	if (t) {
		p = raw_start(t, flags);
		for (i = 0; i < words; i++) { dst[i] = t[p]; if (++p == FD_TRACK_WORDS) p = 0; }
		rot_fx = p << 16;
	}
	dev_leave();
}
void fd_raw_write(int u, int track, const u16 *src, u32 words, int flags)
{
	struct fdrive *f = &fd[u];
	u16 *t;
	u32 p, i;
	dev_enter();
	fd_set_track(u, track);
	t = track_of(f);
	if (t && f->inserted && !f->wprot) {
		p = raw_start(t, flags & 0x10);
		for (i = 0; i < words; i++) { t[p] = src[i]; if (++p == FD_TRACK_WORDS) p = 0; }
		rot_fx = p << 16;
		commit(f);
	}
	dev_leave();
}

/* the status overlay's floppy field (cart/vecs.c ovl_draw): (unit + 1) << 8 | cylinder of the first drive whose motor
 * runs, 0 for none */
u32 fd_lamp(void)
{
	int u;
	for (u = 0; u < FD_UNITS; u++) if (fd[u].present && fd[u].motor) return (u32)(u + 1) << 8 | fd[u].cyl;
	return 0;
}

/* ---------------- lines ---------------- */
u8 fd_pra(void)
{
	u8 v = 0x3C;
	int u;
	if (!sel_mask) return v;                             /* no drive selected: every line high */
	for (u = 0; u < FD_UNITS; u++) {
		struct fdrive *f = &fd[u];
		if (!f->present || !((sel_mask >> u) & 1)) continue;
		if (!f->motor || f->inserted) v &= (u8)~0x20;     /* /RDY: ID bit (DD: 1) or disk spinning */
		if (f->cyl == 0) v &= (u8)~0x10;                  /* /TK0 */
		if (!f->inserted || f->wprot) v &= (u8)~0x08;     /* /WPRO */
		if (f->chng) v &= (u8)~0x04;                      /* /CHNG */
	}
	return v;
}

void fd_prb(u8 out)
{
	u8 old = prb_last, sel = (u8)((~out >> 3) & 15);
	int u;
	prb_last = out;
	side_line = !(out & 0x04);
	for (u = 0; u < FD_UNITS; u++) {
		struct fdrive *f = &fd[u];
		if (!f->present || !((sel >> u) & 1)) continue;
		if (!((sel_mask >> u) & 1)) f->motor = !(out & 0x80);   /* falling edge of /SELn: motor latched */
		f->side = side_line;
		if (!(old & 1) && (out & 1)) {                         /* rising edge of /STEP */
			if (out & 0x02) { if (f->cyl) f->cyl--; }
			else if (f->cyl < FD_MAXCYL) f->cyl++;
			if (f->inserted) f->chng = 0;
			fd_steps_c++;
		}
	}
	sel_mask = sel;
	pra_apply();
}

/* ---------------- Paula disk DMA ---------------- */
#define DSKSYNC CR(0x07E)

void fd_dsklen(u16 v)
{
	u16 prev = dsklen_prev;
	int u;
	dsklen_prev = v;
	if (!(v & 0x8000)) { dma.on = 0; return; }
	if (!(prev & 0x8000)) return;
	dma.write = (v >> 14) & 1;
	dma.left = v & 0x3FFF;
	dma.ptr = CRL(0x020) & chip_mask;
	dma.unit = 0xFF;
	for (u = 0; u < FD_UNITS; u++)
		if (fd[u].present && ((sel_mask >> u) & 1)) { dma.unit = (u8)u; break; }
	dma.waitsync = !dma.write && (adkcon & 0x0400);
	dma.pos = fd_rot_pos();
	dma.on = 1;
	if (dma.write) fd_wdma_c++; else fd_dma_c++;
#ifdef FD_TRACE
	puts_("[fd] dma "); hex(v, 4); puts_(" ptr "); hex(dma.ptr, 6); puts_(" unit "); hex(dma.unit, 2); puts_(" pos "); hex(dma.pos, 8);
	puts_(" adk "); hex(adkcon, 4); puts_(" cyl "); dec_(dma.unit < 4 ? fd[dma.unit].cyl : 0); puts_(" side "); dec_(dma.unit < 4 ? fd[dma.unit].side : 0);
	puts_(" mfm "); hex(dma.unit < 4 ? (u32)fd[dma.unit].mfm : 0, 8); puts_("\n");
#endif
}

static void dma_done(void)
{
	dma.on = 0;
	intreq |= 0x0002;                       /* DSKBLK */
	CW(0x01E) = intreq;
	/* a loader runs the code it read: push the data cache, invalidate the instruction cache, as
	 * a real DMA write into memory leaves no stale cache line (tick context: supervisor) */
	__asm__ volatile("cpusha %%bc" ::: "memory");
}

static void dma_run(u32 budget)
{
	struct fdrive *f = dma.unit < FD_UNITS ? &fd[dma.unit] : 0;
	u16 *t = (f && f->motor && f->inserted) ? track_of(f) : 0;
	u16 sync = DSKSYNC;
	u32 n;
	if (dma.write) {
		int wr = t && !f->wprot;
		for (n = 0; n < budget && dma.left; n++, dma.left--) {
			u16 w = *(volatile u16 *)dma.ptr;
			dma.ptr = (dma.ptr + 2) & chip_mask;
			if (wr) t[dma.pos] = w;
			if (++dma.pos == FD_TRACK_WORDS) dma.pos = 0;
		}
		if (wr) { f->mfm_dirty = 1; dirty_m |= (u8)(1u << dma.unit); }
		if (!dma.left) { if (wr) commit(f); dma_done(); }
	} else {
		if (dma.waitsync) {
			int p = t ? mfm_find_sync(t, dma.pos, sync) : -1;
			if (p < 0) return;                       /* no sync on this track: never ends (as with no disk) */
			dma.pos = (u32)p;
			dma.waitsync = 0;
			intreq |= 0x1000;                        /* DSKSYN */
		}
		for (n = 0; n < budget && dma.left; n++, dma.left--) {
			u16 w = t ? t[dma.pos] : 0;
			*(volatile u16 *)dma.ptr = w;
			dma.ptr = (dma.ptr + 2) & chip_mask;
			if (w == sync) intreq |= 0x1000;
			if (++dma.pos == FD_TRACK_WORDS) dma.pos = 0;
		}
		if (!dma.left) dma_done();
	}
	CWL(0x020, dma.ptr);
	rot_fx = dma.pos << 16;
}

u8 fd_tick(u32 via_clocks)
{
	u8 flg = 0;
	int u;
	u32 pos;
	rot_fx += via_clocks * ROT_PER_CLOCK;
	if (rot_fx >= ROT_END) {                     /* index */
		rot_fx %= ROT_END;
		for (u = 0; u < FD_UNITS; u++)
			if (fd[u].present && ((sel_mask >> u) & 1) && fd[u].motor && fd[u].inserted) flg = 0x10;   /* ICR FLG */
	}
	if (!dev_lock) {
		if (dirty_m) for (u = 0; u < FD_UNITS; u++) if (fd[u].mfm_dirty && !(dma.on && dma.unit == u)) commit(&fd[u]);
		if (dma.on && (dmacon & 0x0210) == 0x0210) dma_run(FD_BURST);
	}
	pos = fd_rot_pos();
	{
		struct fdrive *f = dma.unit < FD_UNITS ? &fd[dma.unit] : 0;
		u16 w = (f && f->mfm && f->mfm_track >= 0) ? f->mfm[pos % FD_TRACK_WORDS] : 0;
		CW(0x01A) = (u16)(0x8000 | (dma.on ? 0x4000 : 0) | (dma.on && dma.write ? 0x2000 : 0) |
		                  (w == CR(0x07E) ? 0x1000 : 0) | (w >> 8));          /* DSKBYTR */
	}
	return flg;
}

/* ---------------- disks ---------------- */
void fd_insert(int u, u8 *adf, int wprot, int src, int srcid, const char *name, int kept)
{
	struct fdrive *f = &fd[u];
	int i;
	dev_enter();
	f->adf = adf; f->inserted = 1; f->wprot = (u8)(wprot != 0); f->modified = 0;
	f->src = (u8)src; f->srcid = (u8)srcid; f->kept = (u8)(kept != 0);
	f->mfm_track = -1; f->mfm_dirty = 0; dirty_m &= (u8)~(1u << u);
	f->counter++;
	f->place[0] = f->place[1] = f->place[2] = 0;
	for (i = 0; i < FD_NAME_LEN - 1 && name && name[i]; i++) f->name[i] = name[i];
	f->name[i] = 0;
	dev_leave();
	fd_handoff_write(u);
	pra_apply();
}

u8 *fd_eject(int u, int *kept)
{
	struct fdrive *f = &fd[u];
	u8 *b;
	dev_enter();
	b = f->adf;
	*kept = f->kept;
	f->adf = 0; f->inserted = 0; f->chng = 1; f->modified = 0; f->kept = 0;
	f->src = FD_SRC_NONE; f->name[0] = 0;
	f->mfm_track = -1; f->mfm_dirty = 0; dirty_m &= (u8)~(1u << u);
	f->counter++;
	dev_leave();
	fd_handoff_write(u);
	pra_apply();
	return b;
}

/* ---------------- FDINFO: the disks across a ColdReboot ----------------
 * In the handoff page ($F7F000-$F7FFFF: zeroed by the loader at every Mac startup, write-through,
 * kept by ColdReboot; chip.c mmu_enable), at $F7F400: [0] 'FDHO', [1] 1, then 32 longs per unit
 * from [4]: [0] flags (bit 0 disk inserted, bit 1 write protected, bit 2 the buffer at [1] is to be
 * kept, bit 3 modified, bits 8-11 source FD_SRC_*, bits 16-23 SCSI ID), [1] image buffer,
 * [2] ~(flags + buffer + unit + 'FD'), [3] change counter, [4..28] name (100 bytes), [29..31] the
 * place of its file (fdrive.place).
 * A buffer is kept only in Mac RAM that exec gets from add_fast_ram alone (2 MB to $A00000, from
 * 16 MB up): exec rebuilds chip RAM and its $C00000 memory at every cold start, and add_fast_ram
 * (vecs.c) leaves kept buffers out (fd_reserve). A disk whose buffer is not kept comes back from
 * its SCSI source; one read from a file is lost. */
#define FDINFO ((volatile u32 *)0x00F7F400)
#define FDI_MAGIC 0x4644484F           /* 'FDHO' */
#define FDI(u) (FDINFO + 4 + (u) * 32)

/* RAM that only add_fast_ram gives to exec: fast RAM from the end of chip RAM (2 MB or more) to
 * $A00000 and from 16 MB up (memmap.h) */
int fd_keepable(u32 b)
{
	return b >= chip_mask + 2 && (b + FD_ADF_SIZE <= 0x00A00000 || b >= 0x01000000);
}
static u32 fdi_check(int u) { return ~(FDI(u)[0] + FDI(u)[1] + (u32)u + 0x46440000u); }

void fd_handoff_write(int u)
{
	struct fdrive *f = &fd[u];
	volatile u32 *r = FDI(u);
	u32 fl = 0, i;
	if (FDINFO[0] != FDI_MAGIC) {
		for (i = 0; i < 4 + 32 * FD_UNITS; i++) FDINFO[i] = 0;
		FDINFO[0] = FDI_MAGIC; FDINFO[1] = 1;
	}
	if (f->inserted) {
		fl = 1 | (f->wprot ? 2 : 0) | (f->modified ? 8 : 0) | ((u32)f->src << 8) | ((u32)f->srcid << 16);
		if (fd_keepable((u32)f->adf)) fl |= 4;
	}
	r[0] = fl; r[1] = (u32)f->adf; r[3] = f->counter;
	for (i = 0; i < 25; i++) {
		const u8 *s = (const u8 *)f->name + 4 * i;
		r[4 + i] = ((u32)s[0] << 24) | ((u32)s[1] << 16) | ((u32)s[2] << 8) | (i == 24 ? 0 : s[3]);
	}
	for (i = 0; i < 3; i++) r[29 + i] = f->place[i];
	r[2] = fdi_check(u);
}

int fd_handoff_valid(void) { return FDINFO[0] == FDI_MAGIC && FDINFO[1] == 1; }
u32 fd_handoff_flags(int u) { return fd_handoff_valid() && FDI(u)[2] == fdi_check(u) ? FDI(u)[0] : 0; }
u8 *fd_handoff_buf(int u) { return (u8 *)FDI(u)[1]; }
const char *fd_handoff_name(int u) { return (const char *)(FDI(u) + 4); }
const u32 *fd_handoff_place(int u) { return (const u32 *)(FDI(u) + 29); }
void fd_set_place(int u, const u32 *place)
{
	int i;
	for (i = 0; i < 3; i++) fd[u].place[i] = place[i];
	fd_handoff_write(u);
}

/* HWINFO[17] bits 20-22: number of drives, 1-4; 0 (no setting) = 2 (bootcfg.h) */
#define HWINFO ((volatile u32 *)0x00F7F000)
int fd_drives_setting(void)
{
	u32 n = HWINFO[0] == 0x414F5348 && HWINFO[1] >= 3 ? (HWINFO[17] >> 20) & 7 : 0;
	return n >= 1 && n <= FD_UNITS ? (int)n : 2;
}

/* vecs.c add_fast_ram, resident init at priority 90 (before disk.resource, 70): the drives present
 * (disk.resource reads their IDs at its init) and the kept image buffers left out of exec's
 * memory. A record whose buffer is not mapped RAM loses its buffer. */
void fd_reserve(int (*mapped)(u32 lo, u32 hi), void (*res)(u32 lo, u32 hi))
{
	int u, n = fd_drives_setting();
	for (u = 0; u < FD_UNITS; u++) { fd[u].present = u < n; fd[u].chng = 1; fd[u].mfm_track = -1; }
	if (!fd_handoff_valid()) return;
	for (u = 0; u < FD_UNITS; u++) {
		u32 fl = fd_handoff_flags(u), b = (u32)fd_handoff_buf(u);
		if (!(fl & 4)) continue;
		if (u >= n || (b & 3) || !fd_keepable(b) || !mapped(b, b + FD_ADF_SIZE)) {
			puts_("[fd] DF"); dec_((u32)u); puts_(": image at $"); hex(b, 8); puts_(" not in mapped fast RAM\n");
			FDI(u)[0] = fl & ~4u; FDI(u)[2] = fdi_check(u);
			continue;
		}
		res(b, b + FD_ADF_SIZE);
		puts_("[fd] DF"); dec_((u32)u); puts_(": image kept at $"); hex(b, 8); puts_("\n");
	}
}
