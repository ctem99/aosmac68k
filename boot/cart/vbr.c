/* Private vector table (68040 VBR) of the cartridge.
 *
 * The Mac's interrupts reach the CPU through the same autovectors as the Amiga levels (GLUE A/UX
 * mapping: VIA1 level 6, sound chip 5, SONIC 3, SCC 4, VIA2 2), and an access fault and a trace
 * carry the custom-chip and CIA write trap (chip.c). A program that takes the machine over writes
 * its own handlers into the vectors ($6C for its vertical blank, $78 for CIA-B, ...); a handler of
 * its own at $78 took the VIA1 tick, never acknowledged it, and the machine hung (Laser Squad).
 * So the CPU runs on a table of its own, vbr_tab, and programs see "the Amiga table":
 *  - vbr_amiga: the Amiga table, address 0 (what VBR is on a 68000), or the table a program moved
 *    VBR to (adopted, below). Programs write their vectors there.
 *  - vbr_tab: the CPU's table. Slots of the cartridge (vecs.c install_diag, chip.c mmu_enable,
 *    vecs_init): access fault (2) and trace (9) for the write trap, Line-A (10) for the Line-A sites
 *    (cart.S aline_hook, below), the diagnostics hook on the
 *    error vectors (3-8, 10 through aline_hook, 11, 14, 24; it reports an exception only when the Amiga table still
 *    holds exec's handler for it, then goes on to that slot), the Mac interrupt levels (4, the
 *    SCC; 5; 6; and, on the real Mac, 1-3). Every other slot is a stub that jumps to the same slot of the Amiga
 *    table, with the exception frame as the CPU made it.
 *  - Amiga interrupt level n (vecs_service, cart.S l6_handler): while the Amiga table holds at
 *    $60 + 4n the handler it had at start (exec's), the interrupt goes into exec's IntVects as
 *    exec's handler would take it; when a program put its own handler there, that handler is
 *    entered as the CPU would enter it: the exception frame with vector offset $60 + 4n, the SR of
 *    the interrupted code stacked, the IPL of the level.
 *  - Writes into vbr_tab (a program that reads VBR with MOVEC and writes $6C(VBR)): the page is
 *    write protected (chip.c), and every long written goes into the same slot of the Amiga table;
 *    vbr_tab keeps its value. A value written back that is the cartridge's own for that slot (a
 *    program restoring what it read) puts back the handler the Amiga table had at start.
 *  - A program that moves VBR to a table of its own (MOVEC to VBR; 68040.library does it with a
 *    copy of the table it found): the next VIA1 tick (vecs_service1) adopts that table as the Amiga
 *    table and sets VBR back to vbr_tab; slots of the new table that hold the cartridge's values
 *    get the previous Amiga table's handlers. The tick needs the program's table to send level 6
 *    to the cartridge (a copy does); a new table with a handler of its own at $78 is not caught
 *    (MOVEC cannot be trapped).
 * Hooks for programs that manage vectors themselves (vecs.h): vbr_amiga (the Amiga table),
 * vbr_adopt(table), vbr_ours(slot, value), vbr_get/vbr_put (slot n of the Amiga table).
 *
 * VBR 0 (a program running on the table at address 0 itself: WHDLoad with NoVBRMove sets VBR to 0
 * for the installed program, and checks at every resload call that it stays 0, so it cannot be moved
 * back): the CPU then takes every exception through page 0. The slots the cartridge needs there
 * (access fault 2, trace 9, Line-A 10, the Mac interrupt levels) are guarded (vbr_guard_low): page 0 is write
 * protected while VBR is 0 (chip.c custom_rmode), those cells keep the cartridge's handlers, and a long a program writes into one
 * of them goes into vbr_low, the Amiga view of the slot, for the state it was written in ([0] VBR on
 * vbr_tab, [1] VBR at 0). A write of the cartridge's own value changes nothing: WHDLoad swaps the low
 * chip memory between the operating system and the installed program (both directions, after
 * loading VBR), and writes back what it read, which in guarded cells is the cartridge's handler;
 * each state keeps its own handlers that way. Other cells of page 0 take writes as they come. A tick
 * that finds VBR at 0 leaves it there (vecs_service1).
 * Cost in normal use: none. Kickstart 40.063 puts the chip RAM MemHeader at $1000 and ExecBase into
 * the $C00000 memory, so page 0 holds the vectors only; the test suite's runs (Workbench, MultiView,
 * serial transfer, HWProbe) take one fault there, exec's clear of $0 at boot. */
