/* audtest: audio.device test tone (cart/devices/audio.c). Allocates channels 0 and 1 (left and right),
 * plays a 32-sample sine at period 111 (3546895 / (32 * 111) = 998.6 Hz, PAL clock as audio.c) for
 * 999 cycles (1.00 s) on both, then reports to the cartridge's serial console (RTGINFO[8] puts_,
 * RTGINFO[9] hex, cart/vecs.c). The host side (tests/run.py) records qemu's sound output with
 * -audiodev wav and checks pitch and duration. Run it from S:User-Startup ("audtest").
 * IOAudio layout (devices/audio.h): io_Device 20, io_Unit 24, io_Command 28, io_Flags 30, io_Error 31,
 * ioa_AllocKey 32, ioa_Data 34, ioa_Length 38, ioa_Period 42, ioa_Volume 44, ioa_Cycles 46; 68 bytes.
 * Built by "make audtest" (bench/), position independent, one hunk, no relocations. */
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef signed char s8;

#define RTGINFO ((volatile u32 *)0x00F7F100)
static void say(const char *s) { if (RTGINFO[8]) ((void (*)(const char *))RTGINFO[8])(s); }
static void hx(u32 v, int n) { if (RTGINFO[9]) ((void (*)(u32, int))RTGINFO[9])(v, n); }

static u32 ex(int lvo, u32 d0, u32 d1, u32 a0, u32 a1)
{
	register u32 r0 __asm__("d0") = d0;
	register u32 r1 __asm__("d1") = d1;
	register u32 ra0 __asm__("a0") = a0;
	register u32 ra1 __asm__("a1") = a1;
	register void *a6 __asm__("a6") = *(void **)4;
	__asm__ volatile("jsr (%%a6,%c5:w)" : "+d"(r0), "+d"(r1), "+a"(ra0), "+a"(ra1) : "a"(a6), "i"(lvo) : "memory", "cc");
	return r0;
}
static void begin_io(void *dev, u8 *io)                                   /* device LVO -30 */
{
	register u8 *ra1 __asm__("a1") = io;
	register void *a6 __asm__("a6") = dev;
	__asm__ volatile("jsr -30(%%a6)" : "+a"(ra1) : "a"(a6) : "d0", "d1", "a0", "memory", "cc");
}

#define W16(p, o, v) (*(u16 *)((p) + (o)) = (u16)(v))
#define W32(p, o, v) (*(u32 *)((p) + (o)) = (u32)(v))
#define R32(p, o) (*(u32 *)((p) + (o)))

static const s8 sine[32] = { 0, 20, 38, 56, 71, 83, 92, 98, 100, 98, 92, 83, 71, 56, 38, 20,
                             0, -20, -38, -56, -71, -83, -92, -98, -100, -98, -92, -83, -71, -56, -38, -20 };

int _start(void)
{
	u8 io0[68], io1[68], map[2] = { 3, 0 };
	static const char name[] = "audio.device";
	u32 port, e, i;
	for (i = 0; i < 68; i++) io0[i] = 0;
	port = ex(-666, 0, 0, 0, 0);                                      /* CreateMsgPort */
	if (!port) return 20;
	W32(io0, 14, port); W16(io0, 18, 68);
	W32(io0, 34, (u32)map); W32(io0, 38, 1);
	e = ex(-444, 0, 0, (u32)name, (u32)io0);                          /* OpenDevice, allocates 0+1 */
	say("[audtest] audio.device open "); hx(e, 2); say(" unit "); hx(R32(io0, 24), 2); say("\n");
	if (e) { ex(-672, 0, 0, 0, port); return 20; }
	for (i = 0; i < 68; i++) io1[i] = io0[i];
	W32(io0, 24, 1); W32(io1, 24, 2);
	for (i = 0; i < 2; i++) {
		u8 *io = i ? io1 : io0;
		W16(io, 28, 3); io[30] = 0x10;                            /* CMD_WRITE, ADIOF_PERVOL */
		W32(io, 34, (u32)sine); W32(io, 38, 32);
		W16(io, 42, 111); W16(io, 44, 64); W16(io, 46, 999);
	}
	say("[audtest] tone 998.6 Hz, 1.00 s\n");
	begin_io((void *)R32(io0, 20), io0);
	begin_io((void *)R32(io1, 20), io1);
	ex(-474, 0, 0, 0, (u32)io0); ex(-474, 0, 0, 0, (u32)io1);         /* WaitIO */
	say("[audtest] done, errors "); hx(io0[31], 2); hx(io1[31], 2); say("\n");
	W32(io0, 24, 3);
	ex(-450, 0, 0, 0, (u32)io0);                                      /* CloseDevice */
	ex(-672, 0, 0, 0, port);                                          /* DeleteMsgPort */
	return 0;
}
