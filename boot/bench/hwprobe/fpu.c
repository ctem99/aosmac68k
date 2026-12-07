/* Hardware probe: FPU (HWProbe FPU), analysis/gap-plan.md H3, pitfalls.md R4 (F1, F2); docs/diagnostics.md
 * "Coherency and FPU sets". The MC68040 leaves the instructions of M68040 UM table 9-10 (FSIN, FCOS, FTAN, FATAN,
 * FETOX, FLOGN, FTWOTOX, FASIN and others) to software: each raises an unimplemented floating-point instruction
 * exception, vector 11 with a format $2 frame whose PC is the next instruction's (UM 9.6.1), which an FPSP
 * (68040.library on AmigaOS) emulates. The set runs twelve instructions (the hardware test's table, hwtest/cpu.c;
 * expected values computed on the host, 4 ulp for the emulated ones) twice under Disable: with slot 11 of the
 * Amiga table as found and its entries counted (rt.S fl_count), when 68040.library is loaded, and with the set's
 * own handler there (rt.S fl_skip), as without 68040.library: which instructions trap, the frame, the first long
 * of the FSAVE inside the handler; then the handler's own check with an F-line word that traps on both. FSAVE frames (UM 9.8): null $00, idle $41000000, unimplemented instruction
 * $41300000 (52 bytes), busy $41600000 (100 bytes). qemu computes every instruction in softfloat and never traps. */
#include "hwp.h"

union dv { double d; u32 w[2]; };
static const struct fop { char name[8]; u32 xh, xl, yh, yl, rh, rl; u8 op, tol, fpsp; } ft[] = {
	{ "FADD", 0x3FF80000, 0, 0x40020000, 0, 0x400E0000, 0, 0, 0, 0 },
	{ "FMUL", 0x400921F9, 0xF01B866E, 0xC0040000, 0, 0xC01F6A78, 0x6C22680A, 1, 0, 0 },
	{ "FDIV", 0x3FF00000, 0, 0x40080000, 0, 0x3FD55555, 0x55555555, 2, 0, 0 },
	{ "FSQRT", 0x40000000, 0, 0, 0, 0x3FF6A09E, 0x667F3BCD, 3, 0, 0 },
	{ "FSIN", 0x3FE00000, 0, 0, 0, 0x3FDEAEE8, 0x744B05F0, 4, 4, 1 },
	{ "FCOS", 0x3FF00000, 0, 0, 0, 0x3FE14A28, 0x0FB5068C, 5, 4, 1 },
	{ "FTAN", 0x3FE66666, 0x66666666, 0, 0, 0x3FEAF406, 0xC2FC78AD, 6, 4, 1 },
	{ "FATAN", 0x40000000, 0, 0, 0, 0x3FF1B6E1, 0x92EBBE45, 7, 4, 1 },
	{ "FETOX", 0x3FF00000, 0, 0, 0, 0x4005BF0A, 0x8B145769, 8, 4, 1 },
	{ "FLOGN", 0x40240000, 0, 0, 0, 0x40026BB1, 0xBBB55516, 9, 4, 1 },
	{ "FTWOTOX", 0x3FE00000, 0, 0, 0, 0x3FF6A09E, 0x667F3BCD, 10, 4, 1 },
	{ "FASIN", 0x3FD33333, 0x33333333, 0, 0, 0x3FD38015, 0x9E14F6FE, 11, 4, 1 },
};
struct res { u32 w[2], n, fv, pc, ea, fr; };

/* fl_next: where fl_skip returns to; fl_ins: the instruction's own address (rt.S) */
#define MARK "lea 2f(%%pc),%%a0\n\tmove.l %%a0,fl_next\n\tlea 1f(%%pc),%%a0\n\tmove.l %%a0,fl_ins\n1:\t"
#define FOP2(ins) __asm__ volatile("fmove.d %1,%%fp1\n\tfmove.d %2,%%fp0\n\t" MARK ins " %%fp0,%%fp1\n2:\tfmove.d %%fp1,%0" \
	: "=m"(r) : "m"(x), "m"(y) : "a0", "fp0", "fp1", "memory")