#include "vecs.h"

/* vbr_tab: a page placed by cart/link.ld (outside .bss), write protected as a whole, filled by vbr_init at each
 * cold start: the 256 slots (bytes 0-1023), the Line-A site set (AL_SET, 2 KB, below) and vbr_exec_tab (VBR_EXEC,
 * the last 1 KB), so that nothing but the cartridge, through vbr_w, writes them */
volatile u32 *vbr_w = vbr_tab;          /* writable view: vbr_tab, or its alias once the MMU is on (chip.c) */
volatile u32 *vbr_amiga = 0;            /* the Amiga table */
u32 vbr_init_tab[256];                  /* the Amiga table's handlers at start, then at adoption */
u32 vbr_fault_c;
u32 istack[IST_SIZE / 4] __attribute__((aligned(16)));   /* the handlers' own stack (cart.S ISTACK) */
extern u8 vbr_stubs[];                  /* cart.S: 10 bytes per slot */

static u32 stub(int n) { return (u32)vbr_stubs + 10 * (u32)n; }
int vbr_ours(int n, u32 v) { return v == stub(n) || v == vbr_w[n]; }

u8 vbr_guard[256];                      /* guarded slot of page 0: its index in vbr_low + 1 (cart.S vbr_common) */
u32 vbr_low[2][16];                     /* Amiga view of the guarded slots: [0] VBR on vbr_tab, [1] VBR 0 */
volatile u32 *vbr_low_w;                /* writable alias of page 0 once it is guarded (chip.c) */
static u8 low_slot[16], low_n;
static int vbr_at0(void) { u32 v; __asm__ volatile("movec %%vbr, %0" : "=d"(v)); return v == 0; }

/* slot n of the Amiga table */
/* page 0 is write protected only on VBR 0 (chip.c custom_rmode); on vbr_tab a guarded cell takes
 * a program's write itself, and reads as vbr_low[0] while it holds the cartridge's handler */
u32 vbr_get(int n)
{
	if (!vbr_amiga && vbr_guard[n]) {
		u32 v;
		if (vbr_at0() || !vbr_low_w) return vbr_low[vbr_at0()][vbr_guard[n] - 1];
		v = vbr_low_w[n];
		return vbr_ours(n, v) ? vbr_low[0][vbr_guard[n] - 1] : v;
	}
	return vbr_amiga[n];
}
void vbr_put(int n, u32 v)
{
	if (!vbr_amiga && vbr_guard[n] && (vbr_at0() || !vbr_low_w)) vbr_low[vbr_at0()][vbr_guard[n] - 1] = v;
	else if (!vbr_amiga && vbr_low_w) vbr_low_w[n] = v;
	else vbr_amiga[n] = v;
}

/* Guard the cartridge's slots of page 0 (after they are set in vbr_tab and the MMU is on): their
 * cells get the cartridge's handlers, the values they held (exec's) become the Amiga view of both
 * states. alias = writable view of page 0. */
void vbr_guard_low(volatile u32 *alias)
{
	static const u8 own[] = { 2, 9, 10, 25, 26, 27, 28, 29, 30 };
	u32 i;
	for (i = 0; i < sizeof own; i++) {
		int n = own[i];
		if (vbr_w[n] == stub(n)) continue;
		vbr_low[0][low_n] = vbr_low[1][low_n] = alias[n];
		low_slot[low_n++] = (u8)n;
		vbr_guard[n] = (u8)low_n;
		alias[n] = vbr_w[n];
	}
	vbr_low_w = alias;
}

/* VBR 0 begins (chip.c custom_rmode, before page 0 is write protected): values programs wrote into
 * the guarded cells meanwhile become the Amiga view of VBR on vbr_tab, the cells get the
 * cartridge's handlers */
