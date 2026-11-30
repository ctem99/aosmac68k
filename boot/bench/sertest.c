/* sertest: serial.device test program (cart/devices/serial.c), remote-controlled over unit 0 by a
 * host (bench/sertest_host.py; qemu: the modem port on a TCP socket; a real Mac: a serial adapter).
 * Run from a CLI or S:User-Startup ("sertest"); it opens unit 0 shared, sets the command terminator
 * (EOF mode, io_TermArray = CR), writes "READY" and then executes one command per CR-terminated line,
 * each answered with one line (the data commands also move raw bytes):
 *   PING                -> PONG
 *   ECHO n              reads n bytes and writes them back
 *   RECV n              reads n bytes in QUERY-sized pieces -> SUM n crc32 reads
 *   SEND n seed         writes n LCG bytes (s = s * 1103515245 + 12345, byte = s >> 16) -> SENT crc32
 *   PAR baud xdis 7wire SDCMD_SETPARAMS (after "OK" at the old rate) -> PAR baud err serflags
 *   BAUDX baud          SETPARAMS with this baud, settings restored -> BAUDX err
 *   RBUF n              SETPARAMS io_RBufLen n -> RBUF err rbuflen
 *   QUERY               -> Q actual status
 *   HOLD s n            no reading for s seconds, then reads n bytes -> HELD actual status actual status
 *                       (before and after the read)
 *   CLEAR               2 s without reading, CMD_CLEAR -> CLEAR actual-before actual-after
 *   BRK / QBRK          SDCMD_BREAK (QBRK: SERF_QUEUEDBRK after a write) -> BRK err status
 *   STOP                CMD_STOP, a write, 1 s, CMD_START -> STOP done-while-stopped err
 *   ABORT               read, AbortIO -> ABORT err actual;   FLUSH: two reads, CMD_FLUSH -> FLUSH c1 e2 e1
 *   EXCL                exclusive and shared second opens of unit 0 -> EXCL e1 e2
 *   UNIT1 text          open unit 1, write text, close -> U1 openerr writeerr
 *   OVF                 3 s without reading, then one 200-byte read -> OVF err actual
 *   RBRK                "GO", then one 10-byte read -> RBRK err actual
 *   RESET               CMD_RESET (terminator set again) -> RESET err baud rbuflen serflags
 *   QUIT                -> BYE, exit
 * The program runs at task priority 5 (see _start).
 * Built by "make sertest" (position-independent code in one hunk, like bench/agatest.c). */
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef signed char s8;

struct node { struct node *succ, *pred; u8 type; s8 pri; const char *name; };
struct msg  { struct node n; void *port; u16 len; };
struct ioser { struct msg m; void *device, *unit; u16 cmd; u8 flags; s8 error; u32 actual, length; u8 *data; u32 offset;
               u32 ctlchar, rbuflen, extflags, baud, brktime; u8 term[8]; u8 readlen, writelen, stopbits, serflags; u16 status; };
_Static_assert(sizeof(struct ioser) == 82, "struct IOExtSer");

#define CMD_RESET 1
#define CMD_READ  2
#define CMD_WRITE 3
#define CMD_CLEAR 5
#define CMD_STOP  6
#define CMD_START 7
#define CMD_FLUSH 8
#define SDCMD_QUERY 9
#define SDCMD_BREAK 10
#define SDCMD_SETPARAMS 11
#define SERF_XDISABLED 0x80
#define SERF_EOFMODE   0x40
#define SERF_SHARED    0x20
#define SERF_QUEUEDBRK 0x08
#define SERF_7WIRE     0x04
#define BUFSZ 65536

/* library calls through assembly stubs: a6 may be gcc's frame pointer, so it is saved there.
 * lvo(base, offset, d0, d1, a0, a1); dwr(dos, fh, buf, len) = dos Write (d1-d3) */
u32 lvo(void *base, int off, u32 d0, u32 d1, u32 a0, u32 a1);
u32 dwr(void *dos, u32 fh, const char *buf, u32 len);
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
	"	.globl	dwr\n"
	"dwr:	movem.l	%d2-%d3/%a6, -(%sp)\n"
	"	move.l	16(%sp), %a6\n"
	"	movem.l	20(%sp), %d1-%d3\n"
	"	jsr	-48(%a6)\n"
	"	movem.l	(%sp)+, %d2-%d3/%a6\n"
	"	rts\n");
