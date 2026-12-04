/* Hardware test: the report table (report.h; the block before the boot settings block) and block I/O
 * of the reserved files: through the Mac ROM's SCSI Manager while it runs (../mactrap.inc scsi_io,
 * 64 blocks per command as stage 1), through the 53C96 (scsi.c esp_cmd) after the test left the ROM. */
#include "hwtest.h"

u32 rpt_tab[128];

int blk_io(int write, u32 lba, u32 n, void *buf)
{
	u8 cdb[10], *p = buf, st;
	u32 i, k, act;
	while (n) {
		k = n > 64 ? 64 : n;
		for (i = 0; i < 10; i++) cdb[i] = 0;
		cdb[0] = write ? 0x2A : 0x28;
		cdb[2] = (u8)(lba >> 24); cdb[3] = (u8)(lba >> 16); cdb[4] = (u8)(lba >> 8); cdb[5] = (u8)lba; cdb[8] = (u8)k;
		if (!rom_gone) { if (scsi_io(C->scsi_id, cdb, 10, p, k * 512, (u32)write)) return -1; }
		else {
			int t, r = -1;
			for (t = 0; t < 3 && r; t++) {
				r = esp_cmd((int)C->scsi_id, cdb, 10, p, k * 512, &act, &st, write);
				if (!r && st) { u8 rs[6] = { 0x03, 0, 0, 0, 18, 0 }, sense[18], s2; esp_cmd((int)C->scsi_id, rs, 6, sense, 18, &act, &s2, 0); r = -1; }
			}
			if (r) return -1;
		}
		lba += k; n -= k; p += k * 512;
	}
	return 0;
}

int rpt_load(void)
{
	u32 i, s = 0;
	if (!C->cfg_lba || blk_io(0, C->cfg_lba - 1, 1, rpt_tab)) return -1;
	for (i = 0; i < 127; i++) s += rpt_tab[i];
	return rpt_tab[0] == RPT_MAGIC && rpt_tab[127] == ~s ? 0 : -1;
}

struct rpt_ent *rpt_find(u32 kind)
{
	u32 i;
	for (i = 0; i < rpt_tab[2] && i < RPT_MAXF; i++) if (RPT_ENT(rpt_tab, i)->kind == kind) return RPT_ENT(rpt_tab, i);
	return 0;
}
