/* AmigaOS side of the filesystem handler: library calls with register arguments per the AmigaOS 3.1
 * autodocs (v40 fd files), through lcall() of start.S */
#ifndef MACFS_AMIGA_H
#define MACFS_AMIGA_H
struct regs { u32 d0, d1, d2, d3, d4, a0, a1, a2, a3; };
u32 lcall(void *base, s32 lvo, struct regs *r);
u32 run_on_stack(void (*fn)(void), void *sss);
u32 hook_call(void *hook, void *object, void *message);
void chg_stub(void);

extern void *g_sys, *g_dos, *g_pool;

static inline u32 X(void *b, s32 lvo, u32 d0, u32 d1, u32 d2, u32 a0, u32 a1)
{
	struct regs r;
	r.d0 = d0; r.d1 = d1; r.d2 = d2; r.d3 = 0; r.d4 = 0; r.a0 = a0; r.a1 = a1; r.a2 = 0; r.a3 = 0;
	return lcall(b, lvo, &r);
}
/* exec.library */
#define Forbid()                 X(g_sys, -132, 0, 0, 0, 0, 0)
#define Permit()                 X(g_sys, -138, 0, 0, 0, 0, 0)
#define FindTask(n)              ((void *)X(g_sys, -294, 0, 0, 0, 0, (u32)(n)))
#define Wait(m)                  X(g_sys, -318, (m), 0, 0, 0, 0)
#define Signal(t, m)             X(g_sys, -324, (m), 0, 0, 0, (u32)(t))
#define AllocSignal(n)           ((s32)X(g_sys, -330, (u32)(n), 0, 0, 0, 0))
#define PutMsg(p, m)             X(g_sys, -366, 0, 0, 0, (u32)(p), (u32)(m))
#define GetMsg(p)                ((void *)X(g_sys, -372, 0, 0, 0, (u32)(p), 0))
#define ReplyMsg(m)              X(g_sys, -378, 0, 0, 0, 0, (u32)(m))
#define WaitPort(p)              X(g_sys, -384, 0, 0, 0, (u32)(p), 0)
#define CloseLibrary(l)          X(g_sys, -414, 0, 0, 0, 0, (u32)(l))
#define OpenDevice(n, u, io, f)  ((s32)(signed char)X(g_sys, -444, (u), (f), 0, (u32)(n), (u32)(io)))
#define CloseDevice(io)          X(g_sys, -450, 0, 0, 0, 0, (u32)(io))
#define DoIO(io)                 ((s32)(signed char)X(g_sys, -456, 0, 0, 0, 0, (u32)(io)))
#define SendIO(io)               X(g_sys, -462, 0, 0, 0, 0, (u32)(io))
#define CheckIO(io)              X(g_sys, -468, 0, 0, 0, 0, (u32)(io))
#define WaitIO(io)               X(g_sys, -474, 0, 0, 0, 0, (u32)(io))
#define AbortIO(io)              X(g_sys, -480, 0, 0, 0, 0, (u32)(io))
#define OpenLibrary(n, v)        ((void *)X(g_sys, -552, (v), 0, 0, 0, (u32)(n)))
#define CopyMem(s, d, n)         X(g_sys, -624, (u32)(n), 0, 0, (u32)(s), (u32)(d))
#define CreateIORequest(p, n)    ((void *)X(g_sys, -654, (n), 0, 0, (u32)(p), 0))
#define DeleteIORequest(io)      X(g_sys, -660, 0, 0, 0, (u32)(io), 0)
#define CreateMsgPort()          ((void *)X(g_sys, -666, 0, 0, 0, 0, 0))
#define DeleteMsgPort(p)         X(g_sys, -672, 0, 0, 0, (u32)(p), 0)
#define AllocVec(n, f)           ((void *)X(g_sys, -684, (n), (f), 0, 0, 0))
#define FreeVec(p)               X(g_sys, -690, 0, 0, 0, 0, (u32)(p))
#define CreatePool(f, p, t)      ((void *)X(g_sys, -696, (f), (p), (t), 0, 0))
#define DeletePool(p)            X(g_sys, -702, 0, 0, 0, (u32)(p), 0)
#define AllocPooled(p, n)        ((void *)X(g_sys, -708, (u32)(n), 0, 0, (u32)(p), 0))
#define FreePooled(p, m, n)      X(g_sys, -714, (u32)(n), 0, 0, (u32)(p), (u32)(m))
/* dos.library */
#define DateStamp(d)             X(g_dos, -192, 0, (u32)(d), 0, 0, 0)
#define LockDosList(f)           X(g_dos, -654, 0, (f), 0, 0, 0)
#define UnLockDosList(f)         X(g_dos, -660, 0, (f), 0, 0, 0)
#define AttemptLockDosList(f)    X(g_dos, -666, 0, (f), 0, 0, 0)
#define RemDosEntry(e)           X(g_dos, -672, 0, (u32)(e), 0, 0, 0)
#define AddDosEntry(e)           X(g_dos, -678, 0, (u32)(e), 0, 0, 0)
#define MakeDosEntry(n, t)       ((void *)X(g_dos, -696, 0, (u32)(n), (u32)(t), 0, 0))
#define FreeDosEntry(e)          X(g_dos, -702, 0, (u32)(e), 0, 0, 0)
#define MatchPatternNoCase(p, s) X(g_dos, -972, 0, (u32)(p), (u32)(s), 0, 0)
/* locale.library */
#define CloseLocale(b, l)        X(b, -42, 0, 0, 0, (u32)(l), 0)
#define OpenLocale(b, n)         ((void *)X(b, -156, 0, 0, 0, (u32)(n), 0))
#endif