void vbr_low_enter(void)
{
	int i;
	if (!vbr_low_w) return;
	for (i = 0; i < low_n; i++) {
		int n = low_slot[i];
		u32 v = vbr_low_w[n];
		if (v == vbr_w[n]) continue;
		if (!vbr_ours(n, v)) vbr_low[0][i] = v;
		vbr_low_w[n] = vbr_w[n];
	}
}

/* after a write into page 0 (in the cells now): guarded cells get the cartridge's handlers back, the
 * value written goes into the Amiga view of the current state. Returns 1 when VBR is 0. */
int vbr_low_fix(void)
{
	int s = vbr_at0(), i;
	for (i = 0; i < low_n; i++) {
		int n = low_slot[i];
		u32 v = vbr_low_w[n];
		if (v == vbr_w[n]) continue;
		vbr_low_w[n] = vbr_w[n];
		if (!vbr_ours(n, v)) vbr_low[s][i] = v;
	}
	return s;
}

/* WHDLoad with NoVBRMove sets VBR 0 for the installed program and reads it back at every resload call.
 * On VBR 0 the CPU takes every exception through page 0, so the cartridge's slots there must be guarded
 * by write protection, and an exception frame stacked into page 0 (WHDLoad's Kickstart emulation: its
 * supervisor stack at $400) then faults while it is stacked and halts the CPU. So VBR 0 is virtual
 * under WHDLoad: the first time the cartridge finds VBR 0 (the tick, or a write into page 0 on VBR 0),
 * WHDLoad's MOVEC to and from VBR around that code (+-96 KB: $4E7A/$4E7B with control register $801)
 * become MOVEC with control register $FFF, which a 68040 rejects as an illegal instruction (M68040 UM
 * MOVEC: unimplemented control registers); cart.S movec_hook carries them out on vbr_virt (vbr_movec).
 * The CPU stays on vbr_tab, the program sees VBR 0 and page 0 as its vector table (vbr_amiga 0, the
 * cells writable, chip.c low_open), the custom page traps reads as for VBR 0 (chip.c custom_rmode). A
 * MOVEC of another value to VBR ends it: the Amiga table the system had (vbr_os) again. */
u8 vbr_virt0;                           /* a program runs on the virtual VBR 0 */
volatile u32 *vbr_os;                   /* the Amiga table before VBR 0 */
u32 vbr_movec_c, vbr_patched_c;
#define MOVEC_VIRT 0x0FFF
int vecs_ram_addr(u32 a), vecs_prog_ram(u32 a);
/* the running task is WHDLoad: its name or, for a CLI process, its command name ends in "WHDLoad"
 * (exec/tasks.i ln_Name 10, dos/dosextens.h pr_CLI 172, cli_CommandName 16) */
static int ends_whd(const volatile u8 *s, u32 n)
{
	static const char w[] = "whdload";
	u32 i;
	if (n < 7) return 0;
	for (i = 0; i < 7; i++) if ((s[n - 7 + i] | 0x20) != w[i]) return 0;
	return 1;
}
static int is_whdload(void)
{
	u32 eb = *(volatile u32 *)4, t, s, n, cli;
	if (!vecs_ram_addr(eb)) return 0;
	t = *(volatile u32 *)(eb + 0x114);
	if (!vecs_ram_addr(t)) return 0;
	s = *(volatile u32 *)(t + 10);
	if (vecs_ram_addr(s)) { for (n = 0; n < 64 && *(volatile u8 *)(s + n); n++) ; if (ends_whd((volatile u8 *)s, n)) return 1; }
	if (*(volatile u8 *)(t + 8) != 13) return 0;
	cli = *(volatile u32 *)(t + 172) << 2;
	if (!cli || !vecs_ram_addr(cli)) return 0;
	s = *(volatile u32 *)(cli + 16) << 2;
	return s && vecs_ram_addr(s) && ends_whd((volatile u8 *)(s + 1), *(volatile u8 *)s);
}
int vbr_whd_patch(u32 anchor)
{
	u32 a, lo, hi, ok = 0;
	int n = 0;
	if (anchor < 0x1000 || anchor >= 0x00F00000 || !vecs_prog_ram(anchor) || !is_whdload()) return 0;
	lo = (anchor > 0x19000 ? anchor - 0x18000 : 0x1000) & ~1u;
	hi = anchor + 0x18000 < 0x00F00000 ? anchor + 0x18000 : 0x00F00000;
	for (a = lo; a + 4 <= hi; a += 2) {
		u16 w;
		/* a page of a program's RAM: the block's read-only view (memmap.h MMX_VIEW, 1 MB above the
		 * start of fast RAM) holds the cartridge's own MOVEC to VBR, and a write there faults
		 * (WHDLoad loaded at the top of the fast RAM below it, Alien Breed 3D) */
		if (a == lo || !(a & 0xFFF)) ok = vecs_prog_ram(a) && vecs_prog_ram(a | 0xFFF);
		if (!ok) continue;
		w = *(volatile u16 *)a;
		if ((w & 0xFFFE) == 0x4E7A && (*(volatile u16 *)(a + 2) & 0x0FFF) == 0x0801) {
			*(volatile u16 *)(a + 2) |= MOVEC_VIRT;
			n++;
		}
	}
	if (n) __asm__ volatile("nop\n\tcpusha %%bc\n\tnop" ::: "memory");
	vbr_patched_c += (u32)n;
	return n;
}
static void virt_on(void)
{
	if (vbr_amiga) vbr_os = vbr_amiga;
	vbr_amiga = 0;
	vbr_virt0 = 1;
	low_open();
	custom_rmode(1);
}
/* VBR is 0 (a MOVEC not patched yet); anchor: an address in the code that set it. 1 when the
 * program now runs on the virtual VBR 0, with VBR on vbr_tab. */
