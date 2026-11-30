/* macmidi: CAMD driver (camd.library, DEVS:Midi/macmidi) for MIDI interfaces on the Mac serial ports,
 * through serial.device's MIDI mode (cart/devices/serial.c: 31250 baud from the clock the interface
 * drives on TRxC; Serial Options ▸ MIDI Clock). Driver interface: CAMD drivers.doc (Aminet
 * mus/midi/camd) and camd.library 40.5 (Aminet mus/midi/camd40, src/drivers.c, openmididevice.c,
 * miditodriver.c, midifromdriver.c): a load file whose first hunk starts with MOVEQ #0,D0 / RTS and the
 * struct MidiDeviceData; Flags 1 = the transmit function returns $100 when it has nothing to send.
 *
 * Ports (cluster names "macmidi.out.<n>", "macmidi.in.<n>"):
 *   0      modem port, the bytes as they are
 *   1      printer port, the bytes as they are (serial.device unit 1: the debug console off)
 *   2-9    MIDI Timepiece on the modem port, its MIDI ports 1-8
 *   10     MIDI Timepiece on the modem port: output to all its ports; input from other sources
 *   11-18  MIDI Timepiece on the printer port, its MIDI ports 1-8
 *   19     MIDI Timepiece on the printer port: all ports; other sources
 * A serial port runs either as one plain interface (port 0 or 1) or as a MIDI Timepiece (its ports):
 * opening the other kind while one is open fails.
 *
 * MIDI Timepiece multiport addressing, as Linux sound/drivers/mtpav.c does it: the byte $F5 followed by
 * a port number selects the port for the bytes that follow, in both directions (1-8 the MIDI ports,
 * 0 all of them). Output: $F5 n before the first byte for another port than the last one; when that
 * byte is a data byte (running status), the port's last status byte goes before it again. Input:
 * $F5 n sets the port the following bytes come from; real-time bytes ($F8-$FF) go to the current port
 * without changing the state. The first open sends $F5 p $FE for p = 0-7 (mtpav snd_mtpav_portscan:
 * the interface's smart routing mode).
 *
 * One exec task per serial port in use (priority 20): it keeps a 1-byte read on serial.device and
 * then takes everything waiting (SDCMD_QUERY), and on a signal from ActivateXmit collects the bytes of
 * every port waiting to send and writes them in one CMD_WRITE. camd.library's transmit and receive
 * functions are made for interrupt code; they are called here inside Disable()/Enable(). */
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef signed char s8;

#define NPORTS 20
#define MDD_MAGIC 0x4D444556                 /* 'MDEV' */

/* ---- exec ---- */
struct node  { struct node *succ, *pred; u8 type; s8 pri; const char *name; };
struct list  { struct node *head, *tail, *tailpred; u8 type, pad; };
struct ioser { struct node n; void *port; u16 len; void *device, *unit; u16 cmd; u8 flags; s8 error;
               u32 actual, length; u8 *data; u32 offset;
               u32 ctlchar, rbuflen, extflags, baud, brktime; u8 term[8]; u8 readlen, writelen, stopbits, serflags; u16 status; };
_Static_assert(sizeof(struct ioser) == 82, "struct IOExtSer");
struct task  { struct node n; u8 flags, state; s8 idnest, tdnest; u32 sigalloc, sigwait, sigrecvd, sigexcept;
               u16 trapalloc, trapable; void *exceptdata, *exceptcode, *trapdata, *trapcode;
               void *spreg, *splower, *spupper; void *sw, *launch; struct list mementry; void *userdata; };
_Static_assert(sizeof(struct task) == 92, "struct Task");

