/* Hardware probe: cache coherency (HWProbe COHERENCY), analysis/gap-plan.md H3, pitfalls.md R1 (C1, C2, C3);
 * docs/diagnostics.md "Coherency and FPU sets". Each case runs in supervisor mode at IPL 7 (rt.S coh_code,
 * coh_loop) on a 256-byte block of chip and of fast memory: code written as data through the data cache and run
 * with and without a push (C1), CACR written by MOVEC while a line is dirty (C2), a loop inside the first six
 * bytes of a half-line with the instruction cache off (C3). Each line gives what was read and what it means;
 * qemu has no cache model (every case reads as written). The answer decides the cache policy (pitfalls.md 4.1). */
#include "hwp.h"

struct coh { u32 line, cell, r[8]; };
struct cohl { u32 code, cacr, n; };

/* cache mode of the page of la from its page descriptor (4 KB pages) */
static const char *cmode(const u32 *r, u32 la)
{
	u32 d;
	if (!(r[1] & 0x8000) || (r[1] & 0x4000) || !(d = pdesc(r[6], la))) return T(S_CH_R_PT);
	switch ((R32(d) >> 5) & 3) {
	case 0: return T(S_CM_WT);
	case 1: return T(S_CM_CB);
	case 2: return T(S_CM_NCS);
	default: return T(S_CM_NC);
	}
}

void set_coher(void)
{
	static const u32 kind[2] = { MEMF_CHIP, MEMF_FAST };
	static const u16 kname[2] = { S_CO_CHIP, S_CO_FAST };
	static const u32 lcacr[2] = { 0, 0x80000000u };     /* both caches off; data cache only */
	u32 r[16], k, raw, b, i, j;
	struct coh c;
	struct cohl l;
	sv(cpu_regs, (u32)r);
	head(S_CO_TITLE);
	P(S_CO_CACR, r[0]);
	for (k = 0; k < 2 && !brk(); k++) {
		raw = AllocMem(256, kind[k]);
		if (!raw) { notdone(S_NOT_RUN, S_CO_O_MEM, T(S_R_NOMEM), T(kname[k])); continue; }
		b = (raw + 15) & ~15u;                           /* code line, cell at +32, loop at +64 */
		head(S_CO_H_MEM, T(kname[k]), b, cmode(r, b));
		c.line = b; c.cell = b + 32;
		mset(c.r, 0, sizeof c.r);
		sv(coh_code, (u32)&c);
		P(S_CO_C1A, c.r[0]);
		P(S_CO_C1B, c.r[1]);
		P(S_CO_C1C, c.r[2]);
		P(S_CO_C1D, c.r[3]);
		P(S_CO_C1E, c.r[4]);
		P(S_CO_C2A, c.r[5]);
		P(S_CO_C2B, r[0], c.r[6]);
		P(S_CO_C2C, c.r[7]);
		for (i = 0; i < 2; i++)
			for (j = 0; j < 2; j++) {
				l.code = b + 64 + j * 4;                 /* +0: inside the first six bytes of the half-line; +4: across it */
				l.cacr = lcacr[i];
				l.n = 999;
				P(S_CO_C3, l.cacr, j * 4, sv(coh_loop, (u32)&l), l.n, l.n);
			}
		FreeMem(raw, 256);
	}
	sv(cpu_regs, (u32)r);
	P(S_CO_BACK, r[0]);
}
