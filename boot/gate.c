/* Machine gate: the first code of the loader after the boot blocks. It runs on every Mac that starts
 * from this disk, so it is built for the 68000 (-mcpu=68000) and touches no hardware: it reads low
 * memory, the ROM and Gestalt only, writes RAM and the frame buffer the ROM set up.
 *  - Supported family (Gestalt machine type of a Quadra 800, Centris/Quadra 610 or 650; 68040 CPU and
 *    MMU; the ROM matches its checksum): returns 0 and the loader goes on (stage2_main). In 24-bit mode
 *    it first sets 32-bit addressing in PRAM ($8A |= 5) and restarts the Mac through ROMBase+$0A, the
 *    ReStart entry ShutDownMgr.a ShutRestart uses (mactrap.inc mac_restart). EMILE first/32bitmode.i
 *    jumps to ROMBase+$90, which on the $067C ROMs skips StartBoot's MOVE #$2700,SR (analysis/machines.md
 *    section 8): the ROM's startup then runs at the boot blocks' interrupt level, open to the interrupts of
 *    the devices its first start set up.
 *  - Any other machine or emulator: a short message on the screen, the Mac profile when P is held or the
 *    report table asks for it (s2prof.c), then returns 1 and the boot blocks return to the ROM. ROMs
 *    $0075-$067C then boot the same volume with the boot-block header, find no System file on it, eject
 *    the disk or clear its BootMask bit and search again; $077D ROMs go to ReBoot at once (SuperMario
 *    OS/StartMgr/StartBoot.a 362-399). Either way the Mac starts from its next startup device
 *    (analysis/machines.md section 8, ROM offsets per version).
 * Machine facts: low memory (SuperMario Interfaces/AIncludes/SysEqu.a: CPUFlag $12F, ROMBase $2AE,
 * ROM85 $28E, ScreenRow $106, ScrnBase $824, CrsrPin $834, MainDevice $8A4, MMU32Bit $CB2, Ticks $16A),
 * Gestalt (GestaltEqu.a: 'mach' 534-575, 'mmu ', 'rom '), the ROM header (checksum at +0, version word
 * at +8; Guide to the Macintosh Family Hardware, ROM chapter). Gestalt is called only when the ROM has
 * the trap: ROM version low byte $78 or higher (split OS/Toolbox trap tables, Inside Macintosh V
 * "Trap Dispatcher") and the trap's address differs from _Unimplemented's.
 * Status for test beds: ApplScratch $A78 (SysEqu.a, 12 bytes of application scratch, unused before
 * the System starts): 'S2' and a status byte, then the Gestalt machine type and the CPU flag. */
typedef unsigned char u8; typedef unsigned short u16; typedef unsigned int u32; typedef short s16;
#include "gatefont.h"

#define LM8(a)  (*(volatile u8 *)(a))
#define LM16(a) (*(volatile u16 *)(a))
#define LM32(a) (*(volatile u32 *)(a))

extern long mac_gestalt(u32 sel, u32 *resp);
extern long trap_impl(u32 trap);
extern u32 mac_stripaddr(u32 a);
extern long mac_readxpram(u32 cnt_start, void *buf);
extern long mac_writexpram(u32 cnt_start, void *buf);
extern void mac_restart(void) __attribute__((noreturn));
extern u32 mac_swapmmu(u32 mode);
extern u32 mac_spl7(void);
extern void mac_setsr(u32 sr);
extern long mac_profile(int always, u32 scsi_id, u32 *bytes, u8 *buf, u32 room);
extern int key_p(void);
extern u32 rpt_flags(u32 scsi_id, u32 cfg_lba);

/* screen strings (LANGUAGE.md LR-10): the gate's string table */
#define G_NOTSUP   " is not supported yet."
#define G_NEXT     "Startup continues with the next disk."
#define G_ROMDIFF  "The ROM differs from its checksum."
#define G_NOTREAD  "Not read: Kickstart (SCSI Manager error "
#define G_CLOSE    ")."
#define G_MACHINE  "Macintosh (machine type "
#define G_ROMNAME  "Macintosh (ROM "
#define G_PAREN    ")"