#define CALL(base, off, D0, D1, A0, A1) lvo((void *)(base), (off), (u32)(D0), (u32)(D1), (u32)(A0), (u32)(A1))

struct ctx { void *exec, *dos; u32 out; void *port; struct ioser *io, *rd, *rd2; u8 *buf; u32 n; char line[128], msg[160]; };

static void dwrite(void *dos, u32 fh, const char *s, u32 n) { dwr(dos, fh, s, n); }
static u32 slen(const char *s) { u32 n = 0; while (s[n]) n++; return n; }
static void cat(struct ctx *c, const char *s) { while (*s && c->n < sizeof c->msg - 1) c->msg[c->n++] = *s++; c->msg[c->n] = 0; }
static void catd(struct ctx *c, int v)
{
	char b[12]; int i = 0; u32 x = v < 0 ? (u32)-v : (u32)v;
	if (v < 0) cat(c, "-");
	do { b[i++] = (char)('0' + x % 10); x /= 10; } while (x);
	while (i--) { char t[2] = { b[i], 0 }; cat(c, t); }
}
static void cath(struct ctx *c, u32 v, int n) { static const char h[] = "0123456789abcdef"; while (n--) { char t[2] = { h[(v >> (4 * n)) & 15], 0 }; cat(c, t); } }
static void begin(struct ctx *c, const char *s) { c->n = 0; c->msg[0] = 0; cat(c, s); }
static void sp(struct ctx *c, int v) { cat(c, " "); catd(c, v); }

static s8 doio(struct ctx *c, struct ioser *io) { return (s8)CALL(c->exec, -456, 0, 0, 0, io); }
static s8 cmd(struct ctx *c, struct ioser *io, u16 cmd, void *data, u32 len)
{
	io->cmd = cmd; io->data = data; io->length = len; io->actual = 0; io->flags = 0;
	return doio(c, io);
}
static void sendio(struct ctx *c, struct ioser *io, u16 cmd, void *data, u32 len)
{
	io->cmd = cmd; io->data = data; io->length = len; io->actual = 0; io->flags = 0;
	CALL(c->exec, -462, 0, 0, 0, io);
}
static u32 checkio(struct ctx *c, struct ioser *io) { return CALL(c->exec, -468, 0, 0, 0, io); }
static s8 waitio(struct ctx *c, struct ioser *io) { return (s8)CALL(c->exec, -474, 0, 0, 0, io); }
static void abortio(struct ctx *c, struct ioser *io) { CALL(c->exec, -480, 0, 0, 0, io); }
static void delay(struct ctx *c, u32 t) { CALL(c->dos, -198, 0, t, 0, 0); }
static void *alloc(struct ctx *c, u32 n) { return (void *)CALL(c->exec, -198, n, 0x10001, 0, 0); }    /* MEMF_PUBLIC|MEMF_CLEAR */
static void release(struct ctx *c, void *p, u32 n) { CALL(c->exec, -210, n, 0, 0, p); }
static s8 opendev(struct ctx *c, u32 unit, struct ioser *io) { return (s8)CALL(c->exec, -444, unit, 0, "serial.device", io); }
static void closedev(struct ctx *c, struct ioser *io) { CALL(c->exec, -450, 0, 0, 0, io); }
static struct ioser *newio(struct ctx *c, u8 serflags)
{
	struct ioser *io = alloc(c, sizeof *io);
	if (!io) return 0;
	io->m.n.type = 5; io->m.port = c->port; io->m.len = sizeof *io; io->serflags = serflags;
	return io;
}
static void copyio(struct ioser *d, const struct ioser *s) { const u8 *p = (const u8 *)s; u8 *q = (u8 *)d; u32 i; for (i = 0; i < sizeof *s; i++) q[i] = p[i]; }

