/* Crash capture (level 2 of the machine reports; docs/diagnostics.md "Machine reports"). Every exception that
 * reaches exec's handler and ends a program or the system, and every dead-end Alert(), is recorded
 * with registers, exception frame, stack, code bytes, task or process, the loaded segment holding the
 * PC and the tail of the RAM log, into "Crash report.txt" (text, one 8 KB slot per entry) and "Crash
 * report.bin" (binary records, the same slot) on the HFS partition of the boot disk. The blocks are
 * written through the 53C96 directly (scsi.c scsi_raw), not through DOS or the device task, so the
 * report is written while DOS or the system is dead; the slot LBAs come from the report table
 * (report.h). The record waits in crash_rec (link.ld: outside the image, kept by a ColdReboot) while
 * the SCSI bus is in use, and the VIA1 tick writes it once the bus is free, at the latest 10 s later
 * (the request that holds the bus is then taken as dead), or at the next start after a reset.
 * Which exceptions end a program: exec's exception handler (exceptions.asm) calls the task's
 * tc_TrapCode; exec's default (ExecBase TaskTrapCode, alert.asm DfltTaskTrap: dead-end alert) and
 * dos.library's AbortHandler for processes (doslib.asm 1306: "Software Failure" requester, Suspend or
 * Reboot) are in the Kickstart ROM. A trap code elsewhere is a program's own handler, which may
 * resume: not recorded. Exceptions in supervisor mode always end the system. DfltTaskTrap enters
 * Alert's code directly (alert.asm 190-192), not through the library vector, so such a crash is the
 * exception record alone; Alert() through its vector (alert_hook) is recorded when AT_DeadEnd
 * (bit 31) is set, unless it follows a recorded exception of the same vector within 2 s. An access fault that the
 * extension's fault-loop guard gave up (chip.c acc_fault_c) is recorded whoever handles it, with a "Fault loop" line.
 * Structures: exec/execbase.i (ThisTask $114, TaskTrapCode $130, ResModules $12C, IDNestCnt $126,
 * TDNestCnt $127, TaskReady $196, TaskWait $1A4), exec/tasks.i (tc_State 15, tc_SPReg 54,
 * tc_SPLower 58, tc_SPUpper 62, tc_TrapCode 50), dos/dosextens.h (pr_SegList 128, pr_CLI 172;
 * cli_CommandName 16, cli_Module 60), dos/doshunks.h and the LoadSeg segment layout (size long at -4,
 * next BPTR at 0, code from +4), exec/resident.h (rt_EndSkip 6, rt_Name 14, rt_IdString 18). */
#include "vecs.h"
#include "../report.h"