/* Gestalt machine types: GestaltEqu.a 535-575; the later ones as Linux arch/m68k/include/uapi/asm/
 * bootinfo-mac.h (MAC_MODEL_*) lists them. Char arrays, not pointers: the loader is position
 * independent. */
static const struct { u8 id; char n[25]; } models[] = {
	{ 1, "Macintosh" }, { 2, "Macintosh XL" }, { 3, "Macintosh 512Ke" }, { 4, "Macintosh Plus" },
	{ 5, "Macintosh SE" }, { 6, "Macintosh II" }, { 7, "Macintosh IIx" }, { 8, "Macintosh IIcx" },
	{ 9, "Macintosh SE/30" }, { 10, "Macintosh Portable" }, { 11, "Macintosh IIci" }, { 13, "Macintosh IIfx" },
	{ 17, "Macintosh Classic" }, { 18, "Macintosh IIsi" }, { 19, "Macintosh LC" }, { 20, "Macintosh Quadra 900" },
	{ 21, "PowerBook 170" }, { 22, "Macintosh Quadra 700" }, { 23, "Macintosh Classic II" }, { 24, "PowerBook 100" },
	{ 25, "PowerBook 140" }, { 26, "Macintosh Quadra 950" }, { 27, "Macintosh LC III" }, { 29, "PowerBook Duo 210" },
	{ 30, "Macintosh Centris 650" }, { 32, "PowerBook Duo 230" }, { 33, "PowerBook 180" }, { 34, "PowerBook 160" },
	{ 35, "Macintosh Quadra 800" }, { 36, "Macintosh Quadra 650" }, { 37, "Macintosh LC II" }, { 38, "PowerBook Duo 250" },
	{ 44, "Macintosh IIvi" }, { 45, "Performa 600" }, { 48, "Macintosh IIvx" }, { 49, "Macintosh Color Classic" },
	{ 50, "PowerBook 165c" }, { 52, "Macintosh Centris 610" }, { 53, "Macintosh Quadra 610" }, { 54, "PowerBook 145" },
	{ 56, "Macintosh LC 520" }, { 60, "Macintosh Quadra 660AV" }, { 62, "Performa 460" }, { 71, "PowerBook 180c" },
	{ 72, "PowerBook 520" }, { 77, "PowerBook Duo 270c" }, { 78, "Macintosh Quadra 840AV" }, { 80, "Macintosh LC 550" },
	{ 83, "Color Classic II" }, { 84, "PowerBook 165" }, { 85, "PowerBook 190" }, { 88, "Macintosh TV" },
	{ 89, "Macintosh LC 475" }, { 90, "Macintosh LC 475" }, { 92, "Macintosh LC 575" }, { 94, "Macintosh Quadra 605" },
	{ 95, "Macintosh Quadra 605" }, { 98, "Macintosh Quadra 630" }, { 99, "Macintosh LC 580" },
	{ 102, "PowerBook Duo 280" }, { 103, "PowerBook Duo 280c" }, { 115, "PowerBook 150" },
};
/* ROMs without Gestalt: the ROM checksum (analysis/machines.md section 2) */
static const struct { u32 sum; char n[33]; } romnames[] = {
	{ 0x28BA61CE, "Macintosh 128K" }, { 0x28BA4E50, "Macintosh 512K" }, { 0x4D1EEEE1, "Macintosh Plus" },
	{ 0x4D1EEAE1, "Macintosh Plus" }, { 0x4D1F8172, "Macintosh Plus" }, { 0xB2E362A8, "Macintosh SE" },
	{ 0xB306E171, "Macintosh SE FDHD" }, { 0xA49F9914, "Macintosh Classic" }, { 0x97851DB6, "Macintosh II" },
	{ 0x9779D2C4, "Macintosh II" }, { 0x97221136, "Macintosh II, IIx, IIcx or SE/30" },
	{ 0x96CA3846, "Macintosh Portable" }, { 0x96645F9C, "PowerBook 100" }, { 0x368CADFE, "Macintosh IIci" },
	{ 0x4147DD77, "Macintosh IIfx" }, { 0x350EACF0, "Macintosh LC" }, { 0x36B7FB6C, "Macintosh IIsi" },
};
/* the supported family: Quadra 800 and the Centris/Quadra 610 and 650 of the same ROM and logic board
 * family (analysis/machines.md section 5, order 1) */