static s8 put(struct ctx *c, const char *s) { return cmd(c, c->io, CMD_WRITE, (void *)s, 0xFFFFFFFF); }
static void reply(struct ctx *c)
{
	cat(c, "\r\n");
	put(c, c->msg);
	dwrite(c->dos, c->out, "sertest: ", 9); dwrite(c->dos, c->out, c->msg, c->n - 1); dwrite(c->dos, c->out, "\n", 1);
}
static s8 setparams(struct ctx *c) { return cmd(c, c->io, SDCMD_SETPARAMS, 0, 0); }
static void setterm(struct ioser *io) { int k; for (k = 0; k < 8; k++) io->term[k] = 13; }
static s8 query(struct ctx *c, struct ioser *io) { return cmd(c, io, SDCMD_QUERY, 0, 0); }

static u32 crc32(const u8 *p, u32 n)
{
	u32 crc = 0xFFFFFFFF, i;
	int k;
	for (i = 0; i < n; i++) { crc ^= p[i]; for (k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320 & -(crc & 1)); }
	return ~crc;
}

static int readline(struct ctx *c)
{
	u32 n;
	c->rd->serflags = SERF_SHARED | SERF_EOFMODE;
	if (cmd(c, c->rd, CMD_READ, c->line, sizeof c->line - 1)) return -1;
	n = c->rd->actual;
	while (n && (c->line[n - 1] == 13 || c->line[n - 1] == 10)) n--;
	c->line[n] = 0;
	c->rd->serflags = SERF_SHARED;
	return (int)n;
}
static int word(const char *l, const char *w) { while (*w && *l == *w) l++, w++; return !*w && (*l == ' ' || !*l); }
static const char *arg(const char *l, int k)
{
	while (k--) { while (*l && *l != ' ') l++; while (*l == ' ') l++; }
	return l;
}
static u32 num(const char *l, int k) { u32 v = 0; l = arg(l, k); while (*l >= '0' && *l <= '9') v = v * 10 + (u32)(*l++ - '0'); return v; }

