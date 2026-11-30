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

u32 m68k_regs[15];                      /* d0-d7, a0-a6 of the program at the exception (cart.S exc_hook) */
u32 m68k_sp;                            /* stack pointer for a finished 68000 RTE */
u32 m68k_sr_c, m68k_rte_c, m68k_patch_c;

#define W16(a) (*(volatile u16 *)(a))
#define L32(a) (*(volatile u32 *)(a))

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

/* exc_report (vecs.c): 0 = carried out (resume at the frame), 1 = resume at m68k_sp, -1 = not ours */
int m68k_compat(u32 frame, u32 vec)
{
	if ((W16(frame + 6) >> 12) != 0 || vbr_get((int)vec) != vbr_exec_tab[vec]) return -1;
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
	if (h < 0x400 || h >= 0x00200000) return;           /* chip RAM programs only */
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
