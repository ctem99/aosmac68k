/* aosmac68k "virtual ECS/CIA v0": bootinfo, SCC console, VIA1 timer service, virtual CIA timers/TOD,
 * interrupt selection, copper/bitplane renderer. boot/cart fork: real-Mac handoff (HWINFO), dual SCC,
 * exception/Alert/heartbeat diagnostics, depth-aware pixels.
 * Custom register offsets: AmigaOS 3.1 v40/include/hardware/custom.i (vposr 4, vhposr 6, cop1lc $80,
 * diwstrt $8E, diwstop $90, ddfstrt $92, ddfstop $94, bplpt $E0, bplcon0 $100, bpl1mod $108,
 * bpl2mod $10A, color $180). Bootinfo: Linux uapi/asm/bootinfo.h + bootinfo-mac.h; qemu q800.c puts it
 * at (end of the highest ELF segment + 1) & ~1 = $1000000 for this image.
 * CIA: CIA-A reg n at $BFE001 + n*$100, CIA-B reg n at $BFD000 + n*$100 (hardware/cia.i naming);
 * regs 4 TALO 5 TAHI 6 TBLO 7 TBHI 8 TODLO 9 TODMID A TODHI D ICR E CRA F CRB. */
#include "vecs.h"
#include "../autocfg.h"
#include "diag.h"
#include "../memmap.h"
#define M16_DEFINE                    /* m16_lines, m16_fill defined here for the cartridge (chip.c too) */
#define M16_SCOPE
#include "../move16.h"
#define MREC ((struct mm_rec *)MM_REC_ADDR)
extern u32 mmu_mapped[];              /* chip.c */
extern int mmu_a24;                   /* chip.c: 24-bit addressing in user mode */
void rtg_shadow(int full);            /* chip.c */
extern void mmu_boot(u32 root);       /* cart.S */
extern struct dx_tab dx_tab;
void crash_exc(u32 frame, u32 vec), crash_alert(u32 num, u32 caller), crash_tick(void);   /* crash.c */
extern u32 crash_loop_n;                                   /* crash.c: a fault loop given up (chip.c acc_fault_c) */
static void dx_fill(void);
#define VIA1 ((volatile u8 *)0x50F00000)
#define vT1CL 0x0800
#define vT1CH 0x0A00
#define vT1LL 0x0C00
#define vT1LH 0x0E00
#define vT2CL 0x1000
#define vT2CH 0x1200
#define vACR  0x1600
#define vIFR  0x1A00
#define vIER  0x1C00
#define CIAA(n) (ciaa_p[(n) * 0x100])
#define CIAB(n) (ciab_p[(n) * 0x100])

extern void l6_handler(void);
extern volatile u8 icr_taken_a, icr_taken_b;
extern volatile u8 mouse_x, mouse_y, mouse_left, mouse_right;
extern volatile u32 adb_keys_c, adb_mouse_c, adb_sr_c, adb_replies_c, adb_btn_c;
extern volatile u8 adb_last_status, adb_last_state;
int key_pop(void);
void adb_init(void);
void adb_tick(void);

static u32 fb, fbrow, fbw, fbh, fbdepth, scc;
static u32 ram_size;                /* bytes of Mac RAM (HWINFO[12] or the first bootinfo BI_MEMCHUNK) */
/* Physical RAM chunks (start, size; page aligned, ascending, merged): HWINFO[24..40] from the loader,
 * or the bootinfo BI_MEMCHUNK records on the qemu -kernel bench. mmu_enable() maps them and may
 * shorten the list (tables full, I/O space); what is left is RAM the cartridge may touch. */
#define MAXCK 8
static u32 ck[2 * MAXCK];
static int ck_n;
static void ck_add(u32 s, u32 len)
{
	u32 e = (s + len) & ~0xFFFu;
	int i, j, k;
	s = (s + 0xFFF) & ~0xFFFu;
	if (e <= s) return;
	for (i = 0; i < ck_n; i++) {
		u32 cs = ck[2 * i], ce = cs + ck[2 * i + 1];
		if (e < cs) break;
		if (s <= ce) {
			if (s < cs) cs = s;
			if (e > ce) ce = e;
			for (j = i + 1; j < ck_n && ck[2 * j] <= ce; j++)
				if (ck[2 * j] + ck[2 * j + 1] > ce) ce = ck[2 * j] + ck[2 * j + 1];
			ck[2 * i] = cs; ck[2 * i + 1] = ce - cs;
			for (k = j; k < ck_n; k++) { ck[2 * (k - j + i + 1)] = ck[2 * k]; ck[2 * (k - j + i + 1) + 1] = ck[2 * k + 1]; }
			ck_n -= j - (i + 1);
			return;
		}
	}
	if (ck_n == MAXCK) return;
	for (j = ck_n; j > i; j--) { ck[2 * j] = ck[2 * j - 2]; ck[2 * j + 1] = ck[2 * j - 1]; }
	ck[2 * i] = s; ck[2 * i + 1] = e - s; ck_n++;
}
/* a lies in memory the diagnostics may read: the low 16 MB (every page there is mapped, memmap.h)
 * or fast RAM the full tables map */
static int ram_addr(u32 a)
{
	u32 i;
	if (a < MM_LOW16) return 1;
	for (i = 0; i < MREC->n; i++) if (a - MREC->x[i].log < mmu_mapped[i]) return 1;
	return 0;
}
int vecs_ram_addr(u32 a) { return ram_addr(a); }          /* crash.c, diagrun.c */
/* a lies in RAM a program can own (memmap.h extents MMX_CHIP, MMX_FAST, MMX_EXT, as far as the full
 * tables map them): not the block, its read-only view at its own physical address (MMX_VIEW), the
 * chip RAM mirror or the zero page behind unused addresses (vbr.c vbr_whd_patch) */
int vecs_prog_ram(u32 a)
{
	u32 i, k;
	for (i = 0; i < MREC->n; i++) {
		k = MREC->x[i].kind;
		if ((k == MMX_CHIP || k == MMX_FAST || k == MMX_EXT) && a - MREC->x[i].log < mmu_mapped[i]) return 1;
	}
	return 0;
}
static u32 renders;
u32 chip_mask = 0x001FFFFEu;
volatile u32 frames_c, ticks_c;

/* Real-Mac handoff block written by the boot loader (boot/stage2.c) at $F7F000, in cart space that
 * exec neither scans for code nor allocates. Absent on the qemu -kernel bench (RAM there is zero).
 * Layout (stage2.c header): [1] format, [3..7] framebuffer, [8..10] SCC/VIA1/VIA2, [12] RAM size,
 * [13] boot count, [14] render divisor (Display Updates: 1 every frame, 2 every second frame), [15] CLUT mode, [16] SCSI ID, [24] RAM chunk count,
 * [25..40] chunks; format 3 adds the boot settings (Early Startup Control, bootcfg.h): [17] chip set /
 * P96 / joystick flags, [18] fast RAM limit, [19..21] joystick keys, [22] bit 1 Mac mouse button
 * down at takeover, [23] settings block LBA; [48..55] serial (serial.device); [63] cart_state. */
#define HWINFO ((volatile u32 *)0x00F7F000)
#define HW_MAGIC 0x414F5348          /* 'AOSH' */
static int have_hw, dual_scc, clut_mode, cons_off;
static u32 render_div = 1;           /* a render every render_div frames (HWINFO[14]; diag.h D_RENDER_DIV) */
static u32 fast_limit = 0xFFFFFFFF;  /* bytes of fast RAM add_fast_ram may add (boot settings) */
static int rtg_off;                  /* boot settings: P96 Mac.card off (RTGINFO stays without magic) */

/* ---- P96 Mac.card (boot/p96/) info block: fixed address in the same exec-ignored cart page as HWINFO.
 * Filled in vecs_init on both boot paths; the card reads [1..5,7] in FindCard/InitCard and writes [6]
 * from SetSwitch. [0] 'RTGI', [1] fb, [2] bytes/row, [3] width, [4] height, [5] depth,
 * [6] rtg_active (card-owned: 1 = the RTG screen owns the framebuffer, chipset renderer stays out),
 * [7] clut_mode (what the chipset renderer expects back), [8] puts_, [9] hex (debug console),
 * [10] physical end of the video RAM (HWINFO[43], format 4; 0 = unknown). Depth [5]: 8 (CLUT),
 * 16 (x1555) or 32/24 (xRGB) for the card. */
#define RTGINFO ((volatile u32 *)0x00F7F100)
#define RTG_MAGIC 0x52544749         /* 'RTGI' */

/* ---- sound chip (ASC/EASC, $50F14000: Linux ASC_BASE, qemu q800.c) interrupt ----
 * In the GLUE A/UX interrupt mapping this cartridge selects (VIA1 PB6 low), the sound chip has a CPU
 * level of its own, 5 (qemu hw/m68k/q800-glue.c, NetBSD: 2 VIA2 except ethernet and sound, 3 ethernet,
 * 4 SCC, 5 sound, 6 VIA1); it does not go through VIA2, so VIA2's IER does not hold it off. Reading
 * the FIFO interrupt status (+$804) acknowledges it. l5_handler (cart.S, IPL 7) calls l5_service,
 * which acknowledges and keeps the status bits for the audio.device mixer (asc_irq_st). More than
 * L5_STORM interrupts between two VIA ticks (255 us) means the chip does not let go: FIFO mode off
 * for good (asc_dead), audio.device keeps its timing without sound. */
#define ASC ((volatile u8 *)0x50F14000)
#define L5_STORM 64
volatile u8 asc_irq_st, asc_dead;
static volatile u32 l5_c, l5_tick;
static u8 l5_said;
/* interrupts per Mac level that no source of the extension claimed (diag.h D_IRQ_UNEXP; [PIT] R7, H10: the NuBus
 * controller's write-buffer error interrupt has no documented level): 0 the spurious interrupt (vector 24), 1 and 6
 * VIA1 without its shift register or timer 1 flag (cart.S l6_handler), 2 and 3 every one (macirq_report), 4 the SCC
 * without serial.device, 5 the sound chip with no status bit, 7 the level 7 autovector (passed on) */
u32 irq_unexp[8];
void l5_service(void)
{
	u8 st = ASC[0x804];
	asc_irq_st |= st;
	if (!st) irq_unexp[5]++;
	l5_c++;
	if (++l5_tick > L5_STORM && !asc_dead) {
		asc_dead = 1;
		ASC[0x801] = 0;                  /* FIFO mode off */
		(void)ASC[0x804];
	}
}
static void asc_quiet(void)              /* nothing may interrupt later; pending interrupt acknowledged */
{
	if ((ASC[0x800] & 0xF0) == 0xB0) {
		/* Batman/EASC (Quadra 800): interrupts masked per channel as the ROM leaves them
		 * (SndPrimitives.a FinishBatmanInit); FIFO mode and the sample-rate converter stay as set
		 * up, since a mode change needs Batman's housekeeping (cart/devices/audio.c) */
		ASC[0xF09] = 1; ASC[0xF29] = 1;
	} else {
		ASC[0x801] = 0;                  /* classic ASC: off, FIFOs cleared */
		ASC[0x803] = 0x80; ASC[0x803] = 0;
	}
	(void)ASC[0x804];
}

/* ---- console: SCC channel A (modem port: ctl base+2, data base+6), and channel B (printer port:
 * ctl base+0, data base+4) when the loader set both up. Layout: Linux arch/m68k/mac/config.c
 * (MAC_SCC_QUADRA) and drivers/tty/serial/pmac_zilog. RR0 bit 2 = Tx buffer empty. */
/* A transmitter that never reports "Tx buffer empty" (no clock, absent chip) must not stall the
 * caller, which is often the IPL 6 tick: after 4 timeouts in a row that channel is dropped. */
static __attribute__((unused)) u8 scc_dead[2], scc_to[2];
/* Console output from the VIA tick (heartbeat) waits ~1 ms a character at 9600 baud with the tick
 * held off: meanwhile it keeps draining the serial.device receivers (3-byte FIFOs). */
static volatile u8 in_tick;
extern void macser_rx(void) __attribute__((weak));
#ifndef RELEASE
static void putc1(u32 ctl, u32 dat, char c)
{
	int n = 20000, ch = (ctl & 2) ? 0 : 1;
	if (scc_dead[ch]) return;
	while (!(*(volatile u8 *)ctl & 4) && --n) if (in_tick && macser_rx) macser_rx();
	if (!n) { if (++scc_to[ch] >= 4) scc_dead[ch] = 1; return; }
	scc_to[ch] = 0;
	*(volatile u8 *)dat = (u8)c;
}
/* RAM log: the console text without CRs in a ring at blog_buf (link.ld, outside the loaded image),
 * blog_pos = characters so far; cart/bootlog.c writes it to S:Boot.log once DOS is up. Kept whether
 * or not the serial console is on. */
extern u8 blog_buf[];
volatile u32 blog_pos;
static void blog_put(char c)
{
	/* callers run in user and supervisor mode (no SR access): an interrupt between the read and the
	 * increment of blog_pos can overwrite one character, which a log tolerates */
	if (c == '\r') return;
	blog_buf[blog_pos++ & (BLOG_SIZE - 1)] = (u8)c;
}
static void putc_(char c)
{
	blog_put(c);
	if (!scc || cons_off) return;
	/* both ports set up (real Mac): console on the printer port (B); the modem port (A) belongs to
	 * serial.device (cart/devices/serial.c). Otherwise (qemu -kernel bench) channel A. HWINFO[48]
	 * bits 0-1 = 1 (boot selector; layout in serial.c): console off, the SCC is left alone and both
	 * ports belong to serial.device. */
	if (dual_scc) putc1(scc, scc + 4, c);
	else putc1(scc + 2, scc + 6, c);
}
void puts_(const char *s) { while (*s) { if (*s == '\n') putc_('\r'); putc_(*s++); } }
void hex(u32 v, int n) { static const char h[] = "0123456789abcdef"; while (n--) putc_(h[(v >> (4 * n)) & 15]); }
#endif
static u32 be32(const u8 *p) { return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3]; }

static COLD void bootinfo(void)
{
	const u8 *p = (const u8 *)MM_BOOTINFO;          /* vecs_early's copy (qemu's at $1000000 is fast RAM now) */
	int n;
	for (n = 0; n < 64; n++) {
		u16 tag = (u16)((p[0] << 8) | p[1]), size = (u16)((p[2] << 8) | p[3]);
		const u8 *d = p + 4;
		if (tag == 0 || size < 4) break;
		if (tag == 0x8001) fb = be32(d);
		if (tag == 0x8002) fbdepth = be32(d);
		if (tag == 0x8003) fbrow = be32(d);
		if (tag == 0x8004) { u32 v = be32(d); fbw = v & 0xffff; fbh = v >> 16; }
		if (tag == 0x8006) scc = be32(d);
		if (tag == 0x0005) {                                         /* BI_MEMCHUNK: addr, size */
			if (!ram_size) ram_size = be32(d + 4);
			ck_add(be32(d), be32(d + 4));
		}
		/* BI_COMMAND_LINE (qemu -append; Linux uapi/asm/bootinfo.h tag 7, a NUL-terminated string):
		 * "chipset=ocs", "chipset=ecs" or "chipset=aga" presents that chip set on the -kernel bench, as
		 * the boot settings do on a Mac (boot_settings, HWINFO[17] bits 0-1) */
		if (tag == 0x0007) {
			static const char key[] = "chipset=";
			int i, k;
			for (i = 0; i + 15 <= size && d[i]; i++) {
				for (k = 0; k < 8 && d[i + k] == (u8)key[k]; k++) ;
				if (k < 8) continue;
				if (d[i + 9] == 'c' && d[i + 10] == 's') {
					if (d[i + 8] == 'o') chip_select(0);
					if (d[i + 8] == 'e') chip_select(1);
				}
				if (d[i + 8] == 'a' && d[i + 9] == 'g' && d[i + 10] == 'a') chip_select(2);
				break;
			}
		}
		p += size;
	}
}

static void scc_init(void)
{
	volatile u8 *ctl = (volatile u8 *)(scc + 2);
	static const u8 seq[] = { 9, 0x80, 4, 0x44, 3, 0xc1, 5, 0x6a, 11, 0x50, 12, 10, 13, 0, 14, 1 };
	unsigned i;
	(void)*ctl;
	for (i = 0; i < sizeof seq; i++) *ctl = seq[i];
}

/* ---- virtual CIA v0 ----
 * The registers are memory cells the tick (VIA1, 3916.8 Hz) keeps up to date; reads by Amiga code
 * are plain reads. With the MMU on, the two CIA pages are write-protected like the custom page
 * (chip.c): every write by Amiga code arrives in cia_write(), so the 8520's write semantics hold
 * however often or with whatever value a register is written (8520 data sheet, interval timers;
 * HRM 8520 timers; WinUAE cia.cpp):
 *  - TxLO/TxHI writes go to the latch (reset value $FFFF); a TxHI write loads the counter from the
 *    latch when the timer is stopped, and in one-shot mode (RUNMODE, bit 3) always, starting it
 *    (START then reads back 1). A running continuous timer keeps counting: the counter cells get
 *    their count back.
 *  - FORCE LOAD (CRA/CRB bit 4, a strobe that reads back 0) loads the counter from the latch.
 *  - A timer counts while START (bit 0) is set, and only then: clearing START stops it and the
 *    counter holds its value. (Before, a write was inferred from a changed cell, and a stopped timer
 *    went on counting: a one-shot timer restarted with the count it held was never seen to restart.)
 *  - The count that reaches 0 sets the pending ICR flag and reloads the counter from the latch; a
 *    one-shot timer then stops (START cleared). A continuous timer's reload takes one count, so its
 *    period is latch + 1 counts (WinUAE cia.cpp CIA_update_check: ICR on reaching 0, "period is
 *    latch + 1"); timer.device's E-clock time counts $10000 per underflow of latch $FFFF.
 *  - ICR writes set or clear mask bits (bit 7 SET/CLR) at once; the cell keeps the read value.
 *  - CIA-A PRA/DDRA writes: the input bits read the pins at once (pra_apply).
 * The timers count the E-clock (709379 Hz) from VIA T2 time, at most CIA_STEP counts at a time
 * (cia_count). */
struct ciat { u8 run; u16 last, lat; };
static struct ciat ta_a = { 0, 0, 0xffff }, tb_a = { 0, 0, 0xffff }, ta_b = { 0, 0, 0xffff }, tb_b = { 0, 0, 0xffff };

/* inlined: four calls a tick, whose seven arguments each cost more than a running timer's count */
static inline __attribute__((always_inline)) void tick_timer(volatile u8 *lo, volatile u8 *hi, volatile u8 *cr, struct ciat *t, u8 *pend, u8 flag, u16 dec)
{
	u16 v = (u16)((*hi << 8) | *lo);
	u8 c = *cr;
	if (c & 0x10) { v = t->lat; c &= (u8)~0x10; *cr = c; }       /* FORCE LOAD (cia_write handles it at once) */
	t->run = c & 0x01;                                          /* START clear: stopped, the counter holds */
	if (t->run) {
		if (v <= dec) {
			*pend |= flag;
			if (c & 0x08) { t->run = 0; *cr = (u8)(c & ~1); v = t->lat; }   /* one-shot: reload, stop */
			else {                                              /* period lat + 1: lat twice */
				u32 q = (u32)(dec - v) % ((u32)t->lat + 1);
				v = q ? (u16)(t->lat + 1 - q) : t->lat;
			}
		} else {
			v = (u16)(v - dec);
		}
		*lo = (u8)v; *hi = (u8)(v >> 8);
	}
	t->last = v;
}

/* a write by Amiga code to timer register lo/hi of timer t (control register cr): the byte w is in
 * the cell now; latch, counter and START as an 8520 has them after that write */
static void timer_write(volatile u8 *lo, volatile u8 *hi, volatile u8 *cr, struct ciat *t, int is_hi, u8 w)
{
	u16 cnt = t->last;
	u8 c = *cr;
	t->lat = is_hi ? (u16)((t->lat & 0x00FF) | (w << 8)) : (u16)((t->lat & 0xFF00) | w);
	if (is_hi && (!(c & 0x01) || (c & 0x08))) {
		cnt = t->lat;
		if (c & 0x08) { *cr = (u8)(c | 0x01); t->run = 1; }
	}
	*lo = (u8)cnt; *hi = (u8)(cnt >> 8);
	t->last = cnt;
}

/* CIA-A PRA bits 7-6 (/FIR1, /FIR0) are inputs from the game ports. A write to PRA lands in the
 * cell, bits 7-6 included, and a program that turns a fire line into an output, drives it and turns
 * it back into an input (the CD32 pad clocking of lowlevel.library ReadJoyPort: bset ddra, bclr/bset
 * pra, bclr ddra, then it reads the fire button) left its last output level there, where a real
 * 8520 reads the pin again (pull-up: released): with the joystick layer off, port 2's fire bit read
 * "pressed" until the next tick. pra_apply puts the pin levels back: on every tick, and at once
 * after each PRA/DDRA write (cia_write). Output bits (DDRA set) keep what the program wrote. */
u8 pra_pins = 0xC0;                     /* /FIR1, /FIR0 pin levels (1 = released) */
/* Bits 5-2 (/RDY, /TK0, /WPRO, /CHNG) are the floppy drive lines (cart/floppy/drive.c fd_pra), high
 * without the floppy model. Bits 1-0 (/LED, OVL) are outputs. */
extern u8 fd_pra(void) __attribute__((weak));
u8 pra_dirty = 1;                       /* a CIA-A write since the aliases were last set (chip.c cia_wrote) */
void pra_apply(void)
{
	static u8 last;
	u8 ddr = CIAA(2), pins = (u8)(pra_pins | (fd_pra ? fd_pra() : 0x3C)), v;
	volatile u8 *pra = &CIAA(0);
	int i;
	v = (u8)((*pra & ddr) | (pins & ~ddr & 0xFC) | (*pra & ~ddr & 0x03));
	/* CIA-A decodes A11-A8 only on odd addresses: $BFE003 ... $BFE0FF read as PRA as well (programs
	 * poll the fire buttons and the drive lines there); the cells are plain RAM, so every alias gets
	 * the read value. Only when it changed, or a write may have landed on an alias: the 128 cells on
	 * every tick are a third of the tick's time (HWProbe SPEED). */
	if (v == last && !pra_dirty) return;
	last = v; pra_dirty = 0;
	for (i = 0; i < 0x100; i += 2) pra[i] = v;
}

/* TOD counters and alarms (8520 data sheet "Time of Day clock"; HRM 8520 "Alarm"): CIA-A counts the
 * 50 Hz power-line tick (A2000 J300 default) from VIA time, CIA-B counts HSYNC (one per PAL line).
 * A write to TODHI/TODMID/TODLO sets the alarm when CRB bit 7 (ALARM) is set, else the counter;
 * a counter write to TODHI stops the count until TODLO is written. The counter reaching the alarm
 * value raises ICR ALRM (bit 2). The cells show the counter; the alarm lives here.
 * Users: timer.device keeps the system time as CIA-A TOD ticks x 20 ms (timer/main.asm SetTOD,
 * vblank.asm GetSTTOD) and sets the alarm to $001000 (main.asm "start the counters"), whose
 * interrupt folds the count into TD_SYSTIME and clears the counter (TOD_Int, TODIncSTTOD);
 * graphics' QBSBlit and some loaders wait for a CIA-B alarm. Not emulated: the read latch of
 * TODHI..TODLO (the cells are read directly). */
struct ciatod { u32 cnt, alarm; u8 halt; };
static struct ciatod tod_a, tod_b;
static u32 toda_acc;
static void tod_cells(volatile u8 *c, u32 v) { c[0x800] = (u8)v; c[0x900] = (u8)(v >> 8); c[0xA00] = (u8)(v >> 16); }
static void tod_write(int b, u32 reg, u8 v)
{
	volatile u8 *c = b ? ciab_p : ciaa_p;
	struct ciatod *t = b ? &tod_b : &tod_a;
	u32 sh = (reg - 8) * 8;
	if (c[0xF00] & 0x80) t->alarm = (t->alarm & ~(0xFFu << sh)) | ((u32)v << sh);
	else {
		t->cnt = (t->cnt & ~(0xFFu << sh)) | ((u32)v << sh);
		if (reg == 10) t->halt = 1;
		if (reg == 8) t->halt = 0;
	}
	tod_cells(c, t->cnt);
}
static void tod_count(struct ciatod *t, volatile u8 *c, u32 n, u8 *pend)
{
	u32 k;
	if (t->halt || !n) return;
	k = (t->alarm - t->cnt - 1) & 0xFFFFFF;       /* counts before the one that reaches the alarm */
	t->cnt = (t->cnt + n) & 0xFFFFFF;
	if (k < n) *pend |= 0x04;                       /* ICR ALRM */
	tod_cells(c, t->cnt);
}

/* a read of ICR by a program on VBR 0 (chip.c, traced): the flags it read are cleared, as the
 * read-clear stubs (cart.S) do for the Kickstart's reads */
void cia_icr_read(int b)
{
	volatile u8 *c = b ? ciab_p : ciaa_p;
	u8 v = c[0xD00];
	c[0xD00] = 0;
	if (b) icr_taken_b |= v; else icr_taken_a |= v;
}

/* ICR heuristic (v0, until the D2 MMU trap): the ICR cell holds what we last wrote (flags, plus
 * bit 7 when an enabled flag is pending). A different value means software wrote a mask command
 * (bit 7 = set, else clear). After a delivery the pending flags are dropped on the next tick:
 * the server (cia.resource) has read them inside that interrupt. */
static u8 mask_a, mask_b, pend_a, pend_b, lastw_a, lastw_b, deliv_a, deliv_b;
static u32 keys_delivered;

static void icr_track(volatile u8 *cell, u8 *mask, u8 lastw)
{
	u8 v = *cell;
	if (v != lastw) {
		if (v & 0x80) *mask |= (u8)(v & 0x1f); else *mask &= (u8)~(v & 0x1f);
	}
}

/* floppy drive lines (cart/floppy/drive.c): CIA-B PRB outputs, the index pulse; weak: optional */
extern void fd_prb(u8 out) __attribute__((weak));
extern u8 fd_tick(u32 via_clocks) __attribute__((weak));
extern void fd_reserve(int (*mapped)(u32 lo, u32 hi), void (*res)(u32 lo, u32 hi)) __attribute__((weak));

/* chip.c, after a write by Amiga code to CIA b (0 = A, 1 = B) register reg; v = the byte written
 * (in the cell now). Runs at IPL 7 (access-fault/trace handlers): no tick in between. */
void cia_write(int b, u32 reg, u8 v)
{
	volatile u8 *c = b ? ciab_p : ciaa_p;
	struct ciat *ta = b ? &ta_b : &ta_a, *tb = b ? &tb_b : &tb_a;
	u8 *mask = b ? &mask_b : &mask_a;
	switch (reg) {
	case 0: case 2: if (!b) pra_apply(); break;
	case 1: case 3: if (b && fd_prb) fd_prb((u8)(c[0x100] | (u8)~c[0x300])); break;   /* CIA-B PRB: floppy lines */
	case 8: case 9: case 10: tod_write(b, reg, v); break;
	case 4: timer_write(&c[0x400], &c[0x500], &c[0xE00], ta, 0, v); break;
	case 5: timer_write(&c[0x400], &c[0x500], &c[0xE00], ta, 1, v); break;
	case 6: timer_write(&c[0x600], &c[0x700], &c[0xF00], tb, 0, v); break;
	case 7: timer_write(&c[0x600], &c[0x700], &c[0xF00], tb, 1, v); break;
	case 13:
		if (v & 0x80) *mask |= (u8)(v & 0x1f); else *mask &= (u8)~(v & 0x1f);
		c[0xD00] = b ? lastw_b : lastw_a;        /* reads give the interrupt flags, not the mask */
		break;
	case 14: case 15:
		if (v & 0x10) {                          /* FORCE LOAD strobe */
			struct ciat *t = reg == 14 ? ta : tb;
			u32 o = reg == 14 ? 0x400 : 0x600;
			c[o] = (u8)t->lat; c[o + 0x100] = (u8)(t->lat >> 8); t->last = t->lat;
			c[reg * 0x100] = (u8)(v & ~0x10);
		}
		if (!(v & 0x01)) (reg == 14 ? ta : tb)->run = 0;
		break;
	}
}

void vecs_render(void);
static void ev_alloc(void), sig_alloc(void);
static void fill_screen(u16 c12);
static void clut_rgb332(void);
static int clut_own;                /* AGA build, 8-bit DAFB video: the cartridge loads the CLUT itself */

/* ---- per-tick service, called from l6_handler at IPL 6 ----
 * Returns the INTREQ bit to dispatch into exec now (5 VERTB, 3 PORTS, 13 EXTER), or -1. */
#define LINES_PER_TICK 4                /* 783360/200 = 3916.8 Hz ticks x 4 lines = 15667 lines/s (PAL) */
#define CIA_DEC 181                     /* 709379 Hz E-clock / 3916.8 Hz */
static u16 vpos_c;
static u8 vbl_pend;
static u16 t2_last = 0xffff;
static u32 t2_acc, cia_acc;

/* Mac-native devices: called every VIA tick with the elapsed VIA T2 clocks (783360 Hz). Weak: optional. */
extern void dev_tick(u32 via_clocks) __attribute__((weak));

u32 rnd_clk, rnd_rows, rnd_full, rnd_max;          /* render cost counters (VIA clocks, rows written, full redraws) */
u32 ticks_lost_c;                                   /* VIA1 timer 1 periods without a tick (the status overlay) */
/* the render's parts (diag.h D_RND_COPCLK ...): VIA clocks of the copper run and signatures and of the line
 * loop; rows the rolling band alone drew and their VIA clocks; lines gone through for sprites alone */
u32 rnd_copclk, rnd_lineclk, rnd_bandrows, rnd_bandclk, rnd_sprlines;
static u16 t2_now(void)
{
	u8 h1 = VIA1[vT2CH], l = VIA1[vT2CL], h2 = VIA1[vT2CH];
	if (h1 != h2) l = VIA1[vT2CL];
	return (u16)((h2 << 8) | l);
}
u16 vecs_t2(void) { return t2_now(); }
static u32 via_elapsed(void)
{
	u8 h1, l, h2;
	u16 now, d;
	h1 = VIA1[vT2CH]; l = VIA1[vT2CL]; h2 = VIA1[vT2CH];
	if (h1 != h2) l = VIA1[vT2CL];
	now = (u16)((h2 << 8) | l);
	d = (u16)(t2_last - now);
	t2_last = now;
	return d;
}

/* VPOSR/VHPOSR as the beam stands now: the tick's position plus the VIA clocks since that tick, read
 * on VBR 0 when a program reads the custom page (chip.c acc_fault_c), possibly with interrupts
 * masked for longer than a tick. The tick's own state is left as it is. */
/* Copper writes to INTREQ ($09C; HRM "Copper": the copper writes registers $80 and up, and a MOVE
 * to INTREQ is how a copper list raises COPER or signals a program), and to INTENA ($09A) and
 * DMACON ($096), which programs switch from their list at a line. The display model runs the list
 * once per frame (copper_run); these moves take effect when the beam reaches their line: in the tick
 * as the line count passes them (ci_apply), and on VBR 0 when a program reads the custom page with
 * interrupts masked (beam_live). WHDLoad restores the display through a copper list that ends with
 * MOVE $8004,INTREQ and waits for that bit at IPL 7. */
