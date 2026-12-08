/* crashtest: deliberate crashes for the crash capture (cart/crash.c, docs/diagnostics.md "Machine reports").
 * On the first boot of a Mac startup (HWINFO[13], the boot count, = 1), run from S:User-Startup with
 * "Run >NIL: crashtest":
 *  1. a child process executes ILLEGAL (vector 4): DOS's trap handler ends it with its requester;
 *     the report is written at once;
 *  1a. a child process ("crashtest A-line") executes the A-line word $A123, which is no Line-A site of the extension
 *     (cart/cart.S aline_hook, analysis/gap-plan.md G5a): it is reported ("[exc] vector 0A") and passed on to
 *     exec's handler as before, and the report is written at once;
 *  1b. a child process ("crashtest loop") writes the custom register $DFF1FE after putting that address into the
 *     extension's fault loop test cell (cart/diag.h D_LOOP_TEST, found through the diagnostic table at RTGINFO[15];
 *     development builds): the access fault is taken doing nothing and comes back, the fault-loop guard (cart/chip.c
 *     acc_fault_c) gives it up to exec, and the report, with its "Fault loop" line, is written at once;
 *  1c. this process writes over the lowest long of the canary at the bottom of the extension's interrupt stack
 *     (cart/diag.h D_ISTACK): the VIA1 tick finds it as it would an overflow (cart/vbr.c istack_check), sets it
 *     again, and the crash capture records an "Interrupt stack overflow" entry, written at once;
 *  2. a child process obtains macscsi.device's semaphore (device base + 34, cart/scsi.c struct dev)
 *     and divides by zero (vector 5): the bus stays held, so the report waits and is written by the
 *     VIA1 tick after 10 s;
 *  3. this process calls Alert($81000009) (dead end) in supervisor mode with the bus still held: the
 *     report waits, exec resets the machine, and the next start writes it.
 * On later boots it only logs. Progress goes to the debug console (RTGINFO[8]). Built by
 * "make crashtest", position independent, one hunk. LVOs: exec Forbid -132, Permit -138, FindName
 * -276, ObtainSemaphore -564, OpenLibrary -552, Alert -108; dos Delay -198, CreateNewProc -498;
 * tags dos/dostags.h (NP_Entry $800003EB, NP_Name $800003F4). */
typedef unsigned int u32;
#include "../cart/diag.h"
#define HWINFO ((volatile u32 *)0x00F7F000)
#define RTGINFO ((volatile u32 *)0x00F7F100)
static void say(const char *s) { if (RTGINFO[8]) ((void (*)(const char *))RTGINFO[8])(s); }

/* library call: lvo(base, offset, d0, d1, a0, a1) -> d0 */
u32 lvo(u32 base, int off, u32 d0, u32 d1, u32 a0, u32 a1);
__asm__(
"	.globl	lvo\n"
"lvo:	movem.l	%d2-%d7/%a2-%a6, -(%sp)\n"
"	move.l	48(%sp), %a6\n"
"	move.l	52(%sp), %d2\n"
"	move.l	56(%sp), %d0\n"
"	move.l	60(%sp), %d1\n"
"	move.l	64(%sp), %a0\n"
"	move.l	68(%sp), %a1\n"
"	jsr	0(%a6, %d2.l)\n"
"	movem.l	(%sp)+, %d2-%d7/%a2-%a6\n"
"	rts\n"
/* alert(number): exec Alert (LVO -108, number in d7) in supervisor mode, through Supervisor (LVO -30).
 * From user mode a dead-end Alert() takes the CPU with "move #$2700,sr" after pointing the privilege
 * violation vector at $20 to itself (alert.asm al_stackin); with 68040.library's table adopted as the
 * Amiga table that vector is not the one used, and DOS's requester follows instead of the reset. */
"	.globl	alert\n"
"alert:	movem.l	%d7/%a5-%a6, -(%sp)\n"
"	move.l	16(%sp), %d7\n"
"	move.l	4.w, %a6\n"
"	lea	1f(%pc), %a5\n"
"	jsr	-30(%a6)\n"
"	movem.l	(%sp)+, %d7/%a5-%a6\n"
"	rts\n"
"1:	jsr	-108(%a6)\n"
"	rte\n");
void alert(u32 num);
#define call(b, o, d0, d1, a0, a1) lvo((b), (o), (d0), (d1), (a0), (a1))

