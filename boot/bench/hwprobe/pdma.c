/* Hardware probe: PDMA set (HWProbe PDMA), analysis/gap-plan.md H4 (pitfalls.md R3, H1, H2; docs/diagnostics.md
 * "PDMA, EASC and NMI sets").
 * macscsi.device (cart/scsi.c) moves the blocks of an HD_SCSICMD READ or WRITE whose scsi_Length is exactly the
 * blocks the command names by blind transfer through the 53C96's pseudo-DMA port (blind_cdb, esp_blind: long
 * moves for a long-aligned buffer, word moves otherwise; the FIFO waited for at each 512-byte block); every other
 * HD_SCSICMD moves polled, one byte per Transfer Information command. A READ(10) with scsi_Length 2 bytes longer
 * is therefore the polled reference for the same blocks, independent of the port.
 * - Read compare: commands of 1-128 blocks spread over the whole disk, each read polled, by blind transfer into a
 *   long-aligned buffer and into a buffer at 2 mod 4, the two blind reads compared with the polled one. A disk,
 *   CD-ROM or optical drive (type 0, 5, 7) with blocks of 512, 1024 or 2048 bytes; at most 64 KB a command.
 * - Write compare (WRITE): patterns written by blind transfer (long and word moves in turn) to the scratch area of
 *   the boot disk (report table [6], [7]: the only blocks a HWProbe write test writes), read back polled and by
 *   blind transfer with the other move width, compared.
 * - Commands that end before their data: READ(10) (and with WRITE a WRITE(10)) past the last block, the
 *   following TEST UNIT READY and a compared read.
 * - The bus errors in the port loops during the set, resumed by the fix-up table (diag.h D_FIX_TEA; cart.S fix_tab, P2).
 * A data phase that ends inside a 512-byte block (pitfalls.md H1: a bus error in the port loop) cannot be
 * made with a BlueSCSI target: firmware v2026.08.17 sends data in whole sectors (src/BlueSCSI_disk.cpp
 * diskDataIn_callback, "Macintosh SCSI driver can get confused if pauses occur in middle of a sector"), rejects a
 * READ past the end before the data phase, and ends a READ inside its data phase only on an SD card read failure,
 * at a multiple of 32 KB (start_dataInTransfer; half of the 64 KB buffer). The per-command times show a slow
 * target ([SCSI] DataPhaseDelay in bluescsi.ini delays every data phase's start). */
#include "hwp.h"

#define BUFN (65536u + 16u)
static const u8 runs[8] = { 128, 1, 64, 127, 2, 65, 128, 16 };

struct pk { u32 cmds, blocks, maxt, diff, dcmd, errs; u64 t; };
static u32 freq, bsz = 512;
static u32 first_lba, first_off, have_first;
static u8 first_got, first_want;

static s32 rw10(u32 io, int wr, u32 lba, u32 n, u8 *buf, u32 extra, u32 *act, u8 *st, u32 *t)
{
	u8 cdb[10] = { (u8)(wr ? 0x2A : 0x28), 0, (u8)(lba >> 24), (u8)(lba >> 16), (u8)(lba >> 8), (u8)lba, 0, (u8)(n >> 8), (u8)n, 0 };
	u64 e0 = eclock(0);
	s32 e = scmd(io, cdb, 10, buf, n * bsz + extra, !wr, act, st);
	*t = (u32)(eclock(0) - e0);
	return e;
}
static u32 t_us(u64 t) { return freq ? (u32)(t * 1000000u / freq) : 0; }

/* bytes of a that differ from b; the first one kept for the report */
static u32 cmpb(const u8 *a, const u8 *b, u32 n, u32 lba)
{
	u32 i, d = 0;
	for (i = 0; i < n; i++) if (a[i] != b[i]) {
		if (!d && !have_first) { have_first = 1; first_lba = lba + i / bsz; first_off = i % bsz; first_got = a[i]; first_want = b[i]; }
		d++;
	}
	return d;
}

static void pk_add(struct pk *k, u32 n, u32 t, u32 d)
{
	k->cmds++; k->blocks += n; k->t += t;
	if (t > k->maxt) k->maxt = t;
	if (d) { k->diff += d; k->dcmd++; }
}
static void pk_err(struct pk *k, int obj, u32 lba, u32 n, s32 e, u8 st, u32 act)
{
	if (k->errs++ < 4) P(S_PD_ERR, T(obj), lba, n, e || st ? cmd_reason(e, st) : T(S_PD_R_SHORT), act);
}
static void pk_show(int name, const struct pk *k, int cmp)
{
	u32 ms = (u32)(t_us(k->t) / 1000u), kb = k->blocks * (bsz / 512) / 2;
	P(S_PD_RATE, T(name), kb, k->cmds, ms, ms ? kb * 1000u / ms : 0, t_us(k->maxt), k->errs);
	if (cmp) P(S_PD_DIFF, T(cmp), k->diff, k->dcmd);
}
static void first_show(void)
{
	if (have_first) P(S_PD_FIRST, first_lba, first_off, first_got, first_want);
}