#define MAXCI 16
static u16 ci_line[MAXCI], ci_val[MAXCI], ci_reg[MAXCI];
static int ci_n, ci_next;
static u32 ci_lc = 1;                 /* COP1LC of the list the moves come from (1: none parsed) */
static void ci_apply(u32 v)
{
	int any = 0;
	if (!((dmacon & 0x0280) == 0x0280)) return;  /* DMAEN + COPEN */
	while (ci_next < ci_n && ci_line[ci_next] <= v && (dmacon & 0x0280) == 0x0280) {
		u16 w = ci_val[ci_next], r = ci_reg[ci_next++];
		if (r != 0x09C) { custom_write(r, w); continue; }      /* INTENA, DMACON: as a CPU write */
		intreq = (w & 0x8000) ? (u16)(intreq | (w & 0x7FFF)) : (u16)(intreq & ~w);
		any = 1;
	}
	if (any) CW(0x01E) = intreq;
}
static u32 copper_run(void);
static volatile u8 in_render;
void beam_live(void)
{
	static u32 last_v;
	u32 acc = t2_acc + (u16)(t2_last - t2_now()), v = vpos_c + acc / 50;
	while (v >= 312) v -= 312;
	CW(0x004) = (u16)((CR(0x004) & 0xFFFE) | ((v >> 8) & 1));
	CW(0x006) = (u16)((v << 8) | ((acc % 50) * 227 / 50));
	if (v < last_v) ci_next = 0;                      /* a new frame: the list runs again */
	last_v = v;
	if (!in_render && ci_lc != CRL(0x080)) copper_run();
	ci_apply(v);
}

/* Amiga interrupt levels for the dispatched INTREQ bits (Amiga HRM: PORTS 2, VERTB 3, EXTER 6).
 * EXTER runs at 5 here so the VIA tick (IPL 6) can always nest and keep the virtual CIAs counting;
 * a program's own level 6 handler on VBR 0 runs at 6 (disp_set). */
volatile u16 disp_sr;
static int on0;                     /* the tick found VBR 0 (vecs_service1): custom-page reads trap */

static void heartbeat(u32 pc, u32 ipl);
static int fv_seen;
static volatile u8 in_render, render_due;
static u16 render_wait;

/* Amiga levels (HRM): 0-2 -> 1, 3 -> 2, 4-6 -> 3, 7-10 -> 4, 11-12 -> 5, 13 (EXTER) -> 6, run at 5
 * here so the VIA tick (IPL 6) can always nest; alev: the level of the Amiga vector table's slot */
static const u8 lev[14] = { 1, 1, 1, 2, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5 };
static const u8 alev[14] = { 1, 1, 1, 2, 3, 3, 3, 4, 4, 4, 4, 5, 5, 6 };
/* disp_sr, disp_vec, disp_prog for INTREQ bit b: the handler of its level in the Amiga vector table
 * (vbr.c), exec's (IntVects, cart.S) or a program's own (entered as an autovector); b, or -1.
 * A program's own level 6 handler on VBR 0 runs at IPL 6, as on an Amiga: at 5 the VIA1 tick
 * nests, and a tick taken before acc_fault's first instruction stacks its 8-byte frame under the
 * handler's 60-byte access fault frame (M68040 UM 8.3, 8.4.6: no CPU mode keeps it off the active
 * stack). Turrican 3's level 6 handler runs on its sound mixer's stack (cart.S ISTACKM), whose 148
 * bytes then ran out: qemu stopped with "DOUBLE MMU FAULT" (2 of 8 runs). On VBR 0 the custom page
 * traps reads, so a raster wait in the handler still sees the beam move (beam_live); on vbr_tab its
 * cells change only in the tick, and the level stays at 5. */
static int disp_set(int b)
{
	u32 slot = 24u + alev[b], h = vbr_get((int)slot);
	static u32 said[8];
	static u8 said_n;                          /* a program that switches handlers all the time: 16 lines */
	disp_vec = (u16)(slot * 4);
	disp_prog = h == vbr_exec_tab[slot] ? 0 : h;
	disp_sr = (u16)(0x2000 | ((disp_prog && alev[b] == 6 && on0 ? 6 : lev[b]) << 8));
	if (h & 1) return -1;                      /* no handler a CPU could enter */
	if (disp_prog && said[alev[b]] != h) {
		said[alev[b]] = h;
		m68k_patch_handler(h);
		if (said_n < 16) said_n++; else return b;
		puts_("[vecs] level "); dec_(alev[b]); puts_(" interrupts to a program's handler at $"); hex(h, 8); puts_("\n");
	}
	return b;
}
/* INTREQ bit b into the Amiga side from another interrupt (serial.device's SCC interrupt, IPL 7, cart.S
 * l6_disp): pending and enabled, its level above the interrupted ipl, not inside a tick (a tick
 * dispatches at its end, and a redraw takes none) */
int vecs_disp(int ipl, int b)
{
	if (in_tick || !(intena & 0x4000) || !((intreq & intena) >> b & 1) || lev[b] <= ipl) return -1;
	return disp_set(b);
}

/* The virtual CIAs' timers and TODs, counted by every tick with its elapsed VIA1 T2 clocks d and
 * PAL lines, and by cia_live between ticks. 709379 / 783360 = 0.9055594 = 59347 / 65536 (+1.3 ppm).
 * It was 927 / 1024 (0.9052734): the virtual CIAs, and with them timer.device's E-clock based
 * system time, ran 316 ppm slow, so the Workbench clock fell behind by about 1.1 s an hour (27 s a
 * day). d <= 60000: d * 59347 + 65535 < 2^32. CIA-B TOD counts HSYNC (the lines), CIA-A TOD 50 Hz
 * (783360 / 50 = 78336 / 5 VIA clocks).
 * The timers take at most CIA_STEP counts (11.5 ms of the E-clock) at a time, and none while a
 * tick interrupts a redraw. On an Amiga a program that polls a timer sees every count; here it
 * sees the counter only between ticks or reads. graphics.library's TOD test (Kickstart 40.063,
 * $F8C4B8-$F8C4FA) starts CIA-A timer A one-shot from $FFFF and loops until TAHI reads below $80:
 * the counter stands in that window for 32768 counts (46 ms). A tick or read that counted more
 * than that at once (a long redraw with ticks nested in it, console output from the tick, a
 * stalled host) took the counter past 0, the one-shot timer stopped at $FFFF, and the loop never
 * ended. The counts not taken stay owed (cia_owed) and later ticks and reads take them, so the
 * timers lose no time. */
#define CIA_STEP 0x2000
static u32 cia_owed;
static inline __attribute__((always_inline)) void cia_count(u32 d, u32 lines)
{
	u32 cdec, n;
	cia_acc += d * 59347; cia_owed += cia_acc >> 16; cia_acc &= 0xffff;
	cdec = in_render ? 0 : cia_owed > CIA_STEP ? CIA_STEP : cia_owed;
	cia_owed -= cdec;
	tick_timer(&CIAA(4), &CIAA(5), &CIAA(0xE), &ta_a, &pend_a, 0x01, (u16)cdec);
	tick_timer(&CIAA(6), &CIAA(7), &CIAA(0xF), &tb_a, &pend_a, 0x02, (u16)cdec);
	tick_timer(&CIAB(4), &CIAB(5), &CIAB(0xE), &ta_b, &pend_b, 0x01, (u16)cdec);
	tick_timer(&CIAB(6), &CIAB(7), &CIAB(0xF), &tb_b, &pend_b, 0x02, (u16)cdec);
	tod_count(&tod_b, ciab_p, lines, &pend_b);
	toda_acc += d * 5; n = toda_acc / 78336; toda_acc -= n * 78336;
	tod_count(&tod_a, ciaa_p, n, &pend_a);
}
/* A CIA-page or custom-page read on VBR 0 by code at IPL 6 or 7 (chip.c acc_fault_c), where no tick
 * comes: the CIA timers and TODs counted up to now, the ICR cells and INTREQ (PORTS, EXTER) as the
 * tick would leave them. A program's own level 6 handler runs at IPL 6 (disp_set), and WHDLoad's
 * kernel at 7; one that polls a timer, ICR or INTREQR for an underflow waited for ever. What it
 * counts (live_d clocks, live_l lines since the last tick) the next tick leaves out, so the tick's
 * own path is as it was. Flags a program's ICR read took (cia_icr_read) are dropped first, as the
 * tick drops them, so a second read does not find them again (8520: ICR is cleared on a read). */
static u16 live_t2;
static u32 live_d, live_l, live_frac;
void cia_live(void)
{
	u16 now = t2_now();
	u32 d = (u16)((live_d ? live_t2 : t2_last) - now), l;
	live_t2 = now;
	if (d > 60000) d = 60000;
	live_frac += d; l = live_frac / 50; live_frac -= l * 50;
	live_d += d; live_l += l;
	cia_count(d, l);
	if (icr_taken_a) { pend_a &= (u8)~icr_taken_a; icr_taken_a = 0; deliv_a = 0; }
	if (icr_taken_b) { pend_b &= (u8)~icr_taken_b; icr_taken_b = 0; deliv_b = 0; }
	CIAA(0xD) = lastw_a = (u8)(pend_a ? (0x80 | pend_a) : 0);
	CIAB(0xD) = lastw_b = (u8)(pend_b ? (0x80 | pend_b) : 0);
	if (pend_a) intreq |= 0x0008;
	if (pend_b) intreq |= 0x2000;
	CW(0x01E) = intreq;
}

static int vecs_service1(int ipl, u32 pc, u32 fv);
/* VPOSR LOF (bit 15): Agnus toggles it at each frame while BPLCON0 LACE (bit 2) is set (HRM
 * "Interlaced mode"). A program on VBR 0 with an interlaced display gets the alternating fields; one
 * that waits for the short field hangs on a constant 1 (Alien Breed Tower Assault waits for line $A0
 * of a short frame). The system's views keep LOF 1: graphics then loads the long-field copper list at
 * every frame, and the renderer draws both fields from it (vecs_render, "Interlace"). */
static u16 lof = 0x8000;
int vecs_service(int ipl, u32 pc, u32 fv)
{
	int r;
	in_tick++;
	r = vecs_service1(ipl, pc, fv);
	in_tick--;
	return r;
}
static int vecs_service1(int ipl, u32 pc, u32 fv)
{
	const u16 ir_in = intreq;            /* INTREQ as this tick found it (for the never-cleared check) */
	ticks_c++;
	{
		u32 vbr;                         /* a program moved VBR: its table becomes the Amiga table (vbr.c) */
		__asm__ volatile("movec %%vbr, %0" : "=d"(vbr));
		/* VBR 0: the program runs on the table at 0 (WHDLoad NoVBRMove), whose guarded slots
		 * still lead here (vbr.c); it stays, and the custom page traps reads (chip.c) */
		if (vbr == 0 && vbr_whd_enter(pc)) vbr = (u32)vbr_tab;   /* WHDLoad: VBR 0 virtual (vbr.c) */
		custom_rmode(vbr == 0 || vbr_virt0);
		on0 = vbr == 0 || vbr_virt0;
		if (vbr == 0) { if (vbr_amiga) vbr_os = vbr_amiga; vbr_amiga = 0; }
		else if (vbr != (u32)vbr_tab) {
			vbr_adopt(vbr);
			__asm__ volatile("movec %0, %%vbr" :: "d"((u32)vbr_tab));
		}
	}
	l5_tick = 0;
	if (asc_dead && !l5_said) { l5_said = 1; puts_("[vecs] sound chip interrupt storm (level 5): FIFO mode off, audio.device silent\n"); }
	if (!fv_seen) {
		fv_seen = 1;
		puts_("[vecs] first VIA1 tick via vector offset "); hex(fv & 0xfff, 3);
		puts_((fv & 0xfff) == 0x78 ? " (level 6: GLUE A/UX mapping)\n" : " (not level 6: GLUE classic mapping?)\n");
	}
	{
		static u32 hb_frame;
		if (frames_c - hb_frame >= 250) { hb_frame = frames_c; heartbeat(pc, (u32)ipl); }   /* every 5 s (50 Hz) */
	}
	if (!(ticks_c & 255)) {
		crash_tick();                    /* crash.c: a crash report waiting for the SCSI bus (every 256th tick) */
		if (istack[IST_CANARY - 1] != IST_FILL || istack[0] != IST_FILL || !(ticks_c & 4095))
			istack_check(pc);            /* vbr.c: the interrupt stack's canary (65 ms) and deepest use (1 s) */
	}
	icr_track(&CIAA(0xD), &mask_a, lastw_a);
	icr_track(&CIAB(0xD), &mask_b, lastw_b);
	/* A delivered flag is dropped once the ICR read stub reports it consumed (icr_taken_*), or after
	 * 8 dispatches of the interrupt that no stub read answered (readers that do not go through the
	 * stubs). Counted in dispatches, not ticks: while the Amiga side cannot take the interrupt
	 * (Disable(), a handler at level 2 or above) a pending flag stays; counted in ticks, a key's
	 * SP flag was dropped after 2 ms of that and the key event lost, a key-up included (the key
	 * then stayed down and repeated). Dropping a flag on the very next tick lost CIA interrupts
	 * whenever that tick (or an ADB shift-register interrupt) nested before cia.resource read
	 * ICR: timer.device then never completed and trackdisk/strap hung at boot. */
	if (icr_taken_a) { pend_a &= (u8)~icr_taken_a; icr_taken_a = 0; deliv_a = 0; }
	else if (deliv_a > 8) { pend_a = 0; deliv_a = 0; }
	if (icr_taken_b) { pend_b &= (u8)~icr_taken_b; icr_taken_b = 0; deliv_b = 0; }
	else if (deliv_b > 8) { pend_b = 0; deliv_b = 0; }

	/* Real elapsed time from VIA1 T2 (free-running down-counter at 783360 Hz), so virtual time keeps
	 * pace with the wall clock whatever the tick rate: PAL lines 15625/s (783360/15625 = 50.1 VIA
	 * clocks per line), CIA E-clock 709379 Hz (= 0.9056 VIA clocks, 59347/65536). */
	{
		u32 d = via_elapsed(), lines, render = 0;
		if (d >= 400) ticks_lost_c += d / 200 - 1;      /* held off past the next period: those periods had no tick */
		/* T2 is 16 bits (83.7 ms): deltas up to 60000 (76 ms) are real time. The old 25 ms clamp
		 * dropped time whenever a tick was held off longer (e.g. a full redraw in the tick). */
		if (d > 60000) d = 60000;                 /* clamp catch-up after a long stall */
		t2_acc += d; lines = t2_acc / 50; t2_acc -= lines * 50;
		{
			u32 dc = d, lc = lines;
			if (live_d) {                                    /* cia_live counted part of it already */
				dc = d > live_d ? d - live_d : 0; lc = lines > live_l ? lines - live_l : 0;
				live_d = live_l = live_frac = 0;
			}
			cia_count(dc, lc);                               /* CIA timers and TODs */
		}
		audio_tick(d);                                       /* Paula (paula.c): manual-mode words on the wall clock */
		if (dev_tick) dev_tick(d);                           /* Mac-native devices (cart/devices/): periodic work, IPL 6 */
		if (fd_tick) pend_b |= fd_tick(d);                   /* floppy drives (cart/floppy/): disk DMA, index (ICR FLG) */

		vpos_c += lines;
		while (vpos_c >= 312) {
			ci_apply(311);                             /* the rest of the frame's copper moves */
			ci_next = 0;
			vpos_c -= 312;
			frames_c++;
			lof = (on0 && (CR(0x100) & 4)) ? (u16)(lof ^ 0x8000) : 0x8000;
			vbl_pend = 1;
			intreq |= 0x0020;                          /* VERTB */
			if (frames_c % render_div == 0) render = 1;
		}
		ci_apply(vpos_c);
		if (render) { render_due = 1; render_wait = 0; }
		/* Draw after graphics' VBlank server has run, not in the frame's first tick: for an
		 * interlaced view it loads COP2LC (LOF/SHF list) only while the beam is still above the
		 * display's top line (graphics/c/misc.asm _vbasm, "too far?": ~21 lines, 1.3 ms), and a
		 * redraw in front of it took longer than that at 68040 speed, so laced screens never came
		 * up. So: a tick that interrupted code below Amiga level 3 with VERTB no longer pending,
		 * or one frame (80 ticks) later at the latest. */
		if (render_due && !in_render &&
		    ((ipl < 3 && !((intreq & intena & 0x0020) && (intena & 0x4000))) || ++render_wait > 80)) {
			/* Draw at IPL 3, not 6: VIA1 ticks and ADB bytes (IPL 6), the sound chip (5) and the SCC
			 * receive interrupt (4) nest during a long redraw, so time, input and serial input keep
			 * going; in_render stops a nested tick from rendering. No Amiga interrupt is dispatched
			 * meanwhile (vecs_service1 and serial.device's interrupt check in_render). */
			u16 t0 = t2_now();
			u32 k0 = ticks_c;
			render_due = 0;
			in_render = 1;
			__asm__ volatile ("move.w #0x2300,%%sr" ::: "memory", "cc");
			vecs_render();
			__asm__ volatile ("move.w #0x2600,%%sr" ::: "memory", "cc");
			in_render = 0;
			{
				/* T2 wraps after 65536 clocks (84 ms; a full redraw can take longer): the
				 * wraps from the ticks of 200 clocks that went by */
				u32 d16 = (u16)(t0 - t2_now()), dt = d16 + (((ticks_c - k0) * 200 - d16 + 32768) & 0xFFFF0000u);
				rnd_clk += dt; if (dt > rnd_max) rnd_max = dt;
			}
		}
	}
	CW(0x004) = (u16)(lof | (chip_aga ? 0x2300 : chip_ecs ? 0x2000 : 0) | ((vpos_c >> 8) & 1));   /* VPOSR: LOF + V8; Agnus id 0 (OCS PAL), $20 (ECS 8372 PAL) or $23 (Alice PAL), WinUAE custom.cpp VPOSR */
	/* VHPOSR: V7-V0 and the horizontal position H8-H1 in colour clocks (227 per PAL line), from the
	 * part of the current line VIA T2 has run (t2_acc, 0..49 VIA clocks): graphics busy-waits on H
	 * with interrupts disabled (e.g. graphics.library at $F87CB6). */
	CW(0x006) = (u16)((vpos_c << 8) | (u16)(t2_acc * 227 / 50));

	adb_tick();
	/* inputs (adb.c): mouse counters and buttons, one key per handshake into CIA-A SDR + SP flag */
	{
		static u32 key_ticks;
		u32 pb = joy_bits, pr = (pb >> JOY_RIGHT) & 1, pl = (pb >> JOY_LEFT) & 1;   /* joystick layer: port 2 */
		int ml = mouse_left, mr = mouse_right;
		pra_pins = (u8)(((pb >> JOY_RED) & 1 ? 0 : 0x80) | (ml ? 0 : 0x40));   /* /FIR1 = red, /FIR0 = left */
		pra_apply();
		CW(0x016) = (u16)(0x5500 & ~(mr ? 0x0400 : 0) & ~((pb >> JOY_BLUE) & 1 ? 0x4000 : 0));   /* POTINP: DATLY = right, DATRY = blue */
		CW(0x00A) = (u16)((mouse_y << 8) | mouse_x);                          /* JOY0DAT */
		CW(0x00C) = (u16)((pr << 1) | (pl << 9) | (((pb >> JOY_DOWN) & 1) ^ pr) | ((((pb >> JOY_UP) & 1) ^ pl) << 8));   /* JOY1DAT (HRM) */
		if (++key_ticks >= 8 && (mask_a & 0x08) && !(pend_a & 0x08)) {
			int k = key_pop();
			if (k >= 0) {
				u8 raw = (u8)k;
				CIAA(0xC) = (u8)~(u8)((raw << 1) | (raw >> 7));               /* SDR, active low, rotated */
				pend_a |= 0x08;                                                /* ICR SP */
				key_ticks = 0;
				keys_delivered++;
			}
		}
	}
	/* ICR read value: IR bit + flags. Written after the key delivery above: written before it, the
	 * cell lacked the SP flag the same tick raised the interrupt for, so cia.resource's read in
	 * that interrupt found no SP and the delivery timeout below could drop the key. */
	CIAA(0xD) = lastw_a = (u8)(pend_a ? (0x80 | pend_a) : 0);
	CIAB(0xD) = lastw_b = (u8)(pend_b ? (0x80 | pend_b) : 0);
	/* CIA ICR state -> INTREQ (PORTS = CIA-A, EXTER = CIA-B); the server chain clears INTREQ */
	/* Raise the CIA interrupt for any pending flag, not only the ones the inferred ICR mask
	 * enables: the mask is only seen as the last value in the RAM cell per tick, so two mask writes
	 * between ticks lost an enable (timer.device never completed; trackdisk and strap hung).
	 * cia.resource ANDs ICR with its own enable mask and calls only enabled handlers, as on an
	 * 8520, so extra interrupts are harmless. */
	if (pend_a) intreq |= 0x0008;
	if (pend_b) intreq |= 0x2000;
	CW(0x01E) = intreq;
	if (!(intena & 0x4000) || in_render) return -1;     /* nested in a redraw (IPL 3): after it */
	{
		static const u8 order[14] = { 13, 12, 11, 10, 9, 8, 7, 5, 6, 4, 3, 2, 1, 0 };
		static int last_bit = -1;
		static u32 same_c;
		u16 p = (u16)(intreq & intena & 0x3fff);
		int k;
		if (!p) { last_bit = -1; return -1; }
		for (k = 0; k < 14; k++) {
			int b = order[k];
			if ((p >> b) & 1 && lev[b] > ipl) {
				/* nobody clears it: drop it once and say so. Only a bit still set from the tick before
				 * counts: one that was clear when this tick began was cleared by its handler and raised
				 * again, a new event (devices complete requests via PORTS on every tick under load). */
				if (b == last_bit && ((ir_in >> b) & 1) && ++same_c > 2000) {
					puts_("[vecs] INTREQ bit "); hex((u32)b, 2); puts_(" never cleared; dropped\n");
					intreq &= (u16)~(1u << b); CW(0x01E) = intreq; same_c = 0; return -1;
				}
				if (b != last_bit || !((ir_in >> b) & 1)) same_c = 0;
				last_bit = b;
				/* a dispatch counts only with CIA flags pending: PORTS is also raised for the
				 * Mac-native devices' replies (romdev.c), and counted without a flag those
				 * dispatches made the next CIA-A flag look 8 dispatches old at once */
				if (b == 3 && pend_a && deliv_a < 255) deliv_a++;
				if (b == 13 && pend_b && deliv_b < 255) deliv_b++;
				if (b == 5) vbl_pend = 0;
				return disp_set(b);
			}
		}
	}
	return -1;
}

/* ---- load-time ROM rewrite (D4 idea): ICR reads -> read-clear stubs ---- */
extern u32 icr_stubs_a[8], icr_stubs_b[8];
static int patch_icr_reads(void)
{
	volatile u16 *w = (volatile u16 *)0x00F80000;
	int n = 0;
	u32 i;
	for (i = 0; i + 3 < 0x80000 / 2; i++) {
		u16 op = w[i];
		if ((op & 0xF1FF) == 0x1039) {            /* move.b abs.l,Dn */
			u32 a = ((u32)w[i + 1] << 16) | w[i + 2];
			u32 *tab = a == 0x00BFED01 ? icr_stubs_a : a == 0x00BFDD00 ? icr_stubs_b : 0;
			if (tab) {
				u32 s = tab[(op >> 9) & 7];
				w[i] = 0x4EB9; w[i + 1] = (u16)(s >> 16); w[i + 2] = (u16)s;   /* jsr stub.l */
				n++;
			}
		}
	}
	return n;
}

/* DISABLE and ENABLE (exec/ables.i: "move.w #$4000,$DFF09A" 33FC 4000 00DF F09A, "move.w #$C000,$DFF09A"
 * 33FC C000 00DF F09A; 75 and 86 sites in Kickstart 40.063, DESIGN.md D4) -> "jsr intena_off.l" or
 * "jsr intena_on.l" (cart.S) and a NOP: the write trap costs an access fault and a trace exception
 * per site (on qemu, whose 68040 restarts the faulting instruction, about 550 instructions), and
 * these two make up nearly all trapped writes of a running system (HWProbe SPEED, a count by
 * register). Returns the sites rewritten; 0 when the image is patched already (a warm reboot). */
extern void intena_off(void), intena_on(void);
static int patch_intena(void)
{
	volatile u16 *w = (volatile u16 *)0x00F80000;
	int n = 0;
	u32 i;
	for (i = 0; i + 4 < 0x80000 / 2; i++)
		if (w[i] == 0x33FC && (w[i + 1] == 0x4000 || w[i + 1] == 0xC000) && w[i + 2] == 0x00DF && w[i + 3] == 0xF09A) {
			u32 s = w[i + 1] == 0x4000 ? (u32)intena_off : (u32)intena_on;
			w[i] = 0x4EB9; w[i + 1] = (u16)(s >> 16); w[i + 2] = (u16)s; w[i + 3] = 0x4E71;   /* jsr stub.l; nop */
			n++;
			i += 3;
		}
	return n;
}

/* Kickstart's writes to plain custom registers (vecs.h CUS_PLAIN: custom_write only stores the cell) -> the same
 * write through the cells' writable alias $DFE000 (analysis/gap-plan.md G4): the cell is the whole write, so the
 * access fault and, on qemu, the trace exception of the trapped write go (on qemu 15.7-18.6 us a write). The sites
 * (out/kssites.h, made by tests/kssites.py from cart/ks.rom): "move/clr ...,$00DFFxxx", whose address word $Fxxx
 * becomes $Exxx, and "move/clr ...,d16(An)" with An the custom base on every path to it (graphics.library's blitter,
 * line and vertical blank code), whose displacement becomes d16 - $1000: one word each, the instruction's length and
 * flags kept, no stub. Only at the first start of a Mac boot (restart: a ColdReboot finds them rewritten) and only for
 * the image they were found in: its checksum longword at $FFFFE8 as cart/ks.rom has it (ks_checksum refits it after
 * the patches). A site whose register is not plain (any more) is kept. Returns the sites rewritten, -1 for another
 * image. */
#include "kssites.h"
static COLD int patch_plain(int restart)
{
	volatile u16 *w = (volatile u16 *)0x00F80000;
	const u8 *p = ks_site;
	u32 i, k = 0, b, r;
	int n = 0;
	if (restart) return 0;
	if (*(volatile u32 *)0x00FFFFE8 != KS_SITE_SUM) return -1;
	for (i = 0; i < KS_SITE_N; i++) {
		b = *p++;
		if (b < 2) { b |= (u32)(p[0] << 8 | p[1]) << 1; p += 2; }    /* far: the distance in two bytes */
		k += b >> 1;
		r = w[k] & 0x0FFE;
		if (CUS_PLAIN(r) && CUS_PLAIN(r + ((b & 1) << 1))) { w[k] = (u16)(w[k] - 0x1000); n++; }
	}
	return n;
}

/* The checksum longword ($FFFFE8, ks_checksum below) after one long of the image changed from o to v: the sum of the
 * other longs, ~slot, takes o out and v in (one's complement: end-around carry, -o = ~o). */
static u32 eac(u32 a, u32 b) { u32 t = a + b; return t + (t < a); }
static void ks_sum_fix(u32 o, u32 v)
{
	volatile u32 *slot = (volatile u32 *)0x00FFFFE8;
	*slot = ~eac(eac(~*slot, ~o), v);
}

/* Kickstart's writes to the custom page that the alias rewrite leaves on the trap, as Line-A sites (analysis/gap-plan.md
 * G5b; out/kssites.h ks_al, made by tests/kssites.py from cart/ks.rom; vbr.c al_word, cart.S aline_hook): "move.w/move.l
 * Dn/An/#imm/d16(As),$00DFFxxx" to a register with side effects (INTREQ, INTENA but DISABLE and ENABLE, DMACON, BLTSIZE,
 * BLTSIZH, ADKCON, SERDAT, SERPER, DSKLEN, COLOR00), and "...,d16(An)" with An the custom base (graphics.library's
 * blitter code, the ROM's trackdisk.device) or loaded from a structure (graphics.library's display and sprite setup,
 * a blitter loop whose A4 a call may leave unset): the handler takes the address at each write and completes one
 * elsewhere too. They have no entry in the site set: aline_hook takes an A-line word in the image as a site (Kickstart
 * holds none of its own), so the set stays for programs. make 1 (vecs_init, at every start once the handler, its slot
 * on VBR 0 and the trap are in place, before the VIA1 tick; supervisor mode, super_fn): each opcode word becomes its
 * A-line word, both caches pushed. make 0 (vecs_early, at every start): the original words back where a start before
 * left A-line words (ColdReboot, CrashReset, a jump to ColdStart): exec runs on VBR 0 with its own Line-A handler until
 * vecs_init. Only in the image the sites were found in: the original words, read back through vbr.c al_orig where an
 * A-line word stands, hash to KS_AL_SUM. The checksum longword follows each changed long. Returns the words changed,
 * ~0 for another image. */
static COLD u32 ks_aline(u32 make)
{
	const u8 *p;
	u32 i, k, a, d, h = 0, v, n = 0;
	volatile u16 *w;
	for (k = 0; k < 2; k++) {
		if (k && h != KS_AL_SUM) return ~0u;
		for (p = ks_al, a = MM_KS, i = 0; i < KS_AL_N; i++) {
			if (!(d = *p++)) { d = (u32)p[0] << 16 | (u32)p[1] << 8 | p[2]; p += 3; }
			a += d * 2;
			w = (volatile u16 *)a;
			d = (*w & 0xF800) == 0xA000 ? al_orig(*w) : *w;       /* the original word */
			if (!k) { h = h * 31 + d; continue; }
			if (make) d = al_word((u16)d);
			if (!d || *w == d) continue;
			v = *(volatile u32 *)(a & ~3u);
			*w = (u16)d;
			ks_sum_fix(v, *(volatile u32 *)(a & ~3u));
			n++;
		}
	}
	if (make) __asm__ volatile("nop\n\tcpusha %%bc\n\tnop" ::: "memory");
	return n;
}

/* exec's coldstart check ($F800DA, tested at $F801A6): the end-around-carry sum of the 512K Kickstart
 * must be $FFFFFFFF, or exec shows the red screen and resets. The cold boot passes it with the image
 * the loader copied; the patches above then change that image in RAM, so every warm reboot
 * (ColdReboot, Ctrl-Amiga-Amiga, an Alert dead end) failed it and reset again: a reboot loop. Refit
 * the checksum longword at $FFFFE8 after patching. */
static void ks_checksum(void)
{
	volatile u32 *ks = (volatile u32 *)0x00F80000, *slot = (volatile u32 *)0x00FFFFE8;
	u32 s = 0, i;
	*slot = 0;
	for (i = 0; i < 0x80000 / 4; i++) { u32 t = s + ks[i]; s = t + (t < s); }
	*slot = ~s;
}

/* exec's ColdReboot and CrashReset end in GoAway (exceptions.asm, MagicResetCode): RESET, then a jump
 * to ColdStart, at the interrupt level of the caller. RESET does not quiet the Mac's interrupt sources
 * (qemu: the VIAs keep running), so the cartridge's VIA1 tick went on interrupting exec's ColdStart
 * (its 1 KB TEMP_SUP_STACK at $400, the MMU still on) up to the early hook. GoAway becomes a JMP to
 * cart.S goaway: IPL 7, as the loader enters a cold boot, the data cache pushed and off (copyback
 * RAM), then RESET and the jump to the ColdStart address from the Kickstart header ($F80004).
 * 1 = patched. */
