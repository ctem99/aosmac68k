/* 68000 compatibility for programs written for a 68000 (games from floppies), on the 68040.
 * Each takes effect only while the Amiga vector table (vbr.c vbr_get: the table at 0, an adopted
 * one, or for VBR 0 the Amiga view of page 0) holds exec's handler for that exception: a program's
 * own handler gets its exceptions as on any 68040.
 *  - MOVE from SR in user mode (68000: allowed; 68010 and later: privilege violation, vector 8):
 *    carried out here, the program goes on after the instruction (M68000 PRM "MOVE from SR";
 *    effective addresses Dn, (An), (An)+, -(An), d16(An), d8(An,Xn), abs.W, abs.L; A7 = USP).
 *  - RTE of a frame a program built by hand for a 68000 (SR and PC, 6 bytes): a 68040 reads a
 *    format word behind them; an invalid format raises a format error (vector 14) at the RTE.
 *    Then the RTE is finished as a 68000 does it: SR and PC popped, 6 bytes.
 *  - Such a frame whose word behind happens to carry format 0 is taken without an exception, and
 *    the stack ends up 2 bytes off. The usual way to build it, in an interrupt handler,
 *        pea d16(pc) / move.w sr,-(sp) / (move.l abs,-(sp) / rts | jmp ...)
 *    (Laser Squad's keyboard interrupt calls its music routine so), is rewritten when the cartridge
 *    first enters a program's interrupt handler (vecs.c): the pea and the move become a JSR to a
 *    stub that pushes a format 0 word first, so the routine's RTE finds a 68040 frame. */
#include "vecs.h"

#define W16(a) (*(volatile u16 *)(a))
#define L32(a) (*(volatile u32 *)(a))

/* CPU Options (Early Startup Control, HWINFO[17] bits 24-27 and HWX[6], bootcfg.h): the CPU programs are told
 * of (exec AttnFlags: the 68040's flags, or those of a 68000-68030; no FPU flags below the 68030),
 * the caches (chip.c cache_mode) and the 68000 compatibility below. Choosing a CPU sets the other
 * two to its defaults; they can be changed afterwards. Not emulated: the instructions and
 * addressing modes a 68000 lacks still run, and the 68040's timing stays. */
int m68k_on = 1;                        /* 68000 Compatibility */
int cpu_sel;                            /* 0 the CPU equipped, 1-6 68000 68010 68EC020 68020 68030 68040 */
u32 cpu_attn_real;                      /* exec's AttnFlags as it found them (the equipped CPU) */
u32 cc_allow = 0xFFFFFFFF, cc_orig;     /* cart.S cc_hook */
const u8 cpu_cache_default[7] = { 0, 4, 4, 3, 3, 1, 0 };
static const char *const cpu_name[7] = { "equipped", "68000", "68010", "68EC020", "68020", "68030", "68040" };
static const char *const cache_name[5] = { "Copyback", "Write-Through", "Data Only", "Instruction Only", "Disabled" };

/* boot_settings (vecs.c): HWINFO[17] bits 24-26 CPU, bit 27 68000 Compatibility off; HWX[6]
 * ($F7F900 'AOSX', autocfg.h) bits 0-2 CPU Caches, resolved by stage 2 (without HWX: the CPU's default) */
void cpu_settings(u32 f)
{
	volatile u32 *hwx = (volatile u32 *)0x00F7F900;
	u32 c = (f >> 24) & 7, k = hwx[0] == 0x414F5358 ? hwx[6] & 7 : 7;
	cpu_sel = c <= 6 ? (int)c : 0;
	cache_mode = k <= 4 ? (int)k : cpu_cache_default[cpu_sel];
	m68k_on = !((f >> 27) & 1);
	puts_("[vecs] CPU Options: CPU "); puts_(cpu_name[cpu_sel]); puts_(", caches "); puts_(cache_name[cache_mode]);
	puts_(m68k_on ? ", 68000 compatibility on\n" : ", 68000 compatibility off\n");
}

/* exec reads AttnFlags itself at run time to build exception frames (68010 and up: a format word;
 * interrupts.asm, Supervisor), to drive the caches (CacheControl: 68020/68040) and to switch FPU
 * contexts (tasks.asm: bit 15). With a CPU chosen below the 68040 those reads go to a copy of the
 * real flags in ExecBase->ex_Reserved2[2] (+612, unused in V40): in exec.library's code (RomTag to
 * rt_EndSkip) "btst #n,$129(a6)", "move.w $128(a6),Dn" and "tst.w $128(a6)" get the copy's offset.
 * Other modules (utility.library, mathieeesingbas.library) and programs read the chosen CPU. */
