/* Hardware probe: SYSTEM set (AmigaOS state). Offsets from the 3.1 includes: exec/execbase.h
 * (LibNode Version +20, Revision +22, IdString +24, OpenCnt +32; ExecBase SoftVer +34, MaxLocMem +62,
 * MaxExtMem +78, IntVects +84 (16 x 12: iv_Data, iv_Code, iv_Node), ThisTask +276, IdleCount +280,
 * DispCount +284, Quantum +288, SysFlags +292, IDNestCnt +294, TDNestCnt +295, AttnFlags +296,
 * MemList +322, ResourceList +336, DeviceList +350, LibList +378, TaskReady +406, TaskWait +420,
 * VBlankFrequency +530, PowerSupplyFrequency +531), exec/tasks.h (tc_State +15, tc_SigWait +22,
 * tc_SPReg +54, tc_SPLower +58, tc_SPUpper +62), dos/dosextens.h (pr_CLI +172, cli_CommandName +16;
 * DosList dol_Type +4, dol_Task +8, dol_Lock +12, dol_Startup +28, dol_DiskType +32, dol_Name +40,
 * dol_AssignName +16), dos/filehandler.h (FileSysStartupMsg, DosEnvec), intuition/intuitionbase.h
 * (FirstScreen +60), intuition/screens.h (Width +12, Height +14, Title +22, ViewPort +44, BitMap +184),
 * graphics/gfxbase.h (DisplayFlags +206, ChipRevBits0 +236, MemType +237), graphics/displayinfo.h
 * (DTAG_NAME $80003000, DTAG_DIMS $80001000, DTAG_DISP $80000000). Picasso96API.library: LVOs from
 * the SDK pragmas (p96AllocModeListTagList -72, p96FreeModeList -78, p96GetRTGDataTagList -180,
 * p96GetBoardDataTagList -186), tags from libraries/Picasso96.h (P96RD_NumberOfBoards $80040061,
 * P96BD_* $80050061..), struct P96Mode (Description +14, Width +62, Height +64, Depth +66, DisplayID +68). */
#include "hwp.h"

/* string from a system structure, read through safe_rd: resource nodes have no IdString field, so
 * that pointer can be anything */
static void sstr(char *d, u32 s, u32 n)
{
	u32 i;
	for (i = 0; i + 1 < n; i++) { u8 c = (u8)safe_rd(s + i, 1); if (safe_fault || !c || c == 13 || c == 10) break; d[i] = (char)c; }
	d[i] = 0;
}
static void cstr(char *d, u32 s, u32 n) { if (!s) { scpy(d, T(S_OS_NONAME), n); return; } sstr(d, s, n); }
/* a pointer into RAM (exec TypeOfMem, LVO -534) or into the Kickstart area ($F00000-$FFFFFF) */
static int memok(u32 p) { return p && (EXEC(-534, [RA1] = p) || (p >= 0x00F00000 && p < 0x01000000)); }
static void bstr(char *d, u32 b, u32 n) { const u8 *p = (const u8 *)(b << 2); u32 l, i; if (!b) { d[0] = 0; return; } l = p[0]; if (l >= n) l = n - 1; for (i = 0; i < l; i++) d[i] = (char)p[i + 1]; d[l] = 0; }