extern void goaway(void);
static int patch_goaway(void)
{
	static const u16 pat[10] = { 0x41F9, 0x0100, 0x0000, 0x91E8, 0xFFEC, 0x2068, 0x0004, 0x5588, 0x4E70, 0x4ED0 };
	volatile u16 *p;
	int i;
	for (p = (volatile u16 *)0x00F80000; p < (volatile u16 *)0x00FFFFE8; p += 2) {     /* CNOP 0,4 */
		for (i = 0; i < 10 && p[i] == pat[i]; i++) ;
		if (i == 10) {
			p[0] = 0x4EF9; p[1] = (u16)((u32)goaway >> 16); p[2] = (u16)(u32)goaway;   /* jmp goaway.l */
			for (i = 3; i < 10; i++) p[i] = 0x4E71;
			return 1;
		}
	}
	return 0;
}

/* Boot setting fast RAM limit (HWINFO[18]; 0 = Chip Only). Exec's cold start sizes the A500-style
 * "$C00000" memory itself (coldstart.asm sizeExtMem, $C00000-$DC0000 in 256 KB blocks:
 * romconstants.i EXT_MEM_LOWER/UPPER, EXT_MEM_BLOCK) before any module runs, and on the Mac that range
 * is RAM, so it found all 1792 KB there whatever the setting. The upper bound of the call becomes
 * $C00000 + the limit in whole 256 KB blocks (at most $DC0000: sizeExtMem steps a block at a time up
 * to it), and with no whole block (Chip Only) the call is replaced by "suba.l a4,a4" (A4 = 0:
 * MaxExtMem 0, cs_NoExtMem). The limit counts that memory first (add_fast_ram). Same words, so the
 * patch is found again at a ColdReboot; checksum refit by ks_checksum. 1 = done. */
#define EXT_LO    0x00C00000
#define EXT_HI    0x00DC0000
#define EXT_BLOCK 0x00040000
static int patch_extmem(u32 limit)
{
	u32 blocks = limit / EXT_BLOCK;
	volatile u16 *p;
	if (blocks > (EXT_HI - EXT_LO) / EXT_BLOCK) blocks = (EXT_HI - EXT_LO) / EXT_BLOCK;
	for (p = (volatile u16 *)0x00F80000; p < (volatile u16 *)0x00F80800; p++) {
		/* lea $C00000,a0; lea $C40000..$DC0000,a1; bsr.s sizeExtMem (or suba.l a4,a4); move.l a4,MaxExtMem(a6) */
		if (p[0] == 0x41F9 && p[1] == 0x00C0 && p[2] == 0 && p[3] == 0x43F9 && p[4] >= 0x00C4 && p[4] <= 0x00DC
		    && p[5] == 0 && (p[6] == 0x615E || p[6] == 0x99CC) && p[7] == 0x2D4C) {
			if (blocks) p[4] = (u16)((EXT_LO + blocks * EXT_BLOCK) >> 16);
			p[6] = blocks ? 0x615E : 0x99CC;
			return 1;
		}
	}
	return 0;
}

/* ---- hooks ---- */
/* Mac-native replacements for Kickstart modules (cart/devices/): disable the ROM module of the same
 * name in the RAM copy of Kickstart before exec scans for RomTags. Weak: absent until implemented. */
extern void romdev_patch(void) __attribute__((weak));

/* ColdReboot: the cartridge rebuilds its writable state on every exec cold start. The first start
 * of a Mac boot keeps a copy of its initial .data (link.ld cart_data..cart_data_end, including
 * cart.S .cartbss) at cart_copy and marks HWINFO[63]; a later start (a ColdReboot) copies it back
 * and clears .bss, so the cartridge starts as it did on the first boot; every start clears .hibss. Runs before
 * anything writes a cartridge variable. */
#define DATA_COPY_MAGIC 0x41435044   /* 'ACPD' */
extern u32 cart_data[], cart_data_end[], cart_bss_end[], cart_copy[], hibss[], hibss_end[];
static int cart_restart;              /* this start is a ColdReboot of the same Mac boot */
static void cart_state(void)
{
	volatile u32 *d = cart_data, *c = cart_copy, *p;
	u32 i, n = (u32)(cart_data_end - cart_data);
	u8 ml, mr;
	for (p = hibss; p < hibss_end; p++) *p = 0;      /* .hibss (vecs.h HIBSS): not in the image */
	if (HWINFO[63] != DATA_COPY_MAGIC) {
		for (i = 0; i < n; i++) c[i] = d[i];
		HWINFO[63] = DATA_COPY_MAGIC;
		return;
	}
	/* The mouse buttons are physical state, not cartridge state: an ADB mouse reports a button only
	 * when it changes, so one held through the reboot is never reported again. Keep what the last
	 * reports said (a real Amiga reads the button lines live at every reset: bootmenu's check of
	 * PRA bit 6 then sees it held and opens the Early Startup Control again). */
	ml = mouse_left; mr = mouse_right;
	for (i = 0; i < n; i++) d[i] = c[i];
	for (p = cart_data_end; p < cart_bss_end; p++) *p = 0;
	mouse_left = ml; mouse_right = mr;
	cart_restart = 1;
}

/* qemu -kernel bench, first start: qemu loaded the block at $F00000 and runs with the MMU off. The
 * bootinfo goes into the handoff page (its RAM at $1000000 becomes fast RAM), the layout keeps the
 * block where it is (memmap.h MMP_FIXED), and the boot tables at $F53000 map it at its own address. */
static void kernel_layout(void)
{
	struct mm_par par;
	struct mm_tab t;
	u32 c[16], i;
	int n = 0;
	const u8 *p = (const u8 *)MM_BOOTINFO;
	for (i = 0; i < 128; i++) {                     /* through a register: chkautoinc.py, memmap.h mm_slot */
		u32 v = ((volatile u32 *)0x01000000)[i];
		__asm__ volatile("" : "+d"(v));
		((volatile u32 *)MM_BOOTINFO)[i] = v;
	}
	for (i = 0; i < 64 && p < (const u8 *)MM_BOOTINFO + 512; i++) {
		u16 tag = (u16)((p[0] << 8) | p[1]), size = (u16)((p[2] << 8) | p[3]);
		if (tag == 0 || size < 4) break;
		if (tag == 0x0005 && n < 8) { c[2 * n] = be32(p + 4); c[2 * n + 1] = be32(p + 8); n++; }   /* BI_MEMCHUNK */
		p += size;
	}
	par.chip = 0x00200000u; par.place = MMP_FIXED; par.arg = MM_BLOCK; par.rlo = 0; par.rhi = 0xFFFFFFFFu;
	par.fb_lo = par.fb_hi = 0; par.p96 = 0; par.romx = 0;
	if (mm_layout(MREC, c, n, &par)) { puts_("[vecs] no memory layout for this RAM\n"); return; }
	for (i = MM_CUSTOM_CELLS; i < MM_BOOT_TAB; i += 4) *(volatile u32 *)i = 0;
	MREC->boot_root = MM_BOOT_TAB;
	mm_tab_init(&t, MM_BOOT_TAB, MM_BOOT_TAB, MM_FULL_TAB - MM_BOOT_TAB);
	if (mm_build(&t, MREC, 0, 0, MM_CB)) { MREC->magic = 0; puts_("[vecs] boot tables do not fit\n"); return; }
	mmu_boot(MM_BOOT_TAB);
}

/* A ColdReboot after the chip RAM size or the Picasso96 memory changed (Memory Options, HWINFO[17]
 * bits 29-31, HWX[7] bits 0-2): the same
 * RAM laid out again around the block where it is (memmap.h MMP_FIXED). The new boot tables are
 * first built in the full tables' area, which nothing uses before resident init, and switched to;
 * then in their own area, and switched to again: the tables in use are never written. Fast RAM moves,
 * so floppy images kept across the ColdReboot are not kept (they come back from their SCSI disks). */
/* the RAM layout's word of HWX (memmap.h MM_HWX7; 0 without HWX: the -kernel bench) */
static u32 hwx7(void) { return *MM_HWX_MAGIC == 0x414F5358 ? *MM_HWX7 : 0; }
static struct mm_rec relaid;
static void relayout(u32 chip, u32 p96)
{
	struct mm_rec *r = MREC;
	struct mm_par par;
	struct mm_tab t;
	u32 i;
	if (p96) p96 += HWINFO[1] >= 4 && HWINFO[43] > HWINFO[3] ? HWINFO[43] - HWINFO[3] : MM_BLOCK_SIZE;   /* with the video RAM's share */
	if (chip == r->chip && p96 == r->p96) return;
	par.chip = chip; par.p96 = p96; par.place = MMP_FIXED; par.arg = r->block; par.rlo = r->rlo; par.rhi = r->rhi;
	par.fb_lo = r->fb_lo; par.fb_hi = r->fb_hi; par.romx = (r->flags & MMF_ROMX) != 0;
	if (mm_layout(&relaid, r->ck, (int)r->nck, &par)) { puts_("[vecs] chip RAM size does not fit this RAM: layout kept\n"); return; }
	relaid.boot_root = MM_BPHYS(&relaid, MM_FULL_TAB);
	mm_tab_init(&t, MM_FULL_TAB, relaid.boot_root, MM_TAB_END - MM_FULL_TAB);
	if (mm_build(&t, &relaid, 0, 0, MM_CB)) return;
	mmu_boot(relaid.boot_root);
	relaid.boot_root = MM_BPHYS(&relaid, MM_BOOT_TAB);
	mm_tab_init(&t, MM_BOOT_TAB, relaid.boot_root, MM_FULL_TAB - MM_BOOT_TAB);
	mm_build(&t, &relaid, 0, 0, MM_CB);
	for (i = 0; i < sizeof relaid / 4; i++) {        /* through a register: chkautoinc.py */
		u32 v = ((u32 *)&relaid)[i];
		__asm__ volatile("" : "+d"(v));
		((volatile u32 *)r)[i] = v;
	}
	mmu_boot(r->boot_root);
	*(volatile u32 *)0x00F7F400 = 0;                 /* floppy/drive.c FDINFO: no kept images */
	if (!r->p96 && *MM_HWX_MAGIC == 0x414F5358) *MM_HWX7 &= ~MM_X7_P96;   /* no Picasso96 memory laid out: the setting with it */
	puts_("[vecs] chip RAM "); dec_(chip >> 10); puts_(" KB, Picasso96 memory "); dec_(relaid.p96 >> 10); puts_(" KB: memory laid out again\n");
}

/* exec's cold start sizes chip RAM up to LOC_MEM_UPPER, 2 MB (coldstart.asm 862-879: a 16 KB step,
 * "cmp.l #LOC_MEM_UPPER,a3"); above 2 MB the bound becomes the layout's chip RAM size. Below 2 MB the
 * mirror ends the sizing (memmap.h). Found again patched at a ColdReboot. */
static int patch_locmem(u32 chip)
{
	volatile u16 *p;
	u32 top = chip > 0x00200000u ? chip : 0x00200000u;
	for (p = (volatile u16 *)MM_KS; p < (volatile u16 *)(MM_KS + 0x2000); p++)
		if (p[0] == 0x47EB && p[1] == 0x4000 && p[2] == 0xB7FC && p[3] >= 0x0020 && p[3] <= 0x0080 && p[4] == 0) {
			p[3] = (u16)(top >> 16);
			return 1;
		}
	return 0;
}

/* exec's TypeOfCPU sets DTT0 = $0000C040, DTT1 = ITT0 = ITT1 = $00FFC000 on a 68040 ("effectively
 * turns off the MMU": exceptions.asm 518-530), which would leave the block at $F00000 and every
 * other mapping of memmap.h behind: the four MOVECs become NOPs, so the TT registers stay as the
 * boot tables set them. Runs before TypeOfCPU (the cartridge hook precedes it in ColdStart,
 * coldstart.asm 437 and 845). The words are found again patched at a ColdReboot. 1 = done. */
static int patch_ttregs(void)
{
	/* Kickstart 40.063's TypeOfCPU; the AROS ROM's cpu_detect (arch/m68k-amiga/boot/cpu_detect.S: itt1 0,
	 * dtt0 $0000E040, dtt1 and itt0 $00FFE000) */
	static const u16 pats[2][14] = {
		{ 0x223C, 0x0000, 0xC040, 0x4E7B, 0x1006, 0x223C, 0x00FF, 0xC000, 0x4E7B, 0x1007, 0x4E7B, 0x1004, 0x4E7B, 0x1005 },
		{ 0x4E7B, 0x0005, 0x203C, 0x0000, 0xE040, 0x4E7B, 0x0006, 0x203C, 0x00FF, 0xE000, 0x4E7B, 0x0007, 0x4E7B, 0x0004 } };
	const u16 *pat;
	volatile u16 *p;
	int i, k;
	for (k = 0; k < 2; k++)
	for (pat = pats[k], p = (volatile u16 *)MM_KS; p < (volatile u16 *)(MM_KS + 0x80000 - 28); p++) {
		for (i = 0; i < 14; i++) {
			if (p[i] == pat[i]) continue;
			if (pat[i] == 0x4E7B && p[i] == 0x4E71 && p[i + 1] == 0x4E71) { i++; continue; }
			break;
		}
		if (i < 14) continue;
		for (i = 0; i < 14; i++) if (pat[i] == 0x4E7B) { p[i] = 0x4E71; p[i + 1] = 0x4E71; i++; }
		return 1;
	}
	return 0;
}

/* kernel.resource's serial output (its DebugPutChar: "link a5,#0; move.l d2,-(sp); move.l 8(a5),d2; moveq #10,d0" and
 * the TBE poll of SERDATR) jumps here: the character on the cartridge's console, so that AROS's boot log is seen from
 * its first line, before vecs_init traps SERDAT */
int aros_putc(u32 c)
{
#ifndef RELEASE
	if ((c & 0xFF) == '\n') putc_('\r');
	putc_((char)c);
#else
	(void)c;                         /* no console in a release build: the characters are dropped */
#endif
	return 1;
}

/* The AROS ROM (header "AROS ROM" at $F80018): kernel.resource's Timer_Init (arch/m68k-amiga/kernel/kernel_timer.c)
 * waits twice for CIA-A's TOD to tick, before any resident's init; the cartridge's TOD runs from the VIA1 tick, which
 * vecs_init starts later. The two waits ("move.b $BFE801,d0; cmp.b d1,d0; beq.s" 1039 00BF E801 B001 67F6) lose their
 * branch: PowerSupplyFrequency then comes from whatever timer A reads. Returns the changes made: the waits in bits 0-7, the
 * character routine bit 8, the Zorro III read bit 16, the RAM scan bit 20 (each comment below); 0 for Kickstart. */
static int patch_aros(void)
{
	volatile u16 *p;
	int n = 0;
	if (*(volatile u32 *)(MM_KS + 0x18) != 0x41524F53u) return 0;           /* "AROS" */
	/* SERDATR with TBE and TSRE (Paula at rest): kernel.resource's debug output polls TBE before each character from
	 * its first line on; until vecs_init the SERDAT writes are not trapped and its characters are lost */
	*(volatile u16 *)0x00DFF018 = 0x3800;
	for (p = (volatile u16 *)MM_KS; p < (volatile u16 *)(MM_KS + 0x80000 - 10); p++)
		if (p[0] == 0x1039 && p[1] == 0x00BF && p[2] == 0xE801 && p[3] == 0xB001 && (p[4] == 0x67F6 || p[4] == 0x4E71)) {
			p[4] = 0x4E71;
			n++;
		}
	for (p = (volatile u16 *)MM_KS; p < (volatile u16 *)(MM_KS + 0x80000 - 64); p++)
		if (p[0] == 0x4E55 && p[1] == 0 && p[2] == 0x2F02 && p[3] == 0x242D && p[4] == 8 && p[5] == 0x700A &&
		    p[16] == 0x3039 && p[17] == 0x00DF && p[18] == 0xF018) {
			p[0] = 0x4EF9; p[1] = (u16)((u32)aros_putc >> 16); p[2] = (u16)(u32)aros_putc;   /* jmp aros_putc.l */
			n += 0x100;
			break;
		}
	/* expansion.library's ConfigChain (arch/m68k-amiga/expansion/configchain.c) reads Zorro III configuration space
	 * at $FF000000 when AttnFlags has AFF_ADDR32 ("move.w AttnFlags(a0),d5; andi.w #$2000,d5; move.l #$FF000000,d3;
	 * move.l #$E80000,d4"): on the Mac that address is TT1's, NuBus slot space, and the read faults. maybeZ3 becomes 0
	 * ("moveq #0,d5; nop"): Zorro II space only, as Kickstart 3.1 on an A1200. */
	for (p = (volatile u16 *)MM_KS; p < (volatile u16 *)(MM_KS + 0x80000 - 20); p++)
		if (p[0] == 0x3A28 && p[1] == 0x0128 && p[2] == 0x0245 && p[3] == 0x2000 && p[4] == 0x263C && p[5] == 0xFF00 &&
		    p[6] == 0 && p[7] == 0x283C && p[8] == 0x00E8 && p[9] == 0) {
			p[2] = 0x7A00; p[3] = 0x4E71;
			n += 0x10000;
			break;
		}
	/* and its findmbram (the same file) scans $01000000-$7F000000 for motherboard RAM ("move.w AttnFlags(a0),d0;
	 * btst #1,d0; beq.w out; andi.w #$2002,d0; cmpi.w #2,d0"): through TT0 that reaches the Mac's I/O at $50000000.
	 * The beq.w becomes bra.w: the cartridge adds the RAM above 16 MB itself. */
	for (p = (volatile u16 *)MM_KS; p < (volatile u16 *)(MM_KS + 0x80000 - 20); p++)
		if (p[0] == 0x3028 && p[1] == 0x0128 && p[2] == 0x0800 && p[3] == 0x0001 && (p[4] == 0x6700 || p[4] == 0x6000) &&
		    p[6] == 0x0240 && p[7] == 0x2002 && p[8] == 0x0C40 && p[9] == 0x0002) {
			p[4] = 0x6000;
			n += 0x100000;
			break;
		}
	return n;
}

COLD void vecs_early(void)
{
	/* the boot tables (memmap.h) and VBR 0 before anything else: cart_state rewrites the cartridge's
	 * data, whose private vector table page (vbr.c) is write protected under the full tables. At a
	 * cold start from the loader they are on already; the -kernel bench's first start runs with the
	 * MMU off (kernel_layout, below). */
	if (MREC->magic == MM_MAGIC) mmu_boot(MREC->boot_root);
	__asm__ volatile("cpusha %%bc\n\tmoveq #0, %%d0\n\tmovec %%d0, %%vbr" ::: "d0", "memory");
	cart_state();
	istack_fill();                   /* vbr.c: the interrupt stack's pattern and canary, before a handler uses it */
	if (HWINFO[0] == HW_MAGIC) {     /* real Mac: the loader set up the SCC (9600 8N1, both ports) */
		have_hw = 1;
		cons_off = (HWINFO[48] & 3) == 1;
		scc = HWINFO[8];
		dual_scc = (HWINFO[2] & 2) != 0;
		HWINFO[13]++;
		puts_("\r\n[vecs] cartridge early hook (exec coldstart), boot #"); hex(HWINFO[13], 2); puts_("\n");
	} else {
		scc = 0x5000C020;        /* bootinfo not parsed yet; q800 value (qemu q800.c SCC_BASE) */
		scc_init();
		puts_("\n[vecs] cartridge early hook (exec coldstart)\n");
	}
	{
		int n, ni, np;
		u32 na;
		/* Start exec the way a cold boot does: on the boot tables (no write protection: custom-chip
		 * writes are trapped only from vecs_init's mmu_enable), VBR 0 (above). ColdReboot's RESET
		 * instruction leaves the MMU and VBR as they were; with the full tables exec's first
		 * INTENA/DMACON writes would fault through vector 2 before exec has set any vector, and the
		 * VBR would point at a RAM copy of the table (startup moves it there, with 68040.library's FPU
		 * handlers). After a crash that wrote over low memory or that RAM, each such fault went
		 * through garbage: a reboot loop, or a double fault that halts the CPU. */
		if (MREC->magic != MM_MAGIC) kernel_layout();
		else if (have_hw) relayout(mm_chip_bytes(HWINFO[17] >> MM_CHIP_SHIFT), mm_p96_bytes(hwx7() & MM_X7_P96));
		if (!patch_locmem(MREC->chip)) puts_("[vecs] chip RAM sizing not found\n");
		/* and the VIAs quiet, as the loader hands them over: else the cartridge's VIA1 tick (level 6)
		 * keeps interrupting exec's own level-6 handler, which cannot clear it, before vecs_init */
		{
			volatile u8 *v1 = (volatile u8 *)0x50F00000, *v2 = (volatile u8 *)0x50F02000;
			v1[0x1C00] = 0x7F; v1[0x1A00] = 0x7F; v2[0x1C00] = 0x7F; v2[0x1A00] = 0x7F;
		}
		/* and the SCC's interrupt off: Paula's serial port or serial.device (devices/serial.c) leaves WR1's
		 * interrupt enables and WR9's master enable (MIE, bit 3; serial.c writes $0A) on across a reset, and
		 * exec's level 4 handler (audio) cannot clear an SCC interrupt: from exec's first lowered IPL on it came
		 * again at every RTE (seen after a dead-end Alert() whose SERPER write had set up Paula's serial port,
		 * test crash). serial.c sets them again (cart_state has cleared its state). A control register read
		 * first points the register pointer at WR0. Control: channel A at scc + 2, B at scc + 0. */
		if (have_hw && scc) {
			volatile u8 *ca = (volatile u8 *)(scc + 2), *cb = (volatile u8 *)scc;
			(void)*ca; (void)*cb;
			*ca = 9; *ca = 0x00;
			*ca = 1; *ca = 0x00; *cb = 1; *cb = 0x00;
		}
		n = patch_icr_reads();
		ni = patch_intena();
		np = patch_plain(cart_restart);
		na = ks_aline(0);        /* Line-A words a start before left: exec's own Line-A handler is in place until vecs_init */
		asc_quiet();             /* IPL 7 here: nothing the Mac left in the sound chip may interrupt later */
		if (n == 0) {
			/* Kickstart already patched: a warm reboot after audio.device ran. FIFO mode off, as
			 * the Mac ROM leaves it at a cold boot (mode 00); else the FIFO interrupt (level 5)
			 * keeps hitting exec's handler before vecs_init installs l5_handler */
			ASC[0x801] = 0;
			(void)ASC[0x804];
		}
		if (romdev_patch) romdev_patch();
		cpu_rom_restore();       /* CPU Options: exec's AttnFlags reads as Kickstart has them (m68k.c) */
		if (patch_goaway()) puts_("[vecs] ColdReboot/CrashReset: IPL 7, data cache pushed and off before RESET\n");
		if (!patch_ttregs()) puts_("[vecs] TypeOfCPU's TT register setup not found\n");
		{
			int na2 = patch_aros();
			if (na2) { puts_("[vecs] AROS ROM patched (Z3 probe, putchar, TOD waits): "); hex((u32)na2, 8); puts_("\n"); }
		}
		{
			/* exec sizes no more of $C00000 than the layout put RAM behind (memmap.h), nor more than
			 * the boot settings' fast RAM limit */
			u32 lim = have_hw && HWINFO[1] >= 3 ? HWINFO[18] : 0xFFFFFFFFu;
			if (lim > MREC->ext) lim = MREC->ext;
			if (!patch_extmem(lim)) puts_("[vecs] $C00000 memory sizing not found: the fast RAM limit cannot cover it\n");
			else if (lim == 0) puts_("[vecs] no $C00000 memory: exec's sizing skipped\n");
			else if (lim < EXT_HI - EXT_LO) { puts_("[vecs] exec's $C00000 memory sizing up to $"); hex(EXT_LO + lim / EXT_BLOCK * EXT_BLOCK, 8); puts_("\n"); }
		}
		ks_checksum();
		__asm__ volatile("cpusha %%bc" ::: "memory");
		puts_("[vecs] ICR reads rewritten to read-clear stubs: "); hex((u32)n, 2);
		puts_(", DISABLE/ENABLE to stubs: "); hex((u32)ni, 2);
		puts_(", plain-register writes to the alias: ");
		if (np < 0) puts_("--"); else hex((u32)np, 2);
		puts_(", Line-A words put back: ");
		if (na == ~0u) puts_("--"); else hex(na, 2);
		puts_("\n");
	}
}

/* ---- diagnostics: exceptions, Alert(), Mac interrupts, heartbeat ---- */
extern void exc_hook(void), movec_hook(void), alert_hook(void), macirq_hook(void), scc_irq(void), l5_handler(void), super_flush(void), super_vbr(u32 v);
extern void aline_hook(void);
u32 super_fn(u32 (*fn)(u32), u32 arg);   /* cart.S: fn(arg) in supervisor mode */
extern u32 alert_orig, super_orig, super_probe_c;
extern void super_hook(void);
static u32 exc_count, macirq_count[8];

static void put_name(u32 task)
{
	u32 nm, i __attribute__((unused));
	if (!task || !ram_addr(task)) { puts_("-"); return; }
	nm = *(volatile u32 *)(task + 10);           /* ln_Name (exec/nodes.i) */
	if (!nm || !ram_addr(nm)) { puts_("?"); return; }
#ifndef RELEASE
	for (i = 0; i < 24 && ((volatile char *)nm)[i]; i++) putc_(((volatile char *)nm)[i]);
#endif
}

u32 exc_report(u32 frame)
{
	u16 sr = *(volatile u16 *)frame, fv = *(volatile u16 *)(frame + 6);
	u32 pc = *(volatile u32 *)(frame + 2), v = (fv & 0xfff) >> 2;
	/* the level 7 autovector (the interrupt button, or a source without a documented level): counted, passed on */
	if (v == 31) { irq_unexp[7]++; return m68k_handler(31); }
	if (v == 24) irq_unexp[0]++;
	{
		int c = m68k_compat(frame, v);                 /* 68000 compatibility (m68k.c) */
		if (c >= 0) return (u32)c;
	}
	/* exec Supervisor() raises a privilege violation on purpose at "ori.w #$2000,sr" (007C 2000) */
	if (v == 8 && ram_addr(pc) && *(volatile u32 *)pc == 0x007C2000) return vbr_get(8);
	/* reported while the Amiga table holds exec's handler: a program's own handler expects it */
	if (m68k_handler((int)(v & 255)) == vbr_exec_tab[v & 255] && exc_count++ < 32) {
		u32 eb = *(volatile u32 *)4;
		puts_("[exc] vector "); hex(v, 2); puts_(" sr "); hex(sr, 4); puts_(" pc "); hex(pc, 8);
		puts_(" fmt "); hex(fv >> 12, 1);
		if ((fv >> 12) == 7) { puts_(" addr "); hex(*(volatile u32 *)(frame + 0x14), 8); puts_(" ssw "); hex(*(volatile u16 *)(frame + 0x0C), 4); }
		if (eb && ram_addr(eb)) { puts_(" task "); put_name(*(volatile u32 *)(eb + 0x114)); }
		puts_("\n");
	}
	if (m68k_handler((int)(v & 255)) == vbr_exec_tab[v & 255] || crash_loop_n) crash_exc(frame, v);   /* crash.c: the crash report */
	return m68k_handler((int)(v & 255));               /* the Amiga table's, or a 68000 program's at 0 (m68k.c) */
}

void alert_report(u32 num, u32 caller)
{
	puts_("[alert] Alert("); hex(num, 8); puts_(") from "); hex(caller, 8); puts_("\n");
	crash_alert(num, caller);
}

/* Level 3 (GLUE A/UX mapping) is the on-board Ethernet, a DP83932 SONIC at $50F0A000 (qemu q800.c
 * SONIC_BASE, it_shift 2: 16-bit registers at 4-byte steps; Linux macsonic.c: "All onboard cards are
 * at offset 2 with 32 bit DMA", i.e. register n at +4n+2). Nothing here uses it; whatever the Mac left running is silenced at the source the
 * first time it interrupts (only then: a machine without the chip never interrupts at level 3):
 * IMR (reg 4) = 0 masks every source, ISR (reg 5) bits are cleared by writing 1s, CR (reg 0) RST
 * (bit 7) puts the chip into software reset, which halts transmit, receive and their DMA
 * (DP83932 data sheet: CR, IMR, ISR). Its interrupt line then stays low. */
#define SONIC_REG(n) (*(volatile u16 *)(0x50F0A000 + (n) * 4 + 2))
static void sonic_quiet(void)
{
	SONIC_REG(4) = 0;                    /* IMR: all sources masked */
	SONIC_REG(5) = 0x7FFF;               /* ISR: acknowledge everything pending */
	SONIC_REG(0) = 0x0080;               /* CR: RST, the chip halts */
}

void macirq_report(u32 fv)
{
	u32 lvl = ((fv & 0xfff) - 0x60) >> 2;
	lvl &= 7;
	irq_unexp[lvl]++;
	if (macirq_count[lvl]++ == 0) { puts_("[vecs] Mac interrupt at level "); hex(lvl, 1); puts_(lvl == 3 ? " (first; Ethernet: masked, acknowledged and reset at the SONIC)\n" : " (first)\n"); }
	if (lvl == 2) { volatile u8 *v2 = (volatile u8 *)HWINFO[10]; v2[0x1C00] = 0x7f; v2[0x1A00] = 0x7f; }
	if (lvl == 3) sonic_quiet();
	if (lvl == 4) { volatile u8 *c = (volatile u8 *)(scc + 2); *c = 9; *c = 0; *c = 0; *c = 0x38; }  /* MIE off, reset IUS */
}

/* Mac level 4, the SCC (cart.S scc_irq, IPL 7; ipl = the interrupted code's): serial.device's receive
 * interrupt; without it, silenced as the other Mac levels. Returns an INTREQ bit to dispatch, or -1. */
extern int macser_irq(int ipl) __attribute__((weak));
int scc_service(int ipl)
{
	if (macirq_count[4]++ == 0) puts_("[vecs] Mac interrupt at level 4 (first; SCC)\n");
	if (macser_irq) return macser_irq(ipl);
	irq_unexp[4]++;
	{ volatile u8 *c = (volatile u8 *)(scc + 2); *c = 9; *c = 0; *c = 0; *c = 0x38; }  /* MIE off, reset IUS */
	return -1;
}

static void heartbeat(u32 pc, u32 ipl)
{
	u32 eb = *(volatile u32 *)4, i;
	puts_("[hb] t "); hex(ticks_c, 8); puts_(" frame "); hex(frames_c, 6); puts_(" pc "); hex(pc, 8);
	puts_(" ipl "); hex(ipl, 1);
	if (eb && ram_addr(eb)) {
		puts_(" idn "); hex(*(volatile u8 *)(eb + 0x126), 2); puts_(" task "); put_name(*(volatile u32 *)(eb + 0x114));
	}
	for (i = 2; i < 6; i++) if (macirq_count[i]) { puts_(" irq"); hex(i, 1); puts_("="); hex(macirq_count[i], 6); }
	if (l5_c) { puts_(" snd "); hex(l5_c, 6); }
	if (exc_count) { puts_(" exc "); hex(exc_count, 4); }
	puts_(" wr "); hex(wfaults_c, 6); puts_(" ciaw "); hex(ciafaults_c, 6); puts_(" blit "); hex(blits_c, 5); puts_(" big "); hex(bigblits_c, 5); puts_(" aud "); hex(aud_irqs_c, 5); puts_(" dma "); hex(dmacon, 4);
	if (paula_under_c) { puts_(" aund "); hex(paula_under_c, 4); }
	if (cmfaults_c) { puts_(" movem "); hex(cmfaults_c, 4); }
	if (trfaults_c) { puts_(" traced "); hex(trfaults_c, 6); }
	if (lowfaults_c) { puts_(" low "); hex(lowfaults_c, 6); }
	if (rdfaults_c) { puts_(" rd "); hex(rdfaults_c, 6); }
	if (ciardfaults_c) { puts_(" ciard "); hex(ciardfaults_c, 6); }
	if (super_probe_c) { puts_(" mmuprobe "); hex(super_probe_c, 2); }
	puts_(" is "); hex(ist_deep, 4);     /* vbr.c: the interrupt stack's deepest use, bytes */
	if (ist_over_c) { puts_(" isover "); hex(ist_over_c, 2); }
	{ u32 cacr; __asm__ volatile("movec %%cacr, %0" : "=d"(cacr)); puts_(" cacr "); hex(cacr, 8); }   /* tick: supervisor */
	puts_(" adb "); hex(adb_sr_c, 6); puts_("/"); hex(adb_replies_c, 4); puts_(" st "); hex(adb_last_status, 2); hex(adb_last_state, 1);
	puts_(" keys "); hex(adb_keys_c, 4); puts_(" mouse "); hex(adb_mouse_c, 4); puts_(" btn "); hex(adb_btn_c, 3);
	puts_(" kd "); hex(keys_delivered, 3); puts_(" ma "); hex(mask_a, 2); puts_(" mb "); hex(mask_b, 2);
	puts_(" pra "); hex(CIAA(0), 2); puts_(" ddra "); hex(CIAA(2), 2); puts_(" pot "); hex(CR(0x016), 4);
	{ volatile u8 *v = (volatile u8 *)0x50F00000; puts_(" via ier "); hex(v[0x1C00], 2); puts_(" ifr "); hex(v[0x1A00], 2); puts_(" acr "); hex(v[0x1600], 2); puts_(" b "); hex(v[0], 2); }
	puts_(" ie "); hex(intena, 4); puts_(" ir "); hex(intreq, 4);
	puts_(" rnd "); hex(rnd_clk, 8); puts_("/"); hex(rnd_rows, 6); puts_("/"); hex(rnd_full, 4); puts_("/"); hex(rnd_max, 4);
	puts_("\n");
}