static const u8 family[] = { 35, 30, 36, 52, 53 };

struct gate_info { u32 rombase, romsum, romver, romsize, cpu, gest, mach, mmu, sumok, ok; };
static struct gate_info gi;

/* trap availability: Gestalt-era ROMs (version low byte $78 and up) by the trap table; the 128K and
 * SE-class ROMs have neither Gestalt, the Slot Manager nor (Plus) ADB */
int gate_trap(u32 trap)
{
	u32 v = gi.romver & 0xFF;
	if (v >= 0x78) return trap_impl(trap) != 0;
	if (trap == 0xA1AD || trap == 0xA06E) return 0;               /* _Gestalt, _SlotManager */
	if (trap == 0xA077 || trap == 0xA078) return v >= 0x76;        /* _CountADBs, _GetIndADB: SE and later */
	return 1;
}
u32 gate_gestalt(u32 sel)
{
	u32 r = 0;
	if (!gi.gest || mac_gestalt(sel, &r)) return 0;
	return r;
}
/* ROM size: Gestalt 'rom ', else by the ROM version (64K $69, 128K $75, 256K $76/$78/$7A, 512K $7C) */
u32 gate_romsize(void)
{
	u32 v = gi.romver & 0xFF, s = gate_gestalt(0x726F6D20);
	if (s >= 0x10000 && s <= 0x400000) return s;
	if (v == 0x69) return 0x10000;
	if (v == 0x75) return 0x20000;
	if (v == 0x76 || v == 0x78 || v == 0x7A) return 0x40000;
	if (v == 0x7C) return 0x80000;
	return 0;
}

static void sput(char *d, u32 *n, const char *s) { while (*s && *n < 63) d[(*n)++] = *s++; d[*n] = 0; }
static void dput(char *d, u32 *n, u32 v) { char b[12]; int i = 0; do { b[i++] = (char)('0' + v % 10); v /= 10; } while (v); while (i--) { d[(*n)++] = b[i]; } d[*n] = 0; }
static void hput(char *d, u32 *n, u32 v) { static const char h[] = "0123456789ABCDEF"; int i; d[(*n)++] = '$'; for (i = 7; i >= 0; i--) d[(*n)++] = h[(v >> (4 * i)) & 15]; d[*n] = 0; }

/* model name into d (63 characters at most) */
void gate_model(char *d)
{
	u32 n = 0, i;
	d[0] = 0;
	if (gi.gest && gi.mach) {
		for (i = 0; i < sizeof models / sizeof models[0]; i++)
			if (models[i].id == gi.mach) { sput(d, &n, models[i].n); return; }
		sput(d, &n, G_MACHINE); dput(d, &n, gi.mach); sput(d, &n, G_PAREN);
		return;
	}
	for (i = 0; i < sizeof romnames / sizeof romnames[0]; i++)
		if (romnames[i].sum == gi.romsum) { sput(d, &n, romnames[i].n); return; }
	sput(d, &n, G_ROMNAME); hput(d, &n, gi.romsum); sput(d, &n, G_PAREN);
}
int gate_sumok(void) { return gi.sumok; }
int gate_ok(void) { return gi.ok; }

/* ---- the message: topaz 8 (fontgen.py) drawn into the frame buffer the ROM set up ---- */
static u32 fb, row, w, h, d, b32;

