/* paulaser: test of Paula's serial port on the SCC (cart/devices/serial.c, "Paula's serial port"),
 * driven by bench/paulaser_host.py over the modem port (qemu: the port on a TCP socket). It drives
 * the Amiga serial registers itself, as a MIDI sequencer or a terminal program does: SERPER, SERDAT,
 * SERDATR, INTREQ/INTENA TBE and RBF with its own handlers (SetIntVector), ADKCON UARTBRK. Run it
 * from S:User-Startup ("Run >NIL: paulaser"); results go to the debug console as "[paulaser] ..."
 * lines, ending with "[paulaser] done, errors N". Steps (the host's part in brackets):
 *  1. SERPER 368 (9600 baud, PAL); "P1" sent with SERDATR TBE polled [16 bytes "0123456789ABCDEF"],
 *     read with SERDATR RBF polled and INTREQ RBF cleared after each;
 *  2. RBF and TBE through interrupt handlers: "P2" [1024 bytes, LCG seed 11], "P3 <crc32>", the 1024
 *     bytes echoed;
 *  3. ADKCON UARTBRK set and cleared: the SCC's WR5 send-break bit follows (diagnostic table);
 *  4. SERPER 112 (31388 baud: 31250 on a port with a MIDI Clock): "P4" [a MIDI stream of 300 bytes],
 *     echoed;
 *  5. RBF interrupt off: "P5" [100 bytes], 2 s later read polled: "P6 <count> <OVRUN seen>";
 *  6. "PDONE"; handlers and INTENA as before.
 * Built by "make paulaser" (position-independent code in one hunk, like bench/sertest.c). */
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
#include "../cart/diag.h"

#define CUST(o)  (*(volatile u16 *)(0x00DFF000 + (o)))
#define SERDATR 0x018
#define SERDAT  0x030
#define SERPER  0x032
#define INTENAR 0x01C
#define INTENA  0x09A
#define INTREQ  0x09C
#define ADKCON  0x09E
#define RTGINFO ((volatile u32 *)0x00F7F100)

u32 lvo(void *base, int off, u32 d0, u32 d1, u32 a0, u32 a1);
__asm__("	.text\n"
	"	.globl	lvo\n"
	"lvo:	movem.l	%d2/%a6, -(%sp)\n"
	"	move.l	12(%sp), %a6\n"
	"	move.l	16(%sp), %d2\n"
	"	movem.l	20(%sp), %d0-%d1\n"
	"	movem.l	28(%sp), %a0-%a1\n"
	"	jsr	0(%a6,%d2.l)\n"
	"	movem.l	(%sp)+, %d2/%a6\n"
	"	rts\n");
#define CALL(base, off, D0, D1, A0, A1) lvo((void *)(base), (off), (u32)(D0), (u32)(D1), (u32)(A0), (u32)(A1))

/* interrupt handlers (exec: a1 = is_Data): stubs into C */
void rbf_c(void), tbe_c(void);
extern char rbf_stub[], tbe_stub[];
__asm__("	.globl	rbf_stub, tbe_stub\n"
	"rbf_stub: movem.l	%d2-%d7/%a2-%a4, -(%sp)\n"
	"	jsr	rbf_c(%pc)\n"
	"	movem.l	(%sp)+, %d2-%d7/%a2-%a4\n"
	"	rts\n"
	"tbe_stub: movem.l	%d2-%d7/%a2-%a4, -(%sp)\n"
	"	jsr	tbe_c(%pc)\n"
	"	movem.l	(%sp)+, %d2-%d7/%a2-%a4\n"
	"	rts\n");

struct node { struct node *succ, *pred; u8 type; signed char pri; const char *name; };
struct intr { struct node n; void *data; void (*code)(void); };

static void *sys, *dos;
static u8 rx[2048], tx[2048];
static volatile u32 rx_n, tx_n, tx_i, rx_ovr;
static u32 errors;
static char line[96];

static void say(const char *s) { if (RTGINFO[8]) ((void (*)(const char *))RTGINFO[8])(s); }
static void sayx(const char *s, u32 v)
{
	static const char h[] = "0123456789abcdef";
	char b[12];
	int i;
	for (i = 0; i < 8; i++) b[i] = h[(v >> (28 - 4 * i)) & 15];
	b[8] = '\n'; b[9] = 0;
	say(s); say(b);
}
static void check(int ok, const char *what) { say(ok ? "[paulaser] ok: " : "[paulaser] FAIL: "); say(what); say("\n"); if (!ok) errors++; }
static void delay(u32 ticks) { CALL(dos, -198, 0, ticks, 0, 0); }     /* Delay(d1), 1/50 s */

