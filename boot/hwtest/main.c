/* Hardware test (docs/diagnostics.md "Hardware test" and "Full check"): started by stage 2 (stage2.c hwtest_run,
 * hwctx.h) while the Mac ROM still runs.
 *  - HWC_CHECK (F held, or the Early Startup Control's Full Check): the Mac part of the Full Check
 *    (check.c), read-only, into slot 0 of "Full check.txt"; back to stage 2, which goes on to AmigaOS.
 *  - HWC_TEST (D held): the Mac hardware test without AmigaOS. Part 1 under the Mac ROM (video modes
 *    through the video driver, FPU with the ROM's floating-point package, PRAM through ReadXPRam, slot
 *    and ADB tables); part 2 after leaving it: interrupts masked (IPL 7), the test's own vector table,
 *    MMU off (stage 2 checked that the payload buffer, and with it this program, is identity mapped),
 *    I/O and slot space non-cachable through DTT0/DTT1; then every test, RAM last. The report goes to
 *    "Hardware test.txt" through the 53C96; a key (ADB) or the mouse button restarts the Mac.
 * Results go to the screen, the serial console and the report text (out.c). */
#include "hwtest.h"

struct hwctx *C;
int rom_gone;
static char text[65536];
static int write_floppy;
static u32 rom_vectors[256];                     /* the Mac ROM's exception vectors ($0-$3FF) at entry */
static u32 rom_urp, rom_srp;                     /* and its MMU table pointers */

static void pad_write(struct rpt_ent *e, u32 slot, u32 room, char *buf, int *saved)
{
	u32 n = o_report_len(), i;
	for (i = n; i < room - 1; i++) buf[i] = ' ';
	buf[room - 1] = '\r';
	*saved = !blk_io(1, e->lba + slot * (room / 512), room / 512, buf);
}

static int clut_kind(void) { return (int)C->clut; }

static long run_check(void)
{
	struct rpt_ent *e;
	u32 room = 32768, t0;
	int saved = 0;
	o_screen(C->fb, C->fbrow, C->fbw, C->fbh, C->fbdepth, clut_kind());
	o_cls();
	o_report(text, room - 64);
	o_line(T_CK_TITLE);
	o_line(T_CK_SUB, (C->keys & HWC_KEY_ONCE) ? T_CK_BY_ESC : T_CK_BY_KEY);
	o_line(T_COLUMNS);
	check_run();
	o_head(T_H_SUMMARY);
	o_line(T_SUMMARY, n_pass, n_fail, n_check);
	o_line(T_H_END);
	if (rpt_load() || !(e = rpt_find(RK_CHECK)) || e->slots != RPT_CHECK_SLOTS) { o_line(T_NOTSAVED, T_R_NOTAB); goto out; }
	room = e->blocks * 512 / e->slots;
	if (room > sizeof text) room = sizeof text;
	pad_write(e, 0, room, text, &saved);
	o_report(0, 0);
	if (saved) o_line(T_SAVED_CK); else o_line(T_NOTSAVED, T_R_SCSI);
out:
	t0 = ticks();
	while (ticks() - t0 < 180) ;                 /* 3 s to read the screen */
	return saved ? 0 : -1;
}

/* ---- hardware test ---- */
static int wait_choice(void)
{
	u32 t0 = ticks();
	while (key_held(0x02) && ticks() - t0 < 600) ;      /* D released */
	t0 = ticks();
	while (ticks() - t0 < 600) {
		if (key_held(0x24) || key_held(0x4C)) return 0;   /* Return, Enter */
		if (key_held(0x0D)) {                             /* W: then S confirms a scratch disk */
			o_line(T_HT_SCRATCH);
			t0 = ticks();
			while (ticks() - t0 < 600) if (key_held(0x01)) return 1;
			o_line(T_HT_NOSCR);
			return 0;
		}
	}
	return 0;
}

