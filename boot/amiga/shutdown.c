/* ShutDown: AmigaOS shut-down for the Mac (C:ShutDown; Workbench tool "Shut Down", amiga/install.py).
 *  1. Every disk filesystem (a started handler with a FileSysStartupMsg naming an exec device) is
 *     sent ACTION_FLUSH (dos/dosextens.h 27: dirty buffers out) and inhibited (dos.library Inhibit,
 *     ACTION_INHIBIT): the handler writes what it holds and does no further I/O.
 *  2. The Mac is switched off the way Linux does it on VIA2 machines (arch/m68k/mac/misc.c
 *     via_shutdown(): VIA2 port B bit 2 an output, driven 0; Apple HardwareEqu.a: v2PowerOff EQU 2,
 *     "soft power off signal (when 0)"); the Quadra 800 is one of them (via-macii ADB, VIA2 at
 *     $50F02000; qemu hw/misc/mac_via.c mos6522_q800_via2_portB_write ends the machine on the same
 *     write). The VIA2 address comes from the loader's handoff page (HWINFO[10]).
 *  3. A Mac without software power control is still running 2 s later: a plain screen like the
 *     Workbench one carries one line of text, and the program sleeps.
 * Position independent, one hunk, no relocations (bench/mkhunk.py), so no pointer tables: the
 * strings are arrays in one structure. */
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef int s32;

#define HWINFO ((volatile u32 *)0x00F7F000)
#define HW_MAGIC 0x414F5348
#define MAXDEV 32

static const struct {
	char dos[12], intuition[18], graphics[17];
	char not_inhibited[16];
	char safe[43];
	char lparen[3], rparen[3];
} S = {
	"dos.library", "intuition.library", "graphics.library",
	"Not inhibited: ",
	"The Macintosh is ready to be switched off.",
	" (", ")\n",
};

/* u32 lvocall(base, lvo, regs[10] = d0-d7, a0, a1) */
u32 lvocall(void *base, s32 lvo, u32 *r);
__asm__(
	"	.globl	lvocall\n"
	"lvocall:\n"
	"	movem.l	%d2-%d7/%a2-%a6, -(%sp)\n"
	"	move.l	48(%sp), %a6\n"
	"	move.l	52(%sp), %d0\n"
	"	move.l	56(%sp), %a5\n"
	"	pea	1f(%pc)\n"
	"	pea	0(%a6, %d0.l)\n"
	"	movem.l	(%a5), %d0-%d7/%a0-%a1\n"
	"	rts\n"
	"1:	movem.l	(%sp)+, %d2-%d7/%a2-%a6\n"
	"	rts\n");

static u32 call(void *base, s32 lvo, u32 d0, u32 d1, u32 d2, u32 d3, u32 a0, u32 a1)
{
	u32 r[10] = { d0, d1, d2, d3, 0, 0, 0, 0, a0, a1 };
	return lvocall(base, lvo, r);
}
static u32 strlen_(const char *s) { u32 n = 0; while (s[n]) n++; return n; }

static void out(void *dos, const char *s)
{
	u32 fh = call(dos, -60, 0, 0, 0, 0, 0, 0);                       /* Output() */
	if (fh) call(dos, -48, 0, fh, (u32)s, strlen_(s), 0, 0);       /* Write(fh, s, len) */
}

static int disk_device(u32 dl)
{
	u32 task = *(volatile u32 *)(dl + 8), startup = *(volatile u32 *)(dl + 28), fssm, dev;
	const u8 *b;
	if (!task || startup < 0x400 || startup > 0x3FFFFFFF) return 0;          /* small values: not a FSSM BPTR */
	fssm = startup << 2;
	dev = *(volatile u32 *)(fssm + 4) << 2;                                   /* fssm_Device: BSTR */
	if (!dev) return 0;
	b = (const u8 *)dev;
	return b[0] > 7 && b[b[0] - 6] == '.' && b[b[0]] == 'e' && b[b[0] - 1] == 'c';   /* "....device" */
}