/* report strings (LANGUAGE.md LR-10): the crash report's string table */
#define C_TITLE    "Crash report 000000 (level 2: Kickstart extension, independent of AmigaOS DOS)"
#define C_H_EVENT  "== Event =="
#define C_H_TASK   "== Task =="
#define C_H_REGS   "== Registers =="
#define C_H_SEG    "== Segment =="
#define C_H_CODE   "== Code =="
#define C_H_STACK  "== Stack =="
#define C_H_MACH   "== Machine =="
#define C_H_LOG    "== RAM log =="
#define C_H_END    "== End =="
#define C_EXC      "Exception: vector "
#define C_SR       ", SR "
#define C_PC       ", PC "
#define C_FMT      ", frame format "
#define C_ACCESS   "Access: address "
#define C_SSW      ", SSW "
#define C_LOOP     "Fault loop: the same access fault "
#define C_LOOP2    " times in a row without its instruction completing; given up by the Kickstart extension"
#define C_ISTK     "Interrupt stack overflow: the canary at the bottom of the Kickstart extension's interrupt stack ("
#define C_ISTK2    ", 64 bytes) overwritten"
#define C_ISTK3    "Found by the VIA1 tick at PC "
#define C_ISTK4    "; deepest use "
#define C_ISTK5    " of 16384 bytes; the bytes below the stack were written over (vbr.c)"
#define C_NOREGS   "Not recorded: registers (the overflow is found by the tick, not at an instruction)"
#define C_ALERT    "Alert: "
#define C_DEADEND  " (dead end)"
#define C_FROM     " from "
#define C_MODE_S   "Mode: supervisor"
#define C_MODE_U   "Mode: user"
#define C_BOOT     "Boot: "
#define C_TICKS    ", time since the Kickstart start: "
#define C_SECS     " s"
#define C_TASK     "Task: "
#define C_PROC     " (process)"
#define C_TASKT    " (task)"
#define C_NOTASK   "Not read: task (ExecBase or ThisTask outside RAM)"
#define C_CMD      "Command: "
#define C_STATE    "State "
#define C_PRI      ", priority "
#define C_STACKR   "Stack: "
#define C_SP       ", stack pointer "
#define C_TRAP     "Trap code: "
#define C_TRAPEX   " (exec default: dead-end alert)"
#define C_TRAPROM  " (in the Kickstart ROM: dos.library requester)"
#define C_NEST     "Disable nesting "
#define C_FORBID   ", Forbid nesting "
#define C_USP      "USP "
#define C_SSP      ", SSP "
#define C_SEGPROG  "PC in program \""
#define C_HUNK     "\", hunk "
#define C_OTHER    " (code of another process)"
#define C_SEGAT    ", segment "
#define C_ROMMOD   "PC in Kickstart module \""
#define C_ROMAT    "\" at RomTag "
#define C_PLUS     " + "
#define C_EXT      "PC in the Kickstart extension at + "
#define C_NEARLIB  "PC not in a loaded segment; nearest library base below: \""
#define C_NOSEG    "Not found: segment holding the PC (not in a program, the Kickstart ROM or a library)"
#define C_NOMEM    "Not read: bytes at "
#define C_NOMEMR   " (no RAM there)"
#define C_VBR      "VBR "
#define C_CACR     ", CACR "
#define C_TC       ", TC "
#define C_AMIGAV   "Amiga table handler for the vector: "
#define C_DROPPED  "Events not recorded while this one waited: "
#define C_NOLOG    "Not recorded: RAM log (release build)"
#define C_WAITED   "Written after the SCSI bus was free again"
#define C_FORCED   "Written after 10 s with the SCSI bus still held (its request taken as dead)"
#define C_LATER    "Written at the next start (after a reset)"

#define HWINFO ((volatile u32 *)0x00F7F000)
#define HW_MAGIC 0x414F5348
#define L32(a) (*(volatile u32 *)(a))
#define W16(a) (*(volatile u16 *)(a))
#define B8(a)  (*(volatile u8 *)(a))

extern volatile u32 ticks_c, frames_c, blog_pos;     /* frames_c: 50 Hz from VIA1 T2, real time */
extern u8 blog_buf[];
int vecs_ram_addr(u32 a);
int scsi_raw(int id, int write, u32 lba, u32 n, u8 *buf, int force);

u32 crash_regs[16];                       /* cart.S exc_hook / alert_hook: d0-d7, a0-a6 at entry */
extern u8 crash_buf[];                    /* link.ld: the record, outside the image (kept by a ColdReboot) */
#define REC_PENDING 0x43525348            /* 'CRSH' */
#define REC_WRITTEN 0x43525357            /* 'CRSW' */
struct crec {
	u32 magic, tick, boot, vec, alert, how, dropped, tn, dn, pad[7];
	char text[RPT_SLOT_BYTES];
	u8 dump[RPT_SLOT_BYTES];
};
#define R ((struct crec *)crash_buf)

static volatile u8 busy;
static u32 last_vec, last_tick, boot_now;
/* chip.c acc_fault_c: a fault loop given up (crash_loop_n faults in a row), its frame passed on to the old vector
 * with this PC; recorded whoever handles the access fault (vecs.c exc_report), once per 2 s for the same PC */
u32 crash_loop_pc, crash_loop_n;
static u32 rec_loop, loop_last_pc, loop_last_tick, rec_deep;