struct tk { char name[32]; u8 type, state; s8 pri; u32 used, size, wait; };
static void tasks(void)
{
	static struct tk t[64];
	u32 n = 0, lists[3] = { SysBase + 406, SysBase + 420, 0 }, l, i, me = FindTask(0), sp;
	__asm__ volatile("move.l %%sp,%0" : "=r"(sp));
	Disable();
	for (l = 0; l < 3; l++) {
		u32 nd = l == 2 ? *(u32 *)(SysBase + 276) : *(u32 *)lists[l];
		while (nd && n < 64) {
			if (l < 2 && !*(u32 *)nd) break;
			{
				struct tk *k = &t[n++];
				u32 cli, nm = *(u32 *)(nd + 10), spr = nd == me ? sp : *(u32 *)(nd + 54);
				k->type = *(u8 *)(nd + 8); k->state = *(u8 *)(nd + 15); k->pri = *(s8 *)(nd + 9);
				k->size = *(u32 *)(nd + 62) - *(u32 *)(nd + 58); k->used = *(u32 *)(nd + 62) - spr; k->wait = *(u32 *)(nd + 22);
				cstr(k->name, nm, 32);
				if (k->type == 13 && (cli = *(u32 *)(nd + 172)) != 0) {
					u32 cn = *(u32 *)((cli << 2) + 16);
					if (cn && *(u8 *)(cn << 2)) bstr(k->name, cn, 32);
				}
			}
			if (l == 2) break;
			nd = *(u32 *)nd;
		}
	}
	Enable();
	head(S_H_TASKS, n);
	for (i = 0; i < n; i++)
		P(S_OS_TASK, t[i].name, T(t[i].type == 13 ? S_OS_PROC : S_OS_TASKT),
		  T(t[i].state == 2 ? S_OS_RUN : t[i].state == 3 ? S_OS_READY : t[i].state == 4 ? S_OS_WAIT : S_OS_OTHER),
		  (s32)t[i].pri, t[i].used, t[i].size, t[i].wait);
}

struct lb { char name[30]; char id[44]; u16 ver, rev, open; };
static void libs(u32 list, int title)
{
	static struct lb b[96];
	u32 n = 0, nd, i;
	Forbid();
	for (nd = *(u32 *)list; nd && *(u32 *)nd && n < 96; nd = *(u32 *)nd) {
		struct lb *k = &b[n++];
		u32 ids = *(u32 *)(nd + 24);
		cstr(k->name, *(u32 *)(nd + 10), 30);
		k->id[0] = 0;
		if (memok(ids)) sstr(k->id, ids, 44);
		k->ver = *(u16 *)(nd + 20); k->rev = *(u16 *)(nd + 22); k->open = *(u16 *)(nd + 32);
	}
	Permit();
	head(title, n);
	for (i = 0; i < n; i++) P(S_OS_LIB, b[i].name, b[i].ver, b[i].rev, b[i].open, b[i].id);
}

static void ints(void)
{
	static const u16 nm[16] = { S_IV0, S_IV1, S_IV2, S_IV3, S_IV4, S_IV5, S_IV6, S_IV7, S_IV8, S_IV9, S_IV10, S_IV11, S_IV12, S_IV13, S_IV14, S_IV15 };
	static struct { u32 code, data; char name[30]; s8 pri; u8 v; } s[48];
	u32 n = 0, v, i;
	static u32 iv[16][2];
	Disable();
	for (v = 0; v < 16; v++) {
		u32 a = SysBase + 84 + v * 12, srv = v == 3 || v == 4 || v == 5 || v == 13 || v == 15;
		iv[v][0] = *(u32 *)(a + 4); iv[v][1] = *(u32 *)a;
		if (srv && iv[v][1]) {
			u32 nd;
			for (nd = *(u32 *)iv[v][1]; nd && *(u32 *)nd && n < 48; nd = *(u32 *)nd) {
				s[n].code = *(u32 *)(nd + 18); s[n].data = *(u32 *)(nd + 14); s[n].pri = *(s8 *)(nd + 9); s[n].v = (u8)v;
				cstr(s[n].name, *(u32 *)(nd + 10), 30);
				n++;
			}
		}
	}
	Enable();
	head(S_H_INTS);
	for (v = 0; v < 16; v++) {
		u32 srv = v == 3 || v == 4 || v == 5 || v == 13 || v == 15;
		P(S_OS_IV, T(nm[v]), iv[v][0], iv[v][1], srv ? T(S_OS_SRVCH) : T(S_EMPTY));
		for (i = 0; i < n; i++) if (s[i].v == v) P(S_OS_IVS, T(nm[v]), s[i].name, (s32)s[i].pri, s[i].code);
	}
}