static void screen(void)
{
	u32 gdh = (LM16(0x28E) & 0x4000) ? 0 : LM32(0x8A4);   /* MainDevice only with Color QuickDraw (ROM85 bit 14 clear) */
	fb = 0; b32 = 0;
	if (gdh && LM32(gdh)) {
		u32 gd = LM32(gdh), pmh = LM32(gd + 0x16), pm = pmh ? LM32(pmh) : 0;
		if (pm) {
			fb = LM32(pm); row = LM16(pm + 4) & 0x3FFF;
			h = (u32)((s16)LM16(pm + 10) - (s16)LM16(pm + 6));
			w = (u32)((s16)LM16(pm + 12) - (s16)LM16(pm + 8));
			d = LM16(pm + 32);
		}
	}
	if (!fb) {                                                /* 1-bit screen: ScrnBase, ScreenRow, CrsrPin */
		fb = LM32(0x824); row = LM16(0x106); d = 1;
		h = (u32)((s16)LM16(0x838) - (s16)LM16(0x834));
		w = (u32)((s16)LM16(0x83A) - (s16)LM16(0x836));
		if (h > 2048 || !h) h = 342;
		if (w > 4096 || !w) w = row * 8;
	}
	/* 24-bit mode with a high byte in the address. The CPU decodes the low 24 bits only (68000/68020
	 * pins A0-A23; the 68030's 24-bit tables, TC initial shift 8, MC68030UM 9.5.1.4; the 68040's 24-bit
	 * tables repeat the low 16 MB). Two kinds of address occur:
	 *  - a 24-bit address with flag bits above it, as the ROM's QuickDraw uses it in 24-bit mode: the
	 *    low 24 bits lie above RAM ($800000 and up: a slot window $s00000-$sFFFFF or the I/O space
	 *    $F00000-$FFFFFF). SE/30: $FEE08040 (pseudo-slot $E); IIci and IIsi: $FBB08000 (pseudo-slot
	 *    $B); LC and LC II: $50F40000 (I/O space $F40000). Drawn through the low 24 bits.
	 *  - a 32-bit address (Quadra 700/900/950: $F9001000; IIfx: $F9000A00): the low 24 bits land in
	 *    RAM. $Fs000000-$Fs0FFFFF is drawn through the slot's 24-bit window $s00000-$sFFFFF (Guide to
	 *    the Macintosh Family Hardware, 24-bit address map, slots $9-$E); any other such address after
	 *    _SwapMMUMode to 32-bit (gate_message), as QuickDraw does on the 32-bit clean ROMs.
	 * 24-bit RAM ends at $800000 (8 MB, the 24-bit address map). */
	if ((fb >> 24) && mac_stripaddr(0xFFFFFFFF) != 0xFFFFFFFF) {
		u32 s = (fb >> 24) & 0xF;
		if ((fb & 0xFFFFFF) >= 0x800000) fb &= 0xFFFFFF;
		else if ((fb >> 28) == 0xF && s >= 9 && s <= 0xE && !(fb & 0x00F00000)) fb = (s << 20) | (fb & 0xFFFFF);
		else b32 = 1;
	}
	if (d != 1 && d != 2 && d != 4 && d != 8 && d != 16 && d != 32) fb = 0;
	if (row & 1) fb = 0;
	if (w * d > row * 8) w = row * 8 / d;
}

/* pixel: black = all ones in indexed modes (the ROM's default colour table), 0 in direct modes */
static void pix(u32 x, u32 y, int black)
{
	u32 a = fb + (u32)((u16)y * (u16)row);
	if (d >= 8) {
		u32 on = (d >= 16) ? !black : black;
		a += (u32)((u16)x * (u16)(d >> 3));
		if (d == 8) LM8(a) = on ? 0xFF : 0;
		else if (d == 16) LM16(a) = on ? 0x7FFF : 0;
		else LM32(a) = on ? 0x00FFFFFF : 0;
	} else {
		u32 bit = x * d, sh = 8 - d - (bit & 7);
		u8 m = (u8)(((1u << d) - 1) << sh);
		a += bit >> 3;
		LM8(a) = black ? (u8)(LM8(a) | m) : (u8)(LM8(a) & ~m);
	}
}