/* ---- text and dump builders ---- */
static void ps(const char *s) { while (*s && R->tn < RPT_SLOT_BYTES - 128) R->text[R->tn++] = *s++; }
static void pc(char c) { if (R->tn < RPT_SLOT_BYTES - 128) R->text[R->tn++] = c; }
static void nl(void) { pc('\r'); }
static void line(const char *s) { ps(s); nl(); }
static void pd(u32 v) { char b[12]; int i = 0; do { b[i++] = (char)('0' + v % 10); v /= 10; } while (v); while (i--) pc(b[i]); }
static void psd(s32 v) { if (v < 0) { pc('-'); v = -v; } pd((u32)v); }
static void ph(u32 v, int n) { static const char h[] = "0123456789ABCDEF"; pc('$'); while (n--) pc(h[(v >> (4 * n)) & 15]); }
static void pstr(u32 s, u32 max)
{
	u32 i;
	if (!s || !vecs_ram_addr(s)) { pc('?'); return; }
	for (i = 0; i < max && B8(s + i); i++) pc(B8(s + i) >= 32 && B8(s + i) < 127 ? (char)B8(s + i) : '.');
}
static void pbstr(u32 b)                  /* BCPL string at BPTR b */
{
	u32 s = b << 2, n, i;
	if (!b || !vecs_ram_addr(s)) { pc('?'); return; }
	n = B8(s);
	for (i = 1; i <= n && i < 64; i++) pc(B8(s + i) >= 32 && B8(s + i) < 127 ? (char)B8(s + i) : '.');
}
static void hexrows(u32 a, u32 n)
{
	u32 r, i;
	for (r = 0; r < n; r += 16) {
		ps("  "); ph(a + r, 8); pc(':');
		if (!vecs_ram_addr(a + r) || !vecs_ram_addr(a + r + 15)) { ps(" "); ps(C_NOMEM); ph(a + r, 8); ps(C_NOMEMR); nl(); continue; }
		for (i = 0; i < 16; i += 2) { pc(' '); ph(W16(a + r + i), 4); }
		nl();
	}
}
static void drec(u32 tag, u32 src, u32 n, int mem)     /* mem: src is an address to read guarded */
{
	u8 *d = R->dump;
	u32 i, m = (n + 3) & ~3u;
	if (R->dn + 8 + m > RPT_SLOT_BYTES) return;
	*(u32 *)(d + R->dn) = tag; *(u32 *)(d + R->dn + 4) = n;
	for (i = 0; i < m; i++) {
		u8 v = 0;
		if (i < n) v = mem ? (vecs_ram_addr(src + i) ? B8(src + i) : 0) : ((const u8 *)src)[i];
		d[R->dn + 8 + i] = v;
	}
	R->dn += 8 + m;
}

static void head_(const char *s) { line(s); }
static const char *vec_name(u32 v)
{
	switch (v) {
	case 2: return "access fault"; case 3: return "address error"; case 4: return "illegal instruction";
	case 5: return "zero divide"; case 6: return "CHK"; case 7: return "TRAPV"; case 8: return "privilege violation";
	case 10: return "line 1010 emulator"; case 11: return "line 1111 emulator"; case 14: return "format error";
	case 24: return "spurious interrupt"; default: return "other";
	}
}