#define FOP1(ins) __asm__ volatile("fmove.d %1,%%fp0\n\tfmove.d %2,%%fp1\n\t" MARK ins " %%fp0,%%fp1\n2:\tfmove.d %%fp1,%0" \
	: "=m"(r) : "m"(x), "m"(y) : "a0", "fp0", "fp1", "memory")

/* one instruction: fp1 = x op y, or op(x) with fp1 = y (0) before it */
static void one(const struct fop *f, struct res *o)
{
	union dv u;
	double x, y, r = 0;
	u.w[0] = f->xh; u.w[1] = f->xl; x = u.d;
	u.w[0] = f->yh; u.w[1] = f->yl; y = u.d;
	fl_n = 0; fl_fv = 0; fl_pc = 0; fl_ea = 0; fl_frame = 0;
	switch (f->op) {
	case 0: FOP2("fadd.x"); break;
	case 1: FOP2("fmul.x"); break;
	case 2: FOP2("fdiv.x"); break;
	case 3: FOP1("fsqrt.x"); break;
	case 4: FOP1("fsin.x"); break;
	case 5: FOP1("fcos.x"); break;
	case 6: FOP1("ftan.x"); break;
	case 7: FOP1("fatan.x"); break;
	case 8: FOP1("fetox.x"); break;
	case 9: FOP1("flogn.x"); break;
	case 10: FOP1("ftwotox.x"); break;
	case 11: FOP1("fasin.x"); break;
	}
	u.d = r;
	o->w[0] = u.w[0]; o->w[1] = u.w[1];
	o->n = fl_n; o->fv = fl_fv; o->pc = fl_pc - fl_ins; o->ea = fl_ea; o->fr = fl_frame;
}

/* the handler's own check, as on a 68040 also in qemu: the F-line word $F800 (coprocessor 4, which neither has)
 * takes vector 11 with a format $0 frame whose PC is the word's own address (UM 9.6.1, F-line illegal); fp2 set
 * before it is read after it (fl_skip keeps the FPU registers) */
static void fline_check(struct res *o, u32 *kept)
{
	union dv u;
	double x = 1.25, r = 0;
	fl_n = 0; fl_fv = 0; fl_pc = 0; fl_ea = 0; fl_frame = 0;
	__asm__ volatile("fmove.d %1,%%fp2\n\t" MARK ".word 0xF800\n2:\tfmove.d %%fp2,%0" : "=m"(r) : "m"(x) : "a0", "fp2", "memory");
	u.d = r;
	*kept = u.w[0] == 0x3FF40000 && !u.w[1];
	o->n = fl_n; o->fv = fl_fv; o->pc = fl_pc - fl_ins; o->fr = fl_frame;
}

static const char *cmpres(const struct fop *f, const struct res *o)
{
	u64 a = ((u64)o->w[0] << 32) | o->w[1], b = ((u64)f->rh << 32) | f->rl, d = a > b ? a - b : b - a;
	return T(!d ? S_FP_EQ : d <= f->tol ? S_FP_ULP : S_FP_DIFF);
}

/* the name of an FSAVE frame by its first long (UM figure 9-10) */
static const char *frname(u32 f, char *b, u32 n)
{
	if (!(f >> 24)) return T(S_FP_FR_NULL);
	if (f >> 24 == 0x41 && !((f >> 16) & 0xFF)) return T(S_FP_FR_IDLE);
	if (f >> 24 == 0x41 && ((f >> 16) & 0xFF) == 0x30) return T(S_FP_FR_UNIMP);
	if (f >> 24 == 0x41 && ((f >> 16) & 0xFF) == 0x60) return T(S_FP_FR_BUSY);
	sfmt(b, n, S_FP_FR_OTHER, f >> 24, ((f >> 16) & 0xFF) + 4);
	return b;
}