/* row y from x0 to x1 (exclusive): whole bytes at once where the depth allows, the ends by pixel */
static void hline(u32 x0, u32 x1, u32 y, int black)
{
	u32 a = fb + (u32)((u16)y * (u16)row), x = x0;
	u8 v = (d >= 16 ? !black : black) ? 0xFF : 0x00;
	if (d >= 16) { while (x < x1) pix(x++, y, black); return; }
	while (x < x1 && (x * d) & 7) pix(x++, y, black);
	while (x + (8 / d) <= x1) { LM8(a + ((x * d) >> 3)) = v; x += 8 / d; }
	while (x < x1) pix(x++, y, black);
}

static u32 slen(const char *s) { u32 n = 0; while (s[n]) n++; return n; }

void gate_message(const char *l1, const char *l2, const char *l3)
{
	const char *ln[3];
	u32 n = 0, i, k, x0, y0, bw, bh, x, y, c, mode = 0xFFFFFFFF, sr = 0;
	screen();
	if (!fb) return;
	if (b32) {
		if (!gate_trap(0xA05D)) return;                   /* no _SwapMMUMode: the frame buffer is out of reach */
		/* interrupts off while in 32-bit mode: the handlers of a ROM that is not 32-bit clean use
		 * addresses with flag bits in the high byte (Inside Macintosh VI, "Memory Management Utilities",
		 * 32-bit clean). Only the loader's own code runs until the mode is back. */
		sr = mac_spl7();
		mode = mac_swapmmu(1);
	}
	ln[0] = l1; ln[1] = l2; ln[2] = l3;
	for (i = 0; i < 3; i++) if (ln[i] && slen(ln[i]) > n) n = slen(ln[i]);
	bw = n * 8 + 24; bh = 3 * 14 + 16;
	if (bw > w) bw = w;
	if (bh > h) bh = h;
	x0 = (w - bw) / 2; y0 = (h - bh) / 2;
	for (y = 0; y < bh; y++) {
		if (y < 2 || y >= bh - 2) { hline(x0, x0 + bw, y0 + y, 1); continue; }
		hline(x0, x0 + 2, y0 + y, 1);
		hline(x0 + 2, x0 + bw - 2, y0 + y, 0);
		hline(x0 + bw - 2, x0 + bw, y0 + y, 1);
	}
	for (i = 0; i < 3; i++) {
		const char *s = ln[i];
		if (!s) continue;
		for (k = 0; s[k] && 12 + k * 8 + 8 <= bw; k++) {
			c = (u8)s[k];
			if (c < 0x20 || c > 0x7E) c = '?';
			for (y = 0; y < 8; y++) {
				u8 bits = font8[c - 0x20][y];
				for (x = 0; x < 8; x++)
					if (bits & (0x80 >> x)) pix(x0 + 12 + k * 8 + x, y0 + 10 + i * 14 + y, 1);
			}
		}
	}
	if (mode != 0xFFFFFFFF) { mac_swapmmu(mode); mac_setsr(sr); }
}

/* the message stays 5 s at 60 Hz (Ticks $16A; bounded when Ticks stands) or until a key or the mouse
 * button goes down that was up when the wait started: KeyMap $174 (16 bytes, a set bit is a key down)
 * and MBState $172 (bit 7 clear: button down), both kept by the ROM's keyboard and mouse drivers
 * (SysEqu.a; Inside Macintosh I, "Toolbox Event Manager") */
static void wait(void)
{
	u8 km[16], mb = LM8(0x172) & 0x80;
	u32 t0 = LM32(0x16A), k = 0, i;
	for (i = 0; i < 16; i++) km[i] = LM8(0x174 + i);
	while (LM32(0x16A) - t0 < 300 && ++k < 40000000) {
		if (mb && !(LM8(0x172) & 0x80)) return;
		for (i = 0; i < 16; i++) if (LM8(0x174 + i) & ~km[i]) return;
	}
}