u32 lvo(void *base, int off, u32 d0, u32 d1, u32 a0, u32 a1);
u32 call_xmit(void *fn, void *ud);                  /* camd.library: d0 = byte or $100, a2 = userdata */
void addtask(void *task, void (*pc)(void));          /* exec AddTask(a1 task, a2 initial PC, a3 0) */
void call_recv(void *fn, u32 w, void *ud);          /* camd.library: d0 = byte (bit 15: data lost), a2 = userdata */
__asm__("	.text\n"
	"	.globl	lvo\n"
	"lvo:	movem.l	%d2/%a6, -(%sp)\n"
	"	move.l	12(%sp), %a6\n"
	"	move.l	16(%sp), %d2\n"
	"	movem.l	20(%sp), %d0-%d1\n"
	"	movem.l	28(%sp), %a0-%a1\n"
	"	jsr	0(%a6,%d2.l)\n"
	"	movem.l	(%sp)+, %d2/%a6\n"
	"	rts\n"
	"	.globl	addtask\n"
	"addtask: movem.l %a2-%a3/%a6, -(%sp)\n"
	"	move.l	4, %a6\n"
	"	movem.l	16(%sp), %a1-%a2\n"
	"	sub.l	%a3, %a3\n"
	"	jsr	-282(%a6)\n"
	"	movem.l	(%sp)+, %a2-%a3/%a6\n"
	"	rts\n"
	"	.globl	call_xmit\n"
	"call_xmit: movem.l %d2-%d7/%a2-%a6, -(%sp)\n"
	"	move.l	48(%sp), %a0\n"
	"	move.l	52(%sp), %a2\n"
	"	jsr	(%a0)\n"
	"	movem.l	(%sp)+, %d2-%d7/%a2-%a6\n"
	"	rts\n"
	"	.globl	call_recv\n"
	"call_recv: movem.l %d2-%d7/%a2-%a6, -(%sp)\n"
	"	move.l	48(%sp), %a0\n"
	"	move.l	52(%sp), %d0\n"
	"	move.l	56(%sp), %a2\n"
	"	jsr	(%a0)\n"
	"	movem.l	(%sp)+, %d2-%d7/%a2-%a6\n"
	"	rts\n");
#define SYS (*(void **)4)
#define EX(off, d0, d1, a0, a1) lvo(SYS, (off), (u32)(d0), (u32)(d1), (u32)(a0), (u32)(a1))
#define Disable()   EX(-120, 0, 0, 0, 0)
#define Enable()    EX(-126, 0, 0, 0, 0)
#define Forbid()    EX(-132, 0, 0, 0, 0)
#define AllocMem(n) ((void *)EX(-198, (n), 0x10001, 0, 0))          /* MEMF_PUBLIC | MEMF_CLEAR */
#define FreeMem(p, n) EX(-210, (n), 0, 0, (p))
#define FindTask0() ((struct task *)EX(-294, 0, 0, 0, 0))
#define Signal(t, m) EX(-324, (m), 0, 0, (t))
#define Wait(m)     EX(-318, (m), 0, 0, 0)
#define AllocSignal() ((s8)EX(-330, (u32)-1, 0, 0, 0))
#define SIGF_SINGLE 0x10

/* ---- the driver header: MOVEQ #0,D0 / RTS, then struct MidiDeviceData (camddevices.h) ---- */
struct mdd { u32 magic; const char *name, *idstring; u16 version, revision;
             void *init, *expunge, *openport, *closeport; u8 nports, flags; };
extern char mdd_init[], mdd_expunge[], mdd_open[], mdd_close[], xmit_thunks[];
static const char drv_name[] = "macmidi";
static const char drv_id[] = "Mac serial ports: MIDI interfaces and MIDI Timepiece";
__asm__("	.section .text.head, \"ax\"\n"
	"	moveq	#0, %d0\n"
	"	rts\n");
const struct mdd mdd __attribute__((section(".text.mdd"), aligned(4))) = {
	MDD_MAGIC, drv_name, drv_id, 40, 1, mdd_init, mdd_expunge, mdd_open, mdd_close, NPORTS, 1 };
const char vers[] = "$VER: macmidi 40.1 (01.12.2026)";

