/* Hardware test: memory and string helpers, formatting (%s %c %d %u %x %X with '-', '0' and a width;
 * %q = hundredths as n.nn), VIA1 timer 2 timing (Synertek SY6522: T2C-L $1000, T2C-H $1200 on the Mac;
 * 783360 Hz), protected access through ht_try, Gestalt and the KeyMap ($174) while the Mac ROM runs. */
#include "hwtest.h"
#include <stdarg.h>

void *memcpy(void *d, const void *s, unsigned long n);
void *memset(void *d, int c, unsigned long n);
void mset(void *d, int v, u32 n) { volatile u8 *p = d; while (n--) *p++ = (u8)v; }
void mcpy(void *d, const void *s, u32 n) { volatile u8 *p = d; const volatile u8 *q = s; while (n--) *p++ = *q++; }
void *memcpy(void *d, const void *s, unsigned long n) { mcpy(d, s, (u32)n); return d; }
void *memset(void *d, int c, unsigned long n) { mset(d, c, (u32)n); return d; }
int mcmp(const void *a, const void *b, u32 n) { const u8 *p = a, *q = b; u32 i; for (i = 0; i < n; i++) if (p[i] != q[i]) return p[i] - q[i]; return 0; }
u32 slen(const char *s) { u32 n = 0; while (s[n]) n++; return n; }

struct fb { char *b; u32 n, size; };
static void fput(struct fb *f, char c) { if (f->n + 1 < f->size) f->b[f->n++] = c; }
static void fnum(struct fb *f, u32 v, int base, int neg, int width, int zero, int left, int upper)
{
	char t[12];
	int i = 0, len;
	const char *dg = upper ? "0123456789ABCDEF" : "0123456789abcdef";
	do { t[i++] = dg[v % (u32)base]; v /= (u32)base; } while (v);
	len = i + neg;
	if (neg && zero) fput(f, '-');
	if (!left) while (width-- > len) fput(f, zero ? '0' : ' ');
	if (neg && !zero) fput(f, '-');
	while (i--) fput(f, t[i]);
	if (left) while (width-- > len) fput(f, ' ');
}
static void vfmt(struct fb *f, const char *s, va_list ap)
{
	for (; *s; s++) {
		int width = 0, zero = 0, left = 0;
		if (*s != '%') { fput(f, *s); continue; }
		s++;
		if (*s == '-') { left = 1; s++; }
		if (*s == '0') { zero = 1; s++; }
		while (*s >= '0' && *s <= '9') width = width * 10 + (*s++ - '0');
		switch (*s) {
		case 's': {
			const char *p = va_arg(ap, const char *);
			int len;
			if (!p) p = "";
			len = (int)slen(p);
			if (!left) while (width-- > len) fput(f, ' ');
			while (*p) fput(f, *p++);
			if (left) while (width-- > len) fput(f, ' ');
			break;
		}
		case 'c': fput(f, (char)va_arg(ap, int)); break;
		case 'd': { s32 v = va_arg(ap, s32); fnum(f, v < 0 ? (u32)-v : (u32)v, 10, v < 0, width, zero, left, 0); break; }
		case 'u': fnum(f, va_arg(ap, u32), 10, 0, width, zero, left, 0); break;
		case 'x': fnum(f, va_arg(ap, u32), 16, 0, width, zero, left, 0); break;
		case 'X': fnum(f, va_arg(ap, u32), 16, 0, width, zero, left, 1); break;
		case 'q': {
			s32 v = va_arg(ap, s32);
			u32 a = v < 0 ? (u32)-v : (u32)v;
			if (v < 0) fput(f, '-');
			fnum(f, a / 100, 10, 0, 0, 0, 0, 0);
			fput(f, '.'); fnum(f, a % 100, 10, 0, 2, 1, 0, 0);
			break;
		}
		case '%': fput(f, '%'); break;
		default: fput(f, *s); break;
		}
	}
	f->b[f->n] = 0;
}
void vsfmt(char *b, u32 n, const char *f, va_list ap) { struct fb x = { b, 0, n }; vfmt(&x, f, ap); }
void sfmt(char *b, u32 n, const char *f, ...) { va_list ap; va_start(ap, f); vsfmt(b, n, f, ap); va_end(ap); }

u16 t2(void)
{
	u8 h1 = R8(VIA1 + 0x1200), l = R8(VIA1 + 0x1000), h2 = R8(VIA1 + 0x1200);
	if (h1 != h2) l = R8(VIA1 + 0x1000);
	return (u16)((h2 << 8) | l);
}
void clk_start(struct clk *c) { c->acc = 0; c->last = t2(); }
u32 clk_poll(struct clk *c) { u16 n = t2(); c->acc += (u16)(c->last - n); c->last = n; return c->acc; }
void spin_us(u32 us)
{
	struct clk c;
	u32 want = (u32)(((u64)us * VIA_HZ) / 1000000u);
	clk_start(&c);
	while (clk_poll(&c) < want) ;
}
u32 ticks(void) { return R32(0x16A); }
void wait_ticks(u32 n) { u32 t = ticks(); while (ticks() - t < n) ; }

struct pk { u32 a, v; int size, write; };
static void pk_fn(void *p)
{
	struct pk *k = p;
	if (k->write) { if (k->size == 1) R8(k->a) = (u8)k->v; else if (k->size == 2) R16(k->a) = (u16)k->v; else R32(k->a) = k->v; }
	else k->v = k->size == 1 ? R8(k->a) : k->size == 2 ? R16(k->a) : R32(k->a);
	__asm__ volatile("nop" ::: "memory");          /* pending bus cycles finish inside ht_try */
}
int peek(u32 a, int size, u32 *v) { struct pk k = { a, 0, size, 0 }; int r = ht_try(pk_fn, &k); *v = r ? 0 : k.v; return r; }
int poke(u32 a, int size, u32 v) { struct pk k = { a, v, size, 1 }; return ht_try(pk_fn, &k); }

u32 gestalt(u32 sel, int *ok)
{
	u32 r = 0;
	long e = rom_gone ? -1 : mac_gestalt(sel, &r);
	if (ok) *ok = e == 0;
	return e ? 0 : r;
}
int key_held(u32 k) { return rom_gone ? 0 : (R8(0x174 + (k >> 3)) >> (k & 7)) & 1; }
u32 rnd(u32 *s) { *s = *s * 1103515245u + 12345u; return *s; }