extern void s2_exit(void) __attribute__((noreturn));

/* a failed precondition of the loader (stage2.c halt): the message for 5 s, then back to the ROM */
void gate_stop(const char *l1)
{
	gate_message(l1, G_NEXT, 0);
	wait();
	s2_exit();
}

static void status(u8 code)
{
	LM32(0xA78) = 0x53320000 | code;                         /* 'S2', 0, code */
	LM32(0xA7C) = gi.gest ? gi.mach : 0xFFFFFFFF;
	LM32(0xA80) = (gi.cpu << 24) | (gi.romver & 0xFFFF);
}

struct hdr { u32 bra, magic, alloc, cart_off, cart_len, ks_off, ks_len, file_len, cfg_lba, s2_len, alloc2; };

/* returns 0: supported, the loader goes on; 1: back to the ROM */
int gate(u32 base, u32 scsi_id, u32 partial, u32 s1err)
{
	struct hdr *hd = (struct hdr *)base;
	char model[64], l1[64];
	u32 i, n, spare, room;
	int ok = 0, prof = 0;

	gi.rombase = LM32(0x2AE);
	gi.romsum = LM32(gi.rombase);
	gi.romver = LM16(gi.rombase + 8);
	gi.cpu = LM8(0x12F);
	gi.gest = gate_trap(0xA1AD);
	gi.mach = gate_gestalt(0x6D616368);                       /* 'mach' */
	gi.mmu = gate_gestalt(0x6D6D7520);                        /* 'mmu ' */
	gi.romsize = gate_romsize();
	status(1);
	/* the ROM checksum: the sum of the 16-bit words after the first long (machines.md section 2) */
	if (gi.romsize) {
		u32 s = 0, a, e = gi.rombase + gi.romsize;
		for (a = gi.rombase + 4; a < e; a += 2) s += LM16(a);
		gi.sumok = s == gi.romsum;
	}
	for (i = 0; i < sizeof family; i++)
		if (gi.gest && gi.mach == family[i]) ok = 1;
	ok = ok && gi.cpu == 4 && gi.mmu == 4 && gi.sumok;
	gi.ok = (u32)ok;

	/* buffer of the Mac profile: after the payload, or after stage 2's own part when only that was read */
	spare = partial ? ((hd->cart_off + 15) & ~15u) : ((hd->file_len + 15) & ~15u);
	room = partial ? (hd->alloc2 > spare ? hd->alloc2 - spare : 0) : (hd->alloc > spare ? hd->alloc - spare : 0);

	gate_model(model);
	if (ok && !partial) {
		/* 24-bit mode (EMILE first/32bitmode.i): _StripAddress keeps the high byte only in 32-bit mode */
		if (mac_stripaddr(0xFFFFFFFF) != 0xFFFFFFFF) {
			u8 b = 0;
			status(3);
			mac_readxpram(0x0001008A, &b);
			b |= 5;
			mac_writexpram(0x0001008A, &b);
			mac_restart();
		}
		status(2);
		return 0;
	}
	n = 0; l1[0] = 0;
	if (ok) {
		sput(l1, &n, G_NOTREAD); dput(l1, &n, s1err); sput(l1, &n, G_CLOSE);
		status(5);
	} else {
		sput(l1, &n, model); sput(l1, &n, G_NOTSUP);
		status(4);
	}
	/* the Mac profile first, while the Mac is as the ROM left it: the message may switch the MMU mode
	 * (screen), and nothing of the loader but the wait runs after it */
	if (key_p() || (!partial && (rpt_flags(scsi_id, hd->cfg_lba) & 1))) {
		u32 b = 0;
		prof = 1;
		mac_profile(!key_p(), scsi_id, &b, (u8 *)base + spare, room);
	}
	gate_message(l1, G_NEXT, (gi.romsize && !gi.sumok) ? G_ROMDIFF : 0);
	wait();
	status(prof ? 7 : 6);
	return 1;
}