/* entry stubs: CAMD's register arguments onto the C stack */
int init_c(void);
void *open_c(u32 port, void *xmit, void *recv, void *ud);
void close_c(u32 port);
void activate_c(u32 port);
__asm__("	.text\n"
	"	.balign	4\n"
	"	.globl	mdd_init\n"
	"mdd_init: movem.l %d2-%d7/%a2-%a6, -(%sp)\n"
	"	jsr	init_c\n"
	"	movem.l	(%sp)+, %d2-%d7/%a2-%a6\n"
	"	rts\n"
	"	.balign	4\n"
	"	.globl	mdd_expunge\n"
	"mdd_expunge: rts\n"
	"	.balign	4\n"
	"	.globl	mdd_open\n"                         /* a3 mdd, d0 port, a0 xmit, a1 recv, a2 userdata */
	"mdd_open: movem.l %d2-%d7/%a2-%a6, -(%sp)\n"
	"	move.l	%a2, -(%sp)\n"
	"	move.l	%a1, -(%sp)\n"
	"	move.l	%a0, -(%sp)\n"
	"	move.l	%d0, -(%sp)\n"
	"	jsr	open_c\n"
	"	lea	16(%sp), %sp\n"
	"	movem.l	(%sp)+, %d2-%d7/%a2-%a6\n"
	"	rts\n"
	"	.balign	4\n"
	"	.globl	mdd_close\n"                        /* a3 mdd, d0 port */
	"mdd_close: movem.l %d0-%d7/%a0-%a6, -(%sp)\n"
	"	move.l	%d0, -(%sp)\n"
	"	jsr	close_c\n"
	"	addq.l	#4, %sp\n"
	"	movem.l	(%sp)+, %d0-%d7/%a0-%a6\n"
	"	rts\n"
	/* ActivateXmit, one entry per port: the registers CAMD passes are not used */
	"	.balign	4\n"
	"	.globl	xmit_thunks\n"
	"xmit_thunks:\n"
	"	.set	pn, 0\n"
	"	.rept	20\n"
	"	movem.l	%d0-%d1/%a0-%a1, -(%sp)\n"
	"	pea	pn.w\n"
	"	jsr	activate_c(%pc)\n"
	"	addq.l	#4, %sp\n"
	"	movem.l	(%sp)+, %d0-%d1/%a0-%a1\n"
	"	rts\n"
	"	.set	pn, pn + 1\n"
	"	.endr\n"
	"	.globl	xmit_thunks_end\n"
	"xmit_thunks_end:\n");                                 /* macmidi.ld checks 20 entries of THUNK_SIZE */
#define THUNK_SIZE 20

/* ---- state ---- */
struct cport {                               /* a CAMD port */
	void *xmit, *recv, *ud;
	volatile u8 open, xon;                   /* opened; ActivateXmit since its last empty transmit */
	u8 run;                                  /* the last status byte sent (running status, MTP switch) */
	struct { void *activate; } mpd;          /* struct MidiPortData */
};
struct sport {                               /* a serial port in use */
	u8 mode, opens, ok;                      /* 1 plain, 2 MIDI Timepiece; CAMD ports open; task running */
	struct task *task, *waiter;
	u8 *stack;
	s8 kick, quit;
	u8 out_hw, in_hw, in_f5, err;
	u8 out[512];
	u32 outn;
};
static struct cport cp[NPORTS];
static struct sport sp[2];

static int port_ser(u32 p) { return p == 0 || (p >= 2 && p <= 10) ? 0 : 1; }
static int port_hw(u32 p)                    /* -1 plain; MTP: 1-8, 0 all ports */
{
	if (p < 2) return -1;
	p = p < 11 ? p - 2 : p - 11;
	return p == 8 ? 0 : (int)p + 1;
}
static u32 mtp_base(int s) { return s ? 11 : 2; }

int init_c(void) { return 1; }

