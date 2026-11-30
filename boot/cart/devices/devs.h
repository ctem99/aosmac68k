/* aos31mac68k: shared declarations of the Mac-native device replacements (cart/devices/).
 * Structure layouts: exec/nodes.h, exec/ports.h, exec/io.h (m68k: 2-byte alignment). */
#include "../vecs.h"

typedef signed char s8;
#define SYSBASE (*(u32 *)4)
extern u32 lvo_call(u32 base, s32 lvo, u32 *regs);          /* cart.S: regs = d0, d1, a0, a1, a2, a3 */
extern u32 rtc_super(u32 (*fn)(u32), u32 arg);              /* romtags.S: fn(arg) in supervisor mode at IPL 7 */

struct node  { struct node *succ, *pred; u8 type; s8 pri; const char *name; };          /* 14 */
struct msg   { struct node n; u32 port; u16 len; };                                     /* 20 */
struct ioreq { struct msg m; u32 device, unit; u16 cmd; u8 flags; s8 error; };          /* 32 */
struct iostd { struct ioreq r; u32 actual, length; u8 *data; u32 offset; };             /* 48 */
_Static_assert(sizeof(struct node) == 14 && sizeof(struct ioreq) == 32 && sizeof(struct iostd) == 48, "exec layouts");

#define IOF_QUICK      1
#define IOERR_OPENFAIL (-1)
#define IOERR_ABORTED  (-2)
#define IOERR_NOCMD    (-3)
#define CMD_RESET 1
#define CMD_READ  2
#define CMD_WRITE 3
#define CMD_UPDATE 4
#define CMD_CLEAR 5
#define CMD_STOP  6
#define CMD_START 7
#define CMD_FLUSH 8

/* ---- framework (romdev.c) ----
 * Device state is shared by task context (BeginIO...), by the VIA tick (dev_tick, Mac IPL 6, which
 * exec Disable() does not mask) and by the completion interrupt. Rules:
 *  - task context brackets every state change with dev_enter()/dev_leave() (Disable + dev_lock);
 *  - the tick does nothing while dev_lock is set, never calls exec, and hands finished messages to
 *    dev_done(); they are replied from an Amiga interrupt (a server on the INTB_PORTS chain,
 *    exec-safe context; the AUDx interrupts belong to Paula, cart/paula.c). */
extern volatile u8 dev_lock;
u32  ex(s32 lvo, u32 d0, u32 d1, u32 a0, u32 a1);     /* exec call */
void dev_enter(void);
void dev_leave(void);
void dev_reply(void *msg);                            /* ReplyMsg; task or interrupt context */
void dev_finish(struct ioreq *io);                    /* reply unless IOF_QUICK is still set */
void dev_done(void *msg);                             /* tick context: reply later */
void dev_core_init(void);
u32  dev_add(const u32 *vectors, const char *name, const char *id, u32 size);    /* MakeLibrary + AddDevice */
/* singly linked request lists through ln_Succ (requests in a device are on no exec list) */
#define NEXT(io) (*(void **)(io))
int  dev_unlink(void **head, void *io);

void macaudio_tick(u32 via_clocks);
void macser_tick(u32 via_clocks);
void macser_rx(void);