void rbf_c(void)                         /* level 5: every waiting character, INTREQ RBF cleared after each */
{
	u16 d;
	while ((d = CUST(SERDATR)) & 0x4000) {
		if (d & 0x8000) rx_ovr++;
		if (rx_n < sizeof rx) rx[rx_n++] = (u8)d;
		CUST(INTREQ) = 0x0800;
	}
}
void tbe_c(void)                         /* level 1: the next character, or the end of the transmission */
{
	CUST(INTREQ) = 0x0001;
	if (tx_i < tx_n) CUST(SERDAT) = (u16)(0x100 | tx[tx_i++]);
}
static int dx_val(int id, int i, u32 *v);
static int send_int(const u8 *p, u32 n)  /* through the TBE interrupt; 1 = all sent within 20 s */
{
	u32 i, t;
	for (i = 0; i < n; i++) tx[i] = p[i];
	tx_n = n; tx_i = 1;
	CUST(INTREQ) = 0x0001;
	CUST(SERDAT) = (u16)(0x100 | tx[0]);
	for (t = 0; t < 1000 && tx_i < tx_n; t++) delay(1);
	for (t = 0; t < 50 && !(CUST(SERDATR) & 0x1000); t++) delay(1);   /* TSRE: all sent */
	if (tx_i < tx_n) {                       /* the state for the report */
		u32 v = 0;
		sayx("[paulaser] stopped at character ", tx_i);
		if (dx_val(D_PS_DR, 0, &v)) sayx("[paulaser]   SERDATR ", v);
		if (dx_val(D_INTREQ, 0, &v)) sayx("[paulaser]   INTREQ ", v);
		if (dx_val(D_INTENA, 0, &v)) sayx("[paulaser]   INTENA ", v);
		if (dx_val(D_PS_TX, 0, &v)) sayx("[paulaser]   characters sent ", v);
	}
	return tx_i >= tx_n;
}
static int put_poll(u8 c)
{
	u32 t;
	for (t = 0; !(CUST(SERDATR) & 0x2000); t++) { if (t > 250) return 0; delay(1); }
	CUST(SERDAT) = (u16)(0x100 | c);
	return 1;
}
static u32 slen(const char *s) { u32 n = 0; while (s[n]) n++; return n; }
static u32 crc32(const u8 *p, u32 n)
{
	u32 c = 0xFFFFFFFF, i, k;
	for (i = 0; i < n; i++) { c ^= p[i]; for (k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320 & -(c & 1)); }
	return ~c;
}
static int wait_rx(u32 n, u32 ticks) { u32 t; for (t = 0; t < ticks && rx_n < n; t++) delay(1); return rx_n >= n; }

/* the diagnostic table's value of entry id, index i (cart/diag.h) */
static int dx_val(int id, int i, u32 *v)
{
	const struct dx_tab *t = (const struct dx_tab *)RTGINFO[DX_SLOT];
	u32 p, k;
	if (!t || t->magic != DX_MAGIC) return 0;
	for (p = 0; p < t->nparts && p < 8; p++)
		for (k = 0; k < t->part[p].n; k++) {
			const struct dx_ent *e = &t->part[p].ent[k];
			u32 a;
			if (e->id != id || i >= e->count) continue;
			a = e->addr + (u32)i * e->stride;
			*v = e->size == 1 ? *(volatile u8 *)a : e->size == 2 ? *(volatile u16 *)a : *(volatile u32 *)a;
			return 1;
		}
	return 0;
}

