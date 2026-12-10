/* aosmac68k cartridge: shared declarations */
typedef unsigned char u8; typedef unsigned short u16; typedef unsigned int u32; typedef short s16; typedef int s32;
/* code run once per cold start: gcc optimises a cold function for size (GCC manual, "Common Function
 * Attributes", cold), which keeps the cartridge below $F4DC00 (cart/link.ld) */
#define COLD __attribute__((cold))
/* zeroed state behind vbr_tab's page, outside the image (cart/link.ld .hibss, $F4D000-$F4DBFF; vecs.c cart_state
 * clears it at every start): for buffers that need not lie in the image, so that they take none of its room */
#define HIBSS __attribute__((section(".hibss")))

/* read a custom-chip cell: through the write window too, since the custom page itself traps reads
 * while a program runs on VBR 0 (chip.c custom_rmode) */
#define CR(off)  (*(volatile u16 *)((u32)cw + (off)))
#define CRL(off) (*(volatile u32 *)((u32)cw + (off)))
extern volatile u16 *cw;          /* write window: $DFF000, or the writable alias $DFE000 once the MMU is on */
#define CW(off) (cw[(off) >> 1])
#define CWL(off, v) do { u32 _v = (v); CW(off) = (u16)(_v >> 16); CW((off) + 2) = (u16)_v; } while (0)

/* CIA register windows: CIA-A $BFE001 / CIA-B $BFD000, or their writable aliases $DFD001 / $DFC000
 * once the MMU is on (the CIA pages are write-protected then: chip.c, cia_write in vecs.c) */
extern volatile u8 *ciaa_p, *ciab_p;
void cia_write(int b, u32 reg, u8 v);
void cia_icr_read(int b);

extern u16 intena, intreq, dmacon;
/* chip RAM address mask of the custom chips' DMA pointers: $1FFFFE (2 MB, Agnus/Alice's 21 bits), or
 * the end of a larger chip RAM minus 2 (memmap.h; vecs.c vecs_init) */
extern u32 chip_mask;
extern u32 blits_c, wfaults_c, cmfaults_c, trfaults_c, bigblits_c, ciafaults_c, rdfaults_c, lowfaults_c, ciardfaults_c;
void custom_write(u32 off, u16 v);
/* the plain custom registers: custom_write only stores their cell, so a write through the alias $DFE000 is the whole
 * write (chip.c cus_plain; vecs.c patch_plain rewrites Kickstart's write sites to them). off even. */
extern const u32 cus_plain[8];
#define CUS_PLAIN(off) ((off) < 0x200 && (cus_plain[(off) >> 6] >> (((off) >> 1) & 31) & 1))
extern int chip_set, chip_aga, chip_ecs;   /* chip set presented: 0 OCS, 1 ECS, 2 AGA (chip.c) */
void chip_select(int set);
/* joystick layer on port 2 (adb.c): functions, keys (raw ADB codes), state */
enum { JOY_UP, JOY_DOWN, JOY_LEFT, JOY_RIGHT, JOY_RED, JOY_BLUE, JOY_GREEN, JOY_YELLOW, JOY_PLAY, JOY_FWD, JOY_RWD, JOY_N };
extern u8 joy_keys[JOY_N];
extern volatile u8 joy_on, joy_layout;
extern volatile u8 ovl_on;          /* status overlay shown (vecs.c ovl_draw; adb.c: Command + Control + O) */
extern volatile u32 joy_bits;
void joy_hook(void);
int adb_from_amiga(u8 raw);         /* adb.c: ADB key code of an Amiga raw key code, $FF none */
extern u32 aga_pal[256], pal_gen; /* palette, 24-bit RGB, and its change counter (chip.c) */
int aga_setcol(u32 *pal, u32 n, u16 v, u16 bplcon3, u16 bplcon2);
/* sprites (sprite.c), used by the renderer line by line */
extern u8 spr_arm;                  /* sprites armed by CPU writes (chip.c custom_write) */
extern u16 spr_clx;                 /* collisions of the frame being rendered (CLXDAT bits) */
void spr_frame(const u16 *r, int wb);
void spr_move(u16 reg, u16 v);
int spr_dma(int y, int on);
u32 spr_sig(int m);
int spr_pixels(int m, const u8 *L, int w, int g0, int g1, int x0, int res, int pw, u16 con2, u16 con4, u16 clx, u16 clx2,
               int dpf, u8 bplam, int col, u16 *px, u8 *pc, int max);
void spr_bplcol(const u8 *L, int w, u8 bplam, u16 clx, u16 clx2, int step);
int spr_ecs_shres(int m, u8 *L, int w, int g0, int g1, int x0, u16 con2, u16 clx, int col, u16 *px, u8 *pc, int max);
extern volatile u32 dr_lo[], dr_hi[];
extern volatile int dr_n;
void chip_init(void);
int mmu_enable(void);
/* Paula's audio channels (paula.c) */
extern u16 adkcon;
void audio_tick(u32 via_clocks);                 /* VIA tick: manual-mode words, DMA timing before the mixer runs */
void paula_dmacon(u16 old, u16 now);
void paula_reg(u32 off, u16 v);                  /* AUDxPER, AUDxVOL, AUDxDAT */
void paula_ack(u16 intreq_clr);
int  paula_busy(void);
extern u8 paula_busy_tick;
void paula_render(s16 *l, s16 *r, int n);        /* add n samples at 22254.5 Hz (l = 0: advance only) */
extern u8 paula_mixer, paula_level;          /* paula_level: autocfg.h PAULA_* */
void paula_filter(s16 *l, s16 *r, int n);        /* Maximum: the Amiga's output filters */
u16  vecs_t2(void);                              /* vecs.c: VIA1 T2 now (783360 Hz down-counter) */
extern u32 aud_irqs_c, paula_under_c;

