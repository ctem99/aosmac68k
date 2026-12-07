/* Hardware probe: level 7 interrupt counter (HWProbe NMI [SECS=n]), analysis/gap-plan.md H4 (possibilities.md
 * section 5 question 7, A5; docs/diagnostics.md "PDMA, EASC and NMI sets").
 * The interrupt button of the Quadra 700 and 800 (front panel) raises the NMI, level 7 in both GLUE mappings
 * (possibilities.md section 1: cart/vecs.c, qemu hw/m68k/q800-glue.c). The cartridge passes the level 7 autovector
 * on to slot 31 of the Amiga table and counts it (vecs.c exc_report, diag.h D_IRQ_UNEXP[7]); the set puts its own
 * handler there (rt.S nmi_h: counts, keeps the stacked SR and format/vector word) for two windows of n seconds
 * (15): the interrupt button, then Command-Power (an NMI from the keyboard is unverified on this model:
 * possibilities.md section 1, [NMIKEY]), and puts the previous handler back.
 * Edge or level: the M68040 takes level 7 on each transition from a lower level, and again when the mask drops
 * from 7 (RTE, MOVE to SR) while the request is still at 7 (M68040 UM 8.2.9 "Interrupt Exception", page 8-12); qemu
 * (target/m68k/op_helper.c m68k_cpu_exec_interrupt) takes any pending level above the mask. A request held while
 * the button is down is therefore taken again after every RTE for as long as it is held: many entries in one
 * burst (qemu's monitor command "nmi" holds it 100 ms of its virtual clock, q800-glue.c glue_nmi, but the storm of
 * entries delays the release timer: about 6 s of VIA1 timer 2 in the test); a pulse gives one entry. The E-clock and
 * the extension's tick stand still during a storm (the tick's level 6 is never taken). A burst is
 * the entries less than 50 ms apart as the main loop sees them; its length is the VIA1 timer 2 time between
 * entries that followed each other with no pass of the loop between them (rt.S nmi_h), i.e. how long the level was
 * taken again after each RTE (M68040 UM: a level 7 held while the mask drops from 7 is taken again). */
#include "hwp.h"

extern void nmi_h(void);
extern volatile u32 nmi_n, nmi_span;
extern volatile u16 nmi_sr, nmi_fv, nmi_t2;
extern volatile u8 nmi_mark;

struct ev { u32 us, n, span; };
#define NEV 64

static void phase(int p, u32 secs, u32 fq)
{
	static struct ev ev[NEV];
	u32 nev = 0, last = nmi_n, n0 = nmi_n, c0 = dx_get(D_IRQ_UNEXP, 7), i, b, us;
	u64 e0;
	P(p ? S_NM_ASK2 : S_NM_ASK1, secs);
	out_flush();
	nmi_span = 0; nmi_mark = 1; nmi_t2 = via_t2();
	e0 = eclock(0);
	for (;;) {
		u32 n = nmi_n;
		us = (u32)((eclock(0) - e0) * 1000000u / fq);
		if (n != last) {
			if (nev < NEV) { ev[nev].us = us; ev[nev].n = n - last; ev[nev].span = nmi_span; }
			nev++; last = n;
		}
		nmi_mark = 1;
		if (us >= secs * 1000000u || brk()) break;
	}
	last = nmi_n;
	P(S_NM_SUM, p + 1, last - n0, dx_get(D_IRQ_UNEXP, 7) - c0, nev);
	for (i = 0, b = 0; i < nev && i < NEV; b++) {
		u32 j = i, cnt = ev[i].n, held;
		while (j + 1 < nev && j + 1 < NEV && ev[j + 1].us - ev[j].us < 50000u) { j++; cnt += ev[j].n; }
		held = (u32)(((u64)(ev[j].span - (i ? ev[i - 1].span : 0)) * 1000000u) / VIA_HZ);
		P(S_NM_BURST, b + 1, ev[i].us / 1000000u, ev[i].us / 1000u % 1000u, cnt, held / 1000u, held % 1000u);
		i = j + 1;
	}
	if (nev > NEV) P(S_NM_MORE, nev - NEV);
}

void set_nmi(void)
{
	u32 secs = O.secs ? O.secs : 15, tab, old, fq, done;
	head(S_NM_TITLE);
	if (!dx_ok() || !dx_find(D_VBR_AMIGA) || !dx_find(D_IRQ_UNEXP)) { notdone(S_NOT_RUN, S_NM_O, T(S_R_NODIAG)); return; }
	eclock(&fq);
	if (!fq) { notdone(S_NOT_RUN, S_NM_O, T(S_PD_R_NOTIMER)); return; }
	tab = dx_get(D_VBR_AMIGA, 0);
	old = R32(tab + 0x7C);
	P(S_NM_TAB, tab, old, dx_get(D_IRQ_UNEXP, 7));
	nmi_n = 0; nmi_sr = 0; nmi_fv = 0;
	Disable();
	R32(tab + 0x7C) = (u32)nmi_h;
	Enable();
	phase(0, secs, fq);
	if (!brk()) phase(1, secs, fq);
	Disable();
	done = R32(tab + 0x7C) == (u32)nmi_h;
	if (done) R32(tab + 0x7C) = old;
	Enable();
	if (nmi_n) P(S_NM_FRAME, nmi_sr, (nmi_sr >> 8) & 7, nmi_fv >> 12, nmi_fv & 0xFFF);
	if (done) P(S_NM_BACK, old);
	else notdone(S_NOT_RESTORED, S_NM_O_VEC, T(S_NM_R_CHANGED), R32(tab + 0x7C));
}
