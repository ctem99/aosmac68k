/* camdtest: test of the CAMD driver amiga/macmidi.c through camd.library 40.5, against
 * bench/camdtest_host.py on the modem port (qemu: TCP). Run from S:User-Startup ("Run >NIL: camdtest")
 * after amiga/midi_install.py; needs a MIDI Clock for the modem port (31250 baud in serial.device).
 * Results on the debug console as "[camdtest] ..." lines, ending with "[camdtest] done, errors N".
 *  1. plain interface (macmidi.out.0 / in.0): note on, note off, a SysEx message out; a note on in;
 *  2. MIDI Timepiece (macmidi.out.2, out.3 = its ports 1 and 2; in.2, in.4 = its ports 1 and 3, each
 *     input to a MidiNode of its own): note on port 1, note on port 2, note off on port 1 (CAMD's
 *     running status: the driver sends $F5 1 and the status byte again); in: a note on from port 1,
 *     a note off and a timing clock from port 3.
 * camd.library: CreateMidiA -42, DeleteMidi -48, AddMidiLinkA -84, RemoveMidiLink -90, PutMidi -138,
 * GetMidi -144, PutSysEx -156 (the library's function table, Aminet mus/midi/camd40 src/FunctionTable.h);
 * tags MIDI_Name, MIDI_MsgQueue, MIDI_SysExSize and MLINK_Location (AROS midi/camd.h).
 * Built by "make camdtest" (one hunk, position-independent code). */
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;

#define RTGINFO ((volatile u32 *)0x00F7F100)
#define TAG_USER 0x80000000u
#define MIDI_Name      (TAG_USER + 65)
#define MIDI_MsgQueue  (TAG_USER + 71)
#define MIDI_SysExSize (TAG_USER + 72)
#define MLINK_Location (TAG_USER + 65)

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

static void *sys, *dos, *camd, *node, *node3;
static u32 errors;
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
static void check(int ok, const char *what) { say(ok ? "[camdtest] ok: " : "[camdtest] FAIL: "); say(what); say("\n"); if (!ok) errors++; }
static void delay(u32 t) { CALL(dos, -198, 0, t, 0, 0); }
static void *link(void *n, int type, const char *cluster)
{
	u32 tags[3];
	tags[0] = MLINK_Location; tags[1] = (u32)cluster; tags[2] = 0;
	return (void *)CALL(camd, -84, type, 0, n, tags);
}
static void *mknode(const char *name)
{
	u32 tags[7];
	tags[0] = MIDI_Name; tags[1] = (u32)name; tags[2] = MIDI_MsgQueue; tags[3] = 256;
	tags[4] = MIDI_SysExSize; tags[5] = 1024; tags[6] = 0;
	return (void *)CALL(camd, -42, 0, 0, tags, 0);
}
static void unlink_(void *l) { if (l) CALL(camd, -90, 0, 0, l, 0); }
static void put(void *l, u32 st, u32 d1, u32 d2) { CALL(camd, -138, (st << 24) | (d1 << 16) | (d2 << 8), 0, l, 0); }
static int get(void *n, u32 *m, u32 ticks)   /* the next message of node n (status, data 1, data 2, 0), within ticks/50 s */
{
	u32 t, msg[2];
	for (t = 0; t < ticks; t++) {
		if (CALL(camd, -144, 0, 0, n, msg)) { *m = msg[0] & 0xFFFFFF00; return 1; }
		delay(1);
	}
	return 0;
}

__attribute__((section(".text.entry"))) int _start(void)
{
	u32 m = 0;
	void *o0, *i0, *o1, *o2, *i1, *i3;
	static const u8 sx[6] = { 0xF0, 0x7E, 0x7F, 0x06, 0x01, 0xF7 };
	sys = *(void **)4;
	dos = (void *)CALL(sys, -552, 36, 0, 0, "dos.library");
	if (!dos) return 20;
	say("[camdtest] start\n");
	camd = (void *)CALL(sys, -552, 0, 0, 0, "camd.library");
	check(camd != 0, "camd.library opened");
	if (!camd) goto out;
	node = mknode("camdtest");
	node3 = mknode("camdtest port 3");
	check(node && node3, "MidiNodes created");
	if (!node || !node3) goto close;

	/* 1: plain interface */
	o0 = link(node, 1, "macmidi.out.0");
	i0 = link(node, 0, "macmidi.in.0");
	check(o0 && i0, "links to macmidi.out.0 and macmidi.in.0 (driver open on the modem port)");
	if (o0 && i0) {
		delay(25);
		put(o0, 0x90, 0x3C, 0x64);
		put(o0, 0x80, 0x3C, 0x00);
		CALL(camd, -156, 0, 0, o0, sx);                     /* PutSysEx */
		check(get(node, &m, 750) && m == 0x90456000, "note on received through macmidi.in.0");
		sayx("[camdtest] message ", m);
	}
	unlink_(o0); unlink_(i0);
	delay(25);

	/* 2: MIDI Timepiece on the modem port */
	o1 = link(node, 1, "macmidi.out.2");
	o2 = link(node, 1, "macmidi.out.3");
	i1 = link(node, 0, "macmidi.in.2");
	i3 = link(node3, 0, "macmidi.in.4");
	check(o1 && o2 && i1 && i3, "links to MIDI Timepiece ports 1, 2 (out) and 1, 3 (in)");
	if (o1 && o2 && i1 && i3) {
		delay(25);
		put(o1, 0x90, 0x3C, 0x64); delay(10);
		put(o2, 0x90, 0x3E, 0x64); delay(10);
		put(o1, 0x90, 0x3C, 0x00);
		check(get(node, &m, 750) && m == 0x90407F00, "note on from Timepiece port 1 (macmidi.in.2)");
		sayx("[camdtest] message ", m);
		check(get(node3, &m, 250) && m == 0x80400000, "note off from Timepiece port 3 (macmidi.in.4)");
		sayx("[camdtest] message ", m);
		check(get(node3, &m, 250) && (m >> 24) == 0xF8, "timing clock from Timepiece port 3 (macmidi.in.4)");
		sayx("[camdtest] message ", m);
		check(!get(node, &m, 25), "nothing else on macmidi.in.2");
	}
	unlink_(o1); unlink_(o2); unlink_(i1); unlink_(i3);
	CALL(camd, -48, 0, 0, node, 0);                         /* DeleteMidi */
	CALL(camd, -48, 0, 0, node3, 0);
close:
	CALL(sys, -414, 0, 0, 0, camd);
out:
	sayx("[camdtest] done, errors ", errors);
	CALL(sys, -414, 0, 0, 0, dos);
	return 0;
}