int vbr_whd_enter(u32 anchor)
{
	int i, n = vbr_whd_patch(anchor);
	if (!n) n = vbr_whd_patch(*(volatile u32 *)0x10);   /* its illegal-instruction handler (vector 4) */
	if (!n || !vbr_low_w) return 0;
	for (i = 0; i < low_n; i++)                      /* the program's values of the guarded cells */
		if (vbr_ours(low_slot[i], vbr_low_w[low_slot[i]])) vbr_low_w[low_slot[i]] = vbr_low[1][i];
	__asm__ volatile("movec %0, %%vbr" :: "d"((u32)vbr_tab));
	virt_on();
	puts_("[vecs] VBR 0 virtual: "); dec_((u32)n); puts_(" MOVEC to/from VBR rerouted near $"); hex(anchor, 8); puts_("\n");
	return 1;
}
/* cart.S movec_hook: regs = d0-d7/a0-a6 of the program, the exception frame (format 0) behind them */
void vbr_movec(u32 *regs)
{
	u32 frame = (u32)regs + 60, pc = *(volatile u32 *)(frame + 2), v;
	u16 op = *(volatile u16 *)pc;
	int rn = *(volatile u16 *)(pc + 2) >> 12;
	vbr_movec_c++;
	if (op == 0x4E7A) {                              /* MOVEC VBR,Rn */
		__asm__ volatile("movec %%vbr, %0" : "=d"(v));
		if (rn < 15) regs[rn] = vbr_virt0 ? 0 : v;
	} else {                                         /* MOVEC Rn,VBR */
		v = rn < 15 ? regs[rn] : frame + 8;
		if (!v) { if (!vbr_virt0) virt_on(); }
		else {
			if (vbr_virt0) { vbr_virt0 = 0; vbr_amiga = vbr_os; custom_rmode(0); }
			if (v != (u32)vbr_tab) __asm__ volatile("movec %0, %%vbr" :: "d"(v));   /* adopted by the next tick */
		}
	}
	*(volatile u32 *)(frame + 2) = pc + 4;
}

void vbr_init(void)
{
	int n;
	vbr_amiga = 0;
	for (n = 0; n < 256; n++) { vbr_tab[n] = stub(n); vbr_init_tab[n] = vbr_exec_tab[n] = vbr_amiga[n]; }
	for (n = AL_SET / 4; n < AL_SET / 4 + 2 * AL_N; n++) vbr_tab[n] = 0;    /* no Line-A sites */
	aline_sites = 0;
}