/* The CPU's vector table becomes vbr_tab (vbr.c) with the cartridge's slots; the Amiga table at 0
 * keeps exec's handlers. */
static COLD void install_diag(void)
{
	static const u8 vecs[] = { 2, 3, 4, 5, 6, 7, 8, 10, 11, 14, 24, 31 };
	u32 i, eb = *(volatile u32 *)4;
	vbr_init();
	for (i = 0; i < sizeof vecs; i++) vbr_set(vecs[i], (u32)exc_hook);
	vbr_set(4, (u32)movec_hook);     /* illegal instruction: the rerouted MOVEC VBR first (vbr.c vbr_movec) */
	vbr_set(10, (u32)aline_hook);    /* Line-A: the sites of vbr.c aline_site first, any other A-line word to exc_hook */
	if (have_hw)                     /* levels 2-4 are Mac devices here; Amiga levels come from l6_handler */
		for (i = 26; i <= 27; i++) vbr_set((int)i, (u32)macirq_hook);
	vbr_set(28, (u32)scc_irq);       /* level 4: the SCC (both boot paths; serial.device) */
	vbr_set(29, (u32)l5_handler);    /* level 5: the sound chip (both boot paths) */
	if (eb && ram_addr(eb) && *(volatile u16 *)(eb - 108) == 0x4EF9) {   /* Alert LVO -108: JMP abs.l */
		alert_orig = *(volatile u32 *)(eb - 106);
		*(volatile u32 *)(eb - 106) = (u32)alert_hook;
	}
	if (eb && ram_addr(eb) && *(volatile u16 *)(eb - 30) == 0x4EF9) {    /* Supervisor LVO -30 */
		super_orig = *(volatile u32 *)(eb - 28);
		*(volatile u32 *)(eb - 28) = (u32)super_hook;
	}
	if (eb && ram_addr(eb)) cpu_apply(eb);   /* CPU Options: AttnFlags, CacheControl (m68k.c) */
	super_flush();
	super_vbr((u32)vbr_tab);
}


/* ---- fast RAM ----
 * A real Amiga gets memory beyond chip RAM from autoconfig boards; the Mac has none, so exec only
 * finds the chip RAM at 0 (and the layout's $C00000 memory as "slow" RAM). Every fast RAM range of
 * the layout (memmap.h, as far as the full tables map it: chip.c mmu_mapped) minus the reserved
 * ranges goes on exec's list as MEMF_FAST|MEMF_PUBLIC, priority 0 (above chip -10), one AddMemList
 * (LVO -618: d0 size, d1 attributes, d2 pri, a0 base, a1 name) per contiguous range. Reserved: every
 * MemHeader exec already has (header through mh_Upper) and the floppy images kept across a
 * ColdReboot. */
#ifdef RELEASE
static const char fast_name[] = "Fast Memory";
#else
static const char fast_name[] = "aosmac68k fast memory";
#endif
#define MAXRES 24
static u32 res_lo[MAXRES], res_hi[MAXRES];
static int res_n;
static void res_add(u32 lo, u32 hi) { if (hi > lo && res_n < MAXRES) { res_lo[res_n] = lo; res_hi[res_n] = hi; res_n++; } }
/* contiguous logical fast RAM ranges (merged extents of the layout, as mapped) */
#define MAXFR 8
static u32 fr_lo[MAXFR], fr_hi[MAXFR];
static int fr_n;
static int ram_mapped(u32 lo, u32 hi)            /* [lo, hi) lies in one mapped fast RAM range */
{
	int i;
	for (i = 0; i < fr_n; i++) if (lo >= fr_lo[i] && hi <= fr_hi[i] && hi > lo) return 1;
	return 0;
}
#ifndef RELEASE
void dec_(u32 v) { char b[12]; int i = 0; do { b[i++] = (char)('0' + v % 10); v /= 10; } while (v); while (i--) putc_(b[i]); }
#endif
static void add_mem(u32 lo, u32 size)
{
	register u32 d0 __asm__("d0") = size;
	register u32 d1 __asm__("d1") = 0x0005;          /* MEMF_PUBLIC | MEMF_FAST */
	register u32 d2 __asm__("d2") = 0;
	register u32 a0 __asm__("a0") = lo;
	register u32 a1 __asm__("a1") = (u32)fast_name;
	register u32 a6 __asm__("a6") = *(volatile u32 *)4;
	__asm__ volatile("jsr -618(%%a6)" : "+d"(d0), "+d"(d1), "+a"(a0), "+a"(a1) : "d"(d2), "a"(a6) : "memory", "cc");
}
/* Memory figures for the Early Startup Control's Memory Options page (cart/bootmenu/bootmenu.c reads
 * them in the same layout): the RAM ranges the Mac reported and the part of each the MMU maps, the
 * framebuffer if it lies in RAM, every range fast RAM may take (lo, hi; logical) with the bytes added
 * from lo under the boot settings' limit (entry 0 is exec's $C00000 memory), and the parts of the
 * physical RAM by address (part_lo, part_hi, part_kind MI_*). */
#define MI_MAX 16
#define MI_PARTS 32
enum { MI_CHIP = 1, MI_FAST, MI_NOTUSED, MI_EXTENSION, MI_MMU, MI_HANDOFF, MI_KICKSTART, MI_FB, MI_NOTMAPPED, MI_P96 };
struct mem_info {
	u32 ram_n, ram_lo[MAXCK], ram_sz[MAXCK], ram_map[MAXCK];
	u32 fb_lo, fb_hi;
	u32 n, lo[MI_MAX], hi[MI_MAX], used[MI_MAX];
	u32 fast_max, fast_used;
	u32 part_n, part_lo[MI_PARTS], part_hi[MI_PARTS], part_kind[MI_PARTS];
};
struct mem_info mem_info;
static void mi_add(u32 lo, u32 hi, u32 used)
{
	struct mem_info *m = &mem_info;
	if (m->n < MI_MAX) { m->lo[m->n] = lo; m->hi[m->n] = hi; m->used[m->n] = used; m->n++; }
	m->fast_max += hi - lo;
	m->fast_used += used;
}
static void mi_part(u32 lo, u32 hi, u32 kind)
{
	struct mem_info *m = &mem_info;
	if (hi > lo && m->part_n < MI_PARTS) { m->part_lo[m->part_n] = lo; m->part_hi[m->part_n] = hi; m->part_kind[m->part_n] = kind; m->part_n++; }
}
/* logical [lo, hi) of fast RAM: its physical pieces as parts of kind k */
static void mi_phys(u32 lo, u32 hi, u32 k)
{
	u32 i;
	for (i = 0; i < MREC->n; i++) {
		const struct mm_ext *x = &MREC->x[i];
		u32 s = x->log, e = x->log + mmu_mapped[i];
		if ((x->kind != MMX_FAST && x->kind != MMX_EXT) || e <= lo || s >= hi) continue;
		if (s < lo) s = lo;
		if (e > hi) e = hi;
		mi_part(x->phys + (s - x->log), x->phys + (e - x->log), k);
	}
}
/* the physical parts that are not chip, block, frame buffer or fast RAM: RAM the layout leaves alone
 * (outside the region, or past the table room) */
static void mi_unmapped(void)
{
	struct mem_info *m = &mem_info;
	u32 c, n = m->part_n, i, a, e;
	for (c = 0; c < m->ram_n; c++) {
		a = m->ram_lo[c]; e = a + m->ram_sz[c];
		while (a < e) {
			u32 next = e;
			int in = 0;
			for (i = 0; i < n; i++) {
				if (a >= m->part_lo[i] && a < m->part_hi[i]) { a = m->part_hi[i]; in = 1; break; }
				if (m->part_lo[i] > a && m->part_lo[i] < next) next = m->part_lo[i];
			}
			if (in) continue;
			mi_part(a, next, MI_NOTMAPPED);
			a = next;
		}
	}
}
static void add_fast_ram(void)
{
	const struct mm_rec *r = MREC;
	u32 eb = *(volatile u32 *)4, n, total = 0, ext, a, i, b = r->block;
	int k, ranges = 0;
	ext = *(volatile u32 *)(eb + 0x4E);              /* MaxExtMem: end of exec's own $C00000 memory, 0 = none */
	ext = ext > EXT_LO ? ext - EXT_LO : 0;
	total = ext;                                     /* the boot settings' limit counts it (patch_extmem) */
	mem_info.n = 0; mem_info.fast_max = 0; mem_info.fast_used = 0; mem_info.part_n = 0;
	if (r->ext || ext) mi_add(EXT_LO, EXT_LO + (r->ext > ext ? r->ext : ext), ext);
	/* the logical fast RAM ranges: extents merged where their logical addresses meet */
	fr_n = 0;
	for (i = 0; i < r->n; i++) {
		const struct mm_ext *x = &r->x[i];
		if (x->kind != MMX_FAST || !mmu_mapped[i]) continue;
		if (fr_n && fr_hi[fr_n - 1] == x->log) fr_hi[fr_n - 1] += mmu_mapped[i];
		else if (fr_n < MAXFR) { fr_lo[fr_n] = x->log; fr_hi[fr_n] = x->log + mmu_mapped[i]; fr_n++; }
	}
	res_n = 0;
	for (n = *(volatile u32 *)(eb + 322); n && *(volatile u32 *)n; n = *(volatile u32 *)n) {   /* MemList */
		u32 lo = *(volatile u32 *)(n + 20), hi = *(volatile u32 *)(n + 24);                /* mh_Lower, mh_Upper */
		res_add(n < lo ? n : lo, hi);
	}
	if (fd_reserve) fd_reserve(ram_mapped, res_add);      /* floppy images kept across a ColdReboot */
	for (k = 0; k < fr_n; k++) {
		u32 e = fr_hi[k];
		a = fr_lo[k];
		while (a < e) {
			u32 end = e, lo, hi, take;
			int in = 0, j;
			for (j = 0; j < res_n; j++) {
				if (a >= res_lo[j] && a < res_hi[j]) { a = res_hi[j]; in = 1; break; }
				if (res_lo[j] > a && res_lo[j] < end) end = res_lo[j];
			}
			if (in) continue;
			lo = (a + 15) & ~15u; hi = end & ~15u;
			if (hi > lo && hi - lo >= 0x1000) {
				take = hi - lo;
				if (total >= fast_limit || (mmu_a24 && lo >= MM_LOW16)) take = 0;   /* 24-bit: user mode cannot reach it */
				else if (take > fast_limit - total) take = (fast_limit - total) & ~0xFFFu;   /* boot settings cap */
				if (take < 0x1000) take = 0;
				mi_add(lo, hi, take);
				mi_phys(lo, lo + take, MI_FAST);
				mi_phys(lo + take, hi, MI_NOTUSED);
				if (take) {
					add_mem(lo, take);
					puts_("[vecs] fast RAM $"); hex(lo, 8); puts_("-$"); hex(lo + take - 1, 8); puts_(" ("); dec_(take >> 10); puts_(" KB)\n");
					total += take; ranges++;
				}
			}
			a = end;
		}
	}
	/* the physical parts: chip RAM, the block, the frame buffer, exec's $C00000 memory */
	for (i = 0; i < r->n; i++)
		if (r->x[i].kind == MMX_CHIP) mi_part(r->x[i].phys, r->x[i].phys + r->x[i].len, MI_CHIP);
		else if (r->x[i].kind == MMX_FB) mi_part(r->x[i].phys, r->x[i].phys + r->x[i].len, MI_FB);
		else if (r->x[i].kind == MMX_P96) mi_part(r->x[i].phys, r->x[i].phys + mmu_mapped[i], MI_P96);
	mi_part(b, MM_BPHYS(r, MM_BOOT_TAB), MI_EXTENSION);
	mi_part(MM_BPHYS(r, MM_BOOT_TAB), MM_BPHYS(r, MM_HANDOFF), MI_MMU);
	mi_part(MM_BPHYS(r, MM_HANDOFF), MM_BPHYS(r, MM_KS), MI_HANDOFF);
	mi_part(MM_BPHYS(r, MM_KS), b + MM_BLOCK_SIZE, MI_KICKSTART);
	mi_phys(EXT_LO, EXT_LO + ext, MI_FAST);
	mi_phys(EXT_LO + ext, EXT_HI, MI_NOTUSED);
	mi_unmapped();
	for (i = 0; i < mem_info.ram_n; i++) {           /* bytes of each RAM range the tables map */
		u32 lo = mem_info.ram_lo[i], hi = lo + mem_info.ram_sz[i], j, m = 0;
		for (j = 0; j < mem_info.part_n; j++) {
			u32 s = mem_info.part_lo[j], e = mem_info.part_hi[j];
			if (mem_info.part_kind[j] == MI_NOTMAPPED) continue;
			if (s < lo) s = lo;
			if (e > hi) e = hi;
			if (e > s) m += e - s;
		}
		mem_info.ram_map[i] = m;
	}
	puts_("[vecs] RAM summary: "); dec_((u32)ck_n); puts_(" range(s), "); dec_(ram_size >> 20); puts_(" MB; block at $");
	hex(b, 8); puts_(", chip RAM "); dec_(r->chip >> 10); puts_(" KB (exec: "); dec_(*(volatile u32 *)(eb + 0x3E) >> 10); puts_(" KB); "); dec_((u32)ranges); puts_(" fast range(s) added, fast RAM total ");
	dec_(total >> 10); puts_(" KB");
	if (ext) { puts_(" (with exec's $C00000 memory, "); dec_(ext >> 10); puts_(" KB)"); }
	if (fast_limit != 0xFFFFFFFF) { puts_(" (boot settings: at most "); dec_(fast_limit >> 10); puts_(" KB)"); }
	puts_("; available "); dec_(mem_info.fast_max >> 10); puts_(" KB\n");
}

/* Boot settings (HWINFO format 3, written by the boot selector in stage 2; bootsel.h):
 * [17] bits 0-1 chip set (0 = this build's, 1 OCS, 2 ECS, 3 AGA), bit 8 P96 Mac.card off, bit 9 game
 * pad layer on at startup, bits 12-13 layout (0 joystick 1 button, 1 joystick 2 buttons, 2 CD32),
 * bits 16-17 source (0 built-in defaults, 1 saved on the boot disk, 2 chosen in the selector);
 * [18] fast RAM limit in bytes ($FFFFFFFF = all); [19..21] pad keys (raw ADB codes, MSB first:
 * up down left right / red blue green yellow / play forward reverse -; $FF = none). */
static COLD void boot_settings(void)
{
	u32 f = HWINFO[17], i;
	static const char *const cs_name[4] = { "build default", "OCS", "ECS", "AGA" };
	static const char *const src_name[4] = { "built-in defaults", "saved on the boot disk", "boot selector", "?" };
	if (!have_hw || HWINFO[1] < 3) return;
	if (f & 3) chip_select((int)(f & 3) - 1);
	fast_limit = HWINFO[18];
	mmu_a24 = (hwx7() & MM_A24) != 0;
	rtg_off = (f >> 8) & 1;
	for (i = 0; i < JOY_N; i++) joy_keys[i] = (u8)(HWINFO[19 + i / 4] >> (24 - 8 * (i % 4)));
	joy_layout = (u8)((f >> 12) & 3);
	if (joy_layout > 2) joy_layout = 2;
	joy_on = (f >> 9) & 1;
	/* the loader's reading of the Mac mouse button holds for the takeover only; after a ColdReboot the
	 * live ADB state carried over by cart_state counts */
	if (!cart_restart && (HWINFO[22] & 2)) { mouse_left = 1; puts_("[vecs] Mac mouse button held at takeover\n"); }   /* its release is an ADB change */
	if (cart_restart && (mouse_left | mouse_right)) puts_("[vecs] mouse button held through the reboot\n");
	puts_("[vecs] boot settings ("); puts_(src_name[(f >> 16) & 3]); puts_("): chip set "); puts_(cs_name[f & 3]);
	puts_(", fast RAM "); if (fast_limit == 0xFFFFFFFF) puts_("all"); else { dec_(fast_limit >> 10); puts_(" KB max"); }
	puts_(rtg_off ? ", P96 Mac.card off" : ", P96 Mac.card on"); puts_(", joystick layer ");
	puts_(joy_on ? "on" : "off"); puts_(", layout "); puts_(joy_layout == 2 ? "CD32" : joy_layout == 1 ? "2 Buttons" : "1 Button");
	puts_(render_div == 2 ? ", display every second frame" : ", display every frame");
	/* Paula level (HWX, autocfg.h), handed over by stage 2 and set by the Early Startup Control */
	{
		static const char *const pl_name[4] = { "Disabled", "Minimum", "Standard", "Maximum" };
		volatile u32 *x = (volatile u32 *)(0x00F7F000 + HWX_OFF);
		if (x[0] == HWX_MAGIC && x[3] < PAULA_LEVELS) paula_level = (u8)x[3];
		puts_(", Paula "); puts_(pl_name[paula_level & 3]); puts_("\n");
	}
	cpu_settings(f);
}

COLD void vecs_init(void)
{
	u32 i;
	if (have_hw) {
		fb = HWINFO[3]; fbrow = HWINFO[4]; fbw = HWINFO[5]; fbh = HWINFO[6]; fbdepth = HWINFO[7];
		render_div = HWINFO[14] == 2 ? 2 : 1; clut_mode = (int)HWINFO[15];   /* Display Updates (bootcfg.h) */
		ram_size = HWINFO[12];
		if (HWINFO[24] >= 1 && HWINFO[24] <= MAXCK)
			for (i = 0; i < HWINFO[24]; i++) ck_add(HWINFO[25 + 2 * i], HWINFO[26 + 2 * i]);
		else
			ck_add(0, ram_size);           /* format-1 loader: RAM contiguous from 0 */
		boot_settings();
	} else {
		static const char *const cs_name[3] = { "OCS", "ECS", "AGA" };
		bootinfo();
		puts_("[vecs] chip set "); puts_(cs_name[chip_set]); puts_("\n");
	}
	puts_("[vecs] resident init: fb "); hex(fb, 8); puts_(" "); hex(fbw, 4); puts_("x"); hex(fbh, 4);
	puts_(" depth "); hex(fbdepth, 2); puts_(" row "); hex(fbrow, 4); puts_(" scc "); hex(scc, 8); puts_("\n");
	/* 8-bit built-in video (DAFB: qemu q800, Quadra 700/800/900/950, Centris/Quadra 610/650 by Gestalt
	 * machine type): the CLUT is set to RGB332 here for every chip set, and with AGA the renderer then
	 * loads it itself (clut_own, clut_load()). Not only the loader's CLUT: after a ColdReboot (Early
	 * Startup Control "Use", chip set AGA -> ECS/OCS) the DAFB still held the AGA session's own palette,
	 * so the ECS/OCS renderer's RGB332 pixels showed the wrong colours (Workbench background black). */
	if ((fb >> 24) == 0xF9) {
		u32 m = have_hw ? HWINFO[11] : 35;
		if (m == 20 || m == 22 || m == 26 || m == 30 || m == 35 || m == 36 || m == 52 || m == 53) {
			/* DAFB video base back at the frame buffer base: Mac.card's SetPanning moves it to the
			 * bitmap in front (p96/card.c dafb_base), and a ColdReboot leaves it there. Byte offset
			 * from the video RAM at $F9000000, bits 20:9 at $F9800000, bits 8:5 at $F9800004 (Apple
			 * HardwarePrivateEqu.a DAFB_VidBaseHi/Lo). */
			*(volatile u32 *)0xF9800000 = ((fb - 0xF9000000u) >> 9) & 0xFFF;
			*(volatile u32 *)0xF9800004 = ((fb - 0xF9000000u) >> 5) & 15;
			if (fbdepth == 8) { clut_own = chip_aga; clut_mode = 1; clut_rgb332(); }
		}
	}
	RTGINFO[1] = fb; RTGINFO[2] = fbrow; RTGINFO[3] = fbw; RTGINFO[4] = fbh; RTGINFO[5] = fbdepth;   /* P96 Mac.card */
	RTGINFO[6] = 0; RTGINFO[7] = (u32)clut_mode;
#ifdef RELEASE
	RTGINFO[8] = 0; RTGINFO[9] = 0;
#else
	RTGINFO[8] = (u32)puts_; RTGINFO[9] = (u32)hex;
#endif
	RTGINFO[10] = have_hw && HWINFO[1] >= 4 ? HWINFO[43] : 0;
	/* Picasso96 board memory in system RAM (memmap.h MM_P96_WIN; not with 24-bit addressing, whose
	 * user mode cannot reach it): [11] its address, [12] its size; Mac.card then sets [13] to the
	 * bitmap in front and [14] to its bytes, which chip.c rtg_shadow copies into the video RAM */
	RTGINFO[11] = MREC->p96 && !mmu_a24 ? MM_P96_WIN : 0;
	RTGINFO[12] = RTGINFO[11] ? MREC->p96 : 0;
	RTGINFO[13] = 0; RTGINFO[14] = 0;
	M16_OFF = 0;                          /* RTGINFO[16]: MOVE16 on (move16.h; diag.h D_MOVE16) */
	dx_fill();
	RTGINFO[DX_SLOT] = (u32)&dx_tab;      /* diagnostic table (diag.h) */
	RTGINFO[0] = rtg_off ? 0 : RTG_MAGIC;   /* boot settings "P96 off": Mac.card's FindCard finds no card */
	if (rtg_off) puts_("[vecs] P96 Mac.card disabled by the boot settings: Workbench uses the chip set display\n");
	fill_screen(0x024);
	for (i = 0; i < 16; i++) { CIAA(i) = 0; CIAB(i) = 0; }
	install_diag();
	/* DENISEID ($DFF07C): an OCS Denise has no ID register; the read returns the floating bus,
	 * which graphics' get_denise_id() (graphics/c/misc.asm) primes with an INTENA write of $0009 and
	 * then rejects (low nibble 9 = no id). A constant 0 here would read as ECS-hires + AGA Lisa
	 * (graphics/c/cpwrup.c), so present the OCS answer. Agnus: VPOSR id 0 (PAL OCS).
	 * AGA build: Lisa $00F8 (A1200; MemType 3 = 4x bandwidth) and Alice id $23 in VPOSR (vecs_service),
	 * the values WinUAE presents (custom.cpp DENISEID/VPOSR). BPLCON3/BPLCON4 get Lisa's reset
	 * meaning for programs that never write them (sprite colours from 16). */
	CW(0x07C) = chip_aga ? 0x00F8 : chip_ecs ? 0xFFFC : 0x0009;     /* ECS Denise 8373: $FC (WinUAE DENISEID) */
	if (chip_aga) { CW(0x106) = 0x0C00; CW(0x10C) = 0x0011; }
	chip_init();
	mem_info.ram_n = (u32)ck_n;      /* the physical RAM ranges as reported */
	for (i = 0; i < (u32)ck_n; i++) { mem_info.ram_lo[i] = ck[2 * i]; mem_info.ram_sz[i] = ck[2 * i + 1]; }
	if (MREC->chip > 0x00200000u) chip_mask = MREC->chip - 2;
	mmu_enable();                  /* full tables: custom page read-only from here; writes trap into custom_write() */
	puts_("[vecs] MMU on: custom-chip writes trapped (D2), blitter emulated\n");
	add_fast_ram();                /* fast RAM is mapped now */
	ev_alloc();                    /* room for the copper's moves of a frame */
	sig_alloc();                   /* the renderer's row signatures */
	joy_hook();                    /* joystick layer: lowlevel.library ReadJoyPort (adb.c) */
	vbr_set(30, (u32)l6_handler);            /* level-6 autovector (VIA1 in GLUE A/UX mode) */
	if (have_hw) vbr_set(25, (u32)l6_handler);   /* level 1: VIA1 if GLUE stayed in classic mode */
	vbr_guard_low((volatile u32 *)0x00DFA000);   /* page 0 through its writable alias (chip.c) */
	{
		u32 na = super_fn(ks_aline, 1);   /* Kickstart's Line-A sites: the handler and its slot $28 on VBR 0 are in place */
		puts_("[vecs] Kickstart writes made Line-A sites: ");
		if (na == ~0u) puts_("--"); else hex(na, 2);
		puts_("\n");
	}
	VIA1[vIER] = 0x7f;
	VIA1[vIFR] = 0x7f;
	VIA1[vACR] = (u8)((VIA1[vACR] & 0x1f) | 0x40);   /* T1 free-running; T2 one-shot (keeps counting) */
	VIA1[vT2CL] = 0xff;            /* T2: free-running wall clock for via_elapsed() */
	VIA1[vT2CH] = 0xff;
	VIA1[vT1LL] = 200;             /* 783360 Hz / 200 = 3916.8 Hz: LINES_PER_TICK lines per tick */
	VIA1[vT1LH] = 0;
	VIA1[vT1CL] = 200;
	VIA1[vT1CH] = 0;
	VIA1[vIER] = 0xc0;             /* T1 */
	adb_init();                    /* starts the first Talk; its SR interrupt is taken once enabled */
	VIA1[vIER] = 0x84;             /* + shift register (ADB) */
	puts_("[vecs] level-6 vector installed, VIA1 T1 running; diagnostics hooks in\n");
}

/* ---- renderer ---- */
/* Device pixel for a 24-bit colour. Depth 24 (qemu bootinfo) and 32 are 32-bit xRGB; 16 is x1555;
 * 8 uses the RGB332 CLUT (clut_mode 1: set by the loader, or by clut_rgb332() here) else the Mac
 * standard CLUT (6x6x6 cube at 0..214 from white, black at 255); 4/2 use the loader's gray ramp
 * (clut_mode 2, 0 = black) else the Mac default (0 = white); 1 is Mac mono (1 = black). */