static void run(struct ctx *c)
{
	struct ioser *io = c->io;
	put(c, "\r\nREADY\r\n");
	dwrite(c->dos, c->out, "sertest: READY\n", 15);
	for (;;) {
		const char *l = c->line;
		int r = readline(c);
		if (r < 0) { begin(c, "ERR read"); sp(c, c->rd->error); reply(c); continue; }
		if (!r) continue;
		if (word(l, "PING")) { begin(c, "PONG"); reply(c); }
		else if (word(l, "ECHO")) {
			u32 n = num(l, 1);
			if (n > BUFSZ) n = BUFSZ;
			cmd(c, c->rd, CMD_READ, c->buf, n);
			cmd(c, io, CMD_WRITE, c->buf, c->rd->actual);
		} else if (word(l, "RECV")) {
			u32 n = num(l, 1), got = 0, reads = 0;
			s8 e = 0;
			if (n > BUFSZ) n = BUFSZ;
			while (got < n && !e) {
				u32 k;
				query(c, c->rd);
				k = c->rd->actual ? c->rd->actual : 1;
				if (k > n - got) k = n - got;
				e = cmd(c, c->rd, CMD_READ, c->buf + got, k);
				got += c->rd->actual; reads++;
			}
			begin(c, "SUM"); sp(c, (int)got); cat(c, " "); cath(c, crc32(c->buf, got), 8); sp(c, (int)reads); sp(c, e); reply(c);
		} else if (word(l, "SEND")) {
			u32 n = num(l, 1), s = num(l, 2), i;
			s8 e;
			if (n > BUFSZ) n = BUFSZ;
			for (i = 0; i < n; i++) { s = s * 1103515245u + 12345u; c->buf[i] = (u8)(s >> 16); }
			e = cmd(c, io, CMD_WRITE, c->buf, n);
			begin(c, "SENT "); cath(c, crc32(c->buf, n), 8); sp(c, e); reply(c);
		} else if (word(l, "PAR")) {
			s8 e;
			put(c, "OK\r\n");
			io->baud = num(l, 1);
			io->serflags = (u8)(SERF_SHARED | (num(l, 2) ? SERF_XDISABLED : 0) | (num(l, 3) ? SERF_7WIRE : 0));
			e = setparams(c);
			begin(c, "PAR"); sp(c, (int)io->baud); sp(c, e); cat(c, " "); cath(c, io->serflags, 2); reply(c);
		} else if (word(l, "BAUDX")) {
			u32 old = io->baud;
			s8 e;
			io->baud = num(l, 1);
			e = setparams(c);
			io->baud = old;
			begin(c, "BAUDX"); sp(c, e); reply(c);
		} else if (word(l, "RBUF")) {
			s8 e;
			u32 old = io->rbuflen;
			io->rbuflen = num(l, 1);
			e = setparams(c);
			if (e) io->rbuflen = old;
			begin(c, "RBUF"); sp(c, e); sp(c, (int)io->rbuflen); reply(c);
		} else if (word(l, "CLEAR")) {
			u32 a;
			delay(c, 100);
			query(c, c->rd); a = c->rd->actual;
			cmd(c, io, CMD_CLEAR, 0, 0);
			query(c, c->rd);
			begin(c, "CLEAR"); sp(c, (int)a); sp(c, (int)c->rd->actual); reply(c);
		} else if (word(l, "QUERY")) {
			query(c, c->rd);
			begin(c, "Q"); sp(c, (int)c->rd->actual); cat(c, " "); cath(c, c->rd->status, 4); reply(c);
		} else if (word(l, "HOLD")) {
			u32 a, s;
			delay(c, 50 * num(l, 1));
			query(c, c->rd); a = c->rd->actual; s = c->rd->status;
			cmd(c, c->rd, CMD_READ, c->buf, num(l, 2));
			query(c, c->rd);
			begin(c, "HELD"); sp(c, (int)a); cat(c, " "); cath(c, s, 4);
			sp(c, (int)c->rd->actual); cat(c, " "); cath(c, c->rd->status, 4); reply(c);
		} else if (word(l, "BRK") || word(l, "QBRK")) {
			s8 e;
			if (*l == 'Q') {
				put(c, "before-break\r\n");
				c->rd2->serflags = SERF_SHARED | SERF_QUEUEDBRK;
				e = cmd(c, c->rd2, SDCMD_BREAK, 0, 0);
				c->rd2->serflags = SERF_SHARED;
			} else e = cmd(c, c->rd2, SDCMD_BREAK, 0, 0);
			query(c, c->rd);
			begin(c, *l == 'Q' ? "QBRK" : "BRK"); sp(c, e); cat(c, " "); cath(c, c->rd->status, 4); reply(c);
		} else if (word(l, "STOP")) {
			u32 done;
			s8 e;
			cmd(c, io, CMD_STOP, 0, 0);
			sendio(c, c->rd2, CMD_WRITE, "stopped-text\r\n", 14);
			delay(c, 50);
			done = checkio(c, c->rd2) != 0;
			cmd(c, io, CMD_START, 0, 0);
			e = waitio(c, c->rd2);
			begin(c, "STOP"); sp(c, (int)done); sp(c, e); reply(c);
		} else if (word(l, "ABORT")) {
			s8 e;
			sendio(c, c->rd, CMD_READ, c->buf, 10);
			delay(c, 10);
			abortio(c, c->rd);
			e = waitio(c, c->rd);
			begin(c, "ABORT"); sp(c, e); sp(c, (int)c->rd->actual); reply(c);
		} else if (word(l, "FLUSH")) {
			u32 c1, c2;
			s8 e1, e2;
			sendio(c, c->rd, CMD_READ, c->buf, 10);
			sendio(c, c->rd2, CMD_READ, c->buf + 16, 10);
			cmd(c, io, CMD_FLUSH, 0, 0);
			delay(c, 5);
			c1 = checkio(c, c->rd) != 0; c2 = checkio(c, c->rd2) != 0;
			abortio(c, c->rd);
			e1 = waitio(c, c->rd); e2 = waitio(c, c->rd2);
			begin(c, "FLUSH"); sp(c, (int)c1); sp(c, (int)c2); sp(c, e2); sp(c, e1); reply(c);
		} else if (word(l, "EXCL")) {
			struct ioser *x = newio(c, 0), *y = newio(c, SERF_SHARED);
			s8 e1 = -9, e2 = -9;
			if (x && y) {
				e1 = opendev(c, 0, x); if (!e1) closedev(c, x);
				e2 = opendev(c, 0, y); if (!e2) closedev(c, y);
			}
			if (x) release(c, x, sizeof *x);
			if (y) release(c, y, sizeof *y);
			begin(c, "EXCL"); sp(c, e1); sp(c, e2); reply(c);
		} else if (word(l, "UNIT1")) {
			struct ioser *x = newio(c, 0);
			s8 e = -9, we = -9;
			const char *t = arg(l, 1);
			if (x) {
				e = opendev(c, 1, x);
				if (!e) {
					we = cmd(c, x, CMD_WRITE, (void *)t, slen(t));
					if (!we) we = cmd(c, x, CMD_WRITE, "\r\n", 2);
					closedev(c, x);
				}
				release(c, x, sizeof *x);
			}
			begin(c, "U1"); sp(c, e); sp(c, we); reply(c);
		} else if (word(l, "OVF")) {
			s8 e;
			delay(c, 150);
			e = cmd(c, c->rd, CMD_READ, c->buf, 200);
			begin(c, "OVF"); sp(c, e); sp(c, (int)c->rd->actual); reply(c);
		} else if (word(l, "RBRK")) {
			s8 e;
			put(c, "GO\r\n");
			e = cmd(c, c->rd, CMD_READ, c->buf, 10);
			begin(c, "RBRK"); sp(c, e); sp(c, (int)c->rd->actual); reply(c);
		} else if (word(l, "RESET")) {
			s8 e = cmd(c, io, CMD_RESET, 0, 0);
			begin(c, "RESET"); sp(c, e); sp(c, (int)io->baud); sp(c, (int)io->rbuflen); cat(c, " "); cath(c, io->serflags, 2);
			io->serflags = SERF_SHARED; setterm(io); setparams(c);
			reply(c);
		} else if (word(l, "QUIT")) { begin(c, "BYE"); reply(c); return; }
		else { begin(c, "ERR unknown "); cat(c, l); reply(c); }
	}
}