static void mem(void)
{
	static struct { char name[30]; u32 lo, hi, fr; u16 at; s8 pri; } m[16];
	u32 n = 0, nd, i;
	Forbid();
	for (nd = *(u32 *)(SysBase + 322); nd && *(u32 *)nd && n < 16; nd = *(u32 *)nd) {
		cstr(m[n].name, *(u32 *)(nd + 10), 30);
		m[n].at = *(u16 *)(nd + 14); m[n].lo = *(u32 *)(nd + 20); m[n].hi = *(u32 *)(nd + 24); m[n].fr = *(u32 *)(nd + 28); m[n].pri = *(s8 *)(nd + 9);
		n++;
	}
	Permit();
	head(S_H_MEM);
	for (i = 0; i < n; i++) P(S_OS_MH, m[i].name, m[i].lo, m[i].hi - 1, m[i].at, (s32)m[i].pri, m[i].fr);
	P(S_OS_AVAIL, AvailMem(MEMF_CHIP), AvailMem(MEMF_CHIP | MEMF_LARGEST), AvailMem(MEMF_FAST), AvailMem(MEMF_FAST | MEMF_LARGEST), AvailMem(0));
}

struct de { u8 type; char name[32]; char dev[32]; u32 unit, surf, bpt, lo, hi, dt, task, lock, day; char aname[40]; };
static void doslist(void)
{
	static struct de d[48];
	u32 n = 0, dl, i;
	dl = DOS(-654, [RD1] = 1 | 4 | 8 | 16);
	while ((dl = DOS(-690, [RD1] = dl, [RD2] = 1 | 4 | 8 | 16)) != 0 && n < 48) {
		struct de *k = &d[n++];
		mset(k, 0, sizeof *k);
		k->type = (u8)*(u32 *)(dl + 4);
		bstr(k->name, *(u32 *)(dl + 40), 32);
		k->task = *(u32 *)(dl + 8);
		if (k->type == 0) {
			u32 st = *(u32 *)(dl + 28), fs = st << 2;
			if (st > 64 && EXEC(-534, [RA1] = fs) && *(u32 *)(fs + 4) && *(u32 *)(fs + 8) && EXEC(-534, [RA1] = *(u32 *)(fs + 8) << 2)) {
				u32 env = *(u32 *)(fs + 8) << 2;
				k->unit = *(u32 *)fs;
				bstr(k->dev, *(u32 *)(fs + 4), 32);
				k->surf = *(u32 *)(env + 12); k->bpt = *(u32 *)(env + 20); k->lo = *(u32 *)(env + 36); k->hi = *(u32 *)(env + 40);
				k->dt = *(u32 *)env >= 16 ? *(u32 *)(env + 64) : 0;
			}
		} else if (k->type == 2) { k->dt = *(u32 *)(dl + 32); k->day = *(u32 *)(dl + 16); }
		else if (k->type == 1) k->lock = *(u32 *)(dl + 12);
		else if (*(u32 *)(dl + 16)) scpy(k->aname, (const char *)*(u32 *)(dl + 16), 40);
	}
	DOS(-660, [RD1] = 1 | 4 | 8 | 16);
	head(S_H_DOSL);
	for (i = 0; i < n; i++) {
		struct de *k = &d[i];
		if (k->type == 0) { if (k->dev[0]) P(S_OS_DEV, k->name, k->dev, k->unit, k->surf, k->bpt, k->lo, k->hi, k->dt); else P(S_OS_DEVH, k->name, k->task); }
		else if (k->type == 2) P(S_OS_VOL, k->name, k->dt, k->day, k->task);
		else if (k->type == 1) {
			char p[120];
			p[0] = 0;
			if (!k->lock || !DOS(-402, [RD1] = k->lock, [RD2] = (u32)p, [RD3] = sizeof p)) scpy(p, T(S_OS_ASNP), sizeof p);
			P(S_OS_ASN, k->name, p);
		} else { char p[60]; sfmt(p, sizeof p, S_OS_ASNL, k->aname); P(S_OS_ASN, k->name, p); }
	}
}