/* Line-A sites (analysis/gap-plan.md G5a; cart.S aline_hook, docs/cartridge.md "Line-A sites"). A site is a write
 * "move.w/move.l Dn/An/#imm/d16(As),d16(Am)" or "...,abs.l" whose opcode word became an A-line word $A000-$A7FF (bits
 * 2-0 Am, 6-3 the source register, D0-D7 0-7 and A0-A7 8-15, 7 an immediate source, 8 long, 9 abs.l, 10 a d16(As)
 * source with As in bits 5-3, G5b); its extension words stay, so the instruction keeps its length. Kickstart's sites
 * (vecs.c ks_aline) are not in the set: the handler takes an A-line word in the image as one. The set: AL_N entries of two longs in vbr_tab's page behind the
 * 256 slots (write protected like them; the cartridge writes through vbr_w), {pc, A-line word << 16 | the original
 * opcode word}, at (pc >> 1 ^ pc >> 9) & (AL_N - 1) or the next free one after it; 0 is an empty entry, AL_GONE a
 * removed site (a search goes on past it). Emptied at every cold start (vbr_init). */
#define AL_GONE 1u
u32 aline_n, aline_sites;               /* writes carried out by cart.S aline_hook; sites in the set */
u16 al_word(u16 op)
{
	u32 w = (op >> 12) == 2 ? 0x100 : 0, dm = (op >> 6) & 7, dr = (op >> 9) & 7, sm = (op >> 3) & 7, sr = op & 7;
	if ((op >> 12) != 2 && (op >> 12) != 3) return 0;        /* MOVE.L, MOVE.W */
	if (dm == 5) w |= dr;                                      /* d16(Am) */
	else if (dm == 7 && dr == 1) w |= 0x200;                   /* abs.l */
	else return 0;
	if (sm <= 1) w |= (sm * 8 + sr) << 3;                      /* Dn, An */
	else if (sm == 5) w |= 0x400 | sr << 3;                    /* d16(As) */
	else if (sm == 7 && sr == 4) w |= 0x80;                    /* #imm */
	else return 0;
	return (u16)(0xA000 | w);
}
/* the MOVE whose A-line word w is (al_word's inverse; vecs.c ks_aline reads Kickstart's original words back) */
u16 al_orig(u16 w)
{
	u32 op = w & 0x100 ? 0x2000 : 0x3000;
	op |= w & 0x200 ? 0x03C0 : (w & 7u) << 9 | 0x140;
	op |= w & 0x400 ? 0x28 | ((w >> 3) & 7) : w & 0x80 ? 0x3C : (w >> 3) & 15;
	return (u16)op;
}
/* u32 aline_site(pc, on), supervisor mode (diag.h D_FN_ALINE): on = 1 makes the write at pc a site, 0 puts its
 * opcode word back. 1 done (or already so), 0 not: not a form above, not in RAM a program owns (vecs_prog_ram), the
 * opcode word the last word of a page (an A-line word there is not taken at once when the next page is not resident:
 * analysis/possibilities.md 1.1, M68040 UM 3.5), or the set full. Both caches pushed after a change. Kickstart's
 * sites have no entry (vecs.c ks_aline, analysis/gap-plan.md G5b; cart.S aline_hook takes an A-line word in the
 * image as one). */
COLD u32 aline_site(u32 pc, u32 on)
{
	volatile u32 *s = vbr_w + AL_SET / 4;
	volatile u16 *p = (volatile u16 *)pc;
	u32 k = ((pc >> 1) ^ (pc >> 9)) & (AL_N - 1), i, f = AL_N;
	u16 w;
	for (i = 0; i < AL_N && s[2 * k] && s[2 * k] != pc; i++, k = (k + 1) & (AL_N - 1))
		if (s[2 * k] == AL_GONE && f == AL_N) f = k;
	if (i < AL_N && s[2 * k] == pc) {
		if (on) return 1;
		if (*p == (u16)(s[2 * k + 1] >> 16)) *p = (u16)s[2 * k + 1];
		__asm__ volatile("nop\n\tcpusha %%bc\n\tnop" ::: "memory");
		s[2 * k] = AL_GONE;
		aline_sites--;
		return 1;
	}
	if (!on || (pc & 1) || (pc & 0xFFE) == 0xFFE || !vecs_prog_ram(pc) || !(w = al_word(*p))) return 0;
	if (f == AL_N) { if (i == AL_N) return 0; f = k; }
	s[2 * f + 1] = (u32)w << 16 | *p;
	s[2 * f] = pc;
	*p = w;
	__asm__ volatile("nop\n\tcpusha %%bc\n\tnop" ::: "memory");
	aline_sites++;
	return 1;
}