#define EB_REAL 612
/* exec.library's RomTag in the Kickstart image ($F80000: the first RomTag) to its rt_EndSkip */
static int exec_range(u32 *lo, u32 *hi)
{
	static const char nm[] = "exec.library";
	u32 p;
	for (p = 0x00F80000; p < 0x00F80800; p += 2) {
		const char *s;
		u32 k;
		if (W16(p) != 0x4AFC || L32(p + 2) != p) continue;
		s = (const char *)L32(p + 14);
		for (k = 0; nm[k] && s[k] == nm[k]; k++) ;
		if (nm[k] || s[k] || L32(p + 6) <= p || L32(p + 6) - p > 0x10000) return 0;
		*lo = p; *hi = L32(p + 6);
		return 1;
	}
	return 0;
}
/* the reads of AttnFlags in exec's code: to the copy (to = 1) or back to AttnFlags (to = 0, every
 * cold start in vecs_early: exec starts on its own flags, the copy is not set yet); number changed */
static u32 exec_reads(int to)
{
	u32 lo, hi, p, n = 0;
	u16 b = to ? 0x0129 : EB_REAL + 1, w2 = to ? 0x0128 : EB_REAL;
	if (!exec_range(&lo, &hi)) return 0;
	for (p = lo; p + 6 <= hi; p += 2) {
		u16 w = W16(p), x = W16(p + 2);
		if (w == 0x082E && x < 8 && W16(p + 4) == b) { W16(p + 4) = (u16)(b ^ 0x0129 ^ (EB_REAL + 1)); n++; }
		else if (((w & 0xF1FF) == 0x302E || w == 0x4A6E) && x == w2) { W16(p + 2) = (u16)(w2 ^ 0x0128 ^ EB_REAL); n++; }
	}
	return n;
}
/* cart.S goaway (ColdReboot, CrashReset; caches off, still on the full tables): exec's ColdStart calls CacheControl
 * before the cartridge's early hook, on a fresh ExecBase without the copy */
void cpu_rom_reset(void) { exec_reads(0); }
void cpu_rom_restore(void)
{
	u32 n = exec_reads(0), eb = *(volatile u32 *)4;
	if (!n) return;
	puts_("[vecs] exec's AttnFlags reads restored at "); dec_(n); puts_(" places\n");
	/* exec takes AttnFlags over from the ExecBase it finds (startexec.asm 232): the real ones back */
	if (!(eb & 1) && eb >= 0x400 && eb < 0x0F000000 && (*(volatile u16 *)(eb + EB_REAL) & 0x000F))
		*(volatile u16 *)(eb + 296) = *(volatile u16 *)(eb + EB_REAL);
}

/* install_diag (vecs.c, exec's library base ready): AttnFlags (ExecBase +296) and CacheControl */
void cpu_apply(u32 eb)
{
	static const u16 attn[7] = { 0, 0x0000, 0x0001, 0x0003, 0x0003, 0x0007, 0 };   /* AFF_68010 .. 68030 */
	static const u32 allow[5] = { 0xFFFFFFFF, 0xFFFFFFFF, ~0x11u, ~0x1100u, ~0x1111u };   /* CACRF_EnableI/IBE, EnableD/DBE */
	volatile u16 *af = (volatile u16 *)(eb + 296);
	cpu_attn_real = *af;
	if (cpu_sel >= 1 && cpu_sel <= 5) {
		*(volatile u16 *)(eb + EB_REAL) = (u16)cpu_attn_real;
		puts_("[vecs] exec reads the real AttnFlags at "); dec_(exec_reads(1)); puts_(" places\n");
		*af = (u16)(attn[cpu_sel] | (cpu_attn_real & 0x8000) | (cpu_sel == 5 && (cpu_attn_real & 0x70) ? 0x30 : 0));   /* 68030: 68881/68882 */
	}
	cc_allow = allow[cache_mode];
	if (cc_allow != 0xFFFFFFFF && *(volatile u16 *)(eb - 648) == 0x4EF9 && *(volatile u32 *)(eb - 646) != (u32)cc_hook) {   /* CacheControl LVO -648: JMP abs.l */
		cc_orig = *(volatile u32 *)(eb - 646);
		*(volatile u32 *)(eb - 646) = (u32)cc_hook;
	}
	if (cpu_sel) { puts_("[vecs] AttnFlags $"); hex(*af, 4); puts_(" (the CPU equipped: $"); hex(cpu_attn_real, 4); puts_(")\n"); }
}

u32 m68k_regs[15];                      /* d0-d7, a0-a6 of the program at the exception (cart.S exc_hook) */
u32 m68k_sp;                            /* stack pointer for a finished 68000 RTE */
u32 m68k_sr_c, m68k_rte_c, m68k_patch_c;


static u32 usp_get(void) { u32 v; __asm__ volatile("movec %%usp, %0" : "=a"(v)); return v; }
static void usp_set(u32 v) { __asm__ volatile("movec %0, %%usp" :: "a"(v)); }
static u32 areg(int n) { return n == 7 ? usp_get() : m68k_regs[8 + n]; }
static void areg_set(int n, u32 v) { if (n == 7) usp_set(v); else m68k_regs[8 + n] = v; }