__attribute__((section(".text.entry"))) int _start(void)
{
	static struct intr rbf_is, tbe_is;
	u32 old_rbf, old_tbe, i, t, ch = 0, wr5 = 0, crc;
	u16 inten;
	sys = *(void **)4;
	dos = (void *)CALL(sys, -552, 36, 0, 0, "dos.library");
	if (!dos) return 20;
	say("[paulaser] start\n");
	inten = CUST(INTENAR);
	CUST(INTENA) = 0x0801; CUST(INTREQ) = 0x0801;      /* TBE, RBF off and clear */

	/* 1: polled, 9600 baud */
	CUST(SERPER) = 368;
	for (i = 0; i < 4; i++) put_poll((u8)"P1\r\n"[i]);
	for (i = 0; i < 16; i++) {
		u16 d = 0;
		for (t = 0; t < 1500 && !((d = CUST(SERDATR)) & 0x4000); t++) delay(1);
		if (!(d & 0x4000)) break;
		rx[i] = (u8)d;
		CUST(INTREQ) = 0x0800;
	}
	check(i == 16 && rx[0] == '0' && rx[9] == '9' && rx[10] == 'A' && rx[15] == 'F', "polled: 16 bytes in with SERDATR RBF, P1 out with TBE");

	/* 2: interrupts */
	rbf_is.n.type = 2; rbf_is.n.name = "paulaser RBF"; rbf_is.code = (void (*)(void))rbf_stub;
	tbe_is.n.type = 2; tbe_is.n.name = "paulaser TBE"; tbe_is.code = (void (*)(void))tbe_stub;
	old_rbf = CALL(sys, -162, 11, 0, 0, &rbf_is);       /* SetIntVector(INTB_RBF) */
	old_tbe = CALL(sys, -162, 0, 0, 0, &tbe_is);        /* SetIntVector(INTB_TBE) */
	rx_n = 0;
	CUST(INTENA) = 0x8801;
	check(send_int((const u8 *)"P2\r\n", 4), "TBE interrupt: P2 sent");
	check(wait_rx(1024, 1500), "RBF interrupt: 1024 bytes in");
	crc = crc32(rx, 1024);
	{
		static const char hx[] = "0123456789abcdef";
		char *p = line;
		*p++ = 'P'; *p++ = '3'; *p++ = ' ';
		for (i = 0; i < 8; i++) *p++ = hx[(crc >> (28 - 4 * i)) & 15];
		*p++ = '\r'; *p++ = '\n'; *p = 0;
	}
	sayx("[paulaser] crc32 of the 1024 bytes ", crc);
	check(send_int((const u8 *)line, slen(line)), "TBE interrupt: P3 sent");
	check(send_int(rx, 1024), "TBE interrupt: 1024 bytes echoed");

	/* 3: UARTBRK */
	dx_val(D_PS_CH, 0, &ch);
	CUST(ADKCON) = 0x8800;
	delay(2);
	check(dx_val(D_S_WR5, (int)ch, &wr5) && (wr5 & 0x10), "ADKCON UARTBRK: WR5 send break on");
	CUST(ADKCON) = 0x0800;
	delay(2);
	check(dx_val(D_S_WR5, (int)ch, &wr5) && !(wr5 & 0x10), "ADKCON UARTBRK cleared: WR5 send break off");

	/* 4: MIDI rate */
	CUST(SERPER) = 112;
	rx_n = 0;
	check(send_int((const u8 *)"P4\r\n", 4), "P4 sent at SERPER 112");
	check(wait_rx(300, 1500), "MIDI stream: 300 bytes in");
	check(send_int(rx, 300), "MIDI stream echoed");

	/* 5: OVRUN */
	CUST(INTENA) = 0x0800;                              /* RBF interrupt off */
	rx_n = 0; rx_ovr = 0;
	check(send_int((const u8 *)"P5\r\n", 4), "P5 sent");
	delay(100);
	{
		u32 n = 0, ovr = 0;
		u16 d;
		for (t = 0; t < 50; t++) {
			while ((d = CUST(SERDATR)) & 0x4000) { if (d & 0x8000) ovr++; n++; CUST(INTREQ) = 0x0800; t = 0; }
			delay(1);
		}
		sayx("[paulaser] characters after the pause ", n);
		check(n < 100 && n >= 60 && ovr, "64-character queue: the rest lost, OVRUN seen");
		{
			char *p = line;
			*p++ = 'P'; *p++ = '6'; *p++ = ' ';
			*p++ = (char)('0' + n / 10 % 10); *p++ = (char)('0' + n % 10); *p++ = ' '; *p++ = ovr ? '1' : '0';
			*p++ = '\r'; *p++ = '\n'; *p = 0;
		}
	}
	CUST(INTENA) = 0x8800;
	check(send_int((const u8 *)line, slen(line)), "P6 sent");
	check(send_int((const u8 *)"PDONE\r\n", 7), "PDONE sent");

	CUST(INTENA) = 0x0801; CUST(INTREQ) = 0x0801;
	CALL(sys, -162, 11, 0, 0, old_rbf);
	CALL(sys, -162, 0, 0, 0, old_tbe);
	if (inten & 0x0801) CUST(INTENA) = (u16)(0x8000 | (inten & 0x0801));
	sayx("[paulaser] done, errors ", errors);
	CALL(sys, -414, 0, 0, 0, dos);
	return 0;
}