void vbr_set(int n, u32 handler) { vbr_w[n] = handler; }

/* Interrupt stack checks (analysis/pitfalls.md 4.5; docs/cartridge.md "Interrupt stack"). istack is filled
 * with IST_FILL at every cold start (vecs_early), before a handler runs on it. Its lowest IST_CANARY longs are
 * the canary: every 256th VIA1 tick (vecs_service1, 65 ms) compares the highest and the lowest of them, and
 * istack_check runs when one differs and at every 4096th tick (about 1 s). istack_check compares all of them; a changed canary is an
 * overflow, which has written over the data below istack (vbr.c's tables): counted (ist_over_c), logged, the
 * crash capture records it (crash.c crash_istack) and the canary is set again, so that the next one shows. The
 * deepest use (ist_deep, bytes) reaches from the top of istack down to the lowest long that no longer holds the
 * pattern, found from the last one down, a window of IST_WIN longs (1 KB) at a time: a scan of the whole 16 KB
 * every second cost the Paula mixer and renderer values of the speed set up to 13 %. A part of a frame that
 * stays unwritten (a local array) longer than the window can hide what lies below it. No MMU guard page below: a fault while the CPU stacks an exception frame is a double
 * bus fault and halts the 68040 until reset (M68040 UM 7.6.3), with no record. Development builds also report
 * the ISTACKM slots entered while in use (cart.S ist_reent). */
#define IST_WIN 256
u32 ist_deep, ist_over_c;
void istack_fill(void)
{
	u32 i;
	for (i = 0; i < IST_SIZE / 4; i++) istack[i] = IST_FILL;
}
void istack_check(u32 pc)
{
	u32 i, over = 0;
	u32 m = (IST_SIZE - ist_deep) / 4, lo;
	for (i = 0; i < IST_CANARY; i++) if (istack[i] != IST_FILL) over = 1;
	while (m) {                          /* the deepest use: down from the last mark, IST_WIN longs at a time */
		lo = m > IST_WIN ? m - IST_WIN : 0;
		for (i = lo; i < m && istack[i] == IST_FILL; i++) ;
		if (i == m) break;               /* the window below the mark still holds the pattern */
		m = i;                           /* the lowest long in it that does not */
	}
	ist_deep = IST_SIZE - 4 * m;
	if (over) {
		ist_over_c++;
		puts_("[istack] overflow: the canary at $"); hex((u32)istack, 8); puts_(" overwritten, pc $"); hex(pc, 8); puts_("\n");
		crash_istack(pc, (u32)istack, ist_deep);
		for (i = 0; i < IST_CANARY; i++) istack[i] = IST_FILL;
	}
#ifndef RELEASE
	{
		static u32 said;
		u32 n = ist_reent[0] + ist_reent[1] + ist_reent[2] + ist_reent[3] + ist_reent[4];
		if (n != said) {
			said = n;
			puts_("[istack] ISTACKM slot entered while in use: l6 "); hex(ist_reent[0], 4); puts_(" acc "); hex(ist_reent[1], 4);
			puts_(" trace "); hex(ist_reent[2], 4); puts_(" scc "); hex(ist_reent[3], 4); puts_(" aline "); hex(ist_reent[4], 4); puts_("\n");
		}
	}
#endif
}

/* a long v written by a program into slot n of vbr_tab (the slot holds the cartridge's value again) */
void vbr_wrote(int n, u32 v)
{
	vbr_put(n, vbr_ours(n, v) ? vbr_init_tab[n] : v);
}

/* the table t becomes the Amiga table */
void vbr_adopt(u32 t)
{
	volatile u32 *nt = (volatile u32 *)t;
	int n;
	for (n = 0; n < 256; n++) {
		if (vbr_ours(n, nt[n])) nt[n] = vbr_get(n);
		vbr_init_tab[n] = nt[n];
	}
	vbr_amiga = nt;
	puts_("[vecs] VBR moved by a program to $"); hex(t, 8); puts_(": adopted as the Amiga vector table\n");
}
