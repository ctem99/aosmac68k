/* Hardware probe: shared declarations (docs/diagnostics.md "Hardware probe"). */
#ifndef HWP_H
#define HWP_H
typedef unsigned char u8; typedef unsigned short u16; typedef unsigned int u32;
typedef signed char s8; typedef short s16; typedef int s32; typedef unsigned long long u64;
#include "../../cart/diag.h"
#include "hwp_str.h"

#define R8(a)  (*(volatile u8 *)(a))
#define R16(a) (*(volatile u16 *)(a))
#define R32(a) (*(volatile u32 *)(a))
/* logical address of an MMU table at physical address p: the tables lie in the 1 MB block at
 * $F00000, which the layout record at $F7FC00 ('AOSM', block address at +12) places in physical RAM
 * (boot/memmap.h) */
#define TAB_LOG(p) (R32(0x00F7FC00) == 0x414F534Du && (u32)(p) - R32(0x00F7FC0C) < 0x00100000u ? \
	(u32)(p) - R32(0x00F7FC0C) + 0x00F00000u : (u32)(p))
#define NEL(a) (sizeof(a) / sizeof((a)[0]))

/* rt.S */
u32 lc(u32 base, s32 lvo, u32 *r);
u32 sv(u32 (*fn)(u32), u32 arg);
u32 cpu_regs(u32 out);
u32 cache_push(u32 unused);
u32 safe_rd(u32 addr, u32 size);
u32 safe_wr(u32 addr, u32 size, u32 val);
void trap_code(void);
extern volatile u32 safe_fault, old_trap;
extern volatile u16 sv_sr, sv_set;

/* library bases (rt.c) */
extern u32 SysBase, DOSBase, GfxBase, IntBase, TimerBase;
#define EXEC(lvo, ...) lc(SysBase, lvo, (u32[9]){ __VA_ARGS__ })
#define DOS(lvo, ...)  lc(DOSBase, lvo, (u32[9]){ __VA_ARGS__ })
/* register slots of the u32[9] array */
enum { RD0, RD1, RD2, RD3, RD4, RA0, RA1, RA2, RA3 };
u32 AllocMem(u32 size, u32 flags);
void FreeMem(u32 p, u32 size);
void Forbid(void); void Permit(void); void Disable(void); void Enable(void);
u32 FindTask(u32 name);
u32 OpenLibrary(const char *name, u32 ver);
void CloseLibrary(u32 lib);
u32 OpenDevice(const char *name, u32 unit, u32 io, u32 flags);
void CloseDevice(u32 io);
s32 DoIO(u32 io); void SendIO(u32 io); u32 CheckIO(u32 io); s32 WaitIO(u32 io); void AbortIO(u32 io);
u32 CreateMsgPort(void); void DeleteMsgPort(u32 p);
u32 AvailMem(u32 flags);
u32 CacheControl(u32 bits, u32 mask);
void CacheClearU(void);
u32 SetSignal(u32 n, u32 m);
void Delay(u32 ticks);
u32 dos_open(const char *name, u32 mode);
void dos_close(u32 fh);
s32 dos_read(u32 fh, void *buf, u32 n);
s32 dos_write(u32 fh, const void *buf, u32 n);
u32 IoErr(void);
const char *dos_reason(u32 code);
#define MEMF_PUBLIC 1
#define MEMF_CHIP 2
#define MEMF_FAST 4
#define MEMF_CLEAR 0x10000
#define MEMF_LARGEST 0x20000
#define MODE_OLDFILE 1005
#define MODE_NEWFILE 1006

/* memory and strings */
void mset(void *d, int v, u32 n);
void mcpy(void *d, const void *s, u32 n);
int  mcmp(const void *a, const void *b, u32 n);
u32  slen(const char *s);
int  sieq(const char *a, const char *b);            /* case-insensitive equal */
int  sipre(const char *s, const char *pre);         /* case-insensitive prefix */
char *scpy(char *d, const char *s, u32 n);
int  parse_num(const char *s, u32 *v);              /* $hex, 0xhex, decimal */
u32  be32(const u8 *p);
u16  be16(const u8 *p);

/* output (rt.c): the report file and the console */
void P(int id, ...);                                /* format = string table entry */
void Pt(const char *s);                             /* text read from the system or a device */
void Ptn(const char *s, u32 n);                     /* n characters, unprintables as '.' */
void head(int id, ...);                             /* section heading */
void notdone(int part, int obj, const char *reason, ...);    /* "Not <part>: <obj> (<reason>)"; obj formatted */
void sfmt(char *buf, u32 size, int id, ...);
const char *T(int id);
const char *plural(u32 n, int one, int many);
void out_flush(void);
int  rep_open(const char *set, const char *name);   /* report file S:Probe/<set>.txt or TO= */
void rep_close(void);
int  rep_hold(const char *set);                     /* the set's text held in memory until rep_release (1: held) */
void rep_release(void);
int  brk(void);                                     /* Ctrl-C seen */
u32  save_file(const char *path, const void *buf, u32 n);   /* 0 = written, else the DOS error */
void ensure_dir(void);                              /* S:Probe */
extern const char *rep_path;
extern int quiet;

