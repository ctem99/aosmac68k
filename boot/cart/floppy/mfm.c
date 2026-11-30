/* AmigaDOS track format, encoded and decoded as trackdisk.device does (trackdisk mfm.asm, internal.i;
 * HRM "Disk Subsystem"; the Amiga MFM sector layout as WinUAE's disk.cpp writes ADF tracks).
 *
 * A track is FD_TRACK_WORDS words of MFM (one revolution). Word 0 is the index position: a gap of
 * FD_GAP_WORDS words of encoded zeros, then sectors 0-10, each FD_SEC_WORDS (544) words:
 *    2 words  $AAAA $AAAA   two zero bytes
 *    2 words  $4489 $4489   sync (an $A1 byte with a missing clock bit)
 *    2 longs  info          odd/even: format $FF, track, sector, sectors until the gap (11 - sector)
 *    8 longs  label         odd/even: 16 bytes of zeros
 *    2 longs  header sum    odd/even: XOR of the 10 info and label longs, data bits only
 *    2 longs  data sum      odd/even: XOR of the 256 data longs, data bits only
 *  256 longs  data          512 bytes: the odd bits of all 128 longs, then the even bits
 * "odd/even": a long d is stored as (d >> 1) & $55555555, then d & $55555555. Every long gets MFM
 * clock bits: a clock bit is 1 when the data bits on both sides of it are 0. */
#include "fd.h"

#define M 0x55555555u

static u16 *o;
static u32 prevbit;

static void raw(u16 w) { *o++ = w; prevbit = w & 1; }
static void dlong(u32 x)                          /* x: data bits in the $55555555 positions */
{
	u32 v;
	x &= M;
	v = x | (~((x << 1) | (x >> 1) | (prevbit << 31)) & 0xAAAAAAAAu);
	*o++ = (u16)(v >> 16); *o++ = (u16)v;
	prevbit = v & 1;
}
static u32 be32(const u8 *p) { return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3]; }

void mfm_encode_track(u16 *out, const u8 *data, int track)
{
	int s, i;
	o = out; prevbit = 0;
	for (i = 0; i < FD_GAP_WORDS / 2; i++) dlong(0);
	for (s = 0; s < FD_SECS; s++) {
		const u8 *d = data + s * 512;
		u32 info = 0xFF000000u | ((u32)track << 16) | ((u32)s << 8) | (u32)(FD_SECS - s), hs, ds = 0;
		dlong(0);
		raw(0x4489); raw(0x4489);
		dlong(info >> 1); dlong(info);
		hs = ((info >> 1) ^ info) & M;            /* the label longs are 0 */
		for (i = 0; i < 8; i++) dlong(0);
		dlong(hs >> 1); dlong(hs);
		for (i = 0; i < 128; i++) { u32 v = be32(d + 4 * i); ds ^= (v >> 1) ^ v; }
		ds &= M;
		dlong(ds >> 1); dlong(ds);
		for (i = 0; i < 128; i++) dlong(be32(d + 4 * i) >> 1);
		for (i = 0; i < 128; i++) dlong(be32(d + 4 * i));
	}
}

/* no flux transitions a sync could match: encoded zeros, as a degaussed track reads */
void mfm_unformatted(u16 *out, int track)
{
	u32 i;
	(void)track;
	for (i = 0; i < FD_TRACK_WORDS; i++) out[i] = 0xAAAA;
}

int mfm_find_sync(const u16 *mfm, u32 pos, u16 sync)
{
	u32 n;
	for (n = 0; n < FD_TRACK_WORDS; n++) {
		u32 i = (pos + n) % FD_TRACK_WORDS;
		if (mfm[i] == sync) return (int)((i + 1) % FD_TRACK_WORDS);
	}
	return -1;
}

static const u16 *dm;
static u32 rl(u32 at) { return ((u32)dm[at % FD_TRACK_WORDS] << 16) | dm[(at + 1) % FD_TRACK_WORDS]; }
static u32 oe(u32 at, u32 n) { return ((rl(at) & M) << 1) | (rl(at + 2 * n) & M); }   /* odd long at at, even n longs later */

/* Sectors of the given track found in the circular MFM track, each with a correct header and data
 * sum, go to data (512 bytes each at sector * 512); found[s] = 1 for each. Returns their number. */
int mfm_decode_track(const u16 *mfm, u8 *data, int track, u16 *found)
{
	u32 p, i, n = 0;
	int s;
	dm = mfm;
	for (s = 0; s < FD_SECS; s++) found[s] = 0;
	for (p = 0; p < FD_TRACK_WORDS; p++) {
		u32 at, info, hs, ds, sum;
		if (mfm[p] != 0x4489) continue;
		at = p + 1;
		while (dm[at % FD_TRACK_WORDS] == 0x4489 && at < p + 4) at++;
		info = oe(at, 1);
		if ((info >> 24) != 0xFF || ((info >> 16) & 0xFF) != (u32)track || ((info >> 8) & 0xFF) >= FD_SECS) continue;
		s = (int)((info >> 8) & 0xFF);
		for (sum = 0, i = 0; i < 10; i++) sum ^= rl(at + 2 * i);
		hs = oe(at + 20, 1);
		if ((sum & M) != hs) continue;
		ds = oe(at + 24, 1);
		for (sum = 0, i = 0; i < 256; i++) sum ^= rl(at + 28 + 2 * i);
		if ((sum & M) != ds) continue;
		for (i = 0; i < 128; i++) {
			u32 v = oe(at + 28 + 2 * i, 128);
			u8 *d = data + s * 512 + 4 * i;
			d[0] = (u8)(v >> 24); d[1] = (u8)(v >> 16); d[2] = (u8)(v >> 8); d[3] = (u8)v;
		}
		if (!found[s]) n++;
		found[s] = 1;
		p = at + 28 + 512 - 1;                    /* past this sector's data */
		if (p >= FD_TRACK_WORDS + FD_SEC_WORDS) break;
	}
	return (int)n;
}