static void leave_rom(void)
{
	ht_ipl7();
	ht_cpusha();
	cr_set(CR_VBR, (u32)ht_vectors);
	cr_set(CR_TC, 0);
	ht_pflusha();
	cr_set(CR_ITT0, 0); cr_set(CR_ITT1, 0);
	cr_set(CR_DTT0, 0x500FC040);                 /* $50-$5F: I/O, non-cachable serialized */
	cr_set(CR_DTT1, 0xF00FC040);                 /* $F0-$FF: video RAM and slot space */
	cr_set(CR_CACR, 0x00008000);                 /* instruction cache only: RAM tests and DMA see memory */
	rom_gone = 1;
}

static void restart(void)
{
	o_line(T_RESTART);
	{       /* key events queued in the devices since the start screen are read and dropped first */
		u32 i, quiet = 0;
		for (i = 0; i < 200 && quiet < 5; i++) { quiet = adb_activity() ? 0 : quiet + 1; spin_us(10000); }
	}
	while (!adb_activity()) spin_us(10000);
	adb_quiet();
	mcpy((void *)0, rom_vectors, sizeof rom_vectors);   /* the ROM's restart code takes exceptions through them */
	ht_restart(C->rombase, rom_urp, rom_srp);
}

static void run_test(void)
{
	struct rpt_ent *e = 0;
	int saved = 0, have;
	u32 room = sizeof text;
	o_screen(C->fb, C->fbrow, C->fbw, C->fbh, C->fbdepth, clut_kind());
	o_cls();
	o_line(T_HT_TITLE);
	o_line(T_HT_MENU);
	write_floppy = wait_choice();
	have = !rpt_load() && (e = rpt_find(RK_HWTEST)) != 0;
	if (have && e->blocks * 512 < room) room = e->blocks * 512;
	o_report(text, room - 64);
	o_line(T_HT_TITLE);
	o_line(T_HT_SUB);
	o_line(T_COLUMNS);
	o_head(T_H_VIDEO);
	video_info(0);
	t_video();                                   /* leaves the screen in its mode at entry, own CLUT */
	o_screen(C->fb, C->fbrow, C->fbw, C->fbh, C->fbdepth, own_clut);
	o_cls();
	t_fpu();
	t_rtc_rom();
	nubus_scan(0);
	o_head(T_H_LEAVE);
	mcpy(rom_vectors, (void *)0, sizeof rom_vectors);
	rom_urp = cr_get(CR_URP); rom_srp = cr_get(CR_SRP);
	leave_rom();
	o_screen(C->fb_phys, C->fbrow, C->fbw, C->fbh, C->fbdepth, own_clut);
	o_line(T_LEFT_ROM);
#ifndef HT_ONLY                                 /* test builds (Makefile HTFLAGS): a subset of the tests below */
#define HT_ONLY 0x7FFF
#endif
	if (HT_ONLY & 1) t_vram();                   /* clears the screen afterwards */
	if (HT_ONLY & 2) t_cpu();
	if (HT_ONLY & 4) t_mmu();
	if (HT_ONLY & 8) t_cache();
	if (HT_ONLY & 0x10) t_via();
	if (HT_ONLY & 0x20) t_scc();
	if (HT_ONLY & 0x40) t_asc();
	if (HT_ONLY & 0x80) t_sound();
	if (HT_ONLY & 0x100) t_rtc();
	if (HT_ONLY & 0x200) t_adb();
	if (HT_ONLY & 0x400) t_scsi();
	if (HT_ONLY & 0x800) t_swim(write_floppy);
	if (HT_ONLY & 0x1000) t_sonic();
	if (HT_ONLY & 0x2000) t_nubus();
	if (HT_ONLY & 0x4000) t_ram();
	o_head(T_H_SUMMARY);
	o_line(T_SUMMARY, n_pass, n_fail, n_check);
	o_line(T_H_END);
	if (have) pad_write(e, 0, room, text, &saved);
	o_report(0, 0);
	if (saved) o_line(T_SAVED_HT); else o_line(T_NOTSAVED, have ? T_R_SCSI : T_R_NOTAB);
	restart();
}

long ht_main(struct hwctx *c)
{
	u32 i;
	C = c;
	rom_gone = 0;
	for (i = 0; i < 256; i++) ht_vectors[i] = (u32)ht_exc;
	o_init();
	if (c->magic != HWC_MAGIC) return -1;
	if (c->mode == HWC_CHECK) return run_check();
	run_test();
	return 0;
}