static void screens(void)
{
	static struct { char t[40]; u32 w, h, d, id; } s[16];
	u32 n = 0, l, sc, i;
	if (!IntBase) return;
	/* the screen list under LockIBase; graphics calls only after UnlockIBase (an RTG graphics patch
	 * may take intuition's locks itself) */
	Forbid();
	l = lc(IntBase, -414, (u32[9]){ [RD0] = 0 });
	for (sc = *(u32 *)(IntBase + 60); sc && n < 16; sc = *(u32 *)sc) {
		u32 tt = *(u32 *)(sc + 22) ? *(u32 *)(sc + 22) : *(u32 *)(sc + 26);
		cstr(s[n].t, tt, 40);
		s[n].w = *(u16 *)(sc + 12); s[n].h = *(u16 *)(sc + 14);
		s[n].d = sc; s[n].id = 0;
		n++;
	}
	lc(IntBase, -420, (u32[9]){ [RA0] = l });
	for (i = 0; i < n && GfxBase; i++) {
		sc = s[i].d;
		s[i].d = lc(GfxBase, -960, (u32[9]){ [RA0] = sc + 184, [RD1] = 4 });
		s[i].id = lc(GfxBase, -792, (u32[9]){ [RA0] = sc + 44 });
	}
	Permit();
	head(S_H_SCREENS);
	for (i = 0; i < n; i++) P(S_OS_SCR, s[i].t, s[i].w, s[i].h, s[i].d, s[i].id);
}

static void gfx(void)
{
	u32 id = 0xFFFFFFFF, n = 0, crb;
	u8 b[64];
	if (!GfxBase) return;
	head(S_H_GFX);
	crb = *(u8 *)(GfxBase + 236);
	P(S_OS_GFX, *(u16 *)(GfxBase + 20), *(u16 *)(GfxBase + 22), crb, *(u8 *)(GfxBase + 237), *(u16 *)(GfxBase + 206));
	{
		static const u16 cb[5] = { S_CRB0, S_CRB1, S_CRB2, S_CRB3, S_CRB4 };
		char l[80];
		u32 k, m = 0;
		l[0] = 0;
		for (k = 0; k < 5; k++) if (crb & (1u << k)) { sfmt(l + m, sizeof l - m, S_SP_S, T(cb[k])); m = slen(l); }
		P(S_OS_CRB, l);
	}
	head(S_H_MODES);
	while ((id = lc(GfxBase, -732, (u32[9]){ [RD0] = id })) != 0xFFFFFFFF && n < 300) {
		u32 h = lc(GfxBase, -726, (u32[9]){ [RD0] = id }), w = 0, hh = 0, dp = 0, na = 0;
		char nm[34];
		nm[0] = 0;
		if (h) {
			mset(b, 0, sizeof b);
			if (lc(GfxBase, -756, (u32[9]){ [RA0] = h, [RA1] = (u32)b, [RD0] = 48, [RD1] = 0x80003000, [RD2] = id })) scpy(nm, (const char *)b + 16, 33);
			mset(b, 0, sizeof b);
			if (lc(GfxBase, -756, (u32[9]){ [RA0] = h, [RA1] = (u32)b, [RD0] = 64, [RD1] = 0x80001000, [RD2] = id })) {
				dp = *(u16 *)(b + 16);
				w = (u32)(*(s16 *)(b + 30) - *(s16 *)(b + 26) + 1); hh = (u32)(*(s16 *)(b + 32) - *(s16 *)(b + 28) + 1);
			}
			mset(b, 0, sizeof b);
			if (lc(GfxBase, -756, (u32[9]){ [RA0] = h, [RA1] = (u32)b, [RD0] = 48, [RD1] = 0x80000000, [RD2] = id })) na = *(u16 *)(b + 16);
		}
		P(S_OS_MODE, id, nm, w, hh, dp, na ? T(S_OS_NA) : T(S_EMPTY));
		n++;
		if (brk()) break;
	}
	P(S_OS_MCNT, n);
}

