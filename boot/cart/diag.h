/* Cartridge diagnostic table, read by the hardware probe (bench/hwprobe/hwprobe.c, docs/diagnostics.md "Hardware
 * probe"). RTGINFO[15] ($00F7F13C, the handoff page of vecs.c) holds the address of struct dx_tab;
 * 0 = no table. The table holds numbers only: an entry names a cell by id (enum dx_id below), and the
 * probe's string table gives each id its label.
 * Entry: size = bytes of one value (1, 2 or 4; 0 = an address: a function, a buffer, or a structure
 * whose layout is fixed below), count = number of values, the first at addr, the next at
 * addr + stride (struct arrays: one entry per field). Version 1. */
#ifndef DIAG_H
#define DIAG_H
#define DX_MAGIC   0x44494147          /* 'DIAG' */
#define DX_VERSION 1
#define DX_SLOT    15                  /* RTGINFO index */

struct dx_ent { unsigned short id; unsigned char size, count; unsigned int addr; unsigned short stride, grp; };
struct dx_part { const struct dx_ent *ent; unsigned int n; };
struct dx_tab { unsigned int magic; unsigned short version, nparts; struct dx_part part[8]; };

/* virtual CIA timer (vecs.c struct ciat): run flag, last cell value, latch */
struct dx_ciat { unsigned char run; unsigned short last, lat; };
/* ADB transaction log entry (adb.c): VIA tick count, command byte, data length (0xFF = bus timeout),
 * up to 8 data bytes */
#define DX_ADB_N 64
struct dx_adb { unsigned int tick; unsigned char cmd, len, b[8]; unsigned short pad; };
/* trapped custom-register writes (chip.c acc_fault_c; development builds): writes per register (offset / 2),
 * the samples no site holds (chip.c trap_site: slots taken), and the most frequent writing sites, from one write
 * in DX_SITE_SMP. A site: the stacked PC (0: a free slot), its samples, the register offset of its first write,
 * the form (bits 1-0: SSW
 * SIZE, 0 long, 1 byte, 2 word, 3 line; bit 2: MOVEM; bit 3: completed from the frame's write-backs, so the
 * PC is that of an instruction after the writing one, M68040 UM 8.2.1 and 8.4.6). */
#define DX_SITES 64
#define DX_SITE_SMP 7
struct dx_site { unsigned int pc, n; unsigned short reg; unsigned char form, pad; };
struct dx_traps { unsigned int reg[256], lost; struct dx_site site[DX_SITES]; };

enum dx_grp { DG_CHIP = 1, DG_RENDER, DG_SYS, DG_MEM, DG_CIA, DG_PAULA, DG_AUDIO, DG_SERIAL, DG_ADB, DG_JOY,
              DG_LOG, DG_SCSI, DG_FUNC };

