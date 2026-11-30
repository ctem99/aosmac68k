/* Reserved report files on the HFS partition of the boot disk (mkimage.py writes them and their
 * table; README.md "Machine reports"). Each file is contiguous and keeps its size: the writers
 * (stage 2 through the Mac ROM File Manager, the Kickstart extension and HWProbe through SCSI block
 * writes) never change its length, so its blocks stay where the table says.
 *
 * Table block: the block before the boot settings block (bootcfg.h; LBA = settings LBA - 1, in the
 * AOS31_Payload partition). Longs, big-endian: [0] RPT_MAGIC, [1] version 1, [2] number of files
 * (at most RPT_MAXF), [3] flags (RPT_F_*), [4] first block of the HFS partition, [5] its block count,
 * [6..7] 0; from byte 32 one struct rpt_ent per file; [127] ~(sum of longs [0..126]).
 * Text files: Mac text (CR line ends, type TEXT, creator ttxt); a slotted file holds "slots" equal
 * parts, each padded with spaces and ended with CR; a dump file (.bin) holds binary records
 * (README.md "Machine reports" gives their layouts). */
#ifndef REPORT_H
#define REPORT_H
#define RPT_MAGIC   0x52505454          /* 'RPTT' */
#define RPT_VERSION 1
#define RPT_MAXF    8
#define RPT_F_PROFILE_ALWAYS 1          /* Mac profile at every Mac startup, not only with P held */
enum { RK_PROFILE = 1, RK_PROFILE_BIN, RK_CRASH, RK_CRASH_BIN, RK_DIAG, RK_DIAG_BIN, RK_SNAPSHOT };
struct rpt_ent { u32 lba, blocks, slots, kind; char name[32]; };       /* 48 bytes */
#define RPT_ENT(tab, i) ((struct rpt_ent *)((u8 *)(tab) + 32 + 48 * (i)))
#define RPT_CRASH_SLOTS 8               /* Crash report.txt / .bin: 8 slots of 8 KB each */
#define RPT_SLOT_BYTES  8192
#endif
