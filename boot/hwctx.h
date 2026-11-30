/* Hand-over from stage 2 to the hardware test (hwtest/; README.md "Hardware test" and "Full check"):
 * stage2.c fills it and calls the test's entry with its address; hwtest/main.c reads it. The test
 * image (hwtest/mkimg.py) sits after the payload in the AOS31_Payload partition and is read, relocated
 * and started by stage 2 only when D or F is held at the Mac startup or the report table asks for the
 * Full Check (report.h RPT_F_CHECK_ONCE). */
#ifndef HWCTX_H
#define HWCTX_H
#define HWC_MAGIC 0x48574354           /* 'HWCT' */
#define HWC_CHECK 1                    /* Full Check, Mac part: read-only; returns to stage 2 */
#define HWC_TEST  2                    /* hardware test: does not return (ends in a Mac restart) */
#define HWC_KEY_D 1
#define HWC_KEY_F 2
#define HWC_KEY_P 4
#define HWC_KEY_ONCE 8                 /* started by the report table flag (Early Startup Control) */
/* the Mac ROM's exception vectors ($0-$3FF as the ROM left them), copied by stage 2's takeover to the
 * handoff page: the ROM's restart code (ROMBase + $0A) takes exceptions through low memory, so a Mac
 * restart from AmigaOS (Early Startup Control, Full Check...) writes them back to $0 first */
#define ROMVEC_ADDR 0x00F7FC00
struct hwctx {
	u32 magic, mode, scsi_id, cfg_lba;
	u32 fb, fb_phys, fbrow, fbw, fbh, fbdepth;   /* main screen as the Mac ROM set it: logical, physical */
	u32 refnum;                                  /* its video driver (a negative reference number) */
	u32 via1, via2, scc, rombase;
	u32 mach, ram, lram;                         /* Gestalt 'mach', 'ram ', 'lram' */
	u32 tc, ck_n, ck[16];                        /* TC at entry; physical RAM chunks: start, size (stage2.c ram_scan) */
	u32 self, self_len;                          /* the payload buffer (stage 2, cartridge, Kickstart, test): identity mapped */
	u32 keys;                                    /* HWC_KEY_* */
	u32 ticks;                                   /* Ticks ($16A, 60 Hz) at the call */
	u32 profile;                                 /* Mac profile written in this startup */
	u32 clut;                                    /* stage 2's CLUT: 0 the Mac's, 1 RGB332 (8 bits), 2 grey ramp */
};
#endif