/* ---- segment search ---- */
static int in_seglist(u32 bptr, u32 pc_, u32 *hunk, u32 *off, u32 *start)
{
	u32 n;
	for (n = 0; bptr && n < 256; n++) {
		u32 s = bptr << 2, size;
		if (!vecs_ram_addr(s) || !vecs_ram_addr(s - 4)) return 0;
		size = L32(s - 4);
		if (pc_ >= s + 4 && pc_ < s - 4 + size) { *hunk = n; *off = pc_ - (s + 4); *start = s + 4; return 1; }
		bptr = L32(s);
	}
	return 0;
}
/* the program of a process: its CLI command (cli_Module) or the seglist array (pr_SegList, entries 1-3) */
static int proc_seg(u32 t, u32 pc_, u32 *hunk, u32 *off, u32 *start, u32 *name_bstr)
{
	u32 cli, arr, k;
	if (B8(t + 8) != 13) return 0;
	cli = L32(t + 172) << 2;
	*name_bstr = 0;
	if (cli && vecs_ram_addr(cli)) {
		*name_bstr = L32(cli + 16);
		if (in_seglist(L32(cli + 60), pc_, hunk, off, start)) return 1;
	}
	arr = L32(t + 128) << 2;
	if (arr && vecs_ram_addr(arr))
		for (k = 1; k <= 3; k++) if (in_seglist(L32(arr + 4 * k), pc_, hunk, off, start)) { if (!*name_bstr) *name_bstr = 0; return 1; }
	return 0;
}
static void segment(u32 eb, u32 task, u32 pc_)
{
	u32 hunk, off, start, nb, l;
	head_(C_H_SEG);
	if (eb && task && vecs_ram_addr(task) && proc_seg(task, pc_, &hunk, &off, &start, &nb)) {
		ps(C_SEGPROG); if (nb) pbstr(nb); else pstr(L32(task + 10), 32); ps(C_HUNK); pd(hunk); ps(C_PLUS); ph(off, 6); ps(C_SEGAT); ph(start, 8); nl();
		return;
	}
	if (eb) {
		static const u16 lists[2] = { 0x196, 0x1A4 };
		for (l = 0; l < 2; l++) {
			u32 n = L32(eb + lists[l]), k;
			for (k = 0; n && L32(n) && vecs_ram_addr(n) && k < 128; k++, n = L32(n))
				if (proc_seg(n, pc_, &hunk, &off, &start, &nb)) {
					ps(C_SEGPROG); if (nb) pbstr(nb); else pstr(L32(n + 10), 32); ps(C_HUNK); pd(hunk); ps(C_PLUS); ph(off, 6);
					ps(C_SEGAT); ph(start, 8); ps(C_OTHER); nl();
					return;
				}
		}
	}
	if (pc_ >= 0x00F80000 && pc_ < 0x01000000 && eb) {
		u32 a = L32(eb + 0x12C), best = 0, k;
		for (k = 0; a && vecs_ram_addr(a) && k < 512; k++, a += 4) {
			u32 rt = L32(a);
			if (!rt) break;
			if (rt & 0x80000000) { a = (rt & 0x7FFFFFFF) - 4; continue; }
			if (rt <= pc_ && rt > best && pc_ < L32(rt + 6)) best = rt;
		}
		if (best) { ps(C_ROMMOD); pstr(L32(best + 18), 48); ps(C_ROMAT); ph(best, 8); ps(C_PLUS); ph(pc_ - best, 6); nl(); return; }
	}
	if (pc_ >= 0x00F00000 && pc_ < 0x00F80000) { ps(C_EXT); ph(pc_ - 0x00F00000, 6); nl(); return; }
	if (eb) {
		u32 n = L32(eb + 378), best = 0, k;                    /* LibList */
		for (k = 0; n && L32(n) && vecs_ram_addr(n) && k < 256; k++, n = L32(n))
			if (n <= pc_ && n > best && pc_ - n < 0x40000 && n < 0x00F00000) best = n;
		if (best) { ps(C_NEARLIB); pstr(L32(best + 10), 32); ps("\" "); ph(best, 8); ps(C_PLUS); ph(pc_ - best, 6); nl(); return; }
	}
	line(C_NOSEG);
}

static u32 rd_cacr(void) { u32 v; __asm__ volatile("movec %%cacr, %0" : "=d"(v)); return v; }
static u32 rd_tc(void) { u32 v; __asm__ volatile("movec %%tc, %0" : "=d"(v)); return v; }
static u32 rd_vbr(void) { u32 v; __asm__ volatile("movec %%vbr, %0" : "=d"(v)); return v; }
static u32 rd_usp(void) { u32 v; __asm__ volatile("move.l %%usp, %0" : "=a"(v)); return v; }

