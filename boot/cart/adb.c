/* aosmac68k: ADB keyboard and mouse -> Amiga keyboard/gameport inputs.
 *
 * Mac side: Quadra 800 "Mac II" ADB, VIA1 shift register clocked by the ADB transceiver, state
 * lines ST0/ST1 on VIA1 PB4/PB5, /CTLR_IRQ on PB3. Port of Linux drivers/macintosh/via-macii.c
 * macii_interrupt()/macii_start()/macii_queue_poll(), reduced to autopolling Talk Register 0 of
 * the keyboard (address 2) and the mouse (address 3). Runs from l6_handler on the VIA1 SR interrupt.
 *
 * Amiga side (consumed by Kickstart's own keyboard.device and gameport.device):
 *  - keys: CIA-A SDR = ~rol(raw, 1) and the CIA-A SP interrupt (ICR bit 3); keyboard.device
 *    (rawinput/keyint.asm KDInterrupt) does not.b / ror.b #1 to get the raw code back;
 *  - mouse: JOY0DAT counters (Y high byte, X low byte), button 1 = CIA-A PRA bit 6 (low = down),
 *    buttons 2/3 = POTINP bits 10/8 (low = down) (rawinput/gameint.asm g1Button, g23Buttons).
 * Key map: ADB codes as Linux adbhid.c adb_to_linux_keycodes[], placed on the Amiga raw codes of
 * the same key positions. Command -> Right Amiga, Option -> Alt, Control+click -> right button.
 * Left Amiga: F11 ($67). ADB keyboards send $37 for both Command keys (qemu too: meta_l and meta_r),
 * so Command cannot be split into the two Amiga keys, and the right-Command code $7E that the table
 * also maps is never sent; without F11, Left Amiga combinations (Left Amiga + M/N screen depth,
 * + V/B requesters) could not be typed at all. F11 is not on any Amiga keyboard.
 *
 * Status overlay (cart/vecs.c ovl_draw): Command + Control + O toggles it (that O press and its release are
 * consumed, as the J below).
 *
 * Joystick layer (port 2): Command + Control + J toggles it (that J press and its release are
 * consumed; boot settings HWINFO[17] bit 9 turn it on at startup). While it is on, the keys in
 * joy_keys[] (raw ADB codes; boot settings HWINFO[19..21]) drive a joystick on Amiga port 2 and do
 * not reach the keyboard:
 *   directions -> JOY1DAT ($DFF00C): right = bit 1, left = bit 9, down = bit 0 XOR bit 1,
 *     up = bit 8 XOR bit 9 (HRM, "Reading joysticks"; diagonals: two keys held);
 *   red (fire) -> CIA-A PRA bit 7 (/FIR1), blue (2nd button) -> POTINP bit 14 (DATRY), active low
 *     (the mouse keeps port 1: JOY0DAT, PRA bit 6, POTINP bit 10);
 *   all CD32 buttons -> lowlevel.library ReadJoyPort(1), patched by joy_hook() below.
 * Layout joy_layout: 0 joystick with 1 button (red), 1 joystick with 2 buttons (red, blue), 2 CD32
 * joystick (red, blue, green, yellow, play, forward, reverse); the keys of buttons the type lacks
 * stay keyboard keys. A key belongs to whoever got its press (owner[]): the release of a key pressed
 * before a toggle goes where the press went. Turning the layer off releases every direction and
 * button. The CD32 pad's serial protocol (programs clocking the pad's shift register through CIA-A
 * PRA bit 7 and POTGO themselves) is not emulated.
 * Default keys (the "Keypad Keys" preset of Joystick Options): keypad 8/5/4/6 up/down/left/right,
 * Space red, keypad 0 blue, keypad Enter green, keypad . yellow, P play, keypad + forward,
 * keypad - reverse. */
#include "vecs.h"

#define VIA1 ((volatile u8 *)0x50F00000)
#define vBufB 0x0000
#define vDirB 0x0400
#define vSR   0x1400
#define vACR  0x1600
#define ST_CMD  0x00
#define ST_EVEN 0x10
#define ST_ODD  0x20
#define ST_IDLE 0x30
#define ST_MASK 0x30
#define CTLR_IRQ 0x08
#define SR_EXT  0x0c
#define SR_OUT  0x10
#define SR_CTRL 0x1c