static u32 pix24(u32 c)
{
	u32 r = (c >> 16) & 255, g = (c >> 8) & 255, b = c & 255, l;
	switch (fbdepth) {
	case 32: case 24: return c & 0x00FFFFFF;
	case 16: return ((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3);
	case 8:
		if (clut_mode == 1) return (r >> 5) << 5 | (g >> 5) << 2 | (b >> 6);
		{       /* Mac standard 8-bit CLUT: cube 0..214 (no black), ramps 215..254, black 255 */
			u32 i = (5 - (r * 5 + 127) / 255) * 36 + (5 - (g * 5 + 127) / 255) * 6 + (5 - (b * 5 + 127) / 255);
			return i == 215 ? 255 : i;
		}
	}
	l = (r * 3 + g * 6 + b + 85) / 170;                    /* 0..15 */
	if (fbdepth == 4) return clut_mode == 2 ? l : 15 - l;
	if (fbdepth == 2) return clut_mode == 2 ? l >> 2 : 3 - (l >> 2);
	return l < 8;
}
static u32 pix(u16 c)                                      /* 12-bit Amiga colour */
{
	u32 hi = ((u32)(c & 0xF00) << 12) | ((u32)(c & 0x0F0) << 8) | ((u32)(c & 0x00F) << 4);
	return pix24(hi | (hi >> 4));
}

/* CLUT of the built-in video, AGA build in 8-bit mode (clut_own). DAFB: write 0 to $F9800200 to
 * reset the index, then R,G,B bytes per entry to $F9800213 (Linux drivers/video/fbdev/macfb.c
 * dafb_setpalette; qemu hw/display/macfb.c); the index only restarts from 0, so entries 0..last
 * changed are written. Two states, chosen per frame in vecs_render:
 *   direct: the CLUT holds the Amiga palette and a framebuffer byte is the colour index. Exact
 *     24-bit colours for up to 256 colours, no palette lookup per pixel, and a palette change
 *     (LoadRGB, fades, colour cycling) costs 768 register writes instead of a redraw;
 *   frame CLUT (analysis/gap-plan.md G6): a frame whose palette changes below its first display line
 *     (copper gradients and splits, a second screen dragged into view) with at most 256 distinct
 *     colours in its shown indexes: the frame's first palette at its own indexes, each other colour
 *     in an index no line shows (xm_build), a line whose palette differs from the first maps its
 *     pixels through xm->map (only the changed indexes differ from their own) before the copy;
 *   mapped: a fixed RGB332 CLUT and the nearest entry per pixel, for what one CLUT cannot show:
 *     HAM, and frames whose palette changes take more colours than the CLUT has. Lossy (8 levels
 *     red/green, 4 blue), like the OCS build. */
#define DAFB_RESET (*(volatile u32 *)0xF9800200)
#define DAFB_LUT   (*(volatile u8 *)0xF9800213)
static u32 clut_cur[256];
static int clut_valid, clut_direct;
static void clut_load(const u32 *rgb)
{
	u32 i, n = 256;
	if (clut_valid) while (n && clut_cur[n - 1] == rgb[n - 1]) n--;
	if (!n) return;
	DAFB_RESET = 0;
	for (i = 0; i < n; i++) {
		u32 c = rgb[i];
		DAFB_LUT = (u8)(c >> 16); DAFB_LUT = (u8)(c >> 8); DAFB_LUT = (u8)c;
		clut_cur[i] = c;
	}
	clut_valid = 1;
}
static void clut_rgb332(void)
{
	static u32 t[256];
	u32 i;
	if (!t[255]) for (i = 0; i < 256; i++) t[i] = ((i >> 5) * 255 / 7) << 16 | (((i >> 2) & 7) * 255 / 7) << 8 | ((i & 3) * 85);
	clut_load(t);
}

/* The frame CLUT (above): clut its entries, ht a hash from a colour to its entry + 1 (0: none), m0 the index -> entry
 * map at the first display line, map the one of the line being drawn (xm_nd: its indexes that differ from their own;
 * 0: the line's indexes are its pixels), fl the free entries (xm_build), dl the xm_dn indexes the moves changed since
 * map was made (db: as bits), made when a line is drawn (xm_line; xm_fresh: map made this frame); xum the indexes the
 * frame's lines can show (xm_used) */
struct xmt { u32 clut[256]; u16 ht[512]; u8 m0[256], map[256], fl[256], dl[256], db[32]; };
static struct xmt *xm;                  /* in ev_own, which the moves leave to it when they are in fast RAM (ev_alloc); else none */
static u8 xum[32];
static int xm_nd, xm_nd0, xm_ehb, xm_dn, xm_fresh;
static u32 xm_key;                      /* xm_used: the setup of the line before (~0: none) */
static __attribute__((noinline, optimize("Os"))) u16 *xm_at(u32 v)
{
	struct xmt *x = xm;
	u32 h = (v * 2654435761u) >> 23;
	while (x->ht[h] && x->clut[x->ht[h] - 1] != v) h = (h + 1) & 511;
	return &x->ht[h];
}

static void put_px(u32 row, u32 x, u32 v)
{
	switch (fbdepth) {
	case 32: case 24: ((volatile u32 *)row)[x] = v; break;
	case 16: ((volatile u16 *)row)[x] = (u16)v; break;
	case 8: ((volatile u8 *)row)[x] = (u8)v; break;
	case 4: { volatile u8 *p = (volatile u8 *)row + (x >> 1); u32 s = (x & 1) ? 0 : 4; *p = (u8)((*p & ~(15 << s)) | (v << s)); break; }
	case 2: { volatile u8 *p = (volatile u8 *)row + (x >> 2); u32 s = 6 - 2 * (x & 3); *p = (u8)((*p & ~(3 << s)) | (v << s)); break; }
	default: { volatile u8 *p = (volatile u8 *)row + (x >> 3); u32 s = 7 - (x & 7); *p = (u8)((*p & ~(1 << s)) | (v << s)); break; }
	}
}
#define MAXROWS 1024
/* The columns of each row of the Mac screen that hold a display line. A line drawn narrower than the
 * one before in its row (a display window that shrinks, the screen behind a dragged one) gets the
 * background beside it, not what the wider line left there. */
static u16 row_x0[MAXROWS], row_x1[MAXROWS];
static void fill_span(u32 row, u32 xa, u32 xb, u32 v)
{
	u32 x;
	if (fbdepth == 8) { volatile u8 *d = (volatile u8 *)row; for (x = xa; x < xb; x++) d[x] = (u8)v; }
	else if (fbdepth >= 24) { volatile u32 *d = (volatile u32 *)row; for (x = xa; x < xb; x++) d[x] = v; }
	else for (x = xa; x < xb; x++) put_px(row, x, v);
}
static __attribute__((noinline)) void row_span(u32 rr, u32 row, u32 xa, u32 xb, u32 bg)   /* rr < MAXROWS */
{
	u32 a, b;
	a = row_x0[rr]; b = row_x1[rr];
	if (a < xa) fill_span(row, a, xa < b ? xa : b, bg);
	if (b > xb) fill_span(row, xb > a ? xb : a, b, bg);
	row_x0[rr] = (u16)xa; row_x1[rr] = (u16)xb;
}
static u8 ovl_dirty;                    /* the status overlay's rows were filled: drawn whole again (ovl_draw) */
static __attribute__((optimize("Os"))) void fill_rows(u32 y0, u32 y1, u32 v)
{
	u32 y, b = fbdepth >> 3;                          /* bytes a pixel (24 bits: 4), 0 below 8 bits */
	if (!fb || !fbrow) return;
	ovl_dirty = 1;
	if (y1 > fbh) y1 = fbh;
	if (b == 3) b = 4;
	if (b == 1) v = (v & 0xFF) * 0x01010101u;          /* v as a long of whole pixels (fill_span takes its low pixel) */
	if (b == 2) v = (v & 0xFFFF) * 0x10001u;
	for (y = y0; y < y1; y++) if (y < MAXROWS) row_x0[y] = row_x1[y] = 0;
	/* whole rows by MOVE16 lines (move16.h), else pixel by pixel */
	if (y0 < y1 && b && m16_fill(fb + y0 * fbrow, v, fbw * b, y1 - y0, fbrow)) return;
	for (y = y0; y < y1; y++) fill_span(fb + y * fbrow, 0, fbw, v);
}
/* rows of the Mac screen a frame of the renderer wrote (vecs_render): a full redraw puts the
 * background into the rows the frame before wrote and this one does not (a display that drops its
 * bitplanes or shrinks its window shows colour 0 there, not the last picture) */
static u32 rows_shown[MAXROWS / 32], rows_now[MAXROWS / 32];
static void fill_px(u32 v)
{
	u32 i;
	fill_rows(0, fbh, v);
	for (i = 0; i < MAXROWS / 32; i++) rows_shown[i] = 0;
}
static void fill_screen(u16 c12) { fill_px(pix(c12)); }

static int nplanes(u16 c0, u16 fm);
/* Copper interpreter (HRM: MOVE = IR1 bit 0 clear; WAIT = IR1 bit 0 set, IR2 bit 0 clear; SKIP
 * otherwise; COPJMP1 $088 / COPJMP2 $08A restart at COP1LC / COP2LC; the list ends with WAIT
 * $FFFF,$FFFE). The frame is executed once: every MOVE is recorded with the line it takes effect on,
 * then the renderer replays them line by line. A WAIT compares the low 8 bits of the beam's line
 * with its VP (HRM "Copper": the comparison is "greater than or equal"; V8 is not compared): a VP
 * at or below the line the copper is on is passed at once, as Turrican 3's WAIT $FE after its WAIT
 * $FF07 (its status panel below line 255 then starts on time). A WAIT that holds the copper until late
 * in a line (HP $D8 and up, after the last bitplane fetch) leaves it at the next line for the WAIT
 * after it: WAIT $FF,$DF and the like are how lists reach the lines past 255 (graphics
 * coppermover.asm do_wait, the extra WAIT(255, hwait)). A WAIT passed at once leaves the beam where
 * it was. Every instruction moves the beam on by its time (cop_lines): a list without WAITs (copper
 * chunky) reaches the line each of its moves is made on, and an instruction loop ends at line 312. */
#define MAXEV 2048                      /* one 256-colour AGA viewport alone is ~530 moves */
#define EV_BIG 10880                    /* moves in fast RAM (ev_alloc): 64 KB */
struct cev { u16 line, reg, val; };
static struct cev ev_own[MAXEV] __attribute__((aligned(4)));
static struct cev *ev_buf = ev_own;   /* read into a local (ev) by its users: a global pointer is loaded again at every use */
static u32 ev_max = MAXEV, cop_c2;
/* the renderer's line of 24-bit pixels (vecs_render, MAXW + 16 longs) and its line's sprite pixel colours (spc, MAXSP
 * bytes): behind the moves in the fast RAM of ev_alloc, else at the end of ev_own (fewer moves then); none before
 * ev_alloc, when there is no frame buffer to draw into */
#define RGBL_N 2064
#define MAXSP 1024                              /* visible sprite pixels in one line (8 sprites x 64 x 2 hires pixels) */
static u32 *rgbl;
static u8 *spc;

/* The copper's moves of a frame. A list that races the beam without WAITs (copper chunky: Alien
 * Breed 3D's view, 8438 moves a frame) needs more room than the cartridge has: 64 KB of fast RAM
 * (exec AllocMem, LVO -198: d0 size, d1 MEMF_PUBLIC | MEMF_FAST), else the cartridge's own array. */
static u32 exec_alloc(u32 size, u32 req)
{
	register u32 d0 __asm__("d0") = size;
	register u32 d1 __asm__("d1") = req;
	register u32 a6 __asm__("a6") = *(volatile u32 *)4;
	__asm__ volatile("jsr -198(%%a6)" : "+d"(d0), "+d"(d1) : "a"(a6) : "a0", "a1", "memory", "cc");
	return d0;
}
static void ev_alloc(void)
{
	u32 m = exec_alloc(EV_BIG * sizeof(struct cev) + RGBL_N * 4 + MAXSP, 0x0005);
	if (m) { ev_buf = (struct cev *)m; ev_max = EV_BIG; m += EV_BIG * sizeof(struct cev); xm = (struct xmt *)(void *)ev_own; }
	else { ev_max = (sizeof ev_own - RGBL_N * 4 - MAXSP) / sizeof(struct cev); m = (u32)ev_own + sizeof ev_own - RGBL_N * 4 - MAXSP; }
	rgbl = (u32 *)m; spc = (u8 *)(m + RGBL_N * 4);
}

/* Beam time of the copper (WinUAE custom.cpp generate_copper): it reads a word in each cycle of one
 * parity whose slot is free, 113 of the 227 colour clocks of a PAL line, so an instruction takes 4
 * colour clocks on a free bus. Bitplane fetches (create_cycle_diagram_table: per fetch block of
 * fetchstart cycles the order 8,4,6,2,7,3,5,1, 4,2,3,1 or 2,1 of the block's plane slots) take the
 * cycles of the even places, planes above half the slots: per block max(0, planes - slots / 2). Alien
 * Breed 3D's list (7 planes, FMODE 3, DDF $48-$88: 3 blocks, 9 cycles a line) has 104 instructions
 * per two lines, 113 - 9 = 104 copper cycles a line. cop_lines sets, for the lines outside ([0]) and
 * inside ([1]) the display window: the copper cycles of the line, the factors (16.16) from cycles to
 * colour clocks and back, and the cycle from which a move shows only from the next line (DIWSTOP H in
 * lores pixels / 2 colour clocks: the window's right edge). */
struct cop_ln { u32 ns, kh, ks, lim; };
static struct cop_ln cop_l[2];
static int cop_vs, cop_ve;
static void cop_lines(u16 c0, u16 fm, u16 ds, u16 de, u16 ws, u16 we, u16 dm)
{
	static const u8 fu[9] = { 8, 8, 8, 16, 8, 8, 32, 16, 8 }, fs[9] = { 8, 4, 2, 16, 8, 4, 32, 16, 8 }, mp[9] = { 8, 4, 2, 8, 8, 4, 8, 8, 8 };
	int res = (chip_ecs && (c0 & 0x0040)) ? 2 : (c0 & 0x8000) ? 1 : 0, f = chip_aga ? ((fm & 3) == 3 ? 2 : (fm & 3) ? 1 : 0) : 0;
	int k = f * 3 + res, np = nplanes(c0, fm), d = (int)de - (int)ds, steal = 0, i;
	if ((dm & 0x0300) == 0x0300 && d >= 0 && np > mp[k] / 2)
		steal = ((d + fu[k] - 1) / fu[k] + 1) * fu[k] / fs[k] * (np - mp[k] / 2);
	if (steal > 109) steal = 109;
	cop_vs = ws >> 8; cop_ve = (we >> 8) | ((we & 0x8000) ? 0 : 0x100);
	for (i = 0; i < 2; i++) {
		struct cop_ln *l = &cop_l[i];
		l->ns = 113u - (u32)(i ? steal : 0);
		l->kh = (227u << 16) / l->ns; l->ks = (l->ns << 16) / 227u;
		l->lim = ((((u32)we & 0xFF) | 0x100) >> 1) * l->ns / 227u;
	}
}

static u32 copper_run(void)
{
	u32 pc = CRL(0x080) & chip_mask, c1 = pc, c2 = CRL(0x084) & chip_mask, n = 0, steps = 0, sl = 0;
	u16 line = 0, c0 = CR(0x100), fm = CR(0x1FC), ds = CR(0x092), de = CR(0x094), ws = CR(0x08E), we = CR(0x090), dm = dmacon;
	const struct cop_ln *L;
	struct cev *const ev = ev_buf;
	/* sl: copper cycles of the line gone; L: the line's figures (cop_lines) */
#define COP_L() (L = &cop_l[line >= cop_vs && line < cop_ve])
	cop_lines(c0, fm, ds, de, ws, we, dm);
	COP_L();
	/* the same list as before keeps the frame's progress (its earlier moves were applied already) */
	if (ci_lc != CRL(0x080)) ci_next = 0;
	ci_n = 0; ci_lc = CRL(0x080);
	while (steps++ < 20000 && n < ev_max && pc && pc <= chip_mask) {
		u16 a = *(volatile u16 *)pc, b = *(volatile u16 *)(pc + 2);
		pc += 4;
		sl += 2;
		if (sl >= L->ns) { sl -= L->ns; if (++line >= 312) break; COP_L(); }
		if (!(a & 1)) {
			u16 reg = (u16)(a & 0x1FE);
			ev[n].line = (u16)(line + (sl >= L->lim)); ev[n].reg = reg; ev[n].val = b;
			/* colours, pointers and the rest of $0A0 up: recorded only (most of a list) */
			if (reg >= 0x0A0 && reg != 0x100 && reg != 0x1FC) { n++; continue; }
			if (reg == 0x088) { pc = c1; continue; }
			if (reg == 0x08A) { pc = c2; continue; }
			n++;
			if (reg == 0x080) c1 = (c1 & 0xFFFF) | ((u32)b << 16);
			if (reg == 0x082) c1 = (c1 & 0xFFFF0000) | b;
			if (reg == 0x084) c2 = (c2 & 0xFFFF) | ((u32)b << 16);
			if (reg == 0x086) c2 = (c2 & 0xFFFF0000) | b;
			if ((reg == 0x09C || reg == 0x09A || reg == 0x096) && ci_n < MAXCI) { ci_line[ci_n] = line; ci_val[ci_n] = b; ci_reg[ci_n] = reg; ci_n++; }
			if (reg == 0x100) c0 = b;
			else if (reg == 0x1FC) fm = b;
			else if (reg == 0x092) ds = b;
			else if (reg == 0x094) de = b;
			else if (reg == 0x08E) ws = b;
			else if (reg == 0x090) we = b;
			else if (reg == 0x096) dm = (b & 0x8000) ? (u16)(dm | (b & 0x7FFF)) : (u16)(dm & ~b);
			else continue;
			sl = (sl * L->kh) >> 16;             /* the line's cycles again with the new registers */
			cop_lines(c0, fm, ds, de, ws, we, dm);
			COP_L();
			sl = (sl * L->ks) >> 16;
		} else if (!(b & 1)) {
			u16 v = (u16)((a >> 8) & 0xFF), hp = (u16)(a & 0xFE), h = (u16)((sl * L->kh) >> 16);
			if (a == 0xFFFF && b == 0xFFFE) break;
			if (h >= 0xD8) { line++; h = 0; sl = 0; COP_L(); }  /* the beam is on the next line by now */
			if (v > (line & 0xFF)) { line = (u16)((line & 0x100) | v); h = 0; sl = 0; COP_L(); }
			if (v == (line & 0xFF) && h < hp) sl = (hp * L->ks) >> 16;
			if (line >= 312) break;
		}
	}
#undef COP_L
	cop_c2 = c2;
	if (ci_next > ci_n) ci_next = ci_n;
	return n;
}

/* Fast line writer for the common framebuffer depths: idx[] holds Amiga colour indexes for w
 * pixels, each drawn xs pixels wide. With the Amiga palette in the CLUT (clut_direct) the indexes are
 * the pixels: copied a long at a time. */
static void out_line(u32 rowa, int X0, int w, int xs, const u8 *idx, const u32 *pal)
{
	int x;
	rnd_rows++;
	if (fbdepth == 8) {
		volatile u8 *d = (volatile u8 *)rowa + X0;
		if (clut_direct) {
			if (xs == 2) for (x = 0; x < w; x++) { u16 c = idx[x]; *(volatile u16 *)d = (u16)(c | (c << 8)); d += 2; }
			else {
				/* the empty asm keeps each load apart from its store: GCC 16 fuses the plain copy into
				 * "move.l (a0)+,(0,a0,d4.l)", whose destination the 68k addresses with the already
				 * incremented a0 (the picture lands 4 pixels to the right) */
				const u32 *s = (const u32 *)(const void *)idx;
				volatile u32 *dl = (volatile u32 *)d;
				for (x = 0; x + 4 <= w; x += 4) { u32 v = *s++; __asm__("" : "+d"(v)); *dl++ = v; }
				for (; x < w; x++) { u32 v = idx[x]; __asm__("" : "+d"(v)); d[x] = (u8)v; }
			}
		}
		else if (xs == 2) for (x = 0; x < w; x++) { u8 c = (u8)pal[idx[x]]; d[0] = c; d[1] = c; d += 2; }
		else for (x = 0; x < w; x++) d[x] = (u8)pal[idx[x]];
	} else if (fbdepth == 32 || fbdepth == 24) {
		volatile u32 *d = (volatile u32 *)rowa + X0;
		if (xs == 2) for (x = 0; x < w; x++) { u32 c = pal[idx[x]]; d[0] = c; d[1] = c; d += 2; }
		else for (x = 0; x < w; x++) d[x] = pal[idx[x]];
	} else {
		for (x = 0; x < w; x++) { put_px(rowa, (u32)(X0 + x * xs), pal[idx[x]]); if (xs == 2) put_px(rowa, (u32)(X0 + x * xs + 1), pal[idx[x]]); }
	}
}

/* The same for a line of 24-bit pixels (HAM). */
static void out_rgb(u32 rowa, int X0, int w, int xs, const u32 *c)
{
	int x, k;
	rnd_rows++;
	if (fbdepth == 32 || fbdepth == 24) {
		volatile u32 *d = (volatile u32 *)rowa + X0;
		for (x = 0; x < w; x++) for (k = 0; k < xs; k++) *d++ = c[x];
	} else if (fbdepth == 16) {
		volatile u16 *d = (volatile u16 *)rowa + X0;
		for (x = 0; x < w; x++) { u32 v = c[x]; u16 q = (u16)(((v >> 9) & 0x7C00) | ((v >> 6) & 0x03E0) | ((v >> 3) & 0x001F)); for (k = 0; k < xs; k++) *d++ = q; }
	} else if (fbdepth == 8 && clut_mode == 1) {
		volatile u8 *d = (volatile u8 *)rowa + X0;
		for (x = 0; x < w; x++) { u32 v = c[x]; u8 q = (u8)(((v >> 16) & 0xE0) | ((v >> 11) & 0x1C) | ((v >> 6) & 3)); for (k = 0; k < xs; k++) *d++ = q; }
	} else {
		for (x = 0; x < w; x++) for (k = 0; k < xs; k++) put_px(rowa, (u32)(X0 + x * xs + k), pix24(c[x]));
	}
}

/* Lines shown on more than one row (a 256-line display on 480 rows): the line's output pixels are
 * made once in RAM (line_px), then each row is a copy of them (row_put). Depths 8, 16 and 32 bits;
 * cap = room in buf. wd pixels from idx (colour indexes through pal) or rgb (24-bit, HAM), each xs
 * pixels wide. Returns the bytes, 0 when not done here. */
static __attribute__((noinline)) int line_px(u8 *buf, int cap, int wd, int xs, const u8 *idx, const u32 *rgb, const u32 *pal)
{
	int x, n = wd * xs, b = fbdepth == 8 ? 1 : fbdepth == 16 ? 2 : (fbdepth == 32 || fbdepth == 24) ? 4 : 0;
	if (!b || n * b > cap || (rgb && b == 1 && clut_mode != 1)) return 0;
	if (b == 1 && !rgb) {
		if (xs == 2) {
			u16 *d = (u16 *)(void *)buf;
			if (clut_direct) for (x = 0; x < wd; x++) { u32 c = idx[x]; d[x] = (u16)(c | c << 8); }
			else for (x = 0; x < wd; x++) { u32 c = (u8)pal[idx[x]]; d[x] = (u16)(c | c << 8); }
		} else for (x = 0; x < wd; x++) buf[x] = (u8)pal[idx[x]];
		return n;
	}
	if (b == 1) {                                         /* HAM in the RGB332 CLUT */
		for (x = 0; x < wd; x++) {
			u32 v = rgb[x];
			v = ((v >> 16) & 0xE0) | ((v >> 11) & 0x1C) | ((v >> 6) & 3);
			if (xs == 2) { *(u16 *)(void *)buf = (u16)(v | v << 8); buf += 2; } else *buf++ = (u8)v;
		}
		return n;
	}
	for (x = 0; x < wd; x++) {
		u32 v = rgb ? rgb[x] : pal[idx[x]];
		if (b == 2) {
			if (rgb) v = ((v >> 9) & 0x7C00) | ((v >> 6) & 0x03E0) | ((v >> 3) & 0x001F);
			*(u16 *)(void *)buf = (u16)v; buf += 2; if (xs == 2) { *(u16 *)(void *)buf = (u16)v; buf += 2; }
			continue;
		}
		*(u32 *)(void *)buf = v; buf += 4; if (xs == 2) { *(u32 *)(void *)buf = v; buf += 4; }
	}
	return n * b;
}
/* super-hires shown 2:1: every other pixel of a line, n kept */
static __attribute__((noinline)) void dec8(u8 *L, int n) { const u8 *s = L; for (; n > 0; n--) { *L++ = *s; s += 2; } }
static __attribute__((noinline)) void dec32(u32 *L, int n) { const u32 *s = L; for (; n > 0; n--) { *L++ = *s; s += 2; } }
/* n bytes to the framebuffer at dst (row_move, below) */
static void row_move(u32 d, u32 s, u32 n);
static void row_put(u32 dst, const u8 *src, int n) { row_move(dst, (u32)src, (u32)n); }

/* Hold-and-modify (HRM "Hold-And-Modify Mode"; AGA: WinUAE drawing.cpp decode_ham_pixel_aga_fast).
 * HAM6: planes 5,6 are the control bits (00 palette 0-15, 01 blue, 10 red, 11 green), the 4 data
 * bits go to both nibbles of the gun. HAM8: planes 1,2 are the control bits, the 6 data bits (planes
 * 3-8) index colours 0-63 or replace the gun's top 6 bits. The colour is held along the line from
 * its first fetched pixel, starting at the border colour. idx[] is after the BPLAM XOR. */
static void ham_line(const u8 *idx, int n, int ham8, const u32 *p24, u32 *out)
{
	u32 c = p24[0];
	int x;
	if (ham8) for (x = 0; x < n; x++) {
		u32 v = idx[x], d = v >> 2;
		switch (v & 3) {
		case 0: c = p24[d]; break;
		case 1: c = (c & 0xFFFF03) | (d << 2); break;
		case 2: c = (c & 0x03FFFF) | (d << 18); break;
		default: c = (c & 0xFF03FF) | (d << 10);
		}
		out[x] = c;
	} else for (x = 0; x < n; x++) {
		u32 v = idx[x], d = v & 15;
		switch ((v >> 4) & 3) {
		case 0: c = p24[d]; break;
		case 1: c = (c & 0xFFFF00) | (d * 17); break;
		case 2: c = (c & 0x00FFFF) | ((d * 17) << 16); break;
		default: c = (c & 0xFF00FF) | ((d * 17) << 8);
		}
		out[x] = c;
	}
}

#define MAXW 2048                                /* pixels in one fetched line (super-hires overscan is < 1500) */
_Static_assert(RGBL_N == MAXW + 16 && (EV_BIG * 6) % 4 == 0 && (MAXEV * 6) % 4 == 0 && sizeof(struct xmt) <= sizeof ev_own, "rgbl, xm (ev_alloc)");

/* Planar -> chunky, 32 pixels at a time: a long of each plane (planes p0, p0 + step, ... below
 * planes; the others 0), transposed as a bit matrix by 5 rounds of merges. A merge swaps a bit of
 * the long's number with a bit of the bit position: plane bits 0, 1, 2 with position bits 0, 1, 2
 * (the pixel in its byte), then the pixel's bits 1, 0 (now in the long's number) with position
 * bits 4, 3 (its byte). Longs that start as 0 (above the planes taken: up to 2 planes 2-7, up to
 * 4 planes 4-7) stay 0 through the rounds before the one that copies into them. n8 bytes from each base, rounded up to 4 (the line buffers
 * have room for it). */
#define C2P_MRG(a, b, s, m) do { u32 t_ = (((a) >> (s)) ^ (b)) & (m); (b) ^= t_; (a) ^= t_ << (s); } while (0)
#define C2P_SPL(a, b, s, m) do { (b) = ((a) >> (s)) & (m); (a) &= ~((m) << (s)); } while (0)
static u32 c2p_zero[64];                         /* the planes not taken: never written */
static void c2p_line(u32 *out, const u32 *base, int p0, int step, int planes, int n8, u32 x32)
{
	const volatile u32 *q[8];
	int i, p, n = (n8 + 3) >> 2;
	for (p = 0; p < 8; p++) q[p] = c2p_zero;
	for (p = p0; p < planes; p += step) q[p] = (const volatile u32 *)base[p];
	for (i = 0; i < n; i++) {
		u32 a0 = q[0][i], a1 = q[1][i], a2, a3, a4, a5, a6, a7;
		C2P_MRG(a0, a1, 1, 0x55555555u);
		if (planes <= 2) { C2P_SPL(a0, a2, 2, 0x33333333u); C2P_SPL(a1, a3, 2, 0x33333333u); }
		else {
			a2 = q[2][i]; a3 = q[3][i];
			C2P_MRG(a2, a3, 1, 0x55555555u);
			C2P_MRG(a0, a2, 2, 0x33333333u); C2P_MRG(a1, a3, 2, 0x33333333u);
		}
		if (planes <= 4) {
			C2P_SPL(a0, a4, 4, 0x0F0F0F0Fu); C2P_SPL(a1, a5, 4, 0x0F0F0F0Fu); C2P_SPL(a2, a6, 4, 0x0F0F0F0Fu); C2P_SPL(a3, a7, 4, 0x0F0F0F0Fu);
		} else {
			a4 = q[4][i]; a5 = q[5][i]; a6 = q[6][i]; a7 = q[7][i];
			C2P_MRG(a4, a5, 1, 0x55555555u); C2P_MRG(a6, a7, 1, 0x55555555u);
			C2P_MRG(a4, a6, 2, 0x33333333u); C2P_MRG(a5, a7, 2, 0x33333333u);
			C2P_MRG(a0, a4, 4, 0x0F0F0F0Fu); C2P_MRG(a1, a5, 4, 0x0F0F0F0Fu); C2P_MRG(a2, a6, 4, 0x0F0F0F0Fu); C2P_MRG(a3, a7, 4, 0x0F0F0F0Fu);
		}
		C2P_MRG(a0, a2, 16, 0x0000FFFFu); C2P_MRG(a1, a3, 16, 0x0000FFFFu); C2P_MRG(a4, a6, 16, 0x0000FFFFu); C2P_MRG(a5, a7, 16, 0x0000FFFFu);
		C2P_MRG(a0, a1, 8, 0x00FF00FFu); C2P_MRG(a2, a3, 8, 0x00FF00FFu); C2P_MRG(a4, a5, 8, 0x00FF00FFu); C2P_MRG(a6, a7, 8, 0x00FF00FFu);
		out[0] = a7 ^ x32; out[1] = a3 ^ x32; out[2] = a6 ^ x32; out[3] = a2 ^ x32;
		out[4] = a5 ^ x32; out[5] = a1 ^ x32; out[6] = a4 ^ x32; out[7] = a0 ^ x32;
		out += 8;
	}
}

/* Dual playfield (HRM "Dual-Playfield Mode"; AGA: BPLCON3 PF2OF; WinUAE drawing.cpp gen_pfield_tables,
 * decode_denise_specials): playfield 1 = planes 1, 3, 5, 7 (colours 0-7, AGA 0-15), playfield 2 =
 * planes 2, 4, 6, 8 (colours 8-15; AGA: + PF2OF, BPLCON3 bits 12-10: 0, 2, 4, 8, 16, 32, 64, 128),
 * playfield 1 in front unless PF2PRI (BPLCON2 bit 6), a zero pixel transparent. OCS/ECS: where the
 * playfield in front has priority code PFxP 5-7, its non-zero pixels show colour 0. Fetched pixel ->
 * colour register, for the line's BPLCON2 and BPLCON3. */
static const u8 *dpf_map(u16 c2, u16 c3)
{
	static u8 t[256];
	static u32 key = 0xFFFFFFFF;
	static const u8 ofs[8] = { 0, 2, 4, 8, 16, 32, 64, 128 };
	u32 k = (u32)(c2 & 0x7F) | ((u32)(c3 & 0x1C00) << 8) | ((u32)chip_set << 24), i;
	if (k == key) return t;
	key = k;
	for (i = 0; i < 256; i++) {
		u32 a = (i & 1) | ((i >> 1) & 2) | ((i >> 2) & 4) | ((i >> 3) & 8);
		u32 b = ((i >> 1) & 1) | ((i >> 2) & 2) | ((i >> 3) & 4) | ((i >> 4) & 8), v, code;
		int f2 = (c2 & 0x40) ? b != 0 : (a == 0 && b != 0);
		if (f2) { v = b + (chip_aga ? ofs[(c3 >> 10) & 7] : 8u); code = (c2 >> 3) & 7; }
		else { v = a; code = c2 & 7; }
		if (!chip_aga && (f2 ? b : a) && code >= 5) v = 0;
		t[i] = (u8)v;
	}
	return t;
}

/* Render policy (dirty lines): a full redraw when the display setup changes (copper moves or the
 * display/colour registers); otherwise only lines whose bitplane data a blit wrote (dr_lo/dr_hi
 * from chip.c), the rows under the pointer's old and new position, and the lines whose bitplane
 * bytes the CPU changed (analysis/gap-plan.md G3b): the 68040 sets M in a page descriptor at the
 * first write through the page (M68040 UM 3.2.2.3), so each frame the M bits of the chip RAM pages
 * under the displayed plane rows are read and cleared (chip.c chip_mod_pages, every page once a
 * frame, and its mirrors below 2 MB), and a line with a plane row in a written page is drawn when
 * that row's signature (struct rsig, 32 bits per line and plane) changed: a page of a 40-byte plane
 * holds 102 lines, one CPU-drawn byte redraws one. A line drawn for another reason, or in a full
 * frame, takes no signature: its signatures are marked unknown (rsig ok) when its page was
 * written, and the next write into it draws the line once. A new line layout (sig, the field:
 * map_key) makes every signature unknown. Without M bits (the start's self-check failed: chip.c
 * mbit_self not 1), without exec memory for struct rsig, or with the diagnostic cell D_RND_BAND
 * set (A/B on the Quadra): a rolling band of every 64th line instead (CPU writes to bitplanes
 * show within 64 frames), not a whole-screen redraw once a second, which stalled everything for
 * one long frame. */
static u32 last_sig, roll;
u32 rnd_band;                                   /* diag.h D_RND_BAND: bit 0 the rolling band, also with M bits; bit 1 no reuse for scrolling */
u32 rnd_mpages, rnd_mlines;                     /* diag.h D_RND_MPAGES, D_RND_MLINES: written pages found, lines they drew */
u32 rnd_scroll, rnd_scrrows;                    /* diag.h D_RND_SCROLL, D_RND_SCRROWS: frames reused for scrolling, rows moved */
#define PG_BITS 2048                            /* chip RAM pages (8 MB) */
#define PL_MAX 256                              /* pages a line layout shows, listed (struct rsig pl) */
/* a displayed line of a frame whose display changed, for the next frame's reuse (scr_move, "Scrolling") */
struct lrec {
	u32 o, k;                                   /* first shown pixel: plane 0's bit address (8 x byte + skip); the mapping's key */
	s32 a;                                      /* bits plane 0's rows move on per line */
	u16 ox, wm;                                 /* first Mac column, Mac columns */
	u8 f, pad[3];                               /* LF_* */
};
#define LF_X2    1                              /* lores pixels doubled (xs 2) */
#define LF_DEC   2                              /* super-hires shown 2:1 */
#define LF_ONE   4                              /* one fetch for all planes (skip = skip2), no HAM, no ECS super-hires: may shift */
#define LF_SHOWN 0x80
#define SA_MOVE  1                              /* struct rsig act: the rows moved from line src, */
#define SA_DRAW  2                              /* drawn, */
#define SA_STRIP 3                              /* moved sideways by sh shown pixels, the exposed strip drawn; */
#define SA_WR    0x10                           /* rows written in the first round */
/* in exec memory (sig_alloc; the cartridge has no room for it): none, the rolling band and no reuse */
struct rsig {
	u32 sig[312][8];                            /* row signature per line and plane (9984 bytes) */
	u32 chk[PG_BITS / 32], mod[PG_BITS / 32];   /* this frame: pages looked at, found written */
	u16 pl[PL_MAX];                             /* the pages the line layout map_key shows (chip RAM page numbers) */
	u32 pl_n, pl_ok, rec;                       /* listed; the list is whole for map_key; listing this frame */
	u8 ok[312];                                 /* the line's signatures are those of its bytes */
	struct lrec lr[2][312];                     /* lr[lr_cur]: this frame's lines (recorded when its display changed), the other the last recorded */
	u32 osp[312];                               /* the sprite signatures before the moves (spr_lsig) */
	s16 sh[312];                                /* a line moved sideways: its shift in shown pixels */
	u8 act[312];                                /* per line: SA_* (0: nothing to do) */
	s16 usrc[624], ush[624];                    /* per field row (scr_move): the field row it takes its rows from, their shift */
	u8 uact[624];                               /* per field row: SA_* | SA_WR */
	u32 tsig[312][8];                           /* the signatures before the moves */
	u8 tok[312];
	u32 pfk[312];                              /* CLXDAT bit 0: the key of the line's pixels when last looked at, bit 1 their match (0: unknown) */
};
static struct rsig *rsg;
static u32 map_key;
static u32 exec_alloc(u32 size, u32 req);
static COLD void sig_alloc(void)
{
	rsg = (struct rsig *)exec_alloc(sizeof(struct rsig), 0x0001);      /* MEMF_PUBLIC: fast RAM first */
	if (!rsg) puts_("[vecs] no memory for the row signatures: rolling band\n");
	else { u32 i; for (i = 0; i < 312; i++) rsg->pfk[i] = 0; }
}
/* chip RAM page k (a page number below the chip RAM size) written since the renderer looked at it last: its M bit
 * and those of its mirrors (chip RAM below 2 MB, memmap.h: separate descriptors) read and cleared; noted in chk and
 * mod, listed while g->rec */
static __attribute__((optimize("Os"))) void pg_look(struct rsig *g, u32 k, u32 cs)
{
	u32 b = 1u << (k & 31), top = cs < 0x00200000u ? 0x00200000u : cs, al;
	g->chk[k >> 5] |= b;
	for (al = k << 12; al < top; al += cs)
		if (chip_mod_pages(al, al + 1, 0)) g->mod[k >> 5] |= b;
	if (g->mod[k >> 5] & b) rnd_mpages++;
	if (g->rec) { if (g->pl_n < PL_MAX) g->pl[g->pl_n] = (u16)k; g->pl_n++; }
}
/* 1: a page of the chip RAM bytes [a, a + n) was written since the renderer looked at it last (n > 0); each page
 * looked at once a frame */
static __attribute__((optimize("Os"))) int pg_written(struct rsig *g, u32 a, u32 n, u32 cs)
{
	u32 pg = a >> 12, pe = (a + n - 1) >> 12, np = cs >> 12, top = cs < 0x00200000u ? 0x00200000u : cs, k, b;
	int w = 0;
	for (; pg <= pe; pg++) {
		k = pg & (np - 1);                      /* chip RAM sizes are powers of two (memmap.h mm_chip_bytes) */
		if (pg >= (top >> 12) || k >= PG_BITS) continue;
		b = 1u << (k & 31);
		if (!(g->chk[k >> 5] & b)) pg_look(g, k, cs);
		if (g->mod[k >> 5] & b) w = 1;
	}
	return w;
}
/* the planes of a line (bit p) whose row, or either field row when interlaced (ys 2; shf: the other row above), lies
 * in a written page. A plane's rows move on by adv1 (odd planes adv2) bytes a line, so the answer holds until a row
 * reaches another page: lm_next, the first line at which one can (a line outside the window does not move the rows
 * on, which only makes it early); a copper move sets lm_next 0 (vecs_render). */
static int lm_next;
/* lines until byte b, moving on by adv bytes a line, is in another page */
static __attribute__((optimize("Os"))) u32 pg_steps(u32 b, s32 adv)
{
	return adv > 0 ? ((((b >> 12) + 1) << 12) - b + (u32)adv - 1) / (u32)adv : ((b & 0xFFFu) + (u32)-adv) / (u32)-adv;
}
static __attribute__((noinline, optimize("Os"))) u32 line_mod(struct rsig *g, const u32 *pt, int planes, int words, s32 m1, s32 m2,
                                                             s32 adv1, s32 adv2, int ys, int shf, u32 cs, int y)
{
	u32 mp = 0, nb = (u32)words * 2, p, f, a, k, nx = 0x7FFFFFFFu;
	for (p = 0; p < (u32)planes; p++) {
		s32 adv = (p & 1) ? adv2 : adv1;
		a = pt[p] & chip_mask;
		for (f = 0; f < (u32)ys; f++) {
			if (f) { u32 bpr = (u32)(words * 2 + ((p & 1) ? m2 : m1)) / 2; a = shf ? a - bpr : a + bpr; }
			if (pg_written(g, a, nb, cs)) mp |= 1u << p;
			if (!adv) continue;
			k = pg_steps(a, adv); if (k < nx) nx = k;
			k = pg_steps(a + nb - 1, adv); if (k < nx) nx = k;
		}
	}
	lm_next = nx > 0x7FFFu ? 0x7FFF : y + (int)nx;
	return mp;
}
static u32 row_sig(u32 a, u32 n, u32 h);
/* line y of a frame that looks at its pages (vecs_render): 1 to draw it. A line drawn anyway (draw) with a plane row
 * in a written page takes no signature: unknown from here; one not drawn compares the signatures of those rows (of
 * every plane when they were unknown: drawn) */
static __attribute__((noinline, optimize("Os"))) int line_m(struct rsig *g, int y, int draw, const u32 *pt, int planes, int words,
                                                           s32 m1, s32 m2, s32 adv1, s32 adv2, int ys, int shf, u32 cs)
{
	static u32 lmp;                             /* the planes of the line before (line_mod) */
	u32 mp, nb = (u32)words * 2, a, p, h;
	if (y >= lm_next) lmp = line_mod(g, pt, planes, words, m1, m2, adv1, adv2, ys, shf, cs, y);
	mp = lmp;
	if (!mp) return draw;
	if (draw) { g->ok[y] = 0; return 1; }
	if (!g->ok[y]) { mp = (1u << planes) - 1; g->ok[y] = 1; draw = 1; }
	for (p = 0; p < (u32)planes; p++) if (mp & (1u << p)) {
		a = pt[p] & chip_mask;
		h = row_sig(a, nb, 2166136261u);
		if (ys == 2) { u32 bpr = (u32)(words * 2 + ((p & 1) ? m2 : m1)) / 2; h = row_sig(shf ? a - bpr : a + bpr, nb, h); }
		if (h != g->sig[y][p]) { g->sig[y][p] = h; draw = 1; }
	}
	if (draw) rnd_mlines++;
	return draw;
}
/* at the first displayed line: a new line layout (mk, map_key) makes every signature unknown and its page list
 * unknown; a frame that is not a full redraw then lists the pages anew, looking at them line by line (1). The same
 * layout with its page list whole looks at the listed pages at once: 1 when one was written (the lines then look at
 * the bitmap only), 0 when none was (no line needs a look). A full redraw draws every line anyway: no line looks at
 * its pages (0), the listed ones (of the old layout when it is new) are looked at, their M bits cleared, and a
 * written one makes every signature unknown; with no list the M bits stay for the next frame that is not a full
 * redraw (a program that shows a new buffer each frame pays nothing for the M bits). */
static __attribute__((optimize("Os"))) u32 pg_list(struct rsig *g, u32 cs)
{
	u32 i, k, any = 0;
	for (i = 0; i < g->pl_n; i++) {
		k = g->pl[i];
		if (!(g->chk[k >> 5] & (1u << (k & 31)))) pg_look(g, k, cs);
		any |= g->mod[k >> 5] & (1u << (k & 31));
	}
	return any;
}
static __attribute__((optimize("Os"))) int pg_frame(struct rsig *g, u32 mk, u32 cs, int full)
{
	u32 i;
	g->rec = 0;
	if (mk != map_key) {
		/* a full redraw shows the pages of the old layout's list as they are now (a moved screen shows mostly the
		 * same pages): their M bits cleared, so that the list made at the next frame finds only later writes */
		if (full && g->pl_ok) (void)pg_list(g, cs);
		map_key = mk; for (i = 0; i < 312; i++) g->ok[i] = 0; g->pl_ok = 0;
	}
	if (!g->pl_ok) { if (full) return 0; g->pl_n = 0; g->rec = 1; return 1; }
	if (!pg_list(g, cs)) return 0;
	if (full) { for (i = 0; i < 312; i++) g->ok[i] = 0; return 0; }
	return 1;
}
/* signature of n bytes at a (even; n even): rotate and xor, so that one changed long always changes it */
static __attribute__((noinline)) u32 row_sig(u32 a, u32 n, u32 h)
{
	const volatile u32 *q = (const volatile u32 *)a;
	for (n >>= 1; n >= 2; n -= 2) h = ((h << 5) | (h >> 27)) ^ *q++;
	if (n) h = ((h << 5) | (h >> 27)) ^ *(const volatile u16 *)q;
	return h;
}
/* VIA clocks since t0 (T2) at tick count k0: T2 wraps after 65536 clocks, the wraps from the ticks of 200
 * clocks that went by (as the tick's rnd_clk) */
static u32 clk_since(u16 t0, u32 k0)
{
	u32 d16 = (u16)(t0 - t2_now());
	return d16 + (((ticks_c - k0) * 200 - d16 + 32768) & 0xFFFF0000u);
}
static u32 spr_lsig[320];                       /* sprite content signature per line (sprite.c spr_sig) */

static u32 sig_add(u32 h, u32 v) { return (h ^ v) * 16777619u; }


/* Interlace (BPLCON0 LACE): each field shows every other row of the bitmap; graphics loads the long-
 * or short-field copper list (View->LOFCprList / SHFCprList, graphics/view.h) by VPOSR LOF. Both
 * fields are drawn every frame here (no flicker): the row between two field rows lies one bitmap
 * row away, BytesPerRow = (fetched bytes + field modulo) / 2, below for the long field (even rows)
 * and above for the short field. GfxBase->ActiView is at offset 34 (graphics/gfxbase.h); exec's
 * LibList at SysBase+378. */
static u32 gfx_base;
static u32 find_gfx(void)
{
	u32 sys = *(volatile u32 *)4, n;
	static const char nm[] = "graphics.library";
	if (!sys) return 0;
	for (n = *(volatile u32 *)(sys + 378); n && *(volatile u32 *)n; n = *(volatile u32 *)n) {
		const char *s = *(const char *volatile *)(n + 10);
		int i;
		if (!s) continue;
		for (i = 0; nm[i] && s[i] == nm[i]; i++) ;
		if (!nm[i] && !s[i]) return n;
	}
	return 0;
}
static int short_field(u32 cop1, u32 cop2)
{
	u32 v, l;
	if (!gfx_base && frames_c > 50) gfx_base = find_gfx();
	if (!gfx_base) return 0;
	v = *(volatile u32 *)(gfx_base + 34);
	if (!v || !ram_addr(v)) return 0;
	l = *(volatile u32 *)(v + 8);                       /* SHFCprList */
	if (!l || !ram_addr(l)) return 0;
	l = *(volatile u32 *)(l + 4);                       /* ->start */
	return l && ((cop2 & chip_mask) == (l & chip_mask) || (cop1 & chip_mask) == (l & chip_mask));
}

static const u8 bwsh[4] = { 0, 1, 1, 2 };        /* FMODE bits 1-0: bitplane fetches of 16 << n bits */
/* Planes shown: BPLCON0 BPU; AGA: BPU3 (bit 4) alone = 8 planes. With more planes than the resolution
 * has bitplane DMA slots Agnus fetches none and Denise shows none: 4 slots in hires and 2 in
 * super-hires with 16-bit fetches (FMODE c1 bits 1-0 = 0), 4 in super-hires with 32-bit fetches (HRM
 * Appendix C "SuperHires Mode": 2 bitplanes at most; WinUAE custom.cpp create_cycle_diagram_table,
 * drawing.cpp update_fmode). */
static int nplanes(u16 c0, u16 fm)
{
	int n = (c0 >> 12) & 7, res = (chip_ecs && (c0 & 0x0040)) ? 2 : (c0 & 0x8000) ? 1 : 0, bw = chip_aga ? bwsh[fm & 3] : 0;
	if (chip_aga && (c0 & 0x0010)) n = n ? 0 : 8;
	if (res > bw && n > (8 >> (res - bw))) n = 0;
	return n;
}
/* Extra Half-Brite (HRM: 6 planes, not HAM BPLCON0 bit 11, not dual playfield bit 10; ECS KILLEHB =
 * BPLCON2 bit 9): colour 32+n = colour n with each gun halved. */
static int is_ehb(u16 c0, u16 c2, int planes) { return planes == 6 && !(c0 & 0x0C00) && !(c2 & 0x0200); }
static int is_ham(u16 c0, int planes) { return (c0 & 0x0C00) == 0x0800 && (planes == 5 || planes == 6 || planes == 8); }
static u32 half24(u32 c)
{
	if (chip_aga) return (c >> 1) & 0x7F7F7F;
	c = (c >> 5) & 0x070707;                        /* OCS: the 4-bit gun halved */
	return c | (c << 4);
}

/* ECS Denise super-hires (ECS chip set only; Lisa shows super-hires colours as they are). Two bits
 * a gun, and one colour register read for two pixels (HRM Appendix C "SuperHires Mode and Denise Color
 * Registers"): of the 4 pixels p0-p3 in a lores pixel, p0 and p2 read register (p2 << 2) | p0, p1 and
 * p3 register (p3 << 2) | p1; p0 and p1 show the upper 2 bits of each gun of their register, p2 and
 * p3 the lower 2 bits, each widened to 4 bits (WinUAE drawing.cpp get_shres_pix: (rgb & 0xccc) | >> 2,
 * (rgb & 0x333) << 2; linetoscr_ecs_shres.cpp lts_ecs_shres_dshres). graphics.library loads the
 * registers in that encoding on ECS (newcolorstuff.asm scramble_table: register (b << 2) | a = upper
 * bits of pen a, lower bits of pen b), so each pen shows its own colour at 2 bits a gun. Sprites the
 * same with registers 16-31 (sprite.c spr_ecs_shres); the border in the lower bits of COLOR00
 * (vecs_render's frame scan). Such lines use the colour indexes 64-127, whose colours ecs_shres_pal
 * puts into the palette: 64 + n upper and 80 + n lower bits of register n, 96 + n and 112 + n the
 * same of register 16 + n. */
static u32 ecs_shres24(u32 c, int lo)
{
	u32 r = 0, s, n;
	for (s = 0; s < 24; s += 8) {
		n = (c >> (s + 4)) & 15;                 /* the register's 4-bit gun */
		n = lo ? (n & 3) << 2 : n & 12;
		n |= n >> 2;
		r |= (n * 17) << s;
	}
	return r;
}
static void ecs_shres_pal(u32 *d, const u32 *s)  /* d[64..127] from the colour registers s[0..31] */
{
	u32 i;
	for (i = 0; i < 16; i++) {
		d[64 + i] = ecs_shres24(s[i], 0); d[80 + i] = ecs_shres24(s[i], 1);
		d[96 + i] = ecs_shres24(s[16 + i], 0); d[112 + i] = ecs_shres24(s[16 + i], 1);
	}
}
/* A line of playfield pixels (0-3; w a multiple of 4, L long aligned) to those colour indexes, a lores
 * pixel (4 bytes) at a time through a table of its 256 pixel combinations. half: the line is shown
 * 2:1 and only the pixels p0 and p2 are made, w / 2 of them. */
static __attribute__((noinline)) void ecs_shres_line(u8 *L, int w, int half)
{
	static u32 t4[256];
	static u16 t2[256];
	const u32 *s = (const u32 *)(const void *)L;
	u32 i, v;
	if (!t2[0]) for (i = 0; i < 256; i++) {
		u32 a = 64 + (((i >> 4) & 3) << 2 | (i & 3)), b = 64 + ((i >> 6) << 2 | ((i >> 2) & 3));
		t4[i] = a << 24 | b << 16 | (a + 16) << 8 | (b + 16);
		t2[i] = (u16)(a << 8 | (a + 16));
	}
	if (half) {
		u16 *d = (u16 *)(void *)L;
		for (; w > 0; w -= 4) { v = *s++; *d++ = t2[(v >> 24 & 0x03) | (v >> 14 & 0x0C) | (v >> 4 & 0x30) | (v << 6 & 0xC0)]; }
	} else {
		u32 *d = (u32 *)(void *)L;
		for (; w > 0; w -= 4) { v = *s; *d++ = t4[(v >> 24 & 0x03) | (v >> 14 & 0x0C) | (v >> 4 & 0x30) | (v << 6 & 0xC0)]; s++; }
	}
}

/* AGA additions (active in the AGA build only; WinUAE custom.cpp/drawing.cpp, AGA guide):
 *   planes     BPLCON0 BPU3; BPL7PT/BPL8PT ($F8-$FE).
 *   palette    256 x 24 bit through BPLCON3 bank/LOCT (aga_setcol), replayed per line like OCS colours.
 *   BPLCON4    BPLAM (bits 15-8) is XORed into the pixel's colour index; ESPRM (bits 7-4) x 16 is the
 *              colour base of sprite 0.
 *   FMODE      bits 1-0: 16/32/32/64-bit bitplane fetches. A fetch unit is max(8, (16 << bw) / pixels
 *              per colour clock) colour clocks and holds unit x pixels-per-clock / 16 words per plane;
 *              a line has ceil((DDFSTOP - DDFSTRT) / unit) + 1 units (lores FMODE 3, $38-$D0: 6 x 64
 *              pixels, hence the modulo of -8 such screens use). The first pixel appears
 *              16/8/4 lores pixels (+1) after DDFSTRT for a fetch period of >= 8 / 4 / 2 colour clocks
 *              (graphics CalcScroll's model). Bits 3-2: sprite width 16/32/32/64.
 *   BPLCON1    8-bit scroll in 35 ns units (bits 9-8, 3-0, 11-10), limited to the fetch width.
 *   BPLCON0    SHRES (bit 6): 4 pixels per lores pixel; shown 2:1 when wider than the Mac screen.
 *   DIWHIGH    ($1E4, when written after DIWSTRT/DIWSTOP): V8-V10 and H8 of the window edges.
 *   HAM8       see ham_line. Sprites (sprite.c): SPRES (BPLCON3 bits 7-6), SPRxCTL bits 4-3 (70/35 ns),
 *              ESPRM/OSPRM colour banks.
 *   PF2OF      dual playfield colour offset (dpf_map).
 * Not done: BSCAN2/SSCAN2, border blank, programmable beam. */
/* renderer decisions of the last frame (file scope for the diagnostic table, diag.h) */
static u32 lastcop, lastc2, lastcon, lastn;
static int last_direct = -1, s_firstp, s_lastp, s_ham, s_multi, s_xm, pal_ehb;
static u32 fpal[256], refpal[256];          /* vecs_render: the palette along the frame; at its first display line */
static u32 xm_k0;                           /* the frame scan: the first move after the first display line, */
static u16 xm_c2, xm_c3;                    /* BPLCON2 and BPLCON3 there (xm_build) */
static u16 s_sfm;

#define ROW_MARK(r) do { if ((u32)(r) < MAXROWS) rows_now[(u32)(r) >> 5] |= 1u << ((r) & 31); } while (0)

/* Scrolling (frame reuse; the row "Frame reuse for scrolling"): a frame whose display differs from the last drawn one
 * only in the plane pointers and BPLCON1 (vecs_render: ssig, the signature without their values) keeps the rows it
 * can instead of a full redraw. Each frame whose display changed records its displayed lines (struct lrec): plane
 * 0's bit address of the first shown pixel, a key of the line's mapping (mode, BPLCON2-4, FMODE, fetch, modulos,
 * window, output columns, the other planes' bit offsets from plane 0) and its row advance. A field row of the new
 * frame (a line, or each half of an interlaced one) takes the rows of the field row before with the same key whose
 * address lies a whole number of field rows away from its own (rounded: up to half a row off): the same address moves the rows in the frame buffer (vertical scroll), another
 * shifts them sideways by the difference in shown pixels (horizontal scroll; only with one fetch for all planes, no
 * HAM, no ECS super-hires, no sprite on the line before, 8 bits a pixel or more, and an even difference when shown
 * 2:1), and only the exposed strip is drawn from the bitplanes. A line with no such line before, or whose source
 * rows are gone, is drawn; a line in a written page, under a blit or with changed sprites as in any frame. The rows
 * are moved before any line is drawn (vecs_render's first pass works out the lines, its second draws): first the
 * lines that take a line below or their own, top down, then those that take one above, bottom up, where one whose
 * source was written in the first round is drawn instead. The moved lines take the sprite signatures of the lines
 * they show. A frame buffer base move (Mac.card's SetPanning) was not taken: the rows of a line differ in number
 * (256 lines on 480 rows), so a scroll by one line is no whole number of rows. Needs the M bits (with the rolling
 * band a CPU write into a moved line would not show) and the records of the frame before; a new row mapping
 * (vfirst, hfirst, interlace, centring), no line kept, or bit 1 of D_RND_BAND (the A/B) makes it a full redraw. */
/* n bytes from s to d in the frame buffer, which may overlap (a row shifted in place): into the frame buffer by MOVE16
 * lines when d and s lie a multiple of 16 bytes apart and the copy may go upward (move16.h m16_copy); else MOVEM.L of
 * 32 bytes at a time (one instruction for eight longs; on the 68040 misaligned operands are allowed), from the start
 * when d lies below s or apart, else from the end */
static __attribute__((noinline)) void row_move(u32 d, u32 s, u32 n)
{
	register u32 a0 __asm__("a0"), a1 __asm__("a1"), d0 __asm__("d0");
	if (d == s || !n) return;
	if (fb && d >= fb && m16_copy(d, s, n)) return;
	if (d < s || d >= s + n) {
		a0 = s; a1 = d; d0 = n >> 5;
		if (d0) __asm__ volatile("1:\tmovem.l (%%a0)+,%%d1-%%d6/%%a2-%%a3\n\tmovem.l %%d1-%%d6/%%a2-%%a3,(%%a1)\n\tlea 32(%%a1),%%a1\n\tsubq.l #1,%%d0\n\tbne.s 1b"
		                         : "+a"(a0), "+a"(a1), "+d"(d0) : : "d1", "d2", "d3", "d4", "d5", "d6", "a2", "a3", "memory", "cc");
		for (n &= 31; n >= 4; n -= 4) { *(volatile u32 *)a1 = *(const volatile u32 *)a0; a0 += 4; a1 += 4; }
		for (; n; n--) *(volatile u8 *)a1++ = *(const volatile u8 *)a0++;
	} else {
		a0 = s + n; a1 = d + n;
		for (; n & 3; n--) *(volatile u8 *)--a1 = *(const volatile u8 *)--a0;
		for (; n & 31; n -= 4) { a0 -= 4; a1 -= 4; *(volatile u32 *)a1 = *(const volatile u32 *)a0; }
		d0 = n >> 5;
		if (d0) __asm__ volatile("1:\tlea -32(%%a0),%%a0\n\tmovem.l (%%a0),%%d1-%%d6/%%a2-%%a3\n\tmovem.l %%d1-%%d6/%%a2-%%a3,-(%%a1)\n\tsubq.l #1,%%d0\n\tbne.s 1b"
		                         : "+a"(a0), "+a"(a1), "+d"(d0) : : "d1", "d2", "d3", "d4", "d5", "d6", "a2", "a3", "memory", "cc");
	}
}
/* the Mac rows the picture may write: fbh, or the rows above the status overlay (ovl_draw) */
static u32 rlim;
/* the Mac rows [*a, *b) of field half h of line y under the mapping m (vecs_render: vfirst, hfirst, hl, oy, fields),
 * below rlim */
static __attribute__((optimize("Os"))) void line_rows(const int *m, int y, int h, int *a, int *b)
{
	int d = y - m[0], r0, r1, s;
	if (m[3] >= 0) { r0 = m[3] + 2 * d; r1 = r0 + 2; }
	else { r0 = d * (int)fbh / m[1]; r1 = (d + 1) * (int)fbh / m[1]; }
	if (r1 > (int)rlim) r1 = (int)rlim;
	if (r0 < 0 || r1 <= r0) { *a = *b = 0; return; }
	if (m[4] == 2) {
		if (m[3] >= 0) { r0 += h; r1 = r0 + 1; }
		else { s = 2 * d + h; r0 = s * (int)fbh / (2 * m[2]); r1 = (s + 1) * (int)fbh / (2 * m[2]); }
		if (r1 > (int)rlim) r1 = (int)rlim;
	}
	*a = r0; *b = r1 > r0 ? r1 : r0;
}
/* vecs_render's sig without the values of the plane pointers and BPLCON1 (Scrolling): made only when sig changed */
static __attribute__((noinline, optimize("Os"))) u32 scr_sig(const struct cev *ev, u32 nev, const u16 *r)
{
	u32 h = sig_add(2166136261u, nev), i, reg, v, k;
	for (i = 0; i < nev; i++) {
		reg = ev[i].reg; v = ev[i].val; k = ((u32)ev[i].line << 16) ^ (reg << 20);
		if (reg >= 0x180 && reg < 0x1C0) continue;
		if (reg == 0x106) v &= 0x1DFF;
		h = sig_add(h, (reg >= 0xE0 && reg < 0x100) || reg == 0x102 ? k : k ^ v);
	}
	for (i = 0x8E >> 1; i <= (0x94 >> 1); i++) h = sig_add(h, r[i]);
	for (i = 0x100 >> 1; i <= (0x10C >> 1); i++) if (i != (0x102 >> 1)) h = sig_add(h, r[i]);
	return sig_add(sig_add(h, r[0x1E4 >> 1]), r[0x1FC >> 1]);
}
/* the plan and the moves of a reused frame (Scrolling, above), per field row: unit u is half u % nh of line u / nh
 * (nh 2 with interlace, whose field rows lie half a line's advance apart and are moved apart: a scroll by one bitmap
 * row moves each one into the other field). lr[nw] holds this frame's lines, lr[nw ^ 1] the last drawn frame's; m the
 * row mapping, bg the background pixel. Then each line's act (SA_MOVE, SA_STRIP or SA_DRAW for the second pass, which
 * draws a line whole or its strip): drawn when a half is, its two halves moved alike or drawn; it takes the sprite
 * signature of its source line, and with keep (the M-bit signatures belong to the frame before, map_key) its row
 * signatures, when both halves come from one line moved as it was (else a line with a sprite before is drawn, and
 * it has no signatures). Returns the rows moved, ~0 when no line could be kept (a full redraw then). */
static __attribute__((noinline, optimize("Os"))) u32 scr_move(struct rsig *g, int nw, const int *m, u32 bg, int keep)
{
	const struct lrec *ln = g->lr[nw], *lo = g->lr[nw ^ 1], *n;
	int nh = m[4], nu = 312 * nh, u, uu, y, yy, k, h, a, b, c, rr, q0, q1, sx, kept = 0, bpp = fbdepth == 8 ? 1 : fbdepth == 16 ? 2 : (fbdepth == 32 || fbdepth == 24) ? 4 : 0;
	u32 rows = 0, da, sa;
	s32 q, t, an, au;
	for (u = 0; u < nu; u++) {
		u8 act = 0;
		y = u / nh; h = u - y * nh; n = &ln[y];
		uu = u; g->ush[u] = 0;
		if (n->f & LF_SHOWN) {
			act = SA_DRAW;
			au = n->a / nh;                             /* bits a field row lies from the next */
			if (n->k && au && (lo[y].f & LF_SHOWN)) {
				/* the field row before at a whole number of field rows from this one's address, rounded */
				q = (s32)(n->o - lo[y].o); an = au < 0 ? -au : au;
				k = q / au; t = q - k * au;
				if (2 * (t < 0 ? -t : t) > an) k += (t < 0) == (au < 0) ? 1 : -1;
				uu = u + k;
			}
			yy = uu >= 0 ? uu / nh : 0;
			if (n->k && uu >= 0 && uu < nu && lo[yy].k == n->k && (lo[yy].f & LF_SHOWN)) {
				q = (s32)(n->o - lo[yy].o) + (h - (uu - yy * nh)) * au;
				if (!q) act = uu == u ? 0 : SA_MOVE;
				else if ((n->f & lo[yy].f & LF_ONE) && bpp && !spr_lsig[yy] && !((n->f & LF_DEC) && (q & 1))) {
					t = (n->f & LF_DEC) ? q / 2 : q;
					if ((t < 0 ? -t : t) * ((n->f & LF_X2) ? 2 : 1) < (s32)n->wm) { act = SA_STRIP; g->ush[u] = (s16)t; }
				}
			}
			if (act != SA_DRAW) kept = 1;
		}
		g->uact[u] = act; g->usrc[u] = (s16)uu;
	}
	if (!kept) return ~0u;
	/* the moves: first the field rows that take one below or their own, top down, then those that take one above,
	 * bottom up; one whose source was written in the first round is drawn */
	for (c = 0; c < 2; c++)
		for (u = c ? nu - 1 : 0; c ? u >= 0 : u < nu; u += c ? -1 : 1) {
			k = g->uact[u]; uu = g->usrc[u];
			if ((k != SA_MOVE && k != SA_STRIP) || (uu < u) != c) continue;
			if (c && (g->uact[uu] & SA_WR)) { g->uact[u] = SA_DRAW; continue; }
			y = u / nh; h = u - y * nh; yy = uu / nh;
			n = &ln[y];
			sx = g->ush[u] * ((n->f & LF_X2) ? 2 : 1);
			if (!c) g->uact[u] = (u8)(k | SA_WR);
			line_rows(m, y, h, &a, &b);
			if (a >= b) continue;
			line_rows(m, yy, uu - yy * nh, &q0, &q1);
			if (q0 >= q1) { g->uact[u] = (u8)(SA_DRAW | (c ? 0 : SA_WR)); continue; }
			/* every row from the source's first; that row itself (shifted in place) last */
			for (rr = a; rr <= b; rr++) {
				int r = rr < b ? (rr == q0 ? -1 : rr) : (q0 >= a && q0 < b ? q0 : -1);
				if (r < 0) continue;
				da = fb + (u32)r * fbrow; sa = fb + (u32)q0 * fbrow;
				if (!bpp) row_move(da, sa, fbrow);
				else if (sx >= 0) row_move(da + n->ox * (u32)bpp, sa + (n->ox + (u32)sx) * (u32)bpp, (n->wm - (u32)sx) * (u32)bpp);
				else row_move(da + (n->ox - (u32)sx) * (u32)bpp, sa + n->ox * (u32)bpp, (n->wm + (u32)sx) * (u32)bpp);
				if ((u32)r < MAXROWS) { row_span((u32)r, da, n->ox, (u32)n->ox + n->wm, bg); ROW_MARK(r); }
				rows++;
			}
		}
	/* per line: what the second pass draws, the source line of its sprites and signatures */
	if (keep) { row_move((u32)g->tsig, (u32)g->sig, sizeof g->sig); row_move((u32)g->tok, (u32)g->ok, sizeof g->ok); }
	row_move((u32)g->osp, (u32)spr_lsig, sizeof g->osp);
	for (y = 0; y < 312; y++) {
		int dr = 0, st = 0, mv = 0, one = 1, s0 = 0;
		yy = -1;
		for (h = 0; h < nh; h++) {
			u = y * nh + h; k = g->uact[u] & 15; uu = g->usrc[u] / nh;
			if (k == SA_DRAW) dr = 1;
			else if (k == SA_MOVE || k == SA_STRIP) {
				if (k == SA_STRIP) { if (st && g->ush[u] != s0) dr = 1; st = 1; s0 = g->ush[u]; } else mv = 1;
				if (yy >= 0 && uu != yy) one = 0;
				yy = uu;
			} else if (yy >= 0 ? yy != y : 0) one = 0;
			else { if (yy >= 0 && y != yy) one = 0; yy = y; }
		}
		if (st && mv) dr = 1;                           /* halves moved unlike */
		k = dr ? SA_DRAW : st ? SA_STRIP : mv ? SA_MOVE : 0;
		if (k && k != SA_DRAW) {
			if (!one && (g->osp[g->usrc[y * nh] / nh] || g->osp[g->usrc[y * nh + nh - 1] / nh])) k = SA_DRAW;
			else spr_lsig[y] = one ? g->osp[yy] : 0;
		}
		g->act[y] = (u8)k; g->sh[y] = (s16)s0;
		if (keep && k) {
			g->ok[y] = k == SA_MOVE && one ? g->tok[yy] : 0;
			if (g->ok[y]) for (h = 0; h < 8; h++) g->sig[y][h] = g->tsig[yy][h];
		}
	}
	return rows;
}
/* CLXDAT bit 0 for a shown line of vecs_render while CLXCON enables planes: 1 when the line is to be looked at
 * (its key in pf_pk); 0 when the last look at the same pixels holds (rsg pfk; spr_clx bit 0 set when they matched).
 * fresh: the line is drawn whole (its bytes may have changed). Out of vecs_render's line loop: its registers. */
static u32 pf_pk;
static __attribute__((noinline, optimize("Os"))) int pf_test(const u16 *r, const u32 *pt, int planes, u32 a, u32 b, u32 c, u32 y, int fresh)
{
	u32 cl2 = chip_aga ? r[0x10E >> 1] : 0, pk = sig_add(sig_add(sig_add(((u32)r[0x098 >> 1] << 16) | cl2, a), b), c), k;
	int p;
	for (p = 0; p < planes; p++) pk = sig_add(pk, pt[p] & chip_mask);
	pf_pk = pk = (pk & ~3u) | 1;
	if (!rsg || fresh) return 1;
	k = rsg->pfk[y];
	if ((k & ~2u) != pk) return 1;
	if (k & 2) spr_clx |= 1;
	return 0;
}
/* The indexes a line can show into xum (the frame CLUT): its playfield's (after BPLAM, or through dpf_map), the
 * sprites' two colour banks (BPLCON4 ESPRM, OSPRM; sprite.c) and colour 0 (the border, a closed window part) */
static __attribute__((noinline, optimize("Os"))) void xm_used(u16 c0, u16 c2, u16 c3, u16 c4, int np)
{
	const u8 *t;
	u32 n = 1u << np, k, v, kx = (u32)c4 << 16 | (c3 & 0x1C00) << 3 | (u32)np << 9 | (c0 & 0x0C00) >> 3 | (c2 & 0x7F);
	if (kx == xm_key) return;                      /* the line before's setup */
	xm_key = kx;
	t = (c0 & 0x0C00) == 0x0400 ? dpf_map(c2, c3) : 0;
	for (k = 0; k < n + 32; k++) {
		v = k >= n ? ((k - n < 16 ? (u32)c4 >> 4 : c4) & 15) * 16 + ((k - n) & 15) : t ? t[k] : k ^ ((u32)c4 >> 8);
		xum[v >> 3] |= (u8)(1 << (v & 7));
	}
	xum[0] |= 1;
}
/* The frame CLUT of a frame whose palette changes (vecs_render's frame scan): the first palette p (refpal) at its own
 * indexes, then the colours the moves from xm_k0 up to the last shown line (BPLCON2 and BPLCON3 there: xm_c2, xm_c3;
 * replayed in f, fpal) give a shown index, each in a free entry: an index no line shows, then one whose colour an
 * index before it has (that index then shows through the other: m0). EHB frames (xm_ehb): index n + 32 shows half of
 * n's colour, so a move to 32-63 shows nowhere. 0 when the colours do not fit. */
static __attribute__((noinline, optimize("Os"))) int xm_build(u32 nev)
{
	struct xmt *x = xm;
	const struct cev *ev = ev_buf;
	const u32 *p = refpal;
	u32 *f = fpal, n, nf = 0, nd = 0, k = xm_k0;
	u16 c2 = xm_c2, c3 = xm_c3;
	int last = s_lastp, ehb = xm_ehb;
	u16 *h;
	for (n = 0; n < 512; n++) x->ht[n] = 0;
	/* free entries: from the front of fl the indexes not shown, from its back those of a colour shown before */
	for (n = 0; n < 256; n++) {
		x->clut[n] = f[n] = p[n]; x->m0[n] = (u8)n;
		if (!(xum[n >> 3] >> (n & 7) & 1)) x->fl[nf++] = (u8)n;
		else if (*(h = xm_at(p[n]))) x->fl[255 - nd++] = (u8)n;
		else *h = (u16)(n + 1);
	}
	for (; k < nev && (int)ev[k].line <= last; k++) {
		u32 r = ev[k].reg, v = ev[k].val;
		if (r == 0x104) c2 = (u16)v;
		else if (r == 0x106) c3 = (u16)v;
		else if (r >= 0x180 && r < 0x1C0 && aga_setcol(f, (r - 0x180) >> 1, (u16)v, c3, c2)) {
			n = ((r - 0x180) >> 1) + ((u32)(c3 >> 13) & 7) * 32;
			if (ehb && n - 32 < 32) continue;
			for (v = f[n];; n += 32, v = half24(v)) {
				if (xum[n >> 3] >> (n & 7) & 1 && !*(h = xm_at(v))) {
					u32 s;
					if (nf) s = x->fl[--nf];
					else if (nd) { s = x->fl[256 - nd--]; x->m0[s] = (u8)(*xm_at(p[s]) - 1); }
					else return 0;
					x->clut[s] = v; *h = (u16)(s + 1);
				}
				if (!ehb || n >= 32) break;
			}
		}
	}
	for (n = 0, xm_nd0 = 0; n < 256; n++) xm_nd0 += x->m0[n] != n;
	return 1;
}
/* a move to colour register reg (BPLCON3 c3) changed the line palette: its index noted (dl, db) */
static __attribute__((noinline, optimize("Os"))) void xm_mark(u32 reg, u16 c3)
{
	struct xmt *x = xm;
	u32 n = ((reg - 0x180) >> 1) + ((u32)(c3 >> 13) & 7) * 32;
	if (!(x->db[n >> 3] >> (n & 7) & 1)) { x->db[n >> 3] |= (u8)(1 << (n & 7)); x->dl[xm_dn++] = (u8)n; }
}
/* before a line is drawn: map made from m0 once a frame, then each noted index to its colour's entry in the line
 * palette f, else (a colour of the lines past the last shown one) to the first palette's; frame 1: a new frame */
static __attribute__((noinline, optimize("Os"))) void xm_line(const u32 *f, int frame)
{
	struct xmt *x = xm;
	u32 n, v;
	if (frame || !xm_fresh) {
		for (n = 0; n < 32; n++) x->db[n] = 0;
		if (frame) { xm_dn = 0; xm_fresh = 0; return; }
		for (n = 0; n < 256; n++) x->map[n] = x->m0[n];
		xm_nd = xm_nd0; xm_fresh = 1;
	}
	while (xm_dn) {
		n = x->dl[--xm_dn];
		x->db[n >> 3] &= (u8)~(1 << (n & 7));
		if (xm_ehb && n - 32 < 32) continue;
		for (v = f[n];; n += 32, v = half24(v)) {
			u16 s = *xm_at(v);
			u8 t = s ? (u8)(s - 1) : x->m0[n];
			if (t != x->map[n]) { xm_nd += (t != n) - (x->map[n] != n); x->map[n] = t; }
			if (!xm_ehb || n >= 32) break;
		}
	}
}
static __attribute__((noinline)) void map8(u8 *p, int n, const u8 *t) { for (; n > 0; n--, p++) *p = t[*p]; }

/* Status overlay (analysis/gap-plan.md AN5; adb.c: Command + Control + O): one line of text in the bottom OVL_H rows of
 * the Mac screen, which the picture leaves to it while it is shown (rlim: the renderer and the scrolling moves write
 * only the rows above; switching it on or off fills the screen and redraws the frame whole). Per second: VIA1 ticks
 * lost (ticks_lost_c), renders and their mean time (rnd_clk), trapped custom-chip writes (chip.c wfaults_c, as HWProbe
 * SPEED's "Trapped writes per second"); per render: the floppy drive whose motor runs and its cylinder
 * (floppy/drive.c fd_lamp), the target ID of a SCSI bus command in the last quarter second (scsi.c scsi_act); "-"
 * for none. Characters of
 * Kickstart's topaz 8, read from the ROM where fontgen.py --where found them (none with another image); background
 * the frame's colour 0, text the colour farthest from it (the CLUT's when it holds the Amiga palette). Only the cells
 * whose character changed are drawn, all of them after a fill of the rows. Not over an RTG display (vecs_render
 * returns before). */
#include "topaz8.h"
#define OVL_H 10
volatile u8 ovl_on;
static const char ovl_tpl[] = "Lost ticks #####  Render ##/s ##### us  Traps ######/s  DF# ##  SCSI #";
static char ovl_txt[sizeof ovl_tpl];
extern volatile u32 scsi_act;
u32 fd_lamp(void) __attribute__((weak));
static u32 lum(u32 c) { return ((c >> 16) & 255) + ((c >> 8) & 255) + (c & 255); }
static __attribute__((noinline, optimize("Os"))) void ovl_draw(u32 bg, u32 bg24)
{
	static u32 t_fr, t_lost, t_clk, t_rn, t_wf, t_scsi, s_till, last_fg, last_bg, v[7];
	u32 i, j, m, x, r, g, fg, fl = fd_lamp ? fd_lamp() : 0, ra = fb + rlim * fbrow;
	char t[sizeof ovl_tpl];
	if (*(volatile u32 *)(TOPAZ8_TF + 34) != TOPAZ8_DATA) return;      /* tf_CharData: another Kickstart image */
	if ((x = frames_c - t_fr) >= 50) {                   /* a window of a second or a little more (none after a pause) */
		u32 n = renders - t_rn;
		if (x < 100) {
			v[0] = (ticks_lost_c - t_lost) * 50 / x; v[1] = n * 50 / x; v[3] = (wfaults_c - t_wf) * 50 / x;
			v[2] = n ? (rnd_clk - t_clk) / n * 1307 >> 10 : 0;       /* VIA clocks of 1307/1024 us */
		}
		t_fr = frames_c; t_lost = ticks_lost_c; t_clk = rnd_clk; t_rn = renders; t_wf = wfaults_c;
	}
	v[4] = fl ? (fl >> 8) - 1 : ~0u; v[5] = fl ? fl & 255 : ~0u;
	if (scsi_act != t_scsi) { t_scsi = scsi_act; s_till = frames_c + 12; }
	v[6] = (s32)(s_till - frames_c) > 0 ? t_scsi & 7 : ~0u;
	/* the text: each run of '#' takes the next value, right-aligned, capped at its width; ~0 shows as dashes */
	for (i = j = 0; (x = (u8)ovl_tpl[i]); i++) {
		t[i] = (char)x;
		if (x != '#') continue;
		for (r = i, m = 1; ovl_tpl[r] == '#'; r++) m *= 10;
		x = v[j++];
		if (x != ~0u && x >= m) x = m - 1;
		for (m = r; m-- > i; ) {
			t[m] = x == ~0u ? '-' : (m == r - 1 || x) ? (char)('0' + x % 10) : ' ';
			if (x != ~0u) x /= 10;
		}
		i = r - 1;
	}
	t[i] = 0;
	if (clut_direct) {                                   /* pixels are CLUT indexes: the entry farthest from entry 0 */
		u32 b = lum(clut_cur[0]), best = 0;
		for (i = fg = 0; i < 256; i++) { x = lum(clut_cur[i]); x = x > b ? x - b : b - x; if (x > best) { best = x; fg = i; } }
	} else fg = pix24(lum(bg24) > 383 ? 0 : 0xFFFFFF);
	if (fg != last_fg || bg != last_bg) { last_fg = fg; last_bg = bg; ovl_dirty = 1; }
	for (i = 0; t[i] && i < fbw / 8 - 1; i++) {
		if (!ovl_dirty && t[i] == ovl_txt[i]) continue;
		ovl_txt[i] = t[i];
		for (r = 0; r < OVL_H; r++) {
			g = r - 1 < 8 ? *(const volatile u8 *)(TOPAZ8_DATA + (r - 1) * TOPAZ8_MOD + (u8)t[i] - 32) : 0;
			for (x = 0; x < 8; x++, g <<= 1) put_px(ra + r * fbrow, 8 + i * 8 + x, g & 0x80 ? fg : bg);
		}
	}
	ovl_dirty = 0;
}

/* vecs_render is built for size (the cartridge's room); its per-pixel loops are in the functions it
 * calls, built for speed */
__attribute__((optimize("Os"))) void vecs_render(void)
{
	static u16 r[256];
	static u32 lastbg = 0xffffffff;
	static u32 last_esig, last_gen, last_dsig, dsig, s_bg24, pal_key;
	static int pal_valid, clut_chk;
	static u32 raw32[MAXW / 4 + 8] HIBSS;   /* one line of chunky pixels (colour indexes), 32-bit aligned */
	static u32 pal0[256], pal[256];
	static u16 spx[MAXSP];
	u8 *raw = (u8 *)raw32;
	static u32 last_ssig, scan_ssig;
	static int rec_ok, lr_cur, lmap[6];        /* Scrolling (scr_move): records of the last recorded frame, which; its row mapping */
	u32 nev, e = 0, y, p, i, cop = CRL(0x080), pt[8], sig = 2166136261u, esig = 2166136261u, ssig, kk = 0;
	u32 dlo[32], dhi[32], bgpx;
	const u32 *lp;
	struct lrec *lw;
	int nd, palok, vfirst = -1, ys = 1, oy = 0, hfirst = 0, full, direct, dhv = 0, swb, mb, mq = 0, sc, pass, kd, recd = 0, scx, pfl, pfq;
	u32 cs = MREC->chip;
	int lace_frame = 0, shf = 0, firstp, lastp, hl = 1;
	/* the line layout (worked out again after a copper write; lay 0), kept from line to line: lay 1
	 * bitplanes, lay 2 none */
	u16 bplcon0 = 0, diwstrt, diwstop, ddfstrt = 0, ddfstop = 0, c1, dh = 0;
	int lay, planes = 0, res = 0, mult, bw, words = 0, w = 0, wd = 0, cx = 0, vstart = 0, vstop = 0, hstart = 0, hstop, xs = 1, ox = 0;
	int skip = 0, skip2 = 0, cut = 0, ham = 0, ehb = 0, dec = 0, hg0 = 0, hg1 = 0, hgf = 0;
	s32 adv1 = 0, adv2 = 0;
	s16 mod1 = 0, mod2 = 0;
	u16 dmac, tc = t2_now(), tb = 0;
	u32 kc = ticks_c, kb = 0;

	/* P96 Mac.card: while its RTG screen is switched in, the framebuffer (and the CLUT) is not ours;
	 * when it is switched back out, force one full redraw (background fill and CLUT included). */
	{
		static u32 rtg_was;
		if (RTGINFO[6]) { rtg_shadow(!rtg_was); rtg_was = 1; rec_ok = 0; return; }
		if (rtg_was) { rtg_was = 0; last_sig = 0; lastbg = 0xffffffff; clut_valid = 0; }   /* new signature -> full redraw */
	}
	/* the status overlay switched on or off: the screen filled with the background (also rows the picture leaves, which
	 * the overlay may have used) and drawn whole */
	{
		static u8 ovl_was;
		if (ovl_on != ovl_was) { ovl_was = ovl_on; last_sig = 0; lastbg = 0xffffffff; }
		rlim = ovl_on ? fbh - OVL_H : fbh;
	}

	if (!gfx_base && frames_c > 50 && (renders & 15) == 0) gfx_base = find_gfx();
	if (gfx_base) {
		static u16 lastrev = 0xffff;
		u16 rev = *(volatile u16 *)(gfx_base + 236);        /* gb_ChipRevBits0, gb_MemType (graphics/gfxbase.h) */
		if (rev != lastrev) {
			lastrev = rev;
			puts_("[vecs] graphics ChipRevBits0 "); hex((u32)rev >> 8, 2); puts_(" MemType "); hex(rev & 255u, 2); puts_("\n");
		}
	}

	for (i = 0; i < 256; i++) r[i] = CR(i * 2);
	nev = copper_run();
	const struct cev *const ev = ev_buf;
	for (p = 0; p < 8; p++) pt[p] = ((u32)r[(0xE0 >> 1) + 2 * p] << 16) | r[(0xE2 >> 1) + 2 * p];
	/* signatures: sig = the display setup, esig = the colour moves (with pal_gen: the palette), ssig = sig without the
	 * values of the plane pointers and BPLCON1 (Scrolling) */
	sig = sig_add(sig, nev);
	for (i = 0; i < nev; i++) {
		u32 reg = ev[i].reg, v = ev[i].val, k = ((u32)ev[i].line << 16) ^ (reg << 20);
		if (reg >= 0x180 && reg < 0x1C0) { esig = sig_add(esig, k ^ v); continue; }
		if (reg == 0x106) { esig = sig_add(esig, k ^ v); v &= 0x1DFF; }          /* bank/LOCT: colours only */
		sig = sig_add(sig, k ^ v);
	}
	for (i = 0x8E >> 1; i <= (0x94 >> 1); i++) sig = sig_add(sig, r[i]);
	for (i = 0xE0 >> 1; i < (0x100 >> 1); i++) sig = sig_add(sig, r[i]);
	for (i = 0x100 >> 1; i <= (0x10C >> 1); i++) sig = sig_add(sig, r[i]);
	sig = sig_add(sig, r[0x1E4 >> 1]); sig = sig_add(sig, r[0x1FC >> 1]);
	ssig = sig == last_sig ? last_ssig : scr_sig(ev, nev, r);       /* the same display setup: the same ssig */
	/* top-of-frame state for the log line */
	{
		u32 k = 0;
		u16 t[256];
		for (i = 0; i < 256; i++) t[i] = r[i];
		while (k < nev && ev[k].line < 0x20) { t[ev[k].reg >> 1] = ev[k].val; k++; }
		{
			u16 bplcon0 = t[0x100 >> 1], bg = t[0x180 >> 1];
			if (cop != lastcop || cop_c2 != lastc2 || bplcon0 != lastcon || (nev != lastn && (renders & 63) == 0)) {
				puts_("[vecs] frame "); hex(frames_c, 6); puts_(" cop "); hex(cop, 8); puts_(" cop2 "); hex(cop_c2, 8);
				puts_(" moves "); hex(nev, 3); puts_(" bplcon0 "); hex(bplcon0, 4);
				puts_(" diw "); hex(t[0x8E >> 1], 4); puts_("/"); hex(t[0x90 >> 1], 4); puts_("/"); hex(t[0x1E4 >> 1], 4);
				puts_(" col0 "); hex(bg, 4); puts_(" blits "); hex(blits_c, 5); puts_("\n");
			}
			lastcop = cop; lastc2 = cop_c2; lastcon = bplcon0; lastn = nev;
		}
	}
	/* Frame scan, only when the copper moves, the registers or the palette changed: the lines that
	 * show bitplanes (inside the display window, BPU > 0: an interlaced view's window spans the whole
	 * field, e.g. 256 lines, while the screen may use fewer, WB 640x400 = 200), the palette at the
	 * first of them (refpal), whether it changes further down or HAM is used (then one CLUT cannot
	 * show the frame), and the palette the frame leaves behind: like the registers of the chips, the
	 * palette keeps what the copper wrote. dsig = signature of the colours the frame shows. Plane pointers and BPLCON1
	 * take no part in it (ssig). */
	if (ssig != scan_ssig || !last_sig || esig != last_esig || pal_gen != last_gen) {
		u16 c0 = r[0x100 >> 1], c2 = r[0x104 >> 1], c3 = r[0x106 >> 1], c4 = r[0x10C >> 1], ds = r[0x8E >> 1], de = r[0x90 >> 1], d2 = 0;
		int v2 = 0, yy, chg = -1, ehb0 = 0, ehbm = 0, colev = 0, shr0 = 0;
		u32 k = 0;
		for (i = 0; i < 32; i++) xum[i] = 0;
		xm_key = ~0u;
		last_esig = esig; scan_ssig = ssig;
		s_firstp = s_lastp = -1; s_ham = 0; s_sfm = r[0x1FC >> 1]; s_bg24 = aga_pal[0];
		dsig = 2166136261u;
		for (i = 0; i < 256; i++) fpal[i] = pal0[i] = aga_pal[i];
		for (yy = 0; yy < 312; yy++) {
			int vs, ve, np;
			if (yy == 0x20) s_bg24 = fpal[0];
			while (k < nev && ev[k].line <= (u16)yy) {
				u16 reg = ev[k].reg, v = ev[k].val;
				if (reg >= 0x180 && reg < 0x1C0) {
					colev = 1;
					if (aga_setcol(fpal, (u32)(reg - 0x180) >> 1, v, c3, c2) && s_firstp >= 0 && chg < 0) chg = yy;
					if (s_firstp >= 0) { dsig = sig_add(dsig, ((u32)yy << 16) ^ reg); dsig = sig_add(dsig, ((u32)c3 << 16) ^ v); }
				}
				else if (reg == 0x100) c0 = v; else if (reg == 0x104) c2 = v; else if (reg == 0x106) c3 = v; else if (reg == 0x10C) c4 = v;
				else if (reg == 0x8E) { ds = v; v2 = 0; } else if (reg == 0x90) { de = v; v2 = 0; }
				else if (reg == 0x1E4) { d2 = v; v2 = chip_ecs; }
				else if (reg == 0x1FC) s_sfm = v;
				k++;
			}
			vs = (ds >> 8) | (v2 ? (d2 & 7) << 8 : 0);
			ve = (de >> 8) | (v2 ? ((d2 >> 8) & 7) << 8 : (de & 0x8000) ? 0 : 0x100);
			np = nplanes(c0, s_sfm);
			if (yy >= vs && yy < ve && np) {
				int eh = is_ehb(c0, c2, np);
				if (s_firstp < 0) { s_firstp = yy; ehb0 = eh; shr0 = (c0 & 0x0040) != 0; for (i = 0; i < 256; i++) refpal[i] = fpal[i]; xm_k0 = k; xm_c2 = c2; xm_c3 = c3; }
				else if (eh != ehb0) ehbm = 1;
				s_lastp = yy;
				if (is_ham(c0, np)) s_ham = 1;
				if (xm) xm_used(c0, c2, c3, c4, np);           /* the frame CLUT's shown indexes */
			}
		}
		if (s_firstp < 0) for (i = 0; i < 256; i++) refpal[i] = fpal[i];
		s_multi = ehbm || (chg >= 0 && chg <= s_lastp);
		for (i = 0; i < 256; i++) dsig = sig_add(dsig, refpal[i]);
		/* ECS Denise shows the border of a super-hires display in the lower two bits of each gun of
		 * COLOR00 (WinUAE drawing.cpp update_bordercolor, lts_ecs_shres_dshres) */
		if (shr0 && chip_ecs && !chip_aga) s_bg24 = ecs_shres24(s_bg24, 1);
		dsig = sig_add(dsig, s_bg24);
		if (ehb0 && !ehbm) for (i = 0; i < 32; i++) refpal[32 + i] = half24(refpal[i]);    /* for the CLUT */
		if (chip_ecs && !chip_aga) ecs_shres_pal(refpal, refpal);                                  /* ECS super-hires */
		if (colev) for (i = 0; i < 256; i++) if (aga_pal[i] != fpal[i]) { aga_pal[i] = fpal[i]; pal_gen++; }
		/* a palette that changes down the frame: the frame CLUT when its colours fit (fpal free from here) */
		xm_ehb = ehb0;
		s_xm = clut_own && xm && s_multi && !s_ham && !ehbm && xm_build(nev);
		last_gen = pal_gen;
		clut_chk = 1;
	}
	firstp = s_firstp; lastp = s_lastp;
	renders++;
	if (!fb || !rgbl) { rec_ok = 0; return; }
	direct = !clut_own || s_ham ? 0 : !s_multi ? 1 : s_xm ? 2 : 0;          /* 2: the frame CLUT */
	if (clut_own && (clut_chk || direct != last_direct || !clut_valid)) {
		if (direct == 2) clut_load(xm->clut); else if (direct) clut_load(refpal); else clut_rgb332();
		clut_chk = 0;
	}
	clut_direct = direct;
	bgpx = direct ? 0 : pix24(s_bg24);
	full = sig != last_sig || direct != last_direct || (direct != 1 && dsig != last_dsig);
	/* only the plane pointers or BPLCON1 changed: the rows are reused (Scrolling, scr_move) */
	sc = full && last_sig && ssig == last_ssig && direct == last_direct && (direct || dsig == last_dsig) && !s_multi && rec_ok;
	if (bgpx != lastbg || direct != last_direct) { fill_px(bgpx); lastbg = bgpx; full = 1; sc = 0; }
	last_direct = direct; last_dsig = dsig; last_ssig = ssig;
	if (full) last_sig = sig;
	roll = (roll + 1) & 63;
	/* modified pages or the rolling band (Render policy, above) */
	mb = mbit_self == 1 && !(rnd_band & 1) && rsg;
	{
		static int last_mb = -1;
		if (mb != last_mb) { last_mb = mb; map_key = 0; puts_(mb ? "[vecs] renderer: modified pages (M bits)\n" : "[vecs] renderer: rolling band\n"); }
	}
	if (!mb || (rnd_band & 2)) sc = 0;
	if (sc) full = 0; else if (full) rnd_full++;
	if (mb) for (i = 0; i < PG_BITS / 32; i++) { rsg->chk[i] = 0; rsg->mod[i] = 0; }
	lm_next = 0;
	/* take the blitter's dirty ranges (we run inside the VIA tick, where no Amiga code and so no
	 * blit runs; chip.c adds them at IPL 7) */
	nd = dr_n;
	if (nd > 32) nd = 32;
	for (i = 0; i < (u32)nd; i++) { dlo[i] = dr_lo[i] - 2; dhi[i] = dr_hi[i] + 2; }
	dr_n = 0;
	/* sprites (sprite.c): the registers as the CPU left them; the DMA and the copper's moves follow
	 * line by line. FMODE bits 3-2: 16, 32 or 64 pixels per data word. */
	swb = !chip_aga || !(s_sfm & 0x000C) ? 2 : (s_sfm & 0x000C) == 0x000C ? 8 : 4;
	spr_frame(r, swb);
	dmac = dmacon;
	/* line palette: one for the frame (refpal), or replayed from the frame's start when it changes */
	lp = refpal;
	if (s_multi) { for (i = 0; i < 256; i++) fpal[i] = pal0[i]; lp = fpal; pal_valid = 0; }
	if (direct == 2) xm_line(fpal, 1);
	palok = !s_multi && pal_valid && pal_key == dsig;
	lay = 0;
	rnd_copclk += clk_since(tc, kc);
	tc = t2_now(); kc = ticks_c;
	/* a reused frame (sc) goes through its lines twice: the first pass records them, scr_move moves their rows, the
	 * second draws what is left */
	for (pass = sc ? 0 : 1; pass < 2; pass++) {
	lw = rsg && (!pass || full) ? rsg->lr[lr_cur] : 0;          /* the lines recorded: a reused frame, a full redraw */
	if (lw) { recd = 1; for (y = 0; y < 312; y++) lw[y].f = 0; }
	kd = 1; scx = lw || sc; pfl = pass; pfq = 0;
	for (y = 0; y < 312; y++) {
		int row, rowe, draw, dpf, swiv, sm, out, band, sp, st;
		u32 lsig;
		while (e < nev && ev[e].line <= y) {
			lay = 0; lm_next = 0;
			u16 reg = ev[e].reg;
			r[reg >> 1] = ev[e].val;
			if (reg >= 0xE0 && reg < 0x100) { p = (reg - 0xE0) >> 2; pt[p] = ((u32)r[(0xE0 >> 1) + 2 * p] << 16) | r[(0xE2 >> 1) + 2 * p]; }
			else if (reg >= 0x180 && reg < 0x1C0) {
				if (s_multi && aga_setcol(fpal, (u32)(reg - 0x180) >> 1, ev[e].val, r[0x106 >> 1], r[0x104 >> 1])) {
					palok = 0;
					if (direct == 2 && (int)y > firstp) xm_mark(reg, r[0x106 >> 1]);     /* the frame CLUT's map */
				}
			}
			else if (reg == 0x8E || reg == 0x90) dhv = 0;
			else if (reg == 0x1E4) dhv = chip_ecs;          /* DIWHIGH: ECS Agnus and later */
			else if (reg >= 0x120 && reg < 0x180) { if (pass) spr_move(reg, ev[e].val); }
			else if (reg == 0x096) dmac = (ev[e].val & 0x8000) ? (u16)(dmac | (ev[e].val & 0x7FFF)) : (u16)(dmac & ~ev[e].val);
			e++;
		}
		sm = pass ? spr_dma((int)y, (dmac & 0x0220) == 0x0220) : 0;          /* DMACON DMAEN + SPREN */
		if (!lay) {
			/* the line's layout from the registers: it holds until the copper's next write */
			diwstrt = r[0x8E >> 1]; diwstop = r[0x90 >> 1]; dh = r[0x1E4 >> 1];
			vstart = (diwstrt >> 8) | (dhv ? (dh & 7) << 8 : 0);
			vstop = (diwstop >> 8) | (dhv ? ((dh >> 8) & 7) << 8 : (diwstop & 0x8000) ? 0 : 0x100);
			bplcon0 = r[0x100 >> 1];
			planes = nplanes(bplcon0, r[0x1FC >> 1]);
			res = (chip_ecs && (bplcon0 & 0x0040)) ? 2 : (bplcon0 & 0x8000) ? 1 : 0;     /* SHRES: ECS Denise and later */
			mult = 1 << res;
			bw = chip_aga ? bwsh[r[0x1FC >> 1] & 3] : 0;
			ddfstrt = r[0x92 >> 1]; ddfstop = r[0x94 >> 1];
			mod1 = (s16)r[0x108 >> 1]; mod2 = (s16)r[0x10A >> 1];
			if (!chip_aga) words = ((int)(ddfstop - ddfstrt) >> (3 - res)) + (1 << res);   /* 1/2/4 words per 8 colour clocks */
			else {
				int unit = (16 << bw) >> (res + 1), d = (int)ddfstop - (int)ddfstrt;
				if (unit < 8) unit = 8;
				words = d < 0 ? 0 : ((d + unit - 1) / unit + 1) * ((unit << (res + 1)) >> 4);
			}
			lay = planes == 0 || words <= 0 || words > MAXW / 16 - 2 || (!chip_aga && (planes > 6 || words > (res == 2 ? 128 : 64))) ? 2 : 1;
			if (lay == 1) {
				/* all in 35 ns units (1/4 lores pixel), then playfield pixels. BPLCON1: PF1H scrolls the odd
				 * planes (playfield 1), PF2H the even planes (playfield 2); HRM "Playfield Horizontal Scrolling".
				 * cut = window pixels left of the first fetched pixel (not shown). */
				int m = 2 - res + bw, lead = m >= 2 ? 16 : m == 1 ? 8 : 4, dl, dl2, b0;
				hstart = (diwstrt & 0xFF) | (dhv ? ((dh >> 5) & 1) << 8 : 0);
				hstop = (diwstop & 0xFF) | (dhv ? ((dh >> 13) & 1) << 8 : 0x100);
				c1 = r[0x102 >> 1];
				dl = (c1 & 15) << 2; dl2 = ((c1 >> 4) & 15) << 2;
				if (chip_aga) {                                   /* 16/32/64 lores px */
					dl = (dl | ((c1 >> 8) & 3) | (((c1 >> 10) & 3) << 6)) & ((64 << bw) - 1);
					dl2 = (dl2 | ((c1 >> 12) & 3) | (((c1 >> 14) & 3) << 6)) & ((64 << bw) - 1);
				}
				/* A stop at or below the start, or past 455, is not met after the start on the line: the horizontal
				 * counter runs from 2 to 455 lores pixels, the window flip-flop is set where it equals the start and
				 * cleared where it equals the stop, never at a line's end (Minimig Denise.v; WinUAE drawing.cpp
				 * calchdiw). A screen wider than its display gets such a stop (DIWSTOP past $1FF, its H8 cleared by
				 * DIWHIGH). The window then runs from the start to the line's end (limited by the fetch below), and on
				 * the lines after its first also from 2 up to the stop (a stop past 455: the whole line). When that
				 * part reaches fetched pixels, the layout starts at 2 (hs) and the closed part between is shown as
				 * colour 0 without sprites (window pixels [hg0, hg1) from hs; on the window's first line [0, hgf)). A start past 455
				 * never opens it. */
				{
					int hs = hstart, he = hstop;
					hg0 = hg1 = hgf = 0;
					if (hstop <= hstart || hstop > 455) {
						int hi = hstop > 455 ? 456 : hstop;
						he = hstart > 455 ? hstart : 456;
						if (he > hs && (hi - 2 * (int)ddfstrt - lead - 1) * 4 > (dl < dl2 ? dl : dl2)) {
							hs = 2;
							hgf = (hstart - 2) * mult;
							if (hi < 456) { hg0 = (hi - 2) * mult; hg1 = hgf; }
						}
					}
					b0 = (hs - 2 * (int)ddfstrt - lead - 1) * 4;
					skip = (b0 - dl) / (4 >> res); skip2 = (b0 - dl2) / (4 >> res);
					w = (he - hs) * mult;
					cut = 0;
					if (skip < 0) { w += skip; cut = -skip; skip2 += cut; skip = 0; }
					if (skip + w > words * 16) w = words * 16 - skip;
					if (hgf) { hg0 -= cut; hg1 -= cut; hgf -= cut; }        /* from the first shown pixel (L[0]) */
					hstart = hs;                                              /* the sprites' x0 below */
				}
				ham = is_ham(bplcon0, planes); ehb = is_ehb(bplcon0, r[0x104 >> 1], planes);
				/* output: super-hires wider than the screen is shown 2:1; lores is doubled when it fits;
				 * anything still wider than the screen is cropped evenly on both sides */
				dec = (res == 2 && w > (int)fbw);
				wd = dec ? w >> 1 : w;
				xs = (res == 0 && wd * 2 <= (int)fbw) ? 2 : 1;
				cx = 0;
				if (wd * xs > (int)fbw) { cx = (wd - (int)fbw / xs) / 2; wd = (int)fbw / xs; }
				ox = ((int)fbw - wd * xs) / 2; if (ox < 0) ox = 0;
				adv1 = words * 2 + mod1; adv2 = words * 2 + mod2;
				kd = 1;
			}
		}
		if ((int)y < vstart || (int)y >= vstop || lay == 2) continue;
		if (w <= 0) { for (p = 0; p < (u32)planes; p++) pt[p] += (p & 1) ? adv2 : adv1; continue; }
		if (vfirst < 0) {
			/* Non-interlaced: stretch the display window to the full Mac screen height (PAL 256 ->
			 * 480 lines: also the right aspect for 1:2 hires pixels on a 4:3 screen). Interlaced:
			 * 2 x the field lines; 1:1 and centred when they fit (NTSC 400 in 480), else scaled. */
			vfirst = (int)y; hfirst = vstop - vstart;
			/* a frame of several display windows (Gloom: a 5-line bar whose DIWHIGH ends it at line
			 * $23, then its view from line $2A): the span of the lines that show bitplanes */
			if (lastp + 1 - (int)y > hfirst) hfirst = lastp + 1 - (int)y;
			if (hfirst <= 0) hfirst = 1;
			lace_frame = (bplcon0 & 4) != 0;
			if (lace_frame) shf = short_field(cop, cop_c2);
			ys = lace_frame ? 2 : 1;
			hl = (firstp >= 0 && lastp >= firstp) ? lastp - firstp + 1 : hfirst;
			oy = (lace_frame && 2 * hl <= (int)fbh) ? ((int)fbh - 2 * hl) / 2 : -1;
			if (pass) {
			{ static int last_oy = -2; if (oy != last_oy) { last_oy = oy; fill_px(bgpx); full = 1; } }   /* bars: no leftovers */
			if (mb) mq = pg_frame(rsg, sig_add(sig, (u32)shf + 1), cs, full);    /* the lines look at their pages (mq) */
			if (chip_aga) {         /* the fetch layout of the first display line, when it changes */
				static u32 lastlay;
				u32 lay = sig_add(sig_add(sig_add(sig_add(bplcon0, r[0x1FC >> 1]), ((u32)ddfstrt << 16) | ddfstop), ((u32)words << 16) | (u16)mod1), ((u32)skip << 16) | (u32)w);
				if (lay != lastlay) {
					lastlay = lay;
					puts_("[vecs] aga line "); hex(y, 3); puts_(" bplcon0 "); hex(bplcon0, 4); puts_(" fmode "); hex(r[0x1FC >> 1], 4);
					puts_(" ddf "); hex(ddfstrt, 4); puts_("/"); hex(ddfstop, 4); puts_(" words "); hex((u32)words, 2);
					puts_(" mod "); hex((u16)mod1, 4); puts_(" skip "); hex((u32)skip, 3); puts_(" w "); hex((u32)w, 3);
					puts_(" pt "); hex(pt[0], 6); puts_(" "); hex(pt[1], 6);
					puts_(" diw "); hex(diwstrt, 4); puts_("/"); hex(diwstop, 4); puts_(" diwh "); hex(dhv ? dh : 0xffff, 4);
					puts_(" con1 "); hex(c1, 4); puts_(" con3 "); hex(r[0x106 >> 1], 4); puts_(" con4 "); hex(r[0x10C >> 1], 4);
					puts_(direct ? " clut direct\n" : clut_own ? " clut rgb332\n" : "\n");
				}
			}
			}
		}
		row = (((int)y - vfirst) * (int)fbh) / hfirst;
		rowe = (((int)y - vfirst + 1) * (int)fbh) / hfirst;
		if (oy >= 0) { row = oy + 2 * ((int)y - vfirst); rowe = row + 2; }
		draw = full; st = 0;
		if (scx) {
		if (lw) {
			/* the line's record (Scrolling); its key once per layout: the planes' offsets from plane 0 hold along it
			 * when all planes move on alike (else no key: not reused) */
			struct lrec *q = &lw[y];
			if (kd) {
				u32 h = sig_add(sig_add(sig_add(sig_add(sig_add(2166136261u, bplcon0 | (u32)r[0x1FC >> 1] << 16), ((u32)r[0x104 >> 1] << 16) | r[0x106 >> 1]),
				                                ((u32)r[0x10C >> 1] << 16) | (u16)words), ((u32)(u16)mod1 << 16) | (u16)mod2), ((u32)w << 16) | (u16)cut);
				h = sig_add(sig_add(h, ((u32)cx << 16) | (u16)wd), ((u32)ox << 16) | ((u32)xs << 8) | ((u32)dec << 1) | (u32)ham);
				if (ham) h = sig_add(h, (u32)skip);
				for (p = 1; p < (u32)planes; p++) h = sig_add(h, (((pt[p] & chip_mask) - (pt[0] & chip_mask)) << 3) + (u32)((p & 1) ? skip2 : skip) - (u32)skip);
				kk = planes > 1 && adv1 != adv2 ? 0 : h | 1;
				kd = 0;
			}
			q->o = ((pt[0] & chip_mask) << 3) + (u32)skip; q->k = hgf > 0 && (int)y == vstart ? 0 : kk;   /* a closed part of its own: not reused */ q->a = adv1 * 8; q->ox = (u16)ox; q->wm = (u16)(wd * xs);
			q->f = (u8)(LF_SHOWN | (xs == 2 ? LF_X2 : 0) | (dec ? LF_DEC : 0)
			            | ((skip == skip2 || planes < 2) && !ham && !(res == 2 && chip_ecs && !chip_aga) ? LF_ONE : 0));
		}
		if (!pass) goto next;
		if (sc) { int a = rsg->act[y] & 15; if (a == SA_DRAW) draw = 1; else if (a == SA_STRIP) st = 1; }
		}
		if (!draw && nd)
			for (p = 0; p < (u32)planes && !draw; p++) {
				u32 a = pt[p] & chip_mask, b = a + (u32)words * 2, k;
				if (ys == 2) { u32 bpr = (u32)(words * 2 + ((p & 1) ? mod2 : mod1)) / 2; if (shf) a -= bpr; else b += bpr; }
				for (k = 0; k < (u32)nd; k++) if (a < dhi[k] && b > dlo[k]) { draw = 1; break; }
			}
		if (mq) draw = line_m(rsg, (int)y, draw, pt, planes, words, mod1, mod2, adv1, adv2, ys, shf, cs);
		lsig = sm ? spr_sig(sm) : 0;                     /* what the sprites show on this line */
		sp = lsig != spr_lsig[y];
		if (sp) spr_lsig[y] = lsig;
		band = !mb && !draw && !sp && (y & 63) == roll;  /* the rolling band alone */
		sp = sp && !draw;                                /* the sprites alone */
		draw = draw || sp || band;
		if (st) { if (draw) st = 0; else draw = 1; }     /* the exposed strip alone (Scrolling) */
		if (rowe > (int)rlim) rowe = (int)rlim;
		out = draw && row >= 0 && rowe > row;
		/* CLXDAT bit 0 (sprite.c spr_bplcol) from every shown line, also the lines not drawn: no plane enabled in
		 * CLXCON, every pixel matches; else a line not drawn whose pixels were looked at before (pfk: their key and
		 * whether they matched) adds what they gave, any other is looked at (pfq: whole, without drawing it when not
		 * out), until one matches (pfl 0) */
		if (pfl) {
			u16 cl = r[0x098 >> 1], cl2 = chip_aga ? r[0x10E >> 1] : 0;
			if (spr_clx & 1) pfl = 0;                      /* found: no more looking this frame */
			else if (!(cl & 0x0FC0) && !(cl2 & 0xC0)) { spr_clx |= 1; pfl = 0; }
			else if (pf_test(r, pt, planes, ((u32)bplcon0 << 16) | r[0x10C >> 1], ((u32)(u16)skip << 16) | (u16)skip2,
			                 ((u32)(u16)w << 16) | ((u32)shf << 1), y, out && !st)) { pfq = 1; st = 0; }
		}
		if ((out && sp) || (!out && sm)) rnd_sprlines++;
		if (band && out) { tb = t2_now(); kb = ticks_c; }
		/* a line with sprites is gone through even when it is not redrawn: their collisions */
		if (out || sm || pfq) {
			int eshr = res == 2 && chip_ecs && !chip_aga;     /* ECS Denise super-hires (ecs_shres_line) */
			int rr, half, nh = ys == 2 ? 2 : 1, pw, x0, en, need, nb, bpp = fbdepth == 8 ? 1 : fbdepth == 16 ? 2 : 4;
			/* the window's closed part [g0, g1): playfield colour 0, no sprite pixel (sprite.c spr_pixels) */
			int g0 = hgf > 0 ? ((int)y == vstart ? 0 : hg0) : 0, g1 = hgf > 0 ? ((int)y == vstart ? hgf : hg1) : 0;
			/* the shown pixels [jx, jx + jn) drawn, from the fetched pixels [pa, pb) after skip: the line, or the
			 * exposed strip of a line moved sideways (Scrolling) */
			int jx = 0, jn = wd, pa = 0, pb = w;
			u16 c2 = r[0x104 >> 1], c3 = r[0x106 >> 1], c4 = r[0x10C >> 1], clx = r[0x098 >> 1], clx2 = r[0x10E >> 1];
			u8 am;
			if (out && !pfq && rsg) rsg->pfk[y] = 0;          /* drawn, not looked at: unknown */
			dpf = (bplcon0 & 0x0C00) == 0x0400 && !eshr;  /* BPLCON0 DBLPF; without effect in ECS super-hires (WinUAE drawing.cpp setbplmode) */
			am = chip_aga && !dpf ? (u8)(c4 >> 8) : 0;       /* BPLAM (not in dual playfield) */
			u32 x32 = am * 0x01010101u;
			/* sprite pixel width (AGA BPLCON3 SPRES: 0 ECS rule, 1 lores, 2 hires, 3 super-hires) */
			int sres = chip_aga ? (c3 >> 6) & 3 : 0;
			pw = sres == 3 ? 1 : (sres == 2 || (sres == 0 && res == 2)) ? 2 : 4;
			/* a sprite with the horizontal position H is shown one lores pixel right of the display
			 * window position H (HRM "Sprite Hardware", "Horizontal Position": the window from DIWSTRT
			 * $81 starts at sprite pixel 64 = SPRxPOS bits 7-0 $40, position $80; WinUAE drawing.cpp
			 * spr_arms "Sprite start always has 1 lores pixel delay") */
			x0 = (hstart - 1) * 4 + cut * (4 >> res);
			en = ((clx >> 6) & 63) | (chip_aga ? (clx2 & 0xC0) : 0);
			/* OCS/ECS, single playfield, 5 or more planes, PF2P 5-7: a pixel with plane 5 set shows
			 * colour 16 (WinUAE drawing.cpp decode_denise_specials, "SWIV" scoreboard) */
			swiv = !chip_aga && !dpf && !ham && planes >= 5 && ((c2 >> 3) & 7) >= 5;
			if (st) {
				int s = rsg->sh[y];
				jx = s > 0 ? wd - s : 0; jn = s > 0 ? s : -s;
				pa = dec ? 2 * (cx + jx) : cx + jx; pb = dec ? 2 * (cx + jx + jn) : cx + jx + jn;
			}
			if (out && !direct && !ham && (!palok || pal_ehb != ehb)) {
				for (i = 0; i < 256; i++) pal[i] = pix24(lp[i]);
				if (ehb) for (i = 0; i < 32; i++) pal[32 + i] = pix24(half24(lp[i]));
				if (chip_ecs && !chip_aga)                  /* ECS super-hires (ecs_shres_pal) */
					for (i = 0; i < 16; i++) {
						pal[64 + i] = pix24(ecs_shres24(lp[i], 0)); pal[80 + i] = pix24(ecs_shres24(lp[i], 1));
						pal[96 + i] = pix24(ecs_shres24(lp[16 + i], 0)); pal[112 + i] = pix24(ecs_shres24(lp[16 + i], 1));
					}
				palok = 1; pal_ehb = ehb;
				if (!s_multi) { pal_valid = 1; pal_key = dsig; }
			}
			for (half = 0; half < nh; half++) {
				u32 base[8];
				int r0 = row, r1 = rowe, nsp = 0, k;
				const u8 *src, *Li = 0;
				u32 *Lh = 0;
				if (half && !out) break;
				/* the playfield pixels: for the display, or for sprite/playfield collisions when CLXCON
				 * enables planes (none enabled: every pixel matches) */
				need = out || en;
				if (need) {
					int n8 = (skip + w + 7) >> 3, i0 = st ? (skip + pa) >> 5 : 0;      /* a strip: its longs only */
					if (st) n8 = ((skip + pb + 31) >> 5) * 4 - i0 * 4;
					for (p = 0; p < (u32)planes; p++) {
						s32 bpr = (s32)(words * 2 + ((p & 1) ? mod2 : mod1)) / 2;
						s32 off = nh == 1 ? 0 : shf ? (half ? 0 : -bpr) : (half ? bpr : 0);
						base[p] = (pt[p] + (u32)off + (u32)i0 * 4) & chip_mask;
					}
					if (skip2 == skip || planes < 2) c2p_line(raw32 + 8 * i0, base, 0, 1, planes, n8, x32);
					else {
						/* PF1H != PF2H: odd and even planes fetched apart, the even ones shifted */
						const u8 *e2 = (const u8 *)rgbl;    /* free until ham_line, after the merge */
						int lim = words * 16, j;
						c2p_line(raw32, base, 0, 2, planes, n8, 0);
						c2p_line(rgbl, base, 1, 2, planes, lim >> 3, 0);
						for (k = 0; k < w; k++) {
							j = skip2 + k;
							if (j >= 0 && j < lim) raw[skip + k] |= e2[j];
							raw[skip + k] ^= am;
						}
					}
					for (k = g0 < 0 ? 0 : g0; k < g1 && k < w; k++) raw[skip + k] = 0;     /* the window's closed part */
				}
				if (eshr) {
					/* the sprites first: they clear playfield pixels, which then count as 0 in CLXDAT
					 * bit 0; that bit sees the first pixel of each lores pixel (sprite.c spr_ecs_shres) */
					if (sm) nsp = spr_ecs_shres(sm, need ? raw + skip : 0, w, g0, g1, x0, c2, clx, half == 0, spx, spc, MAXSP);
					if (half == 0) { if (need) spr_bplcol(raw + skip, w, 0, clx, clx2, 4); else spr_clx |= 1; if (pfq && rsg) rsg->pfk[y] = pf_pk | (u32)(spr_clx & 1) << 1; }
				} else {
					if (half == 0) { if (need) spr_bplcol(raw + skip + pa, pb - pa, am, clx, clx2, 1); else spr_clx |= 1; if (pfq && rsg) rsg->pfk[y] = pf_pk | (u32)(spr_clx & 1) << 1; }
					if (sm) nsp = spr_pixels(sm, need ? raw + skip : 0, w, g0, g1, x0, res, pw, c2, c4, clx, clx2, dpf, need ? am : 0, half == 0, spx, spc, MAXSP);
				}
				if (!out) break;
				if (nh == 2) {
					if (oy >= 0) { r0 = row + half; r1 = r0 + 1; }
					else { int s = 2 * ((int)y - vfirst) + half; r0 = s * (int)fbh / (2 * hl); r1 = (s + 1) * (int)fbh / (2 * hl); }
					if (r1 > (int)rlim) r1 = (int)rlim;
				}
				nb = 0;
				src = (const u8 *)rgbl;
				/* the line's output pixels made at the offset in buf that the first row's destination has in its
				 * 16-byte line, so that row_put copies them by MOVE16 lines (move16.h; the other rows too when
				 * fbrow is a multiple of 16) */
#define M16_AT(buf) ((fb + (u32)r0 * fbrow + (u32)((ox + jx * xs) * bpp) - (u32)(buf)) & 15)
				if (ham) {
					Lh = rgbl + skip;
					ham_line(raw, skip + w, planes == 8, lp, rgbl);
					for (k = 0; k < nsp; k++) Lh[spx[k]] = lp[spc[k]];
					if (dec) dec32(Lh, w >> 1);
					Lh += cx;
					src = raw;                                              /* done with: ham_line read it */
					if (r1 - r0 >= 2) {
						u32 o = M16_AT(raw);
						src = raw + o;
						nb = line_px(raw + o, (int)sizeof raw32 - 16, wd, xs, 0, Lh, pal);
					}
				} else {
					u8 *L = raw + skip;
					if (eshr) {
						ecs_shres_line(L, w, dec);
						if (!dec) for (k = 0; k < nsp; k++) L[spx[k]] = spc[k];
						else for (k = 0; k < nsp; k++) if (!(spx[k] & 1)) L[spx[k] >> 1] = spc[k];
					} else {
						if (dpf) { const u8 *t = dpf_map(c2, c3); for (k = pa; k < pb; k++) L[k] = t[L[k]]; }
						else if (swiv) for (k = pa; k < pb; k++) if (L[k] & 0x10) L[k] = 0x10;
						for (k = 0; k < nsp; k++) L[spx[k]] = spc[k];
						if (direct == 2) { xm_line(fpal, 0); if (xm_nd) map8(L + pa, pb - pa, xm->map); }     /* the frame CLUT: the line's colours */
						if (dec) dec8(L, w >> 1);
					}
					Li = L + cx + jx;
					if (r1 - r0 >= 2) {                                     /* rgbl: free outside HAM */
						if (fbdepth == 8 && clut_direct && xs == 1) { src = Li; nb = jn; }
						else { src = (const u8 *)rgbl + M16_AT(rgbl); nb = line_px((u8 *)src, RGBL_N * 4 - 16, jn, xs, Li, 0, pal); }
					}
				}
				for (rr = r0; rr < r1; rr++) {
					u32 ra = fb + (u32)rr * fbrow;
					if ((u32)rr < MAXROWS && (row_x0[rr] != (u16)ox || row_x1[rr] != (u16)(ox + wd * xs)))
						row_span((u32)rr, ra, (u32)ox, (u32)(ox + wd * xs), bgpx);
					if (nb) { row_put(ra + (u32)((ox + jx * xs) * bpp), src, nb); rnd_rows++; }
					else if (ham) out_rgb(ra, ox, wd, xs, Lh);
					else out_line(ra, ox + jx * xs, jn, xs, Li, pal);
					ROW_MARK(rr);
				}
#undef M16_AT
			}
			pfq = 0;                                         /* set only in the test above (pfl) */
		}
		if (band && out) { rnd_bandclk += clk_since(tb, kb); rnd_bandrows += (u32)(rowe - row); }
	next:
		for (p = 0; p < (u32)planes; p++) pt[p] += (p & 1) ? adv2 : adv1;
	}
	if (!pass) {
		/* the rows moved under the same row mapping (else a full redraw), then the second pass from the frame's start */
		int mp[6];

		mp[0] = vfirst; mp[1] = hfirst; mp[2] = hl; mp[3] = oy; mp[4] = ys; mp[5] = shf;
		for (i = 0; i < 6 && mp[i] == lmap[i]; i++) ;
		/* the moved lines keep their row signatures (scr_move): the new layout's pages listed anew, its signatures
		 * not made unknown (pg_frame) */
		if (i < 6 || vfirst < 0 || (kk = scr_move(rsg, lr_cur, mp, bgpx, map_key != 0)) == ~0u) { sc = 0; full = 1; rnd_full++; }
		else {
			rnd_scrrows += kk;
			if (map_key) { map_key = sig_add(sig, (u32)shf + 1); rsg->pl_ok = 0; }
			rnd_scroll++;
		}

		for (i = 0; i < 256; i++) r[i] = CR(i * 2);
		for (p = 0; p < 8; p++) pt[p] = ((u32)r[(0xE0 >> 1) + 2 * p] << 16) | r[(0xE2 >> 1) + 2 * p];
		e = 0; lay = 0; lm_next = 0; dhv = 0; vfirst = -1; dmac = dmacon;
	}
	}
	rnd_lineclk += clk_since(tc, kc);
	if (mb && rsg->rec) rsg->pl_ok = rsg->pl_n <= PL_MAX;       /* the layout's pages listed */
	if (recd) lr_cur ^= 1;
	rec_ok = recd || (!full && rec_ok);
	lmap[0] = vfirst; lmap[1] = hfirst; lmap[2] = hl; lmap[3] = oy; lmap[4] = ys; lmap[5] = shf;
	for (i = 0; i < MAXROWS / 32; i++) {
		u32 gone = full ? rows_shown[i] & ~rows_now[i] : 0, k;
		for (k = 0; gone; k++, gone >>= 1) if (gone & 1) fill_rows(i * 32 + k, i * 32 + k + 1, bgpx);
		rows_shown[i] = full ? rows_now[i] : rows_shown[i] | rows_now[i];
		rows_now[i] = 0;
	}
	if (ovl_on) ovl_draw(bgpx, s_bg24);
	CW(0x00E) = (u16)(spr_clx | 0x8000);             /* CLXDAT: this frame's collisions (sprite.c) */
	(void)ys; (void)oy;
}

/* ---- diagnostic table (diag.h): cells of this file and the parts the other files export ---- */
_Static_assert(sizeof(struct ciat) == sizeof(struct dx_ciat) && __builtin_offsetof(struct ciat, last) == __builtin_offsetof(struct dx_ciat, last)
               && __builtin_offsetof(struct ciat, lat) == __builtin_offsetof(struct dx_ciat, lat), "struct ciat layout (diag.h)");
#ifndef RELEASE
static const u32 blog_size = BLOG_SIZE;          /* the RAM log exists in development builds only */
#endif
extern volatile u8 dev_lock;
static const struct dx_ent dx_vecs[] = {
	DX_V(D_FRAMES, frames_c, DG_RENDER), DX_V(D_TICKS, ticks_c, DG_RENDER), DX_V(D_RENDERS, renders, DG_RENDER),
	DX_V(D_RND_CLK, rnd_clk, DG_RENDER), DX_V(D_RND_ROWS, rnd_rows, DG_RENDER), DX_V(D_RND_FULL, rnd_full, DG_RENDER),
	DX_V(D_RND_MAX, rnd_max, DG_RENDER), DX_V(D_RND_COPCLK, rnd_copclk, DG_RENDER), DX_V(D_RND_LINECLK, rnd_lineclk, DG_RENDER),
	DX_V(D_RND_BANDROWS, rnd_bandrows, DG_RENDER), DX_V(D_RND_BANDCLK, rnd_bandclk, DG_RENDER), DX_V(D_RND_SPRLINES, rnd_sprlines, DG_RENDER),
	DX_V(D_RND_BAND, rnd_band, DG_RENDER), DX_V(D_RND_MPAGES, rnd_mpages, DG_RENDER), DX_V(D_RND_MLINES, rnd_mlines, DG_RENDER),
	DX_V(D_RND_SCROLL, rnd_scroll, DG_RENDER), DX_V(D_RND_SCRROWS, rnd_scrrows, DG_RENDER),
	{ D_MOVE16, 4, 1, (unsigned int)&M16_OFF, 0, DG_RENDER }, DX_V(D_RENDER_DIV, render_div, DG_RENDER), DX_V(D_CLUT_MODE, clut_mode, DG_RENDER),
	DX_V(D_CLUT_OWN, clut_own, DG_RENDER), DX_V(D_CLUT_DIRECT, clut_direct, DG_RENDER), DX_V(D_FB, fb, DG_RENDER),
	DX_V(D_FBROW, fbrow, DG_RENDER), DX_V(D_FBW, fbw, DG_RENDER), DX_V(D_FBH, fbh, DG_RENDER), DX_V(D_FBDEPTH, fbdepth, DG_RENDER),
	DX_V(D_COP_C2, cop_c2, DG_RENDER), DX_V(D_LASTCOP, lastcop, DG_RENDER), DX_V(D_LASTC2, lastc2, DG_RENDER),
	DX_V(D_LASTCON, lastcon, DG_RENDER), DX_V(D_LASTN, lastn, DG_RENDER), DX_V(D_FIRSTP, s_firstp, DG_RENDER),
	DX_V(D_LASTP, s_lastp, DG_RENDER), DX_V(D_HAM, s_ham, DG_RENDER), DX_V(D_MULTI, s_multi, DG_RENDER), DX_V(D_SFM, s_sfm, DG_RENDER),
	DX_V(D_DIRECT, last_direct, DG_RENDER), DX_V(D_EHB, pal_ehb, DG_RENDER), DX_V(D_GFXBASE, gfx_base, DG_RENDER),
	DX_V(D_VPOS, vpos_c, DG_RENDER), DX_V(D_DISP_SR, disp_sr, DG_RENDER), DX_V(D_RTG_OFF, rtg_off, DG_RENDER),
	DX_V(D_HAVE_HW, have_hw, DG_SYS), DX_V(D_DUAL_SCC, dual_scc, DG_SYS), DX_V(D_CONS_OFF, cons_off, DG_SYS),
	DX_V(D_SCC_BASE, scc, DG_SYS), DX_V(D_RAM_SIZE, ram_size, DG_SYS), DX_V(D_FAST_LIMIT, fast_limit, DG_SYS),
	DX_V(D_EXC_COUNT, exc_count, DG_SYS), DX_A(D_MACIRQ, macirq_count, DG_SYS), DX_V(D_L5, l5_c, DG_SYS),
	DX_A(D_IRQ_UNEXP, irq_unexp, DG_SYS), DX_V(D_VBR_AMIGA, vbr_amiga, DG_SYS),
	DX_P(D_ISTACK, istack, DG_SYS), DX_V(D_ISTACK_DEEP, ist_deep, DG_SYS), DX_V(D_ISTACK_OVER, ist_over_c, DG_SYS),
	DX_V(D_ALINE_N, aline_n, DG_SYS), DX_V(D_ALINE_SITES, aline_sites, DG_SYS), DX_P(D_FN_ALINE, aline_site, DG_FUNC),
#ifndef RELEASE
	DX_A(D_ISTACKM_REENT, ist_reent, DG_SYS),
#endif
	DX_V(D_ASC_IRQ_ST, asc_irq_st, DG_SYS), DX_V(D_ASC_DEAD, asc_dead, DG_SYS), DX_V(D_DEV_LOCK, dev_lock, DG_SYS),
	DX_A(D_CK, ck, DG_MEM), DX_V(D_CK_N, ck_n, DG_MEM), DX_A(D_RES_LO, res_lo, DG_MEM), DX_A(D_RES_HI, res_hi, DG_MEM),
	DX_V(D_RES_N, res_n, DG_MEM),
	DX_S(D_CIA_TA_A, ta_a, DG_CIA), DX_S(D_CIA_TB_A, tb_a, DG_CIA), DX_S(D_CIA_TA_B, ta_b, DG_CIA), DX_S(D_CIA_TB_B, tb_b, DG_CIA),
	DX_V(D_CIA_MASK_A, mask_a, DG_CIA), DX_V(D_CIA_MASK_B, mask_b, DG_CIA), DX_V(D_CIA_PEND_A, pend_a, DG_CIA),
	DX_V(D_CIA_PEND_B, pend_b, DG_CIA), DX_V(D_CIA_DELIV_A, deliv_a, DG_CIA), DX_V(D_CIA_DELIV_B, deliv_b, DG_CIA),
	DX_V(D_KEYS_DELIVERED, keys_delivered, DG_CIA), DX_V(D_T2_ACC, t2_acc, DG_CIA), DX_V(D_CIA_ACC, cia_acc, DG_CIA),
#ifndef RELEASE
	DX_P(D_BLOG_BUF, blog_buf, DG_LOG), DX_V(D_BLOG_POS, blog_pos, DG_LOG), DX_V(D_BLOG_SIZE, blog_size, DG_LOG),
#endif
};
extern const struct dx_part dx_part_chip, dx_part_paula, dx_part_audio, dx_part_serial, dx_part_adb, dx_part_scsi;
struct dx_tab dx_tab;
static void dx_fill(void)
{
	dx_tab.part[0].ent = dx_vecs; dx_tab.part[0].n = DX_N(dx_vecs);
	dx_tab.part[1] = dx_part_chip; dx_tab.part[2] = dx_part_paula; dx_tab.part[3] = dx_part_audio;
	dx_tab.part[4] = dx_part_serial; dx_tab.part[5] = dx_part_adb; dx_tab.part[6] = dx_part_scsi;
	dx_tab.nparts = 7; dx_tab.version = DX_VERSION; dx_tab.magic = DX_MAGIC;
}