/* the record for one event; supervisor, IPL 7. kind 1 exception (frame), 2 alert */
static void build(int kind, u32 frame, u32 vec, u32 alert, u32 caller)
{
	u32 eb = L32(4), task = 0, sr = 0, pc_ = caller, sp, i, ssp;
	u32 regs[16];
	if (!vecs_ram_addr(eb) || (eb & 1)) eb = 0;
	if (eb) task = L32(eb + 0x114);
	if (task && (!vecs_ram_addr(task) || (task & 1))) task = 0;
	for (i = 0; i < 15; i++) regs[i] = crash_regs[i];
	R->tn = 0; R->dn = 16; R->how = 0; R->dropped = 0;
	R->boot = boot_now; R->tick = frames_c; R->vec = vec; R->alert = alert;
	line(C_TITLE); nl();
	head_(C_H_EVENT);
	if (kind == 1) {
		u16 fv = W16(frame + 6);
		u32 fmt = fv >> 12;
		static const u8 fsz[16] = { 8, 8, 12, 12, 16, 0, 0, 60, 0, 0, 0, 0, 0, 0, 0, 0 };
		sr = W16(frame); pc_ = L32(frame + 2);
		ssp = frame + (fsz[fmt] ? fsz[fmt] : 8);
		ps(C_EXC); pd(vec); pc(' '); pc('('); ps(vec_name(vec)); pc(')'); ps(C_SR); ph(sr, 4); ps(C_PC); ph(pc_, 8); ps(C_FMT); pd(fmt); nl();
		if (fmt == 7) { ps(C_ACCESS); ph(L32(frame + 0x14), 8); ps(C_SSW); ph(W16(frame + 0x0C), 4); nl(); }
		if (rec_loop) { ps(C_LOOP); pd(rec_loop); ps(C_LOOP2); nl(); }
		line(sr & 0x2000 ? C_MODE_S : C_MODE_U);
		sp = (sr & 0x2000) ? ssp : rd_usp();
		regs[15] = sp;
		drec(0x4652414D, frame, fsz[fmt] ? fsz[fmt] : 8, 1);   /* 'FRAM' */
	} else if (kind == 3) {                                   /* crash_istack: caller = the tick's PC, alert = istack */
		__asm__ volatile("move.w %%sr, %0" : "=d"(sr));
		ps(C_ISTK); ph(alert, 8); ps(C_ISTK2); nl();
		ps(C_ISTK3); ph(caller, 8); ps(C_ISTK4); pd(rec_deep); ps(C_ISTK5); nl();
		ssp = 0;
		sp = alert - 128;                                      /* the Stack part: 128 bytes below it, then the canary */
		regs[15] = sp;
	} else {
		__asm__ volatile("move.w %%sr, %0" : "=d"(sr));
		ps(C_ALERT); ph(alert, 8); if (alert & 0x80000000) ps(C_DEADEND); ps(C_FROM); ph(caller, 8); nl();
		ssp = 0;
		sp = crash_regs[15];
		regs[15] = sp;
	}
	ps(C_BOOT); pd(boot_now); ps(C_TICKS); pd(frames_c / 50); ps(C_SECS); nl();
	nl();
	head_(C_H_TASK);
	if (!task) line(C_NOTASK);
	else {
		ps(C_TASK); ph(task, 8); ps(" \""); pstr(L32(task + 10), 40); pc('"'); ps(B8(task + 8) == 13 ? C_PROC : C_TASKT); nl();
		if (B8(task + 8) == 13 && L32(task + 172) && vecs_ram_addr(L32(task + 172) << 2)) { ps(C_CMD); pc('"'); pbstr(L32((L32(task + 172) << 2) + 16)); pc('"'); nl(); }
		ps(C_STATE); pd(B8(task + 15)); ps(C_PRI); psd((signed char)B8(task + 9)); nl();
		ps(C_STACKR); ph(L32(task + 58), 8); pc('-'); ph(L32(task + 62), 8); ps(C_SP); ph(sp, 8); nl();
		ps(C_TRAP); ph(L32(task + 50), 8);
		if (eb && L32(task + 50) == L32(eb + 0x130)) ps(C_TRAPEX); else if (L32(task + 50) >= 0x00F80000 && L32(task + 50) < 0x01000000) ps(C_TRAPROM);
		nl();
		drec(0x5441534B, task, 232, 1);                         /* 'TASK' */
	}
	if (eb) { ps(C_NEST); psd((signed char)B8(eb + 0x126)); ps(C_FORBID); psd((signed char)B8(eb + 0x127)); nl(); }
	nl();
	head_(C_H_REGS);
	if (kind == 3) line(C_NOREGS);
	else for (i = 0; i < 16; i++) {
		static const char rn[] = "D0D1D2D3D4D5D6D7A0A1A2A3A4A5A6A7";
		pc(rn[2 * i]); pc(rn[2 * i + 1]); pc(' '); ph(regs[i], 8); pc(i % 8 == 7 ? '\r' : ' ');
	}
	ps(C_USP); ph(rd_usp(), 8); ps(C_SSP); ph(ssp, 8); nl();
	{ u32 h[8]; h[0] = 0; h[1] = (u32)kind; h[2] = kind == 1 ? vec : alert; h[3] = pc_; h[4] = sr; h[5] = boot_now; h[6] = frames_c; h[7] = task;
	  drec(0x48454144, (u32)h, 32, 0); }                         /* 'HEAD' (entry number set at write) */
	if (kind != 3) drec(0x52454753, (u32)regs, 64, 0);            /* 'REGS' */
	nl();
	segment(eb, task, pc_);
	nl();
	head_(C_H_CODE);
	hexrows((pc_ & ~15u) - 32, 80);
	drec(0x434F4445, pc_ - 256, 512, 1);                          /* 'CODE': PC - 256 .. PC + 256 */
	nl();
	head_(C_H_STACK);
	hexrows(sp & ~1u, 256);
	drec(0x5354414B, sp & ~1u, 4096, 1);                          /* 'STAK': 4 KB from the stack pointer */
	nl();
	head_(C_H_MACH);
	ps(C_VBR); ph(rd_vbr(), 8); ps(C_CACR); ph(rd_cacr(), 8); ps(C_TC); ph(rd_tc(), 8); nl();
	if (kind == 1) { ps(C_AMIGAV); ph(vbr_get((int)(vec & 255)), 8); nl(); }
	nl();
	head_(C_H_LOG);
#ifdef RELEASE
	line(C_NOLOG);
#else
	{
		u32 p = blog_pos, n = p < 1536 ? p : 1536, k;
		k = p - n;
		if (k) while (k < p && blog_buf[k++ & (BLOG_SIZE - 1)] != '\n') ;     /* from the first whole line */
		for (; k < p; k++) { char c = (char)blog_buf[k & (BLOG_SIZE - 1)]; pc(c == '\n' ? '\r' : c); }
		if (n && blog_buf[(p - 1) & (BLOG_SIZE - 1)] != '\n') nl();
		n = p < 2048 ? p : 2048;
		if (R->dn + 8 + ((n + 3) & ~3u) <= RPT_SLOT_BYTES) {    /* 'BLOG': drec's layout, read from the ring */
			u8 *d = R->dump + R->dn;
			*(u32 *)d = 0x424C4F47; *(u32 *)(d + 4) = n;
			for (k = 0; k < ((n + 3) & ~3u); k++) d[8 + k] = k < n ? blog_buf[(p - n + k) & (BLOG_SIZE - 1)] : 0;
			R->dn += 8 + ((n + 3) & ~3u);
		}
	}
#endif
	nl();
	*(u32 *)R->dump = 0x43525344; *(u32 *)(R->dump + 4) = 1;          /* 'CRSD', version */
	R->magic = REC_PENDING;
	last_vec = kind == 1 ? vec : 0; last_tick = frames_c;
}