/* MOVE from SR, opcode $40C0 | ea, at frame (format 0, user mode): 1 = done */
static int move_from_sr(u32 frame)
{
	u32 pc = L32(frame + 2), op = W16(pc), mode = (op >> 3) & 7, r = op & 7, len = 2, a = 0;
	u16 sr = W16(frame);
	if ((op & 0xFFC0) != 0x40C0) return 0;
	switch (mode) {
	case 0: m68k_regs[r] = (m68k_regs[r] & 0xFFFF0000u) | sr; break;
	case 2: a = areg((int)r); break;
	case 3: a = areg((int)r); areg_set((int)r, a + 2); break;
	case 4: a = areg((int)r) - 2; areg_set((int)r, a); break;
	case 5: a = areg((int)r) + (u32)(s32)(s16)W16(pc + 2); len = 4; break;
	case 6: {
		u16 ext = W16(pc + 2);
		u32 x = (ext & 0x8000) ? areg((ext >> 12) & 7) : m68k_regs[(ext >> 12) & 7];
		if (ext & 0x0100) return 0;                    /* 68020 full extension word: not 68000 code */
		if (!(ext & 0x0800)) x = (u32)(s32)(s16)x;
		a = areg((int)r) + x + (u32)(s32)(signed char)ext; len = 4;
		break;
	}
	case 7:
		if (r == 0) { a = (u32)(s32)(s16)W16(pc + 2); len = 4; }
		else if (r == 1) { a = L32(pc + 2); len = 6; }
		else return 0;
		break;
	default: return 0;
	}
	if (mode) W16(a) = sr;
	L32(frame + 2) = pc + len;
	m68k_sr_c++;
	return 1;
}

/* format error at an RTE (frame: format 0, PC at the RTE; the program's frame follows) */
static int rte_68000(u32 frame)
{
	u32 bf = frame + 8, pc;
	u16 sr;
	if (W16(L32(frame + 2)) != 0x4E73) return 0;
	sr = W16(bf); pc = L32(bf + 2);
	W16(bf - 2) = sr; L32(bf) = pc; W16(bf + 4) = 0;   /* a format 0 frame ending where the 68000's did */
	m68k_sp = bf - 2;
	m68k_rte_c++;
	return 1;
}

/* The handler of exception vector n as a program sees it: the Amiga table's (vbr_get), or, with
 * the Amiga table moved (adopted, vbr.c: SetPatch or 68040.library put VBR on a copy) and 68000
 * Compatibility on, a handler a program wrote into address 0 since: a 68000 program sets its
 * vectors there (Last Ninja 3: its handler at $20, then MOVE #$2700,SR in user mode). */
u32 m68k_handler(int n)
{
	u32 h = vbr_get(n), z;
	if (!m68k_on || !vbr_amiga) return h;
	z = *(volatile u32 *)(4 * n);
	return z != vbr_exec_tab[n] && z != h && !vbr_ours(n, z) ? z : h;
}

/* exc_report (vecs.c): 0 = carried out (resume at the frame), 1 = resume at m68k_sp, -1 = not ours */
int m68k_compat(u32 frame, u32 vec)
{
	if (!m68k_on || (W16(frame + 6) >> 12) != 0 || m68k_handler((int)vec) != vbr_exec_tab[vec]) return -1;
	if (vec == 8 && !(W16(frame) & 0x2000) && move_from_sr(frame)) return 0;
	if (vec == 14 && (W16(frame) & 0x2000) && rte_68000(frame)) return 1;
	return -1;
}

/* stubs for the rewritten "pea d16(pc) / move.w sr,-(sp)" pairs: 18 bytes each
 *   addq.l #4,sp / clr.w -(sp) / pea T.l / move.w sr,-(sp) / jmp C.l */
#define MAXPATCH 16
static u16 stubs[MAXPATCH][9];
static int npatch;

void m68k_patch_handler(u32 h)
{
	u32 p;
	if (!m68k_on || h < 0x400 || h >= 0x00200000) return;   /* chip RAM programs only */
	for (p = h; p < h + 256 && npatch < MAXPATCH; p += 2) {
		u32 t, c = p + 6, s;
		u16 n;
		if (W16(p) != 0x487A || W16(p + 4) != 0x40E7) continue;
		n = W16(c);
		if (!((n == 0x2F38 && W16(c + 4) == 0x4E75) || (n == 0x2F39 && W16(c + 6) == 0x4E75) ||
		      n == 0x4EF9 || n == 0x4EF8 || n == 0x4EFA || (n & 0xFFF8) == 0x4ED0)) continue;
		t = p + 2 + (u32)(s32)(s16)W16(p + 2);
		s = (u32)stubs[npatch++];
		W16(s) = 0x588F; W16(s + 2) = 0x4267;
		W16(s + 4) = 0x4879; L32(s + 6) = t;
		W16(s + 10) = 0x40E7;
		W16(s + 12) = 0x4EF9; L32(s + 14) = c;
		W16(p) = 0x4EB9; L32(p + 2) = s;                  /* jsr stub.l over the pea and the move */
		m68k_patch_c++;
		puts_("[vecs] 68000 interrupt frame built by hand at $"); hex(p, 8); puts_(": made a 68040 frame\n");
	}
	__asm__ volatile("cpusha %%bc" ::: "memory");
}