static const u8 adb2ami[128] = {
	/* 00 */ 0x20, 0x21, 0x22, 0x23, 0x25, 0x24, 0x31, 0x32, 0x33, 0x34, 0x30, 0x35, 0x10, 0x11, 0x12, 0x13,
	/* 10 */ 0x15, 0x14, 0x01, 0x02, 0x03, 0x04, 0x06, 0x05, 0x0C, 0x09, 0x07, 0x0B, 0x08, 0x0A, 0x1B, 0x18,
	/* 20 */ 0x16, 0x1A, 0x17, 0x19, 0x44, 0x28, 0x26, 0x2A, 0x27, 0x29, 0x0D, 0x38, 0x3A, 0x36, 0x37, 0x39,
	/* 30 */ 0x42, 0x40, 0x00, 0x41, 0x43, 0x45, 0x63, 0x67, 0x60, 0x62, 0x64, 0x4F, 0x4E, 0x4D, 0x4C, 0xFF,
	/* 40 */ 0xFF, 0x3C, 0xFF, 0x5D, 0xFF, 0x5E, 0xFF, 0x5A, 0xFF, 0xFF, 0xFF, 0x5C, 0x43, 0xFF, 0x4A, 0xFF,
	/* 50 */ 0xFF, 0x5B, 0x0F, 0x1D, 0x1E, 0x1F, 0x2D, 0x2E, 0x2F, 0x3D, 0xFF, 0x3E, 0x3F, 0xFF, 0xFF, 0xFF,
	/* 60 */ 0x54, 0x55, 0x56, 0x52, 0x57, 0x58, 0xFF, 0x66, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x59, 0xFF, 0xFF,
	/* 70 */ 0xFF, 0xFF, 0x5F, 0xFF, 0xFF, 0x46, 0x53, 0xFF, 0x51, 0xFF, 0x50, 0x61, 0x65, 0x63, 0x66, 0xFF,
};

/* ---- Amiga-side state, read by vecs_service() every tick ---- */
#define KQ 64
static u8 kq[KQ];
static volatile u8 kq_head, kq_tail;
/* key queue (adb_sr_int and the tick both run at IPL 6: no interleaving). A break code is never
 * dropped: a lost key-up leaves the key down on the Amiga side, where input.device repeats it.
 * With the queue full a make code is dropped, and a break code takes the place of the newest
 * queued make code; a break without its make reaches keyboard.device as a harmless key-up. */
static void kq_push(u8 c)
{
	u8 n = (u8)((kq_head + 1) % KQ), i, j;
	if (n == kq_tail) {
		if (!(c & 0x80)) return;
		for (i = kq_head; i != kq_tail; ) {
			i = (u8)((i + KQ - 1) % KQ);
			if (!(kq[i] & 0x80)) break;
		}
		if (kq[i] & 0x80) return;        /* only break codes queued (not with KQ > twice the keys) */
		for (j = i; (u8)((j + 1) % KQ) != kq_head; j = (u8)((j + 1) % KQ)) kq[j] = kq[(j + 1) % KQ];
		kq_head = j;
		n = (u8)((kq_head + 1) % KQ);
	}
	kq[kq_head] = c;
	kq_head = n;
}
static int ctrl_down, cmd_down;
volatile u8 mouse_x, mouse_y, mouse_left, mouse_right;

/* ---- joystick layer ---- */
u8 joy_keys[JOY_N] = { 0x5B, 0x57, 0x56, 0x58, 0x31, 0x52, 0x4C, 0x41, 0x23, 0x45, 0x4E };
volatile u8 joy_on, joy_layout = 2;
volatile u32 joy_bits;              /* 1 << JOY_x while held */
static u8 owner[128];               /* key press went to: 0 nobody seen, 1 keyboard, 2 joystick, 3 eaten */

