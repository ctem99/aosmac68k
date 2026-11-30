/* RAM log writer (development builds; nothing in RELEASE): the console text kept by vecs.c blog_put
 * goes to S:Boot.log (overwritten at each boot). A RomTag with RTF_AFTERDOS (exec/resident.h) is
 * initialised by dos.library's boot process (3.1 source kickstart/dos/cli_init.c, InitCode(RTF_AFTERDOS)
 * before the startup-sequence); its init starts a process (CreateNewProc, dos/dostags.h) that every
 * 2 s rewrites the file while the log grows, until 10 s after the Workbench process exists or 180 s.
 * pr_WindowPtr -1 (NP_WindowPtr): no requester while S: is not there yet. LVOs: exec FindTask -294,
 * OpenLibrary -552, CloseLibrary -414; dos Open -30, Close -36, Write -48, Delay -198,
 * CreateNewProc -498. */
#ifndef RELEASE
#include "vecs.h"

extern u8 blog_buf[];
extern volatile u32 blog_pos;

/* Library calls with the arguments moved inside the asm: operands in registers only, a6 saved and
 * restored inside (GCC keeps a6 as frame pointer here; a memory operand could be a6-relative), the
 * scratch and argument registers declared clobbered, d0 out of the "=d" operand only after the call. */
static u32 lib3(void *base, int lvo, u32 d1, u32 d2, u32 d3)
{
	u32 r;
	__asm__ volatile("move.l %%a6,-(%%sp)\n\tmove.l %2,%%d1\n\tmove.l %3,%%d2\n\tmove.l %4,%%d3\n\t"
			 "move.l %1,%%a6\n\tjsr %c5(%%a6)\n\tmove.l (%%sp)+,%%a6\n\tmove.l %%d0,%0"
			 : "=d"(r) : "r"(base), "r"(d1), "r"(d2), "r"(d3), "i"(lvo)
			 : "d0", "d1", "d2", "d3", "a0", "a1", "memory", "cc");
	return r;
}
#define lib1(base, lvo, d1) lib3(base, lvo, d1, 0, 0)
static u32 exec_a1(int lvo, const void *a1, u32 d0)
{
	u32 r;
	__asm__ volatile("move.l %%a6,-(%%sp)\n\tmove.l %1,%%a1\n\tmove.l %2,%%d0\n\tmove.l 4.w,%%a6\n\t"
			 "jsr %c3(%%a6)\n\tmove.l (%%sp)+,%%a6\n\tmove.l %%d0,%0"
			 : "=d"(r) : "r"(a1), "r"(d0), "i"(lvo) : "d0", "d1", "a0", "a1", "memory", "cc");
	return r;
}

static const char dosname[] = "dos.library", fname[] = "S:Boot.log", wbname[] = "Workbench", pname[] = "Boot log";

static int write_log(void *dos, u32 pos)
{
	u32 fh = lib3(dos, -30, (u32)fname, 1006, 0), ok;     /* MODE_NEWFILE */
	if (!fh) return 0;
	if (pos <= BLOG_SIZE) ok = lib3(dos, -48, fh, (u32)blog_buf, pos) == pos;
	else {
		u32 i = pos & (BLOG_SIZE - 1);
		ok = lib3(dos, -48, fh, (u32)blog_buf + i, BLOG_SIZE - i) == BLOG_SIZE - i &&
		     lib3(dos, -48, fh, (u32)blog_buf, i) == i;
	}
	lib1(dos, -36, fh);
	return ok;
}

static void bootlog_proc(void)
{
	void *dos;
	u32 done = 0, n, wb = 0;
	dos = (void *)exec_a1(-552, dosname, 36);
	if (!dos) return;
	for (n = 0; n < 90; n++) {
		u32 pos = blog_pos;
		lib1(dos, -198, 100);                             /* 2 s */
		if (pos != done && write_log(dos, pos)) done = pos;
		if (!wb && exec_a1(-294, wbname, 0)) wb = n;
		if (wb && n >= wb + 5 && done == blog_pos) break;
	}
	exec_a1(-414, dos, 0);
}

u32 bootlog_init(void)
{
	static const u32 tags[] = { 0x800003EB, (u32)bootlog_proc,      /* NP_Entry */
				    0x800003F4, (u32)pname,             /* NP_Name */
				    0x800003F7, 0xFFFFFFFF,             /* NP_WindowPtr */
				    0x800003F3, 4096,                   /* NP_StackSize */
				    0 };
	void *dos = (void *)exec_a1(-552, dosname, 36);
	if (dos) {
		lib1(dos, -498, (u32)tags);
		exec_a1(-414, dos, 0);
	}
	return 0;
}

/* RomTag (exec/resident.h): RTF_AFTERDOS (4), version 40, NT_UNKNOWN, priority -125 (after ramlib, -100) */
struct romtag { u16 match; const void *self, *end; u8 flags, version, type; signed char pri; const char *name, *id; void *init; }
	__attribute__((packed, aligned(2)));
static const char rtname[] = "bootlog", rtid[] = "bootlog 40.1 (30.11.2026)\r\n";
const struct romtag bootlog_tag = { 0x4AFC, &bootlog_tag, &bootlog_tag + 1, 4, 40, 0, -125, rtname, rtid, (void *)bootlog_init };
#endif