/* private vector table (vbr.c): the CPU's table, the Amiga table programs see, the dispatch to a
 * program's own autovector (cart.S l6_handler) */
extern u32 vbr_tab[], vbr_init_tab[], vbr_fault_c;
#define VBR_EXEC 768                             /* vbr_exec_tab: the Amiga table's handlers at start (exec's), in */
#define vbr_exec_tab (vbr_tab + VBR_EXEC)        /* vbr_tab's page behind the Line-A sites (vbr.c) */
extern volatile u32 *vbr_w, *vbr_amiga;
extern volatile u16 disp_sr, disp_vec;
extern u32 disp_prog;
void vbr_init(void);
#define IST_SIZE   16384                         /* istack (vbr.c): bytes, cart.S ISTACK_SIZE */
#define IST_FILL   0x4953544Bu                   /* 'ISTK': istack's fill pattern */
#define IST_CANARY 16                            /* longs at its bottom: the canary (64 bytes) */
extern u32 istack[], ist_deep, ist_over_c;
#ifndef RELEASE
extern u32 ist_reent[5];                         /* cart.S: ISTACKM slots entered while in use */
#endif
void istack_fill(void);                          /* vbr.c: the pattern, at each cold start */
void istack_check(u32 pc);                       /* vbr.c: from the VIA1 tick */
void crash_istack(u32 pc, u32 lo, u32 deep);     /* crash.c: an interrupt stack overflow recorded */
void vbr_set(int n, u32 handler);
#define AL_SET 1024                              /* Line-A sites (vbr.c, cart.S aline_hook): their set at vbr_tab + AL_SET, */
#define AL_N   256                               /* AL_N entries of 8 bytes */
extern u32 aline_n, aline_sites;
u32 aline_site(u32 pc, u32 on);                  /* vbr.c: the write at pc made a Line-A site (1) or put back (0) */
u16 al_word(u16 op);                             /* vbr.c: the A-line word of a MOVE, 0 for another instruction */
u16 al_orig(u16 w);                              /* vbr.c: the MOVE whose A-line word w is */
void aline_wb(u32 a, u32 d, u32 size, u32 sr);   /* chip.c: a Line-A site's write that is not a plain register */
void vbr_wrote(int n, u32 v);
void vbr_adopt(u32 table);
int  vbr_ours(int n, u32 v);
u32  vbr_get(int n);                             /* slot n of the Amiga table (guarded slots of page 0 included) */
void vbr_put(int n, u32 v);
void vbr_guard_low(volatile u32 *alias);
int  vbr_low_fix(void);
void vbr_low_enter(void);
extern volatile u32 *vbr_low_w;
void custom_rmode(int on);                       /* chip.c: custom-page reads trapped too (VBR 0) */
void low_open(void);                             /* chip.c: page 0 writable (the program's own memory) */
u32 chip_mod_pages(u32 lo, u32 hi, u32 *bm);     /* chip.c: pages of [lo, hi) written since the last call (M bits) */
extern u32 mbit_self;                            /* chip.c: M bit self-check at the start, 1 right */
void crash_super(void (*fn)(void));              /* crash.c: fn in supervisor mode at IPL 7 (exec Supervisor) */
extern u8 vbr_virt0;                             /* vbr.c: a program runs on the virtual VBR 0 (WHDLoad) */
extern volatile u32 *vbr_os;
int vbr_whd_enter(u32 anchor);                   /* vbr.c: WHDLoad's MOVEC VBR rerouted, VBR 0 virtual */
int vbr_whd_patch(u32 anchor);
int  vecs_disp(int ipl, int bit);                /* vecs.c: INTREQ bit set up for cart.S l6_disp from another interrupt, or -1 */
void beam_live(void);                            /* vecs.c: VPOSR/VHPOSR cells from the VIA clock now */
void cia_live(void);                             /* vecs.c: CIA timers, ICR cells, INTREQ now (reads at IPL 6-7) */

/* 68000 compatibility and CPU Options (m68k.c) */
int  m68k_compat(u32 frame, u32 vec);
void m68k_patch_handler(u32 h);
void cpu_settings(u32 hwinfo17);
void cpu_apply(u32 execbase);
void cpu_rom_restore(void);
u32  m68k_handler(int n);
extern int cache_mode, cpu_sel, m68k_on;   /* CPU Caches 0-4 (chip.c), CPU 0-6, 68000 Compatibility */
extern u32 cpu_attn_real, cc_allow, cc_orig;
extern const u8 cpu_cache_default[7];
void cc_hook(void);

#define BLOG_SIZE 32768                 /* RAM log ring (vecs.c blog_put, bootlog.c), power of 2; must match cart/link.ld */
/* Debug console (vecs.c). RELEASE: each call reduces to the evaluation of its arguments, so no log
 * text reaches the binary. */
#ifdef RELEASE
#define puts_(s) ((void)(s))
#define hex(v, n) ((void)(v), (void)(n))
#define dec_(v) ((void)(v))
#else
void puts_(const char *s);
void hex(u32 v, int n);
void dec_(u32 v);
#endif