static int joy_fn(u8 k)             /* the pad function of key k for the current layout, or -1 */
{
	int f, n = joy_layout == 0 ? JOY_BLUE : joy_layout == 1 ? JOY_GREEN : JOY_N;
	for (f = 0; f < n; f++) if (joy_keys[f] == k) return f;
	return -1;
}

static void joy_set(int on)
{
	joy_on = (u8)on;
	if (!on) joy_bits = 0;          /* every direction and button released */
	puts_(on ? "[vecs] joystick layer on (port 2)\n" : "[vecs] joystick layer off\n");
}
volatile u32 adb_keys_c, adb_mouse_c, adb_sr_c, adb_replies_c, adb_btn_c;
volatile u8 adb_last_status, adb_last_state;

static void key_event(u8 code)
{
	u8 k = code & 0x7f, up = code & 0x80, a;
	if (code == 0xff) return;
	if (k == 0x36 || k == 0x7d) ctrl_down = !up;
	if (k == 0x37) cmd_down = !up;
	if (up) {
		u8 o = owner[k];
		owner[k] = 0;
		if (o == 3) return;                                     /* the toggle's J or O */
		if (o == 2) { int f = joy_fn(k); if (f >= 0) joy_bits &= ~(1u << f); return; }
	} else if ((k == 0x26 || k == 0x1F) && cmd_down && ctrl_down) {   /* Command + Control + J, + O */
		owner[k] = 3;
		if (k == 0x26) joy_set(!joy_on);
		else { ovl_on ^= 1; puts_(ovl_on ? "[vecs] status overlay on\n" : "[vecs] status overlay off\n"); }
		return;
	} else {
		int f = joy_on ? joy_fn(k) : -1;
		if (f >= 0) { owner[k] = 2; joy_bits |= 1u << f; return; }
		owner[k] = 1;
	}
	a = adb2ami[k];
#ifdef KEYLOG                       /* test builds (make KEYLOG=1): every key event on the console */
	puts_("[key] adb "); hex(code, 2); puts_(" amiga "); hex((u32)(a | up), 2); puts_("\n");
#endif
	if (a == 0xff) return;
	kq_push((u8)(a | up));
	adb_keys_c++;
}

/* ---- lowlevel.library ReadJoyPort for the joystick layer ----
 * exec AddLibrary is patched (SetFunction, LVO -396; cart.S addlib_hook) so that a lowlevel.library
 * added later (a disk library: Libs:lowlevel.library) gets its ReadJoyPort (LVO -30, d0 = port)
 * replaced by cart.S ll_readjoyport; one already in exec's LibList is patched at once. Port 1 (=
 * Amiga joystick port 2) answers from the layer while it is on; port 0 and the layer-off case run
 * the original. Results per libraries/lowlevel.h: JP_TYPE_GAMECTLR (1 << 28) for the CD32 pad,
 * JP_TYPE_JOYSTK (3 << 28) for the joysticks; JPF_BUTTON_BLUE 1 << 23, RED 22, YELLOW 21, GREEN 20,
 * FORWARD 19, REVERSE 18, PLAY 17; JPF_JOY_UP 1 << 3, DOWN 2, LEFT 1, RIGHT 0. */
extern u32 lvo_call(u32 base, s32 lvo, u32 *regs);
extern void addlib_hook(void), ll_readjoyport(void);
extern u32 addlib_orig, ll_readjoyport_orig;
static u32 ll_base;
volatile u32 ll_calls_c;

u32 joy_readport(void)
{
	static const u8 jbit[JOY_N] = { 3, 2, 1, 0, 22, 23, 20, 21, 17, 19, 18 };
	u32 b = joy_bits, r = joy_layout == 2 ? 1u << 28 : 3u << 28;
	int f;
	for (f = 0; f < JOY_N; f++) if (b & (1u << f)) r |= 1u << jbit[f];
	ll_calls_c++;
	return r;
}

static int is_lowlevel(const char *n)
{
	static const char want[] = "lowlevel.library";
	int i;
	if (!n) return 0;
	for (i = 0; want[i]; i++) if (n[i] != want[i]) return 0;
	return n[i] == 0;
}