static void child_illegal(void)
{
	say("[crashtest] child 1: ILLEGAL\n");
	__asm__ volatile(".short 0x4AFC");
}

static void child_aline(void)
{
	say("[crashtest] child 1a: A-line word\n");
	__asm__ volatile(".short 0xA123");
}

/* the address of a diagnostic table cell (cart/diag.h), 0 when the build has none */
static volatile u32 *dx_cell(unsigned id)
{
	const struct dx_tab *t = (const struct dx_tab *)RTGINFO[DX_SLOT];
	u32 p, i;
	if (!t || t->magic != DX_MAGIC) return 0;
	for (p = 0; p < t->nparts && p < 8; p++)
		for (i = 0; i < t->part[p].n; i++)
			if (t->part[p].ent[i].id == id) return (volatile u32 *)t->part[p].ent[i].addr;
	return 0;
}

static void child_loop(void)
{
	volatile u32 *c = dx_cell(D_LOOP_TEST);
	if (!c) { say("[crashtest] loop: no fault loop test cell\n"); return; }
	say("[crashtest] loop: a write fault taken doing nothing\n");
	*c = 0x00DFF1FE;
	__asm__ volatile("move.w %%d0, 0x00DFF1FE" ::: "memory");
}

static void istack_canary(void)
{
	volatile u32 *c = dx_cell(D_ISTACK);
	if (!c) { say("[crashtest] istack: no interrupt stack in the diagnostic table\n"); return; }
	say("[crashtest] istack: the canary written over\n");
	*c = 0;
}

static void child_hold(void)
{
	u32 sys = *(volatile u32 *)4, dev;
	call(sys, -132, 0, 0, 0, 0);
	dev = call(sys, -276, 0, 0, sys + 350, (u32)"macscsi.device");
	call(sys, -138, 0, 0, 0, 0);
	if (!dev) { say("[crashtest] child 2: macscsi.device not found\n"); return; }
	call(sys, -564, 0, 0, dev + 34, 0);
	say("[crashtest] child 2: bus semaphore held, dividing by zero\n");
	__asm__ volatile("moveq #0, %%d1\n\tdivu.w %%d1, %%d0" ::: "d0", "d1", "cc");
}

static u32 spawn(u32 dos, void (*fn)(void), const char *name)
{
	u32 tags[5];
	tags[0] = 0x800003EB; tags[1] = (u32)fn; tags[2] = 0x800003F4; tags[3] = (u32)name; tags[4] = 0;
	return call(dos, -498, 0, (u32)tags, 0, 0);
}

int _start(void) __attribute__((section(".text.entry")));    /* offset 0: the load file's entry (mkhunk.py) */
int _start(void)
{
	u32 sys = *(volatile u32 *)4, dos;
	if (HWINFO[13] != 1) { say("[crashtest] later boot\n"); return 0; }
	dos = call(sys, -552, 0, 37, 0, (u32)"dos.library");
	if (!dos) return 20;
	say("[crashtest] step 1\n");
	spawn(dos, child_illegal, "crashtest child 1");
	call(dos, -198, 0, 150, 0, 0);
	say("[crashtest] step 1a\n");
	spawn(dos, child_aline, "crashtest A-line");
	call(dos, -198, 0, 150, 0, 0);
	say("[crashtest] step 1b\n");
	spawn(dos, child_loop, "crashtest loop");
	call(dos, -198, 0, 150, 0, 0);
	say("[crashtest] step 1c\n");
	istack_canary();
	call(dos, -198, 0, 150, 0, 0);
	say("[crashtest] step 2\n");
	spawn(dos, child_hold, "crashtest child 2");
	call(dos, -198, 0, 1500, 0, 0);         /* 30 s: the waiting report of step 2 is written after 10 s */
	say("[crashtest] step 3: Alert($81000009)\n");
	alert(0x81000009);
	return 0;
}