static void pd_read(u32 io, u32 blocks, u8 *A, u8 *W, u8 *R)
{
	u32 total = (O.size ? O.size : 2048) * 1024 / bsz, mx = 65536 / bsz, done = 0, i = 0, act, t, n, lba, len;
	struct pk k[3];
	u8 st;
	s32 e;
	mset(k, 0, sizeof k);
	have_first = 0;
	if (blocks < 256) { notdone(S_NOT_RUN, S_PD_O_READ, T(S_PD_R_SMALL)); return; }
	if (total > blocks) total = blocks;
	head(S_PD_H_READ, total, mx, blocks);
	while (done < total && !brk()) {
		n = runs[i++ & 7];
		if (n > mx) n = n % mx + 1;
		if (n > total - done) n = total - done;
		lba = (u32)((u64)done * (blocks - mx) / total);
		len = n * bsz;
		e = rw10(io, 0, lba, n, R, 2, &act, &st, &t);
		if (e || st || act != len) { pk_err(&k[2], S_PD_K_POLL, lba, n, e, st, act); done += n; continue; }
		pk_add(&k[2], n, t, 0);
		e = rw10(io, 0, lba, n, A, 0, &act, &st, &t);
		if (e || st || act != len) pk_err(&k[0], S_PD_K_LONG, lba, n, e, st, act);
		else pk_add(&k[0], n, t, cmpb(A, R, len, lba));
		e = rw10(io, 0, lba, n, W, 0, &act, &st, &t);
		if (e || st || act != len) pk_err(&k[1], S_PD_K_WORD, lba, n, e, st, act);
		else pk_add(&k[1], n, t, cmpb(W, R, len, lba));
		done += n;
	}
	pk_show(S_PD_K_LONG, &k[0], S_PD_C_POLL);
	pk_show(S_PD_K_WORD, &k[1], S_PD_C_POLL);
	pk_show(S_PD_K_POLL, &k[2], 0);
	first_show();
}

/* the pattern of block lba in pass p: no two blocks or passes alike */
static void pattern(u8 *b, u32 lba, u32 n, u32 p)
{
	u32 *l = (u32 *)b, i;
	for (i = 0; i < n * 128; i++) l[i] = ((lba + (i >> 7)) * 0x00010001u) ^ ((i & 127) * 0x01000193u) ^ (p * 0x9E3779B9u);
}

static void pd_write(u32 boot, u8 *A, u8 *W, u8 *R)
{
	u32 slba, sn, total = (O.size ? O.size : 2048) * 2, passes, p, off, i = 0, n, act, t, io[12], lba;
	struct pk wk[2], pp[2], pb[2];
	const char *why;
	u8 st;
	s32 e;
	head(S_PD_H_WRITE);
	if (!O.write) { notdone(S_NOT_RUN, S_PD_O_WRITE, T(S_NEEDWRITE)); return; }
	if ((why = scratch_area(&slba, &sn)) != 0) { notdone(S_NOT_RUN, S_PD_O_WRITE, why); return; }
	if (!scsi_open(boot, (u32)io, &e)) { notdone(S_NOT_OPENED, S_PD_O_UNIT, ioerr_text(e), boot); return; }
	passes = (total + sn - 1) / sn;
	if (passes < 2) passes = 2;
	P(S_PD_SCR, boot, slba, sn, passes, passes * sn / 2);
	mset(wk, 0, sizeof wk); mset(pp, 0, sizeof pp); mset(pb, 0, sizeof pb);
	have_first = 0;
	for (p = 0; p < passes && !brk(); p++) {
		int w = (int)(p & 1);
		for (off = 0; off < sn && !brk(); off += n) {
			u8 *src = w ? W : A, *back = w ? A : W;
			n = runs[i++ & 7];
			if (n > sn - off) n = sn - off;
			lba = slba + off;
			pattern(A, lba, n, p);
			if (w) mcpy(W, A, n * 512);
			e = rw10((u32)io, 1, lba, n, src, 0, &act, &st, &t);
			if (e || st || act != n * 512) { pk_err(&wk[w], w ? S_PD_K_WWORD : S_PD_K_WLONG, lba, n, e, st, act); continue; }
			pk_add(&wk[w], n, t, 0);
			e = rw10((u32)io, 0, lba, n, R, 2, &act, &st, &t);
			if (e || st || act != n * 512) { pk_err(&pp[w], S_PD_K_POLL, lba, n, e, st, act); continue; }
			pk_add(&pp[w], n, t, cmpb(R, src, n * 512, lba));
			e = rw10((u32)io, 0, lba, n, back, 0, &act, &st, &t);
			if (e || st || act != n * 512) pk_err(&pb[w], w ? S_PD_K_LONG : S_PD_K_WORD, lba, n, e, st, act);
			else pk_add(&pb[w], n, t, cmpb(back, R, n * 512, lba));
		}
	}
	pk_show(S_PD_K_WLONG, &wk[0], 0);
	P(S_PD_BACK, T(S_PD_K_POLL), pp[0].diff, pp[0].dcmd, pp[0].errs, T(S_PD_K_WORD), pb[0].diff, pb[0].dcmd, pb[0].errs);
	pk_show(S_PD_K_WWORD, &wk[1], 0);
	P(S_PD_BACK, T(S_PD_K_POLL), pp[1].diff, pp[1].dcmd, pp[1].errs, T(S_PD_K_LONG), pb[1].diff, pb[1].dcmd, pb[1].errs);
	first_show();
	CloseDevice((u32)io);
}

