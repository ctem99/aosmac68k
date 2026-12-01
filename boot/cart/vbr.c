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
 *    vecs_init): access fault (2) and trace (9) for the write trap, the diagnostics hook on the
 *    error vectors (3-8, 10, 11, 14, 24; it reports an exception only when the Amiga table still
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
 * (access fault 2, trace 9, the Mac interrupt levels) are guarded (vbr_guard_low): page 0 is write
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

u32 vbr_tab[1024] __attribute__((aligned(4096)));   /* 256 slots used; the whole page is write protected */
volatile u32 *vbr_w = vbr_tab;          /* writable view: vbr_tab, or its alias once the MMU is on (chip.c) */
volatile u32 *vbr_amiga = 0;            /* the Amiga table */
u32 vbr_init_tab[256];                  /* the Amiga table's handlers at start, then at adoption */
u32 vbr_exec_tab[256];                  /* the Amiga table's handlers at start (exec's) */
u32 vbr_fault_c;
u32 istack[16384 / 4] __attribute__((aligned(16)));   /* the handlers' own stack (cart.S ISTACK) */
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
	static const u8 own[] = { 2, 9, 25, 26, 27, 28, 29, 30 };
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

void vbr_init(void)
{
	int n;
	vbr_amiga = 0;
	for (n = 0; n < 256; n++) { vbr_tab[n] = stub(n); vbr_init_tab[n] = vbr_exec_tab[n] = vbr_amiga[n]; }
}

void vbr_set(int n, u32 handler) { vbr_w[n] = handler; }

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
