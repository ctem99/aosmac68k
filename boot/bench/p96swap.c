/* p96swap: Picasso96 screens beyond the board memory. Opens three screens like the Workbench (each
 * as large as the Workbench screen), fills each with its own pen, brings each to the front in turn and
 * reads the video RAM where the DAFB displays from (its video base: byte offset from $F9000000, bits
 * 20:9 at $F9800000 and bits 8:5 at $F9800004, Apple HardwarePrivateEqu.a DAFB_VidBaseHi/Lo; the
 * cartridge sets it to the frame buffer base, RTGINFO[1], and Mac.card moves it with SetPanning) to see
 * whether the screen in front is the one shown; fills a screen while it is behind and checks it when it comes back. Logs
 * through the debug console (RTGINFO[8]/[9]); "[p96swap] done, errors n". 8, 16, 24 and 32 bits (at 8
 * bits the pen is the pixel value; see the main loop for the direct modes). Run it from S:User-Startup. Built by "make p96swap" (bench/), position
 * independent, one hunk. LVOs: exec OpenLibrary -552, CloseLibrary -414; intuition
 * OpenScreenTagList -612, CloseScreen -66, ScreenToFront -252; graphics SetRast -234; dos Delay -198.
 * struct Screen: sc_RastPort at 84 (intuition/screens.h). */
typedef unsigned int u32;
#define RTGINFO ((volatile u32 *)0x00F7F100)
#define TAG_USER 0x80000000u
#define SA_Quiet (TAG_USER + 32 + 0x18)
#define SA_LikeWorkbench (TAG_USER + 32 + 0x27)
static void say(const char *s) { if (RTGINFO[8]) ((void (*)(const char *))RTGINFO[8])(s); }
static void hx(u32 v) { if (RTGINFO[9]) ((void (*)(u32, int))RTGINFO[9])(v, 8); }
static u32 call(u32 base, int lvo, u32 d0, u32 d1, u32 a0, u32 a1)
{
	register u32 r0 __asm__("d0") = d0;
	register u32 r1 __asm__("d1") = d1;
	register u32 ra0 __asm__("a0") = a0;
	register u32 ra1 __asm__("a1") = a1;
	register u32 a6 __asm__("a6") = base;
	__asm__ volatile("jsr %c6(%%a6)" : "+d"(r0), "+d"(r1), "+a"(ra0), "+a"(ra1) : "a"(a6), "i"(0), "i"(lvo) : "memory", "cc");
	return r0;
}
#define CALL(b, l, d0, d1, a0, a1) call(b, l, d0, d1, a0, a1)
static u32 shown(void)
{
	volatile u32 *dafb = (volatile u32 *)0xF9800000;
	return 0xF9000000u + ((dafb[0] & 0xFFF) << 9) + ((dafb[1] & 15) << 5);
}
/* the displayed pixel at (50, 50): its byte at 8 bits, its word at 16, its long at 24 and 32 */
static u32 pixel(void)
{
	u32 d = RTGINFO[5], a = shown() + 50 * RTGINFO[2] + 50 * (d == 8 ? 1 : d == 16 ? 2 : 4);
	return d == 8 ? *(volatile unsigned char *)a : d == 16 ? *(volatile unsigned short *)a : *(volatile u32 *)a;
}
int _start(void)
{
	u32 exec = *(volatile u32 *)4, intui, gfx, dos, i, r, err = 0, v, want, d = RTGINFO[5];
	static u32 scr[3], first[3];
	static const char in[] = "intuition.library", gn[] = "graphics.library", dn[] = "dos.library";
	static u32 tags[] = { SA_LikeWorkbench, 1, SA_Quiet, 1, 0, 0 };
	say("[p96swap] start\n");
	intui = CALL(exec, -552, 39, 0, 0, (u32)in);
	gfx = CALL(exec, -552, 39, 0, 0, (u32)gn);
	dos = CALL(exec, -552, 0, 0, 0, (u32)dn);
	if (!intui || !gfx || !dos || (d != 8 && d != 16 && d != 24 && d != 32)) { say("[p96swap] not run (libraries or depth)\n"); return 0; }
	say("[p96swap] board memory "); hx(RTGINFO[11]); say(" fb "); hx(RTGINFO[1]); say(" shown "); hx(shown());
	say(" depth "); hx(d); say("\n");
	for (i = 0; i < 3; i++) {
		scr[i] = CALL(intui, -612, 0, 0, 0, (u32)tags);
		if (!scr[i]) { say("[p96swap] FAIL screen not opened\n"); err++; continue; }
		CALL(gfx, -234, 1 + i, 0, 0, scr[i] + 84);
	}
	/* 8 bits: the pixel is the pen; screen 0 is filled with pen 5 while behind. 16, 24 and 32 bits: the
	 * pens' colours of the first round differ from screen to screen and the second round shows them
	 * again; screen 0 is filled with pen 2 while behind and shows screen 1's colour then (pen 5 has the
	 * colour of pen 1 in the Workbench palette) */
	for (r = 0; r < 2; r++)
		for (i = 0; i < 3; i++) {
			int ok;
			if (!scr[i]) continue;
			if (r == 1 && i == 0) CALL(gfx, -234, d == 8 ? 5 : 2, 0, 0, scr[0] + 84);   /* drawn while behind */
			CALL(intui, -252, 0, 0, scr[i], 0);
			CALL(dos, -198, 0, 25, 0, 0);
			v = pixel();
			want = r == 1 && i == 0 ? 5 : 1 + i;
			if (d == 8) ok = v == want;
			else if (r == 0) { first[i] = v; ok = !i || (v != first[0] && (i < 2 || v != first[1])); }
			else ok = v == first[i ? i : 1];
			say(ok ? "[p96swap] ok " : "[p96swap] FAIL "); say("screen "); hx(i);
			say(" in front, shown "); hx(shown()); say(" pixel "); hx(v); say("\n");
			if (!ok) err++;
		}
	for (i = 3; i-- > 0;) if (scr[i]) CALL(intui, -66, 0, 0, scr[i], 0);
	say("[p96swap] done, errors "); hx(err); say("\n");
	return 0;
}
