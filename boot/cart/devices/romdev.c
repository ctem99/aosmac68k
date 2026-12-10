/* aosmac68k: framework for Mac-native replacements of hardware-dependent Kickstart modules.
 *
 * A replacement lives in cart/devices/ and brings its own RomTag (romtags.S) under the SAME name as
 * the Kickstart module. romdev_patch() runs at cold start from vecs_early(), after Kickstart was
 * copied to RAM and before exec scans for RomTags: it clears RT_MATCHWORD of every Kickstart RomTag
 * named in replaced[], so exec only finds the cartridge's module. To replace another module: add its
 * name here and a RomTag + code in this directory.
 *
 * Sources: exec/resident.h (struct Resident: rt_MatchWord $4AFC, rt_MatchTag +2, rt_Name +14). */
#include "devs.h"

static const char *const replaced[] = {
	"battclock.resource",       /* battclock.c: Macintosh RTC instead of the $DC0000 clock chip */
	"audio.device",             /* audio.c: native audio.device on the Mac sound chip (ASC/EASC) */
	"bootmenu",                 /* cart/bootmenu/: the Early Startup Control with the port's own pages */
	"trackdisk.device",         /* cart/floppy/: DF0:-DF3: on ADF images in RAM, no floppy hardware */
	/* serial.device and parallel.device are disk modules in 3.1 (DEVS:): the cartridge residents of
	 * the same name are simply found first. Not replaced, fine on the virtual chips or absent
	 * hardware: see the report/README list. */
	0
};

#define KS_BASE 0x00F80000u
#define KS_SIZE 0x00080000u

static int streq(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return *a == *b; }

void romdev_patch(void)          /* the caller (vecs_early) flushes the caches afterwards */
{
	volatile u16 *w = (volatile u16 *)KS_BASE;
	u32 i;
	int k;
	for (i = 0; i < (KS_SIZE - 26) / 2; i++) {
		u32 a = KS_BASE + i * 2, name;
		if (w[i] != 0x4AFC || (((u32)w[i + 1] << 16) | w[i + 2]) != a) continue;
		name = ((u32)w[i + 7] << 16) | w[i + 8];
		if (name < KS_BASE || name >= KS_BASE + KS_SIZE - 1) continue;
		for (k = 0; replaced[k]; k++)
			if (streq(replaced[k], (const char *)name)) {
				w[i] = 0;        /* no RT_MATCHWORD: exec does not see this module */
				puts_("[dev] ROM "); puts_(replaced[k]); puts_(" at "); hex(a, 6);
				puts_(" disabled (cartridge replacement)\n");
			}
	}
}

/* The AROS ROM (boot/rom/aros/NOTICE.md): stage 2 makes kernel.resource's serial output (its DebugPutChar) jump to
 * cart.S aros_putc_slot ($F00008), which jumps here: the character on the cartridge's console, so that AROS's boot log
 * is seen from its first line, before vecs_init traps SERDAT. In a release build puts_ prints nothing and the
 * characters are dropped. */
int aros_putc(u32 c)
{
	char s[2];
	s[0] = (char)c; s[1] = 0;
	puts_(s);
	return 1;
}

/* ---- shared device framework (devs.h) ---- */
volatile u8 dev_lock;
static struct node *done_h, *done_t;

u32 ex(s32 lvo, u32 d0, u32 d1, u32 a0, u32 a1)
{
	u32 r[6] = { d0, d1, a0, a1, 0, 0 };
	return lvo_call(SYSBASE, lvo, r);
}
void dev_enter(void) { ex(-120, 0, 0, 0, 0); dev_lock = 1; }             /* Disable */
void dev_leave(void) { dev_lock = 0; ex(-126, 0, 0, 0, 0); }             /* Enable */
void dev_reply(void *m) { ex(-378, 0, 0, 0, (u32)m); }                   /* ReplyMsg */
void dev_finish(struct ioreq *io) { if (!(io->flags & IOF_QUICK)) dev_reply(io); }

int dev_unlink(void **head, void *io)
{
	for (; *head; head = (void **)*head)
		if (*head == io) { *head = NEXT(io); return 1; }
	return 0;
}

void dev_done(void *m)           /* tick context (IPL 6, dev_lock clear) */
{
	struct node *n = m;
	n->succ = 0;
	if (done_t) done_t->succ = n; else done_h = n;
	done_t = n;
	intreq |= 0x0008;        /* INTF_PORTS: vecs delivers it as an Amiga level 2 interrupt */
}

/* Replies run from a server on the PORTS chain (level 2), shared with cia.resource and anyone else, so
 * programs that take the AUDx interrupts over (SetIntVector: players, AHI's paula.audio) or switch them
 * off cannot stall the devices. Exec clears INTREQ PORTS after the chain; a request finished after this
 * server ran is raised again by the next tick (dev_tick). The server returns Z set (d0 = 0): the chain
 * goes on to the other servers. */
void __attribute__((used)) dev_int(void)
{
	struct node *n, *nx;
	dev_lock = 1; n = done_h; done_h = done_t = 0; dev_lock = 0;
	for (; n; n = nx) { nx = n->succ; dev_reply(n); }
}
extern void dev_srv(void);
__asm__(".text\n\t.even\ndev_srv:\n\tjsr dev_int\n\tmoveq #0,%d0\n\trts\n");

static struct { struct node n; u32 data; void (*code)(void); } dev_is;       /* struct Interrupt */
void dev_core_init(void)
{
	if (dev_is.code) return;
	dev_is.n.type = 2;       /* NT_INTERRUPT */
#ifdef RELEASE
	dev_is.n.name = "Mac devices";
#else
	dev_is.n.name = "aosmac68k devices";
#endif
	dev_is.code = dev_srv;
	ex(-168, 3, 0, 0, (u32)&dev_is);                 /* AddIntServer(INTB_PORTS) */
	*(volatile u16 *)0x00DFF09A = 0x8008;            /* INTENA: PORTS on (cia.resource has it on already) */
}

u32 dev_add(const u32 *vectors, const char *name, const char *id, u32 size)
{
	u32 r[6] = { size, 0, (u32)vectors, 0, 0, 0 };   /* MakeLibrary(a0 vectors, a1 0, a2 0, d0 size, d1 0) */
	u32 base = lvo_call(SYSBASE, -84, r);
	if (!base) { puts_("[dev] MakeLibrary failed: "); puts_(name); puts_("\n"); return 0; }
	*(u8 *)(base + 8) = 3;                           /* ln_Type = NT_DEVICE */
	*(u32 *)(base + 10) = (u32)name;
	*(u8 *)(base + 14) = 0x06;                       /* LIBF_SUMUSED | LIBF_CHANGED */
	*(u16 *)(base + 20) = 40; *(u16 *)(base + 22) = 1;
	*(u32 *)(base + 24) = (u32)id;
	ex(-432, 0, 0, 0, base);                         /* AddDevice */
	return base;
}

void dev_tick(u32 via_clocks)    /* vecs.c: every VIA tick, IPL 6 */
{
	macser_rx();             /* SCC receive FIFOs -> ring buffers: lock-free, so also while dev_lock is held */
	if (done_h) intreq |= 0x0008;                    /* replies still waiting (see dev_int) */
	if (dev_lock) return;
	macaudio_tick(via_clocks);
	macser_tick(via_clocks);
}