/* timing (rt.c) */
u16 via_t2(void);                                   /* VIA1 timer 2, 783360 Hz, counting down */
struct clk { u32 acc; u16 last; };
void clk_start(struct clk *c);
u32  clk_poll(struct clk *c);                       /* VIA clocks since clk_start; call at least every 80 ms */
u64  eclock(u32 *freq);                             /* timer.device ReadEClock */
u32  ms_since(u64 e0, u32 freq);
#define VIA_HZ 783360u
void spin_us(u32 us);                               /* busy wait on VIA1 timer 2 */

/* the cartridge's diagnostic table (diag.h) */
const struct dx_ent *dx_find(int id);
u32 dx_get(int id, int idx);                        /* value, 0 when absent */
int dx_ok(void);

/* options of the command line */
struct opt {
	int write, force, motor, floppy, extloop, scan, files, all, tracks, poweroff, pending;
	u32 keys;                                     /* VALIDATE KEYS=n: seconds of the key window */
	u32 cyl, head, secs, unit, addr, val, len, size, debug_set, nextcd, fmode;   /* fmode: floppy capture (MODE=) */
	int has_unit, has_debug, has_nextcd, icon_set;
	u32 icon_x, icon_y;                           /* SPEED ICON=x,y */
	u32 speed_parts;                              /* SPEED: parts named (bit n: part n), 0 = all */
	const char *to, *wtest;
};
extern struct opt O;

/* sets (one file each) */
void mon_cmd(int cmd, char **arg, int narg);
void set_floppy(void); void set_sound(void); void set_serial(void); void set_timers(void);
void set_adb(void); void set_scsi(void); void set_dayna(void); void set_cache(void);
void set_cart(void); void set_system(void); void set_test(void); void set_regs(const char *which); void set_cpu(void);
void set_bootlog(void);
void set_speed(void);                               /* speed.c */
void set_dafb(void); void set_display50(void);      /* dafb.c: DAFB set, 50 Hz display trial */
void set_pdma(void);                                /* pdma.c: PDMA set */
void set_easc(void);                                /* easc.c: sound chip set */
void set_nmi(void);                                 /* nmi.c: level 7 interrupt counter */
void set_coher(void);                               /* coher.c: cache coherency set */
void set_fpu(void);                                 /* fpu.c: FPU set */
u32 coh_code(u32 a); u32 coh_loop(u32 a);           /* rt.S: coherency cases (supervisor, sv) */
u32 fpu_frames(u32 out);                            /* rt.S: FSAVE frames (supervisor, sv) */
void fl_count(void); void fl_skip(void);            /* rt.S: F-line handlers for slot 11 of the Amiga table */
extern volatile u32 fl_n, fl_old, fl_pc, fl_ea, fl_frame, fl_next, fl_ins;
extern volatile u16 fl_fv;
const char *cmd_reason(s32 e, u8 st);               /* scsi.c: io_Error, or the status with the autosense data */
const char *scratch_area(u32 *lba, u32 *n);         /* snap.c: the scratch area on the boot disk (0, or the reason) */
void trap_sites(void);                              /* cart.c: trapped writes by register and site */
void set_software(void); void set_snapshot(void); void set_reports(void);   /* snap.c: machine reports */
void snap_to_hfs(const char *path);
void cmd_profile(const char *arg);
const char *ioerr_text(s32 e);
/* VALIDATE (validate.c) and the parts of the sets it measures with */
void set_validate(void);
int  validate_pending(void);                        /* HWINFO[22] bit 2: Full Check, AmigaOS part pending */
s32  tone(u32 hz, u32 ms, u32 *meas);
s32  tone_ch(u32 hz, u32 ms, u32 mask, u32 *meas);
u32  bench(int k, u8 *buf);
u32  pdesc(u32 urp, u32 la);
int  paula_rate(u32 *got, u32 *want);
struct flck { int swim2, drive, disk, hd, motor, recal, seek; u32 edges, steps, bytes, marks, a1; };
int  floppy_check(struct flck *r);
s32  scmd(u32 io, const u8 *cdb, u32 clen, u8 *buf, u32 len, int rd, u32 *act, u8 *st);
u32  scsi_open(u32 id, u32 io, s32 *err);
int  inquiry(u32 io, u8 *b, char *ven, char *prod, char *rev, int show);
int  check_hfs(const char *path, u8 **mac, u32 *mac_n, u32 *mac_size);   /* snap.c: Full check.txt slot 1 written, slot 0 read */
void validate_finish(const char *path);
s32  scratch_rw(int write, u32 n, u8 *buf, u32 *lba);       /* snap.c: blocks of the scratch area */
void trimcpy(char *d, const u8 *s, u32 n);

#define VIA1 0x50F00000u
#define VIA2 0x50F02000u
#define SCC_DEF 0x50F0C020u
#define ASC 0x50F14000u
#define SWIM 0x50F1E000u
#define ESP 0x50F10000u
#define DAFB 0xF9800000u
#define HWINFO ((volatile u32 *)0x00F7F000)
#define RTGINFO ((volatile u32 *)0x00F7F100)
#define HW_MAGIC 0x414F5348
#endif