void set_fpu(void)
{
	u32 attn = R16(SysBase + 296), tab, old, lib, i, n = NEL(ft), fr[2], trapped = 0, listed = 0, done, kept;
	static struct res ra[NEL(ft)], rb[NEL(ft)], rc;
	char b0[32], b1[32];
	head(S_FP_TITLE);
	P(S_FP_ATTN, attn, T(attn & 8 ? S_YES : S_NO), T(attn & 0x70 ? S_YES : S_NO));
	if (!(attn & 0x70)) { notdone(S_NOT_RUN, S_FP_O, T(S_FP_R_NOFPU)); return; }   /* AFF_68881, AFF_68882, AFF_FPU40 */
	if (!dx_find(D_VBR_AMIGA)) { notdone(S_NOT_RUN, S_FP_O, T(S_R_NODIAG)); return; }
	Forbid();
	lib = EXEC(-276, [RA0] = SysBase + 378, [RA1] = (u32)T(S_FP_LIBNAME));          /* FindName(LibList) */
	if (lib) P(S_FP_LIB, R16(lib + 20), R16(lib + 22), lib);
	else P(S_FP_NOLIB);
	Permit();
	tab = dx_get(D_VBR_AMIGA, 0);
	old = R32(tab + 0x2C);
	P(S_FP_TAB, tab, old, R32(tab + 0xDC));
	sv(fpu_frames, (u32)fr);
	P(S_FP_FRAMES, fr[0], frname(fr[0], b0, sizeof b0), fr[1], frname(fr[1], b1, sizeof b1));

	head(S_FP_H_WITH);
	if (!lib) notdone(S_NOT_RUN, S_FP_O_WITH, T(S_FP_R_NOLIB));
	else {
		Disable();
		fl_old = old;
		R32(tab + 0x2C) = (u32)fl_count;
		for (i = 0; i < n; i++) one(&ft[i], &ra[i]);
		done = R32(tab + 0x2C) == (u32)fl_count;
		if (done) R32(tab + 0x2C) = old;
		Enable();
		for (i = 0; i < n; i++) P(S_FP_RES, ft[i].name, ra[i].w[0], ra[i].w[1], ft[i].rh, ft[i].rl, cmpres(&ft[i], &ra[i]), ra[i].n);
		if (!done) { notdone(S_NOT_RESTORED, S_FP_O_VEC, T(S_NM_R_CHANGED), tab + 0x2C); return; }
	}
	if (brk()) return;

	head(S_FP_H_WITHOUT);
	Disable();
	R32(tab + 0x2C) = (u32)fl_skip;
	for (i = 0; i < n; i++) one(&ft[i], &rb[i]);
	fline_check(&rc, &kept);
	done = R32(tab + 0x2C) == (u32)fl_skip;
	if (done) R32(tab + 0x2C) = old;
	Enable();
	for (i = 0; i < n; i++) {
		if (ft[i].fpsp) listed++;
		if (rb[i].n) {
			trapped++;
			P(S_FP_TRAP, ft[i].name, rb[i].fv >> 12, rb[i].fv & 0xFFF, rb[i].pc, rb[i].ea, rb[i].fr, frname(rb[i].fr, b0, sizeof b0));
		} else P(S_FP_NOTRAP, ft[i].name, rb[i].w[0], rb[i].w[1], ft[i].rh, ft[i].rl, cmpres(&ft[i], &rb[i]));
	}
	P(S_FP_SUM, trapped, n, listed);
	P(S_FP_CHECK, T(rc.n ? S_FP_TRAPPED : S_FP_NOTTRAPPED), rc.fv >> 12, rc.fv & 0xFFF, rc.n ? rc.pc : 0, rc.fr, frname(rc.fr, b0, sizeof b0), T(kept ? S_YES : S_NO));
	if (done) P(S_FP_BACK, old);
	else notdone(S_NOT_RESTORED, S_FP_O_VEC, T(S_NM_R_CHANGED), tab + 0x2C);
}
