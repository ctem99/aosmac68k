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
 *    holds exec's handler for it, then goes on to that slot), the Mac interrupt levels (5, 6
 *    and, on the real Mac, 1-4). Every other slot is a stub that jumps to the same slot of the Amiga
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
 * vbr_adopt(table), vbr_ours(slot, value). */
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
	vbr_amiga[n] = vbr_ours(n, v) ? vbr_init_tab[n] : v;
}

/* the table t becomes the Amiga table */
void vbr_adopt(u32 t)
{
	volatile u32 *nt = (volatile u32 *)t;
	int n;
	for (n = 0; n < 256; n++) {
		if (vbr_ours(n, nt[n])) nt[n] = vbr_amiga[n];
		vbr_init_tab[n] = nt[n];
	}
	vbr_amiga = nt;
	puts_("[vecs] VBR moved by a program to $"); hex(t, 8); puts_(": adopted as the Amiga vector table\n");
}