void joy_newlib(u32 lib)            /* from addlib_hook, after exec's AddLibrary */
{
	u32 r[6] = { 0 };
	if (!lib || lib == ll_base || !is_lowlevel(*(const char **)(lib + 10))) return;   /* ln_Name */
	r[0] = (u32)ll_readjoyport; r[2] = (u32)-30; r[3] = lib;
	ll_readjoyport_orig = lvo_call(*(volatile u32 *)4, -420, r);                    /* SetFunction */
	lvo_call(*(volatile u32 *)4, -636, r);                                          /* CacheClearU */
	ll_base = lib;
	puts_("[vecs] lowlevel.library $"); hex(lib, 8); puts_(": ReadJoyPort patched\n");
}

void joy_hook(void)
{
	static const char name[] = "lowlevel.library";
	u32 eb = *(volatile u32 *)4, r[6] = { 0 }, l;
	r[0] = (u32)addlib_hook; r[2] = (u32)-396; r[3] = eb;
	addlib_orig = lvo_call(eb, -420, r);                                            /* SetFunction(exec, AddLibrary) */
	lvo_call(eb, -636, r);
	lvo_call(eb, -132, r);                                                          /* Forbid */
	r[2] = eb + 378; r[3] = (u32)name;                                              /* FindName(a0 = &LibList, a1 = name) */
	l = lvo_call(eb, -276, r);
	if (l) joy_newlib(l);
	lvo_call(eb, -138, r);                                                          /* Permit */
	puts_("[vecs] joystick layer: Cmd-Ctrl-J toggles, port 2; exec AddLibrary patched for lowlevel.library");
	puts_(l ? " (already loaded: patched)\n" : "\n");
	if (joy_on) puts_("[vecs] joystick layer on at startup\n");
}

int adb_from_amiga(u8 raw)          /* for key assignment in the Early Startup Control fork */
{
	int k;
	for (k = 0; k < 128; k++) if (adb2ami[k] == raw) return k;
	return 0xFF;
}

int key_pop(void)
{
	int r;
	if (kq_head == kq_tail) return -1;
	r = kq[kq_tail];
	kq_tail = (u8)((kq_tail + 1) % KQ);
	return r;
}

static int s7(u8 v) { v &= 0x7f; return (v & 0x40) ? (int)v - 0x80 : (int)v; }

static void adb_input(const u8 *b, int len)
{
	u8 addr = b[0] >> 4;
	if ((b[0] & 0x0f) != 0x0c || len < 3) return;        /* Talk R0 replies only */
	if (addr == 2) { key_event(b[1]); key_event(b[2]); }
	if (addr == 3) {
		/* button 1 drives the Amiga button chosen at its press (Control held: right) until its
		 * release; button 2 (two-button ADB mice, qemu's right button) is the right button on its
		 * own. Both are tracked separately: before, right released while left was held stayed down
		 * until left was released too, and left pressed while right was held (Intuition's menu
		 * multi-select) was never seen. */
		static u8 b1;                                       /* 0 up, 1 = Amiga left, 2 = Amiga right */
		int down = !(b[1] & 0x80), down2 = !(b[2] & 0x80);
		if (down != (b1 != 0)) adb_btn_c++;
		mouse_y = (u8)(mouse_y + s7(b[1]));
		mouse_x = (u8)(mouse_x + s7(b[2]));
		if (!down) b1 = 0;
		else if (!b1) b1 = ctrl_down ? 2 : 1;
		mouse_left = b1 == 1;
		mouse_right = b1 == 2 || down2;
#ifdef KEYLOG
		{ static u8 lb = 0xff; u8 nb = (u8)(mouse_left | mouse_right << 1);
		  if (nb != lb) { lb = nb; puts_("[btn] left "); hex(mouse_left, 1); puts_(" right "); hex(mouse_right, 1); puts_("\n"); } }
#endif
		adb_mouse_c++;
	}
}