__attribute__((section(".text.entry"))) int _start(void)
{
	void *exec = *(void **)4, *dos, *ib, *gfx;
	static char names[MAXDEV][34];
	static u32 ports[MAXDEV];
	static char reason[84];
	u32 proc, dl, i, n = 0;
	volatile u8 *via2;

	proc = call(exec, -294, 0, 0, 0, 0, 0, 0);                              /* FindTask(NULL) */
	if (!*(volatile u32 *)(proc + 172)) {                                     /* pr_CLI 0: Workbench start */
		call(exec, -384, 0, 0, 0, 0, proc + 92, 0);                       /* WaitPort(&pr_MsgPort) */
		call(exec, -372, 0, 0, 0, 0, proc + 92, 0);                       /* GetMsg: the WBStartup */
	}
	dos = (void *)call(exec, -552, 37, 0, 0, 0, 0, (u32)S.dos);
	ib = (void *)call(exec, -552, 37, 0, 0, 0, 0, (u32)S.intuition);
	gfx = (void *)call(exec, -552, 37, 0, 0, 0, 0, (u32)S.graphics);
	if (!dos) return 20;

	dl = call(dos, -654, 0, 5, 0, 0, 0, 0);                                 /* LockDosList(LDF_DEVICES|LDF_READ) */
	while (n < MAXDEV && (dl = call(dos, -690, 0, dl, 4, 0, 0, 0)) != 0) {   /* NextDosEntry(dl, LDF_DEVICES) */
		if (disk_device(dl)) {
			const u8 *b = (const u8 *)(*(volatile u32 *)(dl + 40) << 2);     /* dol_Name: BSTR */
			u32 k, len = b[0] > 31 ? 31 : b[0];
			for (k = 0; k < len; k++) names[n][k] = (char)b[1 + k];
			names[n][len] = ':'; names[n][len + 1] = 0;
			ports[n++] = *(volatile u32 *)(dl + 8);                           /* dol_Task: the handler's port */
		}
	}
	call(dos, -660, 0, 5, 0, 0, 0, 0);                                        /* UnLockDosList */

	for (i = 0; i < n; i++) {
		u32 r[10] = { 0, ports[i], 27, 0, 0, 0, 0, 0, 0, 0 };
		lvocall(dos, -240, r);                                                  /* DoPkt(port, ACTION_FLUSH) */
		if (!call(dos, -726, 0, (u32)names[i], (u32)-1, 0, 0, 0)) {             /* Inhibit(name, DOSTRUE) */
			u32 e = call(dos, -132, 0, 0, 0, 0, 0, 0);                        /* IoErr() */
			u32 f[10] = { 0, e, 0, (u32)reason, sizeof reason, 0, 0, 0, 0, 0 };
			lvocall(dos, -468, f);                                            /* Fault(e, NULL, reason, len) */
			out(dos, S.not_inhibited); out(dos, names[i]); out(dos, S.lparen); out(dos, reason); out(dos, S.rparen);
		}
	}
	call(dos, -198, 0, 50, 0, 0, 0, 0);                                       /* Delay(1 s): device I/O ends */

	via2 = (volatile u8 *)(HWINFO[0] == HW_MAGIC && HWINFO[10] ? HWINFO[10] : 0x50F02000);
	call(exec, -120, 0, 0, 0, 0, 0, 0);                                       /* Disable() */
	via2[0x0400] |= 0x04;                                                     /* vDirB: PB2 output */
	via2[0x0000] &= (u8)~0x04;                                                /* vBufB: PB2 = 0, power off */
	call(exec, -126, 0, 0, 0, 0, 0, 0);                                       /* Enable() */
	call(dos, -198, 0, 100, 0, 0, 0, 0);                                      /* Delay(2 s) */

	if (ib && gfx) {
		static const u32 tags[] = { 0x80000047, 1, 0x80000038, 1, 0x80000036, 0, 0 };   /* SA_LikeWorkbench, SA_Quiet, SA_ShowTitle */
		u32 scr = call(ib, -612, 0, 0, 0, 0, 0, (u32)tags);                 /* OpenScreenTagList(NULL, tags) */
		if (scr) {
			u32 vp = scr + 44, rp = scr + 84, len = strlen_(S.safe), w, x, y;
			s32 sw = *(volatile short *)(scr + 12), sh = *(volatile short *)(scr + 14);
			call(gfx, -288, 0, 0, 0, 0, vp, 0);                               /* SetRGB4(vp, 0, 0, 0, 0) */
			{ u32 r[10] = { 1, 15, 15, 15, 0, 0, 0, 0, vp, 0 }; lvocall(gfx, -288, r); }
			call(gfx, -234, 0, 0, 0, 0, 0, rp);                               /* SetRast(rp, 0) */
			call(gfx, -342, 1, 0, 0, 0, 0, rp);                               /* SetAPen(rp, 1) */
			call(gfx, -348, 0, 0, 0, 0, 0, rp);                               /* SetBPen(rp, 0) */
			w = call(gfx, -54, len, 0, 0, 0, (u32)S.safe, rp);                /* TextLength */
			x = (u32)(sw > (s32)w ? (sw - (s32)w) / 2 : 0); y = (u32)(sh / 2);
			call(gfx, -240, x, y, 0, 0, 0, rp);                               /* Move */
			call(gfx, -60, len, 0, 0, 0, (u32)S.safe, rp);                    /* Text */
		}
	}
	call(exec, -318, 0, 0, 0, 0, 0, 0);                                       /* Wait(0): sleeps */
	return 0;
}