/* ---- writing (scsi.c scsi_raw: 0 done, -1 bus in use, other: error) ---- */
static u32 tab[128], blkbuf[128];
static int tab_ok;
static int load_table(int force)
{
	u32 i, s = 0;
	int r;
	if (tab_ok) return 0;
	if (HWINFO[0] != HW_MAGIC || HWINFO[1] < 3 || !HWINFO[23]) return 2;
	r = scsi_raw((int)HWINFO[16], 0, HWINFO[23] - 1, 1, (u8 *)tab, force);
	if (r == -1) return 1;
	if (r || tab[0] != RPT_MAGIC) return 2;
	for (i = 0; i < 127; i++) s += tab[i];
	if (tab[127] != ~s) return 2;
	tab_ok = 1;
	return 0;
}
static struct rpt_ent *find_ent(u32 kind)
{
	u32 i;
	for (i = 0; i < tab[2] && i < RPT_MAXF; i++) if (RPT_ENT(tab, i)->kind == kind) return RPT_ENT(tab, i);
	return 0;
}

/* 0 written, 1 bus in use (later), 2 not writable (no table or files, SCSI error) */
static int write_rec(int force)
{
	struct rpt_ent *t, *b;
	u32 sb, k, maxe = 0, e, slot, i, dpos;
	int id = (int)HWINFO[16], r = load_table(force);
	if (r) return r;
	t = find_ent(RK_CRASH); b = find_ent(RK_CRASH_BIN);
	if (!t || !t->slots || t->blocks / t->slots * 512 < RPT_SLOT_BYTES) return 2;
	sb = t->blocks / t->slots;
	for (k = 0; k < t->slots; k++) {                           /* entry numbers in the slots' first lines */
		const char *p = (const char *)blkbuf;
		r = scsi_raw(id, 0, t->lba + k * sb, 1, (u8 *)blkbuf, force);
		if (r == -1) return 1;
		if (r) return 2;
		if (p[0] == 'C' && p[1] == 'r' && p[12] == ' ') {
			for (e = 0, i = 13; i < 19 && p[i] >= '0' && p[i] <= '9'; i++) e = e * 10 + (u32)(p[i] - '0');
			if (i == 19 && e > maxe) maxe = e;
		}
	}
	e = maxe + 1;
	slot = (e - 1) % t->slots;
	for (i = 0, k = e; i < 6; i++, k /= 10) R->text[18 - i] = (char)('0' + k % 10);
	{
		u32 tn = R->tn;
		if (R->how) line(R->how == 1 ? C_WAITED : R->how == 2 ? C_FORCED : C_LATER);
		if (R->dropped) { ps(C_DROPPED); pd(R->dropped); nl(); }
		line(C_H_END);
		for (i = R->tn; i < RPT_SLOT_BYTES - 1; i++) R->text[i] = ' ';
		R->text[RPT_SLOT_BYTES - 1] = '\r';
		R->tn = tn;
	}
	*(u32 *)(R->dump + 8) = R->dn;
	for (dpos = 16; dpos + 8 <= R->dn; dpos += 8 + ((*(u32 *)(R->dump + dpos + 4) + 3) & ~3u))
		if (*(u32 *)(R->dump + dpos) == 0x48454144) { *(u32 *)(R->dump + dpos + 8) = e; break; }   /* 'HEAD': entry number */
	for (i = R->dn; i < RPT_SLOT_BYTES; i++) R->dump[i] = 0;
	r = scsi_raw(id, 1, t->lba + slot * sb, RPT_SLOT_BYTES / 512, (u8 *)R->text, force);
	if (r == -1) return 1;
	if (r) return 2;
	if (b && b->slots == t->slots && b->blocks / b->slots * 512 >= RPT_SLOT_BYTES)
		(void)scsi_raw(id, 1, b->lba + slot * (b->blocks / b->slots), RPT_SLOT_BYTES / 512, R->dump, force);
	puts_("[crash] report "); dec_(e); puts_(" written to the crash report slot "); dec_(slot); puts_("\n");
	return 0;
}