/* ---- transaction log and one-shot request (diagnostic table, diag.h) ----
 * Every completed transaction goes into adb_log (command, data, bus timeout); a command byte the
 * probe stores in adb_req is sent at the next idle point instead of the autopoll command, and its
 * reply lands in the log (adb_input takes Talk R0 replies only). */
#include "diag.h"
extern volatile u32 ticks_c;
struct dx_adb adb_log[DX_ADB_N];
volatile u32 adb_log_n;
volatile u8 adb_req;

static void adb_logit(const u8 *b, int rlen)
{
	struct dx_adb *e = &adb_log[adb_log_n % DX_ADB_N];
	int i, n = rlen > 1 ? rlen - 1 : 0;
	if (n > 8) n = 8;
	e->tick = ticks_c; e->cmd = b[0]; e->len = rlen ? (u8)n : 0xFF;
	for (i = 0; i < n; i++) e->b[i] = b[1 + i];
	adb_log_n++;
}

/* ---- via-macii port ---- */
static enum { A_IDLE, A_SENDING, A_READING } astate;
static u8 reply[16];
static int rlen, bus_timeout, srq;
static u8 cur_cmd, last_cmd, last_talk_cmd, last_poll_cmd = 0x3c;

static void set_st(u8 st) { VIA1[vBufB] = (u8)((VIA1[vBufB] & ~ST_MASK) | st); }

static void adb_start(u8 cmd)
{
	/* state first: the transceiver can answer (SR interrupt) as soon as the state lines move */
	cur_cmd = cmd;
	astate = A_SENDING;
	bus_timeout = 0; srq = 0;
	VIA1[vACR] |= SR_OUT;
	VIA1[vSR] = cmd;
	set_st(ST_CMD);
}

/* via-macii macii_queue_poll(): switch to the other device when it raised SRQ during our poll;
 * otherwise leave the bus idle and let the transceiver autopoll the last device. adb_tick()
 * forces a switch after ~25 ms idle, so each device is polled at least ~20 times a second even
 * when no SRQ is seen (seen under qemu). */
static u32 adb_idle_ticks;

static void adb_idle_next(void)
{
	u8 addr = (u8)((last_poll_cmd >> 4) & 15), cmd, x;
	if (adb_req) { cmd = adb_req; adb_req = 0; adb_start(cmd); return; }
	if ((srq && last_cmd == last_poll_cmd) || (addr != 2 && addr != 3)) addr = addr == 2 ? 3 : 2;
	cmd = (u8)((addr << 4) | 0x0c);                    /* Talk R0 */
	if (cmd != last_cmd) { adb_start(cmd); return; }
	VIA1[vACR] &= ~SR_OUT;
	x = VIA1[vSR]; (void)x;
	set_st(ST_IDLE);
}

/* VIA1 T1 tick (IPL 6, ~3917 Hz) */
void adb_tick(void)
{
	u8 addr;
	if (adb_req && astate == A_IDLE) { addr = adb_req; adb_req = 0; adb_start(addr); return; }
	/* ticks since the polled device last changed (autopoll replies keep the bus busy, so idle
	 * time alone never runs out under qemu's 50 Hz autopoll) */
	if (++adb_idle_ticks < 100 || astate != A_IDLE) return;
	addr = (u8)((last_poll_cmd >> 4) & 15);
	addr = addr == 2 ? 3 : 2;
	adb_start((u8)((addr << 4) | 0x0c));
}

