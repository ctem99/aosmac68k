/* Hardware test (hwtest/; docs/diagnostics.md "Hardware test" and "Full check"): shared declarations. */
#ifndef HWTEST_H
#define HWTEST_H
typedef unsigned char u8; typedef unsigned short u16; typedef unsigned int u32;
typedef signed char s8; typedef short s16; typedef int s32; typedef unsigned long long u64;
#include "../hwctx.h"
#include "../report.h"
#include "str.h"

#define R8(a)  (*(volatile u8 *)(a))
#define R16(a) (*(volatile u16 *)(a))
#define R32(a) (*(volatile u32 *)(a))
#define NEL(a) (sizeof(a) / sizeof((a)[0]))

#define VIA1 0x50F00000u
#define VIA2 0x50F02000u
#define ASC  0x50F14000u
#define SWIM 0x50F1E000u
#define ESP  0x50F10000u
#define SONIC 0x50F0A000u
#define SONIC_PROM 0x50F08000u
#define DAFB 0xF9800000u
#define VIA_HZ 783360u

extern struct hwctx *C;          /* hand-over from stage 2 */
extern int rom_gone;             /* hardware test after the Mac ROM was left (no traps, MMU off) */

/* hwtest.S */
u32 cr_get(int r); void cr_set(int r, u32 v);
enum { CR_CACR, CR_TC, CR_VBR, CR_ITT0, CR_ITT1, CR_DTT0, CR_DTT1, CR_URP, CR_SRP, CR_MMUSR, CR_SR };
u32 ht_ipl7(void); void ht_setsr(u32 sr);
u32 ht_ptest(u32 a, int write);
void ht_cpusha(void); void ht_cinva(void); void ht_pflusha(void); void ht_cpushl(u32 a); void ht_cinvl(u32 a);
void ht_move16(void *d, const void *s);
int ht_try(void (*fn)(void *), void *arg);
void ht_exc(void);
void ht_restart(u32 rombase, u32 urp, u32 srp) __attribute__((noreturn));
extern u32 ht_vectors[256];
extern volatile u32 ht_exc_vec, ht_exc_pc, ht_exc_addr, ht_exc_ssw, ht_exc_fmt, ht_exc_count;
void ht_fl_count(void);          /* F-line counter: ht_fl_n += 1, then ht_fl_old */
extern volatile u32 ht_fl_n, ht_fl_old;
/* Mac traps (../mactrap.inc); only while the Mac ROM runs */
long mac_gestalt(u32 sel, u32 *resp);
long mac_control(void *pb);
long mac_status(void *pb);
long mac_slot(u32 selector, void *spb);
long mac_readxpram(u32 cnt_start, void *buf);
long mac_countadbs(void);
long mac_getindadb(u32 index, void *blk);
long scsi_io(u32 id, const u8 *cdb, u32 cdblen, void *buf, u32 len, u32 write);
void mac_hidecursor(void);

/* lib.c: memory, strings, formatting, timing, protected access */
void mset(void *d, int v, u32 n);
void mcpy(void *d, const void *s, u32 n);
int  mcmp(const void *a, const void *b, u32 n);
u32  slen(const char *s);
void sfmt(char *b, u32 n, const char *f, ...);
u16  t2(void);                   /* VIA1 timer 2, 783360 Hz, counting down */
struct clk { u32 acc; u16 last; };
void clk_start(struct clk *c);
u32  clk_poll(struct clk *c);     /* VIA clocks since clk_start; to be called at least every 80 ms */
void spin_us(u32 us);
u32  ticks(void);                /* Ticks ($16A, 60 Hz) while the Mac ROM runs */
void wait_ticks(u32 n);
int  peek(u32 a, int size, u32 *v);          /* 0, or the exception vector (access fault: 2) */
int  poke(u32 a, int size, u32 v);
u32  gestalt(u32 sel, int *ok);
int  key_held(u32 adb_code);     /* KeyMap while the Mac ROM runs */
u32  rnd(u32 *seed);

/* out.c: screen, serial console, report text */
enum { ST_PASS, ST_FAIL, ST_CHECK };
enum { CO_BLACK, CO_WHITE, CO_RED, CO_GREEN, CO_YELLOW, CO_BLUE, CO_CYAN, CO_GREY };
void o_init(void);
void o_screen(u32 fb, u32 row, u32 w, u32 h, u32 depth, int clut);   /* clut: 0 Mac default, 1 RGB332, 2 grey ramp, 3 o_palette */
void o_palette(void);            /* the test's own CLUT through the video driver (indexed depths) */
void o_cls(void);
void o_out(const char *s);       /* screen (white), console, report */
void o_line(const char *f, ...);
void o_head(const char *title);
void o_item(int st, const char *name, const char *measured, const char *expected);
void o_report(char *buf, u32 size);
u32  o_report_len(void);
void o_pixel(u32 x, u32 y, int co);          /* one pixel in a palette colour */
u32  o_rgb(u32 r, u32 g, u32 b);             /* pixel value of an RGB colour (direct depths) */
extern u32 n_pass, n_fail, n_check;
extern u32 scr_fb, scr_row, scr_w, scr_h, scr_depth;

/* report file blocks (report.c) */
int  rpt_load(void);              /* the report table; 0 = read */
struct rpt_ent *rpt_find(u32 kind);
int  blk_io(int write, u32 lba, u32 n, void *buf);  /* 0 = done: SCSI Manager while the ROM runs, else 53C96 */
extern u32 rpt_tab[128];

/* test parts */
void check_run(void);                        /* check.c: Full Check, Mac part */
void t_cpu(void); void t_fpu(void); void t_mmu(void); void t_cache(void);    /* cpu.c */
void t_ram(void); void t_vram(void);         /* mem.c */
void t_via(void); void t_scc(void); void t_asc(void); void t_sound(void); void t_rtc(void);
void t_sonic(void); void t_nubus(void);      /* chips.c */
void t_scsi(void);                           /* scsi.c */
int  esp_cmd(int id, const u8 *cdb, int clen, u8 *buf, u32 len, u32 *act, u8 *st, int write);
void esp_init(void);
void t_adb(void);                            /* adb.c */
int  adb_talk(u32 cmd, u8 *reply);           /* polled; bytes received, -1 timeout */
int  adb_activity(void);                     /* a key down or the mouse button */
void adb_quiet(void);
void t_swim(int write);                      /* swim.c */
void t_video(void); void video_info(int items);  /* video.c */
extern int own_clut;                         /* CLUT kind for o_screen after t_video */
void t_rtc_rom(void);                        /* chips.c: PRAM through the ROM, for t_rtc */
void check_items_rtc(void);
void swim_probe(int items);
void adb_rom(int items);
void nubus_scan(int items);
void sonic_prom(int items);
#endif