static void try_write(int force)
{
	int r = write_rec(force);
	if (r == 0) R->magic = REC_WRITTEN;
	else if (r == 2) { R->magic = 0; puts_("[crash] report not written (no report table or SCSI error)\n"); }
}

static u32 boot_count(void) { return HWINFO[0] == HW_MAGIC ? HWINFO[13] : 0; }

/* exc_report (vecs.c): an exception that goes on to exec's handler; supervisor, exception frame at frame */
void crash_exc(u32 frame, u32 vec)
{
	u16 sr = W16(frame), osr;
	u32 loop = vec == 2 && crash_loop_n && L32(frame + 2) == crash_loop_pc ? crash_loop_n : 0;
	crash_loop_n = 0;
	if (busy) return;
	if (loop) {                                                /* a fault loop: recorded whatever handles it */
		if (L32(frame + 2) == loop_last_pc && frames_c - loop_last_tick < 100) return;
		loop_last_pc = L32(frame + 2); loop_last_tick = frames_c;
	} else if (!(sr & 0x2000)) {                               /* user mode: does the task's trap code end it? */
		u32 eb = L32(4), task = vecs_ram_addr(eb) ? L32(eb + 0x114) : 0, tc;
		if (task && vecs_ram_addr(task)) {
			tc = L32(task + 50);
			if (tc != L32(eb + 0x130) && !(tc >= 0x00F80000 && tc < 0x01000000)) return;   /* a program's own handler */
		}
	}
	__asm__ volatile("move.w %%sr, %0\n\tori.w #0x0700, %%sr" : "=d"(osr) :: "memory");
	busy = 1;
	boot_now = boot_count();
	if (R->magic == REC_PENDING) R->dropped++;
	else {
		puts_(loop ? "[crash] fault loop recorded\n" : "[crash] exception recorded\n");
		rec_loop = loop; build(1, frame, vec, 0, 0); rec_loop = 0;
		try_write(0);
	}
	busy = 0;
	__asm__ volatile("move.w %0, %%sr" :: "d"(osr) : "memory");
}