void adb_sr_int(void)
{
	u8 status = VIA1[vBufB] & (ST_MASK | CTLR_IRQ), x;
	adb_sr_c++; adb_last_status = status; adb_last_state = (u8)astate;
	switch (astate) {
	case A_IDLE:
		x = VIA1[vSR];
		bus_timeout = 0; srq = 0; rlen = 0;
		if (!(status & CTLR_IRQ)) {                       /* autopoll reply waiting in the transceiver */
			astate = A_READING;
			reply[0] = x; rlen = 1;
			set_st(ST_EVEN);
		}
		break;
	case A_SENDING:
		if (status == (ST_CMD | CTLR_IRQ)) {
			if (((last_poll_cmd ^ cur_cmd) & 0xf0) != 0) adb_idle_ticks = 0;   /* device switched */
			last_cmd = cur_cmd;
			if ((cur_cmd & 0x0c) == 0x0c) { last_talk_cmd = cur_cmd; if ((cur_cmd & 0x0f) == 0x0c) last_poll_cmd = cur_cmd; }
		}
		astate = A_READING;
		reply[0] = status == ST_CMD ? last_talk_cmd : cur_cmd;   /* ST_CMD: an autopoll reply preempted us */
		rlen = 1;
		VIA1[vACR] &= ~SR_OUT;
		x = VIA1[vSR]; (void)x;
		if ((VIA1[vBufB] & ST_MASK) == ST_CMD) set_st(ST_EVEN);
		else VIA1[vBufB] ^= ST_MASK;
		break;
	case A_READING:
		x = VIA1[vSR];
		if (!(status & CTLR_IRQ)) {
			if (status == ST_EVEN && rlen == 1) bus_timeout = 1;
			else if (status == ST_ODD && rlen == 2) srq = 1;
			else {
				astate = A_IDLE;
				if (bus_timeout) rlen = 0;
				adb_logit(reply, rlen);
				if (rlen) { adb_replies_c++; adb_input(reply, rlen); }
				break;
			}
		}
		if (rlen < 16) reply[rlen++] = x;
		VIA1[vBufB] ^= ST_MASK;
		break;
	}
	if (astate == A_IDLE) adb_idle_next();
}

void adb_init(void)
{
	u8 x;
	VIA1[vDirB] = (u8)((VIA1[vDirB] | ST_EVEN | ST_ODD) & ~CTLR_IRQ);
	VIA1[vBufB] |= ST_IDLE;
	VIA1[vACR] = (u8)((VIA1[vACR] & ~SR_CTRL) | SR_EXT);
	x = VIA1[vSR]; (void)x;
	astate = A_IDLE;
	last_cmd = 0;
	/* Talk R0 to the mouse first: a button held or pressed through a ColdReboot is reported by the
	 * first transaction, before Early Startup Control reads PRA bit 6 */
	adb_start(0x3c);
}

/* diagnostic table part (diag.h) */
static const struct dx_ent dx_adb[] = {
	DX_V(D_ADB_KEYS, adb_keys_c, DG_ADB), DX_V(D_ADB_MOUSE, adb_mouse_c, DG_ADB), DX_V(D_ADB_SR, adb_sr_c, DG_ADB),
	DX_V(D_ADB_REPLIES, adb_replies_c, DG_ADB), DX_V(D_ADB_BTN, adb_btn_c, DG_ADB), DX_V(D_ADB_LAST_STATUS, adb_last_status, DG_ADB),
	DX_V(D_ADB_LAST_STATE, adb_last_state, DG_ADB), DX_V(D_ADB_STATE, astate, DG_ADB), DX_V(D_ADB_LAST_POLL, last_poll_cmd, DG_ADB),
	DX_V(D_MOUSE_X, mouse_x, DG_ADB), DX_V(D_MOUSE_Y, mouse_y, DG_ADB), DX_V(D_MOUSE_LEFT, mouse_left, DG_ADB),
	DX_V(D_MOUSE_RIGHT, mouse_right, DG_ADB),
	{ D_ADB_LOG, 0, DX_ADB_N, (u32)adb_log, sizeof(struct dx_adb), DG_ADB }, DX_V(D_ADB_LOG_N, adb_log_n, DG_ADB),
	DX_V(D_ADB_REQ, adb_req, DG_ADB),
	DX_V(D_JOY_ON, joy_on, DG_JOY), DX_V(D_JOY_LAYOUT, joy_layout, DG_JOY), DX_V(D_JOY_BITS, joy_bits, DG_JOY),
	DX_A(D_JOY_KEYS, joy_keys, DG_JOY), DX_V(D_LL_CALLS, ll_calls_c, DG_JOY), DX_V(D_LL_BASE, ll_base, DG_JOY),
};
const struct dx_part dx_part_adb = { dx_adb, DX_N(dx_adb) };
