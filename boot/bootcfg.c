/* aosmac68k boot settings (stage 2): read the settings block of the boot disk through the SCSI
 * Manager (stage2.S scsi_io, as stage1.S reads) and fill the HWINFO words. Formats: bootcfg.h.
 * Position independent like the rest of stage 2. */
typedef unsigned char u8; typedef unsigned short u16; typedef unsigned int u32;
#include "bootcfg.h"
#include "autocfg.h"

#define MBSTATE (*(volatile u8 *)0x172)   /* SysEqu.a MBState: bit 7 set = mouse button up */

extern long scsi_io(u32 id, const u8 *cdb, u32 cdblen, void *buf, u32 len, u32 write);

static u32 blk[128];
static const u8 keys_keypad[11] = { 0x5B, 0x57, 0x56, 0x58, 0x31, 0x52, 0x4C, 0x41, 0x23, 0x45, 0x4E };

int cfg_button(void) { return !(MBSTATE & 0x80); }

/* a number key 1-8 held (KeyMap $174: ADB key code n is bit n & 7 of byte n >> 3, Inside Macintosh:
 * Toolbox Essentials, GetKeys; codes $12 $13 $14 $15 $17 $16 $1A $1C for 1-8): its number, else 0 */
int cfg_numkey(void)
{
	static const u8 code[8] = { 0x12, 0x13, 0x14, 0x15, 0x17, 0x16, 0x1A, 0x1C };
	int i;
	for (i = 0; i < 8; i++) if (*(volatile u8 *)(0x174 + (code[i] >> 3)) & (1 << (code[i] & 7))) return i + 1;
	return 0;
}

void cfg_defaults(struct cfg *c, u32 def_chipset)
{
	int i;
	c->chipset = def_chipset; c->mem = MEM_MAX; c->flags = 0; c->layout = 2; c->ser = 0; c->disp = 0; c->disp_try = 0; c->mach = 0; c->memx = 0;
	c->autom = AUTO_ALL; c->paula = PAULA_MINIMUM;           /* a fresh disk: every setting automatic */
	for (i = 0; i < 11; i++) c->keys[i] = keys_keypad[i];
	c->keys[11] = 0xFF;
}

static u32 keys_long(const struct cfg *c, int i)
{
	return ((u32)c->keys[4 * i] << 24) | ((u32)c->keys[4 * i + 1] << 16) | ((u32)c->keys[4 * i + 2] << 8) | c->keys[4 * i + 3];
}

void cfg_hwinfo(const struct cfg *c, int src, u32 *hw)
{
	hw[17] = (src == SRC_DEFAULT ? 0 : (c->chipset & 3)) | (c->flags & CFG_NOP96 ? 0x100 : 0) | (c->flags & CFG_JOYON ? 0x200 : 0)
		| ((c->layout & 3) << 12) | ((u32)src << 16);
	hw[18] = c->mem == MEM_CHIP ? 0 : c->mem == MEM_8MB ? 0x00800000 : c->mem == MEM_MAX ? 0xFFFFFFFF : c->mem;
	hw[19] = keys_long(c, 0); hw[20] = keys_long(c, 1); hw[21] = keys_long(c, 2) | 0xFF;
	hw[48] = c->ser & CFG_SER;
	hw[41] = c->disp;
	hw[17] |= (((c->mach >> 4) & 7) << 20) | ((c->mach & 0xF) << 24);   /* CPU Caches: HWX[6] (stage2.c) */
	hw[17] |= ((c->mach >> 13) & 7) << 29;          /* chip RAM size (memmap.h mm_chip_bytes) */
	hw[14] = c->mach & CFG_UPD2 ? 2 : 1;            /* Display Updates: the render divisor */
}

/* One logical block of the boot drive: READ(10)/WRITE(10), a CHECK CONDITION (a unit attention) sent again. */
static long dev_io(u32 scsi_id, u32 lba, void *buf, u32 len, int write)
{
	u8 cdb[10];
	long e = 0;
	int i, t;
	for (i = 0; i < 10; i++) cdb[i] = 0;
	cdb[0] = write ? 0x2A : 0x28;
	cdb[2] = (u8)(lba >> 24); cdb[3] = (u8)(lba >> 16); cdb[4] = (u8)(lba >> 8); cdb[5] = (u8)lba; cdb[8] = 1;
	for (t = 0; t < 3; t++) {
		e = scsi_io(scsi_id, cdb, 10, buf, len, (u32)write);
		if (e != 2 && e != -4) break;
	}
	return e;
}

/* 512-byte block lba of the boot drive into or from buf. A drive with larger logical blocks (READ
 * CAPACITY(10): block length at +4; a CD-ROM with 2048) is read a whole block at a time through dblk,
 * and a write changes its 512 bytes there and writes the block back. */