/* the VIA1 tick (vbr.c istack_check, IPL 6): the canary at the bottom of the interrupt stack lo found overwritten,
 * with the tick's interrupted PC and the deepest use in bytes; once per 2 s */
void crash_istack(u32 pc_, u32 lo, u32 deep)
{
	static u32 said, said_tick;
	u16 osr;
	if (busy || (said && frames_c - said_tick < 100)) return;
	said = 1; said_tick = frames_c;
	__asm__ volatile("move.w %%sr, %0\n\tori.w #0x0700, %%sr" : "=d"(osr) :: "memory");
	busy = 1;
	boot_now = boot_count();
	if (R->magic == REC_PENDING) R->dropped++;
	else {
		puts_("[crash] interrupt stack overflow recorded\n");
		rec_deep = deep; build(3, 0, 0, lo, pc_);
		try_write(0);
	}
	busy = 0;
	__asm__ volatile("move.w %0, %%sr" :: "d"(osr) : "memory");
}

/* alert_report (vecs.c): Alert() through its library vector, in the caller's mode */
static u32 a_num, a_caller;
static void alert_sv(void)
{
	busy = 1;
	boot_now = boot_count();
	if (R->magic == REC_PENDING) R->dropped++;
	else { puts_("[crash] dead-end alert recorded\n"); build(2, 0, 0, a_num, a_caller); try_write(0); }
	busy = 0;
}
void crash_alert(u32 num, u32 caller)
{
	if (!(num & 0x80000000) || busy) return;
	if (last_vec && (num & 0x7FFFFFFF) == last_vec && frames_c - last_tick < 100) return;   /* the exception just recorded (2 s) */
	crash_regs[15] += 20;                                      /* the caller's SP: alert_hook's 16 bytes and JSR's return address */
	a_num = num; a_caller = caller;
	crash_super(alert_sv);
}

/* VIA1 tick (vecs.c vecs_service1), IPL 6: a record still waiting is written once the bus is free */
void crash_tick(void)
{
	if (R->magic != REC_PENDING || busy || (ticks_c & 255)) return;
	busy = 1;
	boot_now = boot_count();
	if (R->boot != boot_now) R->how = 3;
	else if (frames_c - R->tick > 500) R->how = 2;              /* 10 s (frames_c: 50 Hz) */
	else R->how = 1;
	try_write(R->how == 2);
	busy = 0;
}

/* fn in supervisor mode at IPL 7, through exec Supervisor() (exceptions.asm Supervisor010: also from
 * supervisor mode) */
void (*crash_fn)(void);
__asm__(
"	.globl	crash_super\n"
"crash_super:\n"
"	movem.l	%d2-%d7/%a2-%a6, -(%sp)\n"
"	move.l	48(%sp), crash_fn\n"
"	move.l	4.w, %a6\n"
"	lea	1f(%pc), %a5\n"
"	jsr	-30(%a6)\n"
"	movem.l	(%sp)+, %d2-%d7/%a2-%a6\n"
"	rts\n"
"1:	move.w	%sr, -(%sp)\n"
"	ori.w	#0x0700, %sr\n"
"	movem.l	%d0-%d1/%a0-%a1, -(%sp)\n"
"	move.l	crash_fn, %a0\n"
"	jsr	(%a0)\n"
"	movem.l	(%sp)+, %d0-%d1/%a0-%a1\n"
"	move.w	(%sp)+, %sr\n"
"	rte\n");