__attribute__((section(".text.entry"))) int _start(void)
{
	struct ctx cx, *c = &cx;
	s8 e;
	c->exec = *(void **)4;
	/* Task priority 5 (SetTaskPri, FindTask(0)): above Workbench (1) and the Shell that started the
	 * program (0), below the filesystems (10) and input.device (20). The transfers without handshake
	 * (RECV) need a read at least once per receive buffer: 1024 bytes last 1.07 s at 9600 baud, and
	 * Workbench, started right after S:User-Startup, draws its windows and icons for longer than that
	 * at priority 1: at priority 0 the reads wait and the buffer overflows (SerErr_BufOverflow). */
	CALL(c->exec, -300, 5, 0, 0, CALL(c->exec, -294, 0, 0, 0, 0));
	c->dos = (void *)CALL(c->exec, -552, 36, 0, 0, "dos.library");
	if (!c->dos) return 20;
	c->out = CALL(c->dos, -60, 0, 0, 0, 0);
	c->port = (void *)CALL(c->exec, -666, 0, 0, 0, 0);                  /* CreateMsgPort */
	c->buf = alloc(c, BUFSZ);
	c->io = newio(c, SERF_SHARED); c->rd = newio(c, 0); c->rd2 = newio(c, 0);
	if (!c->port || !c->buf || !c->io || !c->rd || !c->rd2) { dwrite(c->dos, c->out, "sertest: no memory\n", 19); return 20; }
	e = opendev(c, 0, c->io);
	if (e) { begin(c, "sertest: OpenDevice unit 0 error "); catd(c, e); cat(c, "\n"); dwrite(c->dos, c->out, c->msg, c->n); return 20; }
	setterm(c->io);
	e = setparams(c);
	begin(c, "sertest: unit 0 open, baud "); catd(c, (int)c->io->baud); cat(c, " rbuflen "); catd(c, (int)c->io->rbuflen);
	cat(c, " setparams "); catd(c, e); cat(c, "\n"); dwrite(c->dos, c->out, c->msg, c->n);
	copyio(c->rd, c->io); copyio(c->rd2, c->io);
	run(c);
	closedev(c, c->io);
	release(c, c->rd2, sizeof *c->rd2); release(c, c->rd, sizeof *c->rd); release(c, c->io, sizeof *c->io);
	release(c, c->buf, BUFSZ);
	CALL(c->exec, -672, 0, 0, c->port, 0);                             /* DeleteMsgPort */
	CALL(c->exec, -414, 0, 0, 0, c->dos);
	return 0;
}