/* a command the target ends before its data phase, then the bus checked */
static void pd_past(u32 io, u32 blocks, u8 *A, u8 *R)
{
	u32 act, t, d;
	u8 st, cdb[6] = { 0, 0, 0, 0, 0, 0 };
	s32 e;
	int k;
	head(S_PD_H_PAST);
	for (k = 0; k < (O.write ? 2 : 1); k++) {
		if (k) mset(A, 0, 16 * bsz);
		e = rw10(io, k, blocks, 16, A, 0, &act, &st, &t);
		P(S_PD_PAST, T(k ? S_PD_WRITE10 : S_PD_READ10), blocks, e, st, e || st ? cmd_reason(e, st) : T(S_PD_GOOD), act, t_us(t));
		e = scmd(io, cdb, 6, A, 0, 1, &act, &st);
		P(S_PD_TUR, e, st);
		e = rw10(io, 0, 0, 16, R, 2, &act, &st, &t);
		if (!e && !st && act == 16 * bsz) e = rw10(io, 0, 0, 16, A, 0, &act, &st, &t);
		if (e || st || act != 16 * bsz) { notdone(S_NOT_READ, S_PD_O_AFTER, e || st ? cmd_reason(e, st) : T(S_PD_R_SHORT)); continue; }
		have_first = 0;
		d = cmpb(A, R, 16 * bsz, 0);
		P(S_PD_AFTER, d);
	}
}

void set_pdma(void)
{
	u32 boot = HWINFO[0] == HW_MAGIC ? HWINFO[16] : 0, id = O.has_unit ? O.unit : boot, io[12], blocks = 0, act;
	u8 *mem = (u8 *)AllocMem(4 * BUFN, MEMF_PUBLIC | MEMF_CLEAR), *A, *W, *R, st;
	char ven[10], prod[18], rev[6];
	int type;
	s32 e;
	u32 tea0 = dx_find(D_FIX_TEA) ? dx_get(D_FIX_TEA, 0) : 0;
	head(S_PD_TITLE);
	eclock(&freq);
	if (!mem) { notdone(S_NOT_RUN, S_PD_O_READ, T(S_R_NOMEM)); return; }
	A = (u8 *)(((u32)mem + 15) & ~15u);
	W = (u8 *)((((u32)mem + BUFN + 15) & ~15u) + 2);
	R = (u8 *)(((u32)mem + 2 * BUFN + 15) & ~15u);
	if (!freq) notdone(S_NOT_MEASURED, S_PD_O_TIME, T(S_PD_R_NOTIMER));
	if (!scsi_open(id, (u32)io, &e)) { notdone(S_NOT_OPENED, S_PD_O_UNIT, ioerr_text(e), id); FreeMem((u32)mem, 4 * BUFN); return; }
	type = inquiry((u32)io, R, ven, prod, rev, 0);
	{
		u8 c[10] = { 0x25, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
		e = scmd((u32)io, c, 10, R, 8, 1, &act, &st);
		bsz = 0;
		if (!e && !st && act >= 8) { blocks = be32(R) + 1; bsz = be32(R + 4); }
	}
	P(S_PD_UNIT, id, ven, prod, rev, type, blocks, bsz, T(id == boot ? S_PD_BOOT : S_EMPTY));
	if ((type != 0 && type != 5 && type != 7) || (bsz != 512 && bsz != 1024 && bsz != 2048) || !blocks)
		notdone(S_NOT_RUN, S_PD_O_READ, T(S_PD_R_NOTDISK));
	else {
		pd_read((u32)io, blocks, A, W, R);
		if (!brk()) pd_past((u32)io, blocks, A, R);
	}
	CloseDevice((u32)io);
	bsz = 512;                                          /* the scratch area: the boot disk's 512-byte blocks */
	if (!brk()) pd_write(boot, A, W, R);
	FreeMem((u32)mem, 4 * BUFN);
	if (dx_find(D_FIX_TEA)) P(S_PD_TEA, dx_get(D_FIX_TEA, 0) - tea0);
	else notdone(S_NOT_RUN, S_PD_O_TEA, T(S_R_NODIAG));
}