/* ---- the task of a serial port ---- */
static void put(struct sport *s, struct ioser *wr, u8 b)
{
	if (s->outn == sizeof s->out) {
		wr->cmd = 3; wr->data = s->out; wr->length = s->outn; EX(-456, 0, 0, 0, wr);   /* CMD_WRITE, DoIO */
		s->outn = 0;
	}
	s->out[s->outn++] = b;
}
static void gather(int si, struct ioser *wr)  /* every port of this serial port with bytes to send */
{
	struct sport *s = &sp[si];
	u32 k;
	for (k = 0; k < NPORTS; k++) {
		struct cport *c = &cp[k];
		int hw;
		if (!c->open || port_ser(k) != si) continue;
		hw = port_hw(k);
		for (;;) {
			u32 v;
			Disable();
			if (!c->xon) { Enable(); break; }
			v = call_xmit(c->xmit, c->ud);
			if (v & 0x100) c->xon = 0;
			Enable();
			if (v & 0x100) break;
			v &= 0xFF;
			if (hw >= 0 && s->out_hw != hw) {    /* MIDI Timepiece: port select, status again */
				s->out_hw = (u8)hw;
				put(s, wr, 0xF5); put(s, wr, (u8)hw);
				if (!(v & 0x80) && c->run) put(s, wr, c->run);
			}
			if (v & 0x80) c->run = v < 0xF0 ? (u8)v : v < 0xF8 ? 0 : c->run;
			put(s, wr, (u8)v);
		}
	}
	if (s->outn) { wr->cmd = 3; wr->data = s->out; wr->length = s->outn; EX(-456, 0, 0, 0, wr); s->outn = 0; }
}
static void deliver(int si, u8 b)
{
	struct sport *s = &sp[si];
	u32 k;
	u16 w = (u16)(b | (s->err ? 0x8000 : 0));
	if (s->mode == 1) k = (u32)si;
	else {
		if (b < 0xF8) {
			if (s->in_f5) { s->in_hw = b; s->in_f5 = 0; return; }
			if (b == 0xF5) { s->in_f5 = 1; return; }
		}
		k = mtp_base(si) + (s->in_hw >= 1 && s->in_hw <= 8 ? s->in_hw - 1u : 8u);
	}
	if (!cp[k].open) return;
	s->err = 0;
	Disable();
	call_recv(cp[k].recv, w, cp[k].ud);
	Enable();
}
static void task_main(void)
{
	struct task *me = FindTask0();
	int si = (int)(u32)me->userdata;
	struct sport *s = &sp[si];
	void *rport = (void *)EX(-666, 0, 0, 0, 0), *wport = (void *)EX(-666, 0, 0, 0, 0);   /* CreateMsgPort */
	struct ioser *rd = 0, *wr = 0, *q = 0;
	u8 inb[256];
	u32 rsig, i;
	s->kick = AllocSignal(); s->quit = AllocSignal();
	if (rport && wport) {
		rd = (struct ioser *)EX(-654, sizeof *rd, 0, rport, 0);          /* CreateIORequest */
		wr = (struct ioser *)EX(-654, sizeof *wr, 0, wport, 0);
		q = (struct ioser *)EX(-654, sizeof *q, 0, wport, 0);
	}
	if (rd && wr && q && s->kick >= 0 && s->quit >= 0 &&
	    !EX(-444, si, 0, "serial.device", rd)) {                           /* OpenDevice: unit si, exclusive */
		rd->cmd = 11;                                                    /* SDCMD_SETPARAMS */
		rd->baud = 31250; rd->readlen = rd->writelen = 8; rd->stopbits = 1;
		rd->serflags = 0x90;                                             /* SERF_XDISABLED | SERF_RAD_BOOGIE */
		rd->rbuflen = 4096;
		if (!EX(-456, 0, 0, 0, rd) && !rd->error) {
			for (i = 0; i < sizeof *rd; i++) ((u8 *)wr)[i] = ((u8 *)q)[i] = ((u8 *)rd)[i];
			wr->n.succ = q->n.succ = wr->n.pred = q->n.pred = 0;
			wr->port = q->port = wport;
			s->ok = 1;
		} else EX(-450, 0, 0, 0, rd);                                    /* CloseDevice */
	}
	if (s->ok) {
		Signal(s->waiter, SIGF_SINGLE);                                  /* running; a failed start signals once, at the end */
		rsig = 1u << *((u8 *)rport + 15);                                /* mp_SigBit */
		if (s->mode == 2) {                                              /* smart routing mode (mtpav) */
			for (i = 0; i < 8; i++) { put(s, wr, 0xF5); put(s, wr, (u8)i); put(s, wr, 0xFE); }
			s->out_hw = 0xFF;
			gather(si, wr);
		}
		rd->cmd = 2; rd->data = inb; rd->length = 1;                     /* CMD_READ */
		EX(-462, 0, 0, 0, rd);                                           /* SendIO */
		for (;;) {
			u32 got = Wait(rsig | (1u << s->kick) | (1u << s->quit));
			if (got & (1u << s->quit)) break;
			if (EX(-468, 0, 0, 0, rd)) {                                 /* CheckIO */
				u32 n;
				EX(-474, 0, 0, 0, rd);                                   /* WaitIO: off the reply port */
				if (rd->error) s->err = 1;
				if (rd->actual) deliver(si, inb[0]);
				do {
					q->cmd = 9; EX(-456, 0, 0, 0, q);                    /* SDCMD_QUERY */
					n = q->actual > sizeof inb ? sizeof inb : q->actual;
					if (n) {
						q->cmd = 2; q->data = inb; q->length = n; EX(-456, 0, 0, 0, q);
						if (q->error) s->err = 1;
						for (i = 0; i < q->actual; i++) deliver(si, inb[i]);
					}
				} while (n);
				rd->cmd = 2; rd->data = inb; rd->length = 1;
				EX(-462, 0, 0, 0, rd);
			}
			gather(si, wr);
		}
		EX(-480, 0, 0, 0, rd); EX(-474, 0, 0, 0, rd);                    /* AbortIO, WaitIO */
		EX(-450, 0, 0, 0, rd);
	}
	if (q) EX(-660, 0, 0, q, 0);
	if (wr) EX(-660, 0, 0, wr, 0);
	if (rd) EX(-660, 0, 0, rd, 0);                                       /* DeleteIORequest */
	if (wport) EX(-672, 0, 0, wport, 0);
	if (rport) EX(-672, 0, 0, rport, 0);                                 /* DeleteMsgPort */
	Forbid();
	Signal(s->waiter, SIGF_SINGLE);
	EX(-288, 0, 0, 0, 0);                                                /* RemTask(0) */
}