enum dx_id {
	D_NONE,
	/* chip.c */
	D_INTENA, D_INTREQ, D_DMACON, D_ADKCON, D_CHIPSET, D_BLITS, D_BIGBLITS, D_WFAULTS, D_CMFAULTS, D_TRFAULTS,
	D_DIRTY_N, D_PAL_GEN, D_PTE_CUSTOM, D_MMU_PTR_NEXT, D_MMU_PT_NEXT,
	/* vecs.c: renderer */
	D_FRAMES, D_TICKS, D_RENDERS, D_RND_CLK, D_RND_ROWS, D_RND_FULL, D_RND_MAX, D_RENDER_DIV, D_CLUT_MODE,
	D_CLUT_OWN, D_CLUT_DIRECT, D_FB, D_FBROW, D_FBW, D_FBH, D_FBDEPTH, D_COP_C2, D_LASTCOP, D_LASTC2,
	D_LASTCON, D_LASTN, D_FIRSTP, D_LASTP, D_HAM, D_MULTI, D_SFM, D_DIRECT, D_EHB, D_GFXBASE, D_VPOS,
	D_DISP_SR, D_RTG_OFF,
	/* vecs.c: system */
	D_HAVE_HW, D_DUAL_SCC, D_CONS_OFF, D_SCC_BASE, D_RAM_SIZE, D_FAST_LIMIT, D_EXC_COUNT, D_MACIRQ, D_L5,
	D_ASC_IRQ_ST, D_ASC_DEAD, D_DEV_LOCK,
	/* vecs.c: memory */
	D_CK, D_CK_N, D_RES_LO, D_RES_HI, D_RES_N,
	/* vecs.c: virtual CIAs */
	D_CIA_TA_A, D_CIA_TB_A, D_CIA_TA_B, D_CIA_TB_B, D_CIA_MASK_A, D_CIA_MASK_B, D_CIA_PEND_A, D_CIA_PEND_B,
	D_CIA_DELIV_A, D_CIA_DELIV_B, D_KEYS_DELIVERED, D_T2_ACC, D_CIA_ACC,
	/* paula.c */
	D_P_POS, D_P_END, D_P_PER, D_P_VOL, D_P_MODE, D_P_STARVED, D_P_MQR, D_P_MQW, D_PAULA_MIXER, D_PAULA_LAG,
	D_AUD_IRQS, D_PAULA_UNDER,
	/* devices/audio.c */
	D_A_CUR, D_A_QH, D_A_PTR, D_A_LEN, D_A_IDX, D_A_STEP, D_A_VOL, D_A_CYCLES, D_A_KEY, D_A_PREC, D_A_STOPPED,
	D_A_ALLOCQ, D_A_NEXTKEY, D_ASC_UP, D_ASC_ON, D_ASC_BM, D_ROM_VOL, D_ROM_FIFO, D_ASC_VOL, D_TIME_PACE,
	D_SAMPLES, D_WRITES, D_LEVEL_EST, D_PACE_ACC, D_SINCE,
	/* devices/serial.c */
	D_S_ON, D_S_OPENS, D_S_BAUD, D_S_READLEN, D_S_STOPBITS, D_S_SERFLAGS, D_S_WR3, D_S_WR4, D_S_WR5, D_S_TC,
	D_S_RBSIZE, D_S_RBH, D_S_RBT, D_S_ERR, D_S_OVR, D_S_RXOFF, D_S_TXOFF, D_S_STOPPED, D_S_RR0, D_UNIT1_OK,
	D_DEF_BAUD, D_SER_RX, D_SER_TX,
	/* adb.c */
	D_ADB_KEYS, D_ADB_MOUSE, D_ADB_SR, D_ADB_REPLIES, D_ADB_BTN, D_ADB_LAST_STATUS, D_ADB_LAST_STATE,
	D_ADB_STATE, D_ADB_LAST_POLL, D_MOUSE_X, D_MOUSE_Y, D_MOUSE_LEFT, D_MOUSE_RIGHT, D_ADB_LOG, D_ADB_LOG_N,
	D_ADB_REQ, D_JOY_ON, D_JOY_LAYOUT, D_JOY_BITS, D_JOY_KEYS, D_LL_CALLS, D_LL_BASE,
	/* vecs.c: RAM log */
	D_BLOG_BUF, D_BLOG_POS, D_BLOG_SIZE,
	/* scsi.c */
	D_ESP_OK, D_NBOOTVOL,
	/* functions */
	D_FN_SNDVARIANT,
	/* devices/serial.c: receive interrupt */
	D_SER_IRQ, D_SER_RXI, D_SER_STORM,
	/* devices/serial.c: MIDI mode */
	D_S_WR11, D_S_MIDICLK, D_S_MIDI,
	/* devices/serial.c: Paula's serial port */
	D_S_PAULA, D_PS_CH, D_PS_DR, D_PS_PER, D_PS_RX, D_PS_TX, D_PS_DROP,
	/* paula.c: the level (autocfg.h PAULA_*; HWProbe SPEED sets it for its measurement) */
	D_PAULA_LEVEL,
	/* chip.c: trapped writes by register and site (struct dx_traps; development builds) */
	D_TRAPS,
	/* vecs.c: the renderer's parts (VIA clocks: copper run and signatures, line loop; rows the rolling band
	 * alone drew and their clocks; lines gone through for sprites alone) */
	D_RND_COPCLK, D_RND_LINECLK, D_RND_BANDROWS, D_RND_BANDCLK, D_RND_SPRLINES,
	/* chip.c: trapped writes into page 0; vecs.c: interrupts per Mac level that no source of the extension claimed
	 * (index 0: the spurious interrupt, vector 24; 7: the level 7 autovector, passed on to the Amiga table) */
	D_LOWFAULTS, D_IRQ_UNEXP,
	/* vbr.c: the Amiga table (vbr_amiga: 0, or the table a program moved VBR to; HWProbe NMI puts its level 7
	 * handler into slot 31 there) */
	D_VBR_AMIGA,
	/* chip.c: bus errors resumed by the fix-up table (cart.S fix_tab: the pseudo-DMA moves of scsi.c esp_blind) */
	D_FIX_TEA,
	/* chip.c: access fault loops given up (the fault-loop guard, acc_fault_c); development builds: the address whose
	 * fault is taken doing nothing, so that it comes back (bench/crashtest's loop step) */
	D_FAULT_LOOPS, D_LOOP_TEST,
	/* chip.c: not 0: every descriptor change of the trap paths flushes with PFLUSHA instead of PFLUSH (An) of its page
	 * (analysis/gap-plan.md G2); bit 0 the cell's own (HWProbe SPEED measures both), bit 1 set with 24-bit user tables */
	D_FLUSH_ALL,
	/* chip.c: the M bit self-check at the start (mbit_check: 1 right, 2 M clear after a write that followed a read, 3
	 * M set by a read, 0 not run) and the modified-page collector u32 chip_mod_pages(u32 lo, u32 hi, u32 *bm),
	 * supervisor mode (analysis/gap-plan.md G3a) */
	D_MBIT_SELF, D_FN_MOD_PAGES,
	/* vecs.c: the renderer on the M bits (analysis/gap-plan.md G3b): bit 0 the rolling band instead (A/B), bit 1 no
	 * frame reuse for scrolling (A/B); the written pages it found and the lines it drew for a changed row signature */
	D_RND_BAND, D_RND_MPAGES, D_RND_MLINES,
	/* vecs.c: frame reuse for scrolling (cart/vecs.c "Scrolling", scr_move): renders whose rows were reused, rows moved */
	D_RND_SCROLL, D_RND_SCRROWS,
	/* vbr.c: the interrupt stack (analysis/gap-plan.md P6): its address (IST_SIZE bytes, the lowest 64 the canary),
	 * its deepest use in bytes (from its fill pattern), the overflows found (canary overwritten); development builds:
	 * the entries of each ISTACKM slot (cart.S: l6_sp, acc_sp, trace_sp, scc_sp) that found it in use */
	D_ISTACK, D_ISTACK_DEEP, D_ISTACK_OVER, D_ISTACKM_REENT,
	/* vbr.c: Line-A sites (analysis/gap-plan.md G5a; cart.S aline_hook): the writes carried out (Kickstart's sites', G5b,
	 * among them), the sites in the set (programs' only), and
	 * u32 aline_site(u32 pc, u32 on), supervisor mode: on 1 makes the write at pc a site, 0 puts it back; 1 done */
	D_ALINE_N, D_ALINE_SITES, D_FN_ALINE,
	/* move16.h: not 0 = no MOVE16 in the renderer's row copies and fills, rtg_shadow and Mac.card (analysis/gap-plan.md
	 * G8: the A/B; HWProbe SPEED measures both); the cell is RTGINFO[16] ($00F7F140), which Mac.card reads too */
	D_MOVE16,
	D_COUNT
};

/* entry initialisers: a variable, an array, a field of a struct array, a function or buffer address */
#define DX_V(id, v, g)     { id, sizeof(v), 1, (unsigned int)&(v), 0, g }
#define DX_A(id, a, g)     { id, sizeof((a)[0]), sizeof(a) / sizeof((a)[0]), (unsigned int)(a), sizeof((a)[0]), g }
#define DX_F(id, a, f, g)  { id, sizeof((a)[0].f), sizeof(a) / sizeof((a)[0]), (unsigned int)&(a)[0].f, sizeof((a)[0]), g }
#define DX_S(id, v, g)     { id, 0, 1, (unsigned int)&(v), sizeof(v), g }
#define DX_P(id, p, g)     { id, 0, 1, (unsigned int)(p), 0, g }
#define DX_N(a)            (sizeof(a) / sizeof((a)[0]))
#endif