long blk512(u32 scsi_id, u32 lba, u32 *buf, int write)
{
	static u32 dblk[1024];
	static int shift = -1;
	long e;
	u32 i, off;
	if (shift < 0) {
		u8 cdb[10];
		for (i = 0; i < 10; i++) cdb[i] = 0;
		cdb[0] = 0x25;
		shift = 0;
		if (scsi_io(scsi_id, cdb, 10, dblk, 8, 0) == 0)
			for (i = dblk[1]; i > 512 && shift < 3; i >>= 1) shift++;
	}
	if (!shift) return dev_io(scsi_id, lba, buf, 512, write);
	if ((e = dev_io(scsi_id, lba >> shift, dblk, 512u << shift, 0)) != 0) return e;
	off = (lba & ((1u << shift) - 1)) * 128;
	for (i = 0; i < 128; i++) { if (write) dblk[off + i] = buf[i]; else buf[i] = dblk[off + i]; }
	return write ? dev_io(scsi_id, lba >> shift, dblk, 512u << shift, 1) : 0;
}

static long blk_io(u32 scsi_id, u32 lba, int write)
{
	return blk512(scsi_id, lba, blk, write);
}

static u32 sum(int n) { u32 s = 0; int i; for (i = 0; i < n; i++) s += blk[i]; return s; }

int cfg_mark(u32 scsi_id, u32 lba, u32 disp_try)
{
	if (!lba || blk_io(scsi_id, lba, 0) || blk[0] != CFG_MAGIC || blk[1] < 2 || blk[1] > CFG_VERSION || blk[13] != ~sum(13)) return -1;
	if (blk[1] >= 3 && blk[15] != ~sum(15)) return -1;
	blk[12] = disp_try;
	blk[13] = ~sum(13);
	if (blk[1] >= 3) blk[15] = ~sum(15);
	return blk_io(scsi_id, lba, 1) ? -1 : 0;
}

int cfg_load(u32 scsi_id, u32 lba, struct cfg *c)
{
	int i;
	if (!lba) return 0;
	if (blk_io(scsi_id, lba, 0)) return -1;
	if (blk[0] != CFG_MAGIC || blk[1] < 1 || blk[1] > CFG_VERSION || blk[10] != ~sum(10)) return 0;
	if (blk[1] >= 2 && blk[13] != ~sum(13)) return 0;
	if (blk[1] >= 3 && blk[15] != ~sum(15)) return 0;
	if (blk[1] >= 4 && blk[50] != ~(blk[48] + blk[49])) return 0;
	if (blk[2] < CS_OCS || blk[2] > CS_AGA || (blk[3] > MEM_CHIP && (blk[3] & 0xFFF)) || blk[5] > 2 || (blk[9] & 3) > 1 || ((blk[9] >> 8) & 0xFF) > 11) return 0;
	c->chipset = blk[2]; c->mem = blk[3]; c->flags = blk[4] & (CFG_NOP96 | CFG_JOYON); c->layout = blk[5]; c->ser = blk[9] & (blk[1] >= 5 ? CFG_SER : 0xFF03);
	for (i = 0; i < 12; i++) c->keys[i] = (u8)(blk[6 + i / 4] >> (24 - 8 * (i % 4)));
	c->keys[11] = 0xFF;
	if (blk[1] >= 2) { c->disp = blk[11]; c->disp_try = blk[12]; }
	if (blk[1] >= 3 && ((blk[14] >> 4) & 7) <= 4 && (blk[14] & 7) <= 6 && ((blk[14] >> 8) & 7) <= 4)
		c->mach = (blk[14] & 0x77F) | (((blk[14] >> 13) & 7) < 6 ? blk[14] & 0xE000 : 0) | (blk[1] >= 6 ? blk[14] & CFG_UPD2 : 0);
	c->autom = AUTO_PAULA | AUTO_CPU | AUTO_CHIPRAM | AUTO_P96MEM;   /* versions 1-3: manual choices; Paula, CPU and the RAM layout came later */
	c->paula = PAULA_MINIMUM;
	if (blk[1] >= 4 && blk[54] == ~blk[53]) c->memx = blk[53] & 0x107;   /* memmap.h: HWX[7] */
	if (blk[1] >= 4) { c->autom = blk[48]; c->paula = blk[49] < PAULA_LEVELS ? blk[49] : PAULA_MINIMUM; }
	if (blk[1] < 5) c->autom |= AUTO_MIDICLK | AUTO_PAULASER;      /* settings added in version 5 */
	if (blk[1] < 6) c->autom |= AUTO_UPDATES;                      /* and in version 6 */
	return 1;
}