#define STACK 4096
static int start_task(int si)
{
	struct sport *s = &sp[si];
	struct task *t = AllocMem(sizeof *t);
	u8 *st = AllocMem(STACK);
	if (!t || !st) { if (t) FreeMem(t, sizeof *t); if (st) FreeMem(st, STACK); return 0; }
	t->n.type = 1; t->n.pri = 20; t->n.name = drv_name;                  /* NT_TASK */
	t->splower = st; t->spupper = st + STACK; t->spreg = st + STACK;
	t->mementry.head = (struct node *)&t->mementry.tail; t->mementry.tailpred = (struct node *)&t->mementry.head;
	t->userdata = (void *)(u32)si;
	s->task = t; s->stack = st; s->ok = 0;
	s->waiter = FindTask0();
	EX(-306, 0, SIGF_SINGLE, 0, 0);                                      /* SetSignal: SIGF_SINGLE clear */
	addtask(t, task_main);
	return 1;
}

void *open_c(u32 port, void *xmit, void *recv, void *ud)
{
	int si, mode;
	struct sport *s;
	struct cport *c;
	if (port >= NPORTS || cp[port].open) return 0;
	si = port_ser(port); mode = port_hw(port) < 0 ? 1 : 2;
	s = &sp[si]; c = &cp[port];
	if (s->opens && s->mode != mode) return 0;                           /* the other kind of interface is open */
	c->xmit = xmit; c->recv = recv; c->ud = ud; c->xon = 0; c->run = 0;
	c->mpd.activate = xmit_thunks + port * THUNK_SIZE;
	if (!s->opens) {
		s->mode = (u8)mode; s->out_hw = 0xFF; s->in_hw = 0; s->in_f5 = 0; s->err = 0; s->outn = 0;
		if (!start_task(si)) return 0;
		Wait(SIGF_SINGLE);
		if (!s->ok) {                                                    /* serial.device refused: no MIDI Clock, unit busy; the task has ended */
			FreeMem(s->task, sizeof *s->task); FreeMem(s->stack, STACK);
			s->task = 0;
			return 0;
		}
	}
	s->opens++;
	c->open = 1;
	return &c->mpd;
}

void close_c(u32 port)
{
	struct cport *c;
	struct sport *s;
	if (port >= NPORTS || !cp[port].open) return;
	c = &cp[port]; s = &sp[port_ser(port)];
	Disable(); c->open = 0; c->xon = 0; Enable();
	if (--s->opens) return;
	s->waiter = FindTask0();
	Signal(s->task, 1u << s->quit);
	Wait(SIGF_SINGLE);
	FreeMem(s->task, sizeof *s->task); FreeMem(s->stack, STACK);
	s->task = 0;
}

void activate_c(u32 port)                    /* CAMD has bytes for this port: wake its serial port's task */
{
	struct sport *s;
	if (port >= NPORTS || !cp[port].open) return;
	s = &sp[port_ser(port)];
	cp[port].xon = 1;
	if (s->task && s->ok) Signal(s->task, 1u << s->kick);
}