static void p96(void)
{
	u32 lib = OpenLibrary(T(S_LIB_P96), 0), nb = 0, b, tags[16], l, nd, n = 0;
	head(S_H_P96);
	if (!lib) { notdone(S_NOT_OPENED, S_P9_O, T(S_R_NOTFOUND)); return; }
	P(S_P9_LIB, *(u16 *)(lib + 20), *(u16 *)(lib + 22));
	if (*(u16 *)(lib + 16) < 192) notdone(S_NOT_READ, S_P9_O_RTG, T(S_P9_R_OLD));
	else {
		tags[0] = 0x80040061; tags[1] = (u32)&nb; tags[2] = 0;
		lc(lib, -180, (u32[9]){ [RA0] = (u32)tags });
		P(S_P9_BOARDS, nb);
		for (b = 0; b < nb && b < 8; b++) {
			u32 name = 0, chip = 0, tot = 0, fr = 0, lg = 0, fmt = 0, clk = 0;
			tags[0] = 0x80050061; tags[1] = (u32)&name; tags[2] = 0x80050062; tags[3] = (u32)&chip;
			tags[4] = 0x80050064; tags[5] = (u32)&tot; tags[6] = 0x80050065; tags[7] = (u32)&fr;
			tags[8] = 0x80050066; tags[9] = (u32)&lg; tags[10] = 0x80050068; tags[11] = (u32)&fmt;
			tags[12] = 0x80050069; tags[13] = (u32)&clk; tags[14] = 0;
			lc(lib, -186, (u32[9]){ [RD0] = b, [RA0] = (u32)tags });
			P(S_P9_BOARD, b, name ? (const char *)name : T(S_EMPTY), chip ? (const char *)chip : T(S_EMPTY), tot, fr, lg, fmt, clk);
		}
	}
	tags[0] = 0;
	l = lc(lib, -72, (u32[9]){ [RA0] = (u32)tags });
	if (!l) notdone(S_NOT_READ, S_P9_O_MODES, T(S_R_NOMEM));
	else {
		for (nd = *(u32 *)l; *(u32 *)nd; nd = *(u32 *)nd) n++;
		P(S_P9_MODES, n);
		for (nd = *(u32 *)l; *(u32 *)nd; nd = *(u32 *)nd) {
			char d[50];
			trimcpy(d, (const u8 *)(nd + 14), 48);
			P(S_P9_MODE, *(u32 *)(nd + 68), d, *(u16 *)(nd + 62), *(u16 *)(nd + 64), *(u16 *)(nd + 66));
		}
		lc(lib, -78, (u32[9]){ [RA0] = l });
	}
	CloseLibrary(lib);
}

void set_system(void)
{
	head(S_H_EXEC);
	P(S_OS_EXEC, *(u16 *)(SysBase + 20), *(u16 *)(SysBase + 34), *(u16 *)(SysBase + 296), *(u8 *)(SysBase + 530), *(u8 *)(SysBase + 531),
	  *(u32 *)(SysBase + 62), *(u32 *)(SysBase + 78));
	P(S_OS_EXEC2, *(u32 *)(SysBase + 280), *(u32 *)(SysBase + 284), *(u16 *)(SysBase + 288), *(u16 *)(SysBase + 292),
	  (s32)*(s8 *)(SysBase + 294), (s32)*(s8 *)(SysBase + 295));
	tasks();
	libs(SysBase + 378, S_H_LIBS);
	libs(SysBase + 350, S_H_DEVS);
	libs(SysBase + 336, S_H_RES);
	ints();
	mem();
	doslist();
	screens();
	gfx();
	p96();
}
