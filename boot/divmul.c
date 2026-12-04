/* 32-bit multiply and divide for the 68000 code of the loader (gate.c, s2prof.c, -mcpu=68000): GCC calls
 * these names for operations the 68000 has no instruction for (MULU/DIVU are 16-bit there, MC68000UM
 * 4.3); libgcc's m68000 copies are not position independent. Shift-and-subtract division, 16 x 16
 * partial products for the multiply. */
typedef unsigned int u32; typedef int s32; typedef unsigned short u16;

static u32 udivmod(u32 a, u32 b, u32 *rem)
{
	u32 q = 0, r = 0;
	int i;
	if (!b) { *rem = a; return 0xFFFFFFFF; }
	for (i = 31; i >= 0; i--) {
		r = (r << 1) | ((a >> i) & 1);
		if (r >= b) { r -= b; q |= 1u << i; }
	}
	*rem = r;
	return q;
}
u32 __udivsi3(u32 a, u32 b) { u32 r; return udivmod(a, b, &r); }
u32 __umodsi3(u32 a, u32 b) { u32 r; udivmod(a, b, &r); return r; }
s32 __divsi3(s32 a, s32 b)
{
	u32 r, q = udivmod(a < 0 ? -(u32)a : (u32)a, b < 0 ? -(u32)b : (u32)b, &r);
	return (a < 0) != (b < 0) ? -(s32)q : (s32)q;
}
s32 __modsi3(s32 a, s32 b)
{
	u32 r;
	udivmod(a < 0 ? -(u32)a : (u32)a, b < 0 ? -(u32)b : (u32)b, &r);
	return a < 0 ? -(s32)r : (s32)r;
}
u32 __mulsi3(u32 a, u32 b)
{
	u16 al = (u16)a, ah = (u16)(a >> 16), bl = (u16)b, bh = (u16)(b >> 16);
	return (u32)al * bl + (((u32)ah * bl + (u32)al * bh) << 16);
}
