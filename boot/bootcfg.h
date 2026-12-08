/* aosmac68k boot settings (stage 2, bootcfg.c): the settings block on the boot disk and the HWINFO
 * words that hand the settings to the cartridge. They are edited in Kickstart's Early Startup
 * Control (the cartridge's fork, cart/bootmenu/: hold the mouse button while Kickstart starts),
 * which keeps them in HWINFO across its ColdReboot and writes this block on "Save".
 *
 * Boot settings (struct cfg): the built-in defaults (this build's chip set, all RAM, P96 on,
 * joystick layer off / CD32 layout / keypad keys, serial defaults), or the settings block when it
 * holds valid settings. Stage 2 hands them over in HWINFO format 3:
 *   [14] Display Updates: the cartridge's render divisor (cart/vecs.c render_div), 1 the Amiga display
 *        drawn onto the Mac screen every frame, 2 every second frame (the program's frames, interrupts
 *        and beam position stay at 50 Hz);
 *   [17] bits 0-1 chip set (0 = the cartridge build's default, 1 OCS, 2 ECS, 3 AGA),
 *        bit 8 P96 Mac.card off, bit 9 joystick layer on at startup,
 *        bits 12-13 joystick layout (0 1 Button, 1 2 Buttons, 2 CD32),
 *        bits 16-17 source (0 built-in defaults, 1 saved on the boot disk, 2 Early Startup Control),
 *        bits 20-22 floppy drives DF0:-DF3: (0 = 2 drives, else 1-4; cart/floppy/drive.c),
 *        CPU Options (cart/m68k.c): bits 24-26 CPU (0 the CPU equipped, 1-6 68000, 68010, 68EC020,
 *        68020, 68030, 68040), bit 27 68000 Compatibility off (CPU Caches: HWX[6], autocfg.h);
 *        bits 29-31 chip RAM size (0 = 2 MB, 1 512 KB, 2 1 MB, 3 2 MB, 4 4 MB, 5 8 MB; memmap.h);
 *   [18] fast RAM limit in bytes ($FFFFFFFF = all, 0 = chip RAM only; the cartridge counts exec's
 *        $C00000 memory first: cart/vecs.c patch_extmem, add_fast_ram);
 *   [19..21] joystick keys, raw ADB key codes, one byte each, MSB first: up down left right /
 *        red blue green yellow / play forward reverse $FF ($FF = no key);
 *   [22] bit 1: the Mac mouse button was down at takeover (stage 2 reads MBState last thing; an ADB
 *        mouse reports changes only, so the cartridge would not learn of a button held since then);
 *   [23] LBA of the settings block (0 = none), for the Early Startup Control's "Save";
 *   [41] Display Mode setting, packed DM(width, height, depth) (0 = the mode the Mac starts in);
 *   [42] the Mac video mode stage 2 hands over, packed the same way;
 *   [43] physical end of the video RAM (the video sResource's MinorLength after the device base;
 *        0 = unknown), for Mac.card's board memory size;
 *   [44..47], [56..62] the Mac video driver's modes with 8, 16 or 32 bits per pixel that fit in the
 *        video RAM, packed DM(); 0 ends the list (at most DM_MAX);
 *   [48] serial (read by serial.device; [48..55] are reserved for serial): bits 0-1 debug console
 *        (0 = default: on, printer port B on the real-Mac path; 1 = off, the printer port is free for
 *        serial.device unit 1), bits 8-15 default baud index (0 9600, 1 110, 2 300, 3 600, 4 1200,
 *        5 2400, 6 4800, 7 14400, 8 19200, 9 28800, 10 38400, 11 57600; others 9600), bits 16-17 MIDI
 *        Clock of the modem port and bits 18-19 of the printer port (0 None, 1 0.5 MHz, 2 1 MHz,
 *        3 2 MHz: the clock a MIDI interface drives on the TRxC pin; serial.device takes 31250 baud
 *        from it, sccclk.h), bit 20 Paula's serial port (0 modem port, SCC A; 1 printer port, SCC B:
 *        the SCC channel behind SERDAT, SERDATR and SERPER), other bits 0 (cart/devices/serial.c);
 *   [63] used by the cartridge (cart_state, ColdReboot).
 * Settings block: one 512-byte block of the AOS31_Payload partition that mkimage.py reserves (its
 * last block; LBA in the stage 2 header at +32). Longs: [0] 'AOSC', [1] version 1, [2] chip set
 * (1..3), [3] memory (0 all, 1 8 MB fast, 2 chip only, else the fast RAM limit in bytes, a multiple of
 * 4096), [4] flags (bit 0 P96 off, bit 1 joystick layer
 * on), [5] joystick layout, [6..8] joystick keys as HWINFO[19..21], [9] serial as HWINFO[48],
 * [10] ~(sum of [0..9]); version 2 adds [11] Display Mode (as HWINFO[41]), [12] the Display Mode stage 2
 * last restarted the Mac for (0 = none; a second restart for the same mode is not tried) and
 * [13] ~(sum of [0..12]); version 3 adds [14] machine settings (bits 4-6 floppy drives, as HWINFO[17]
 * bits 20-22; bits 0-3 CPU Options as HWINFO[17] bits 24-27, bits 8-10 CPU Caches as HWX[6]; bits 13-15
 * chip RAM size, as HWINFO[17] bits 29-31; bit 16 Display Updates, 1 every second frame, from version 6;
 * other bits 0) and [15] ~(sum of [0..14]); version 4 adds [48]
 * the automatic mask and [49] the Paula level (autocfg.h) with [50] ~([48] + [49]); version 5 has the
 * layout of version 4 and [9] bits 16-20 (MIDI Clock, Paula's serial port; in versions 1-4 they are 0
 * and the two settings are Automatic); version 6 has the layout of version 5 and [14] bit 16 (Display
 * Updates; in versions 1-5 it is 0 and the setting is Automatic); a text tag at byte 64; from byte 256 the
 * Early Startup Control's file picker search choices ('PICK', cart/bootmenu/bootmenu.c PickRecord;
 * their own sum; also kept in the handoff page at $F7F700); from version 4 also [51] the profile it
 * was set from (Set As Default: 0 Automatic, 1-8 a profile; $FF none) and [52] ~[51]; [53] the
 * RAM layout's word as HWX[7] (bits 0-2 Picasso96 memory, bit 8 24-bit addressing; memmap.h) and [54]
 * ~[53].
 * Profiles: 8 blocks before the module table, profile n (1-8) at the settings block's LBA - 2 - n,
 * each a settings block of version 4, 5 or 6 with the profile's name at byte 128 (NUL-terminated, at most 31
 * characters); a block without 'AOSC' is an empty slot. Anything else in that block (an image built before
 * the block existed: zeros) means "not saved".
 * One version sequence, every older version still read: 1 (base), 2 (Display Mode), 3 (machine word
 * [14]), 4 (automatic mask, Paula level, profile number; the RAM layout's word [53]/[54], valid only
 * when [54] = ~[53]), 5 (MIDI Clock and Paula's serial port in [9]), 6 (Display Updates in [14] bit 16;
 * written by the Early Startup Control, CFG_VERSION). The automatic mask's bits keep their meaning in every version (autocfg.h);
 * settings a version does not hold are Automatic when it is read (cfg_load). */
#ifndef BOOTCFG_H
#define BOOTCFG_H
enum { CS_DEFAULT, CS_OCS, CS_ECS, CS_AGA };
enum { MEM_MAX, MEM_8MB, MEM_CHIP };
#define CFG_NOP96  1
#define CFG_JOYON  2
#define CFG_MAGIC  0x414F5343          /* 'AOSC' */
#define CFG_VERSION 6
#define CFG_UPD2   0x10000             /* block [14]: Display Updates every second frame (HWINFO[14] = 2) */
#define CFG_SER    0x1FFF03            /* the serial bits kept (HWINFO[48], block [9]) */
#define SRC_DEFAULT 0
#define SRC_SAVED   1
#define SRC_MENU    2           /* Early Startup Control (set by the cartridge fork) */
#define DM(w, h, d) (((u32)(w) << 20) | ((u32)(h) << 8) | (u32)(d))   /* display mode word: w, h < 4096 */
#define DM_W(m) ((m) >> 20)
#define DM_H(m) (((m) >> 8) & 0xFFF)
#define DM_D(m) ((m) & 0xFF)
#define DM_MAX 11
#define HW_DM_SLOT(i) ((i) < 4 ? 44 + (i) : 56 + (i) - 4)   /* HWINFO index of mode list entry i */

struct cfg {
	u32 chipset, mem, flags, layout;
	u8 keys[12];                      /* 11 used, raw ADB codes */
	u32 ser;                          /* HWINFO[48] */
	u32 disp, disp_try;               /* HWINFO[41]; block [12] */
	u32 mach;                         /* block [14]: bits 4-6 floppy drives, 0-3 and 8-10 CPU Options, 13-15 chip RAM size, 16 Display Updates */
	u32 autom, paula;                 /* block [48], [49] (autocfg.h) */
	u32 memx;                         /* block [53]: HWX[7], the RAM layout's word (memmap.h) */
};


void cfg_defaults(struct cfg *c, u32 def_chipset);
int  cfg_load(u32 scsi_id, u32 lba, struct cfg *c);      /* 1 = a valid saved block, 0 = none, < 0 = read error */
int  cfg_button(void);                                    /* Mac mouse button down (MBState) */
int  cfg_numkey(void);                                    /* number key 1-8 held (KeyMap), else 0 */
void cfg_hwinfo(const struct cfg *c, int src, u32 *hw);   /* fill HWINFO[14], [17..21], [41] and [48] */
int  cfg_mark(u32 scsi_id, u32 lba, u32 disp_try);         /* rewrite block [12]: 0 = written */
#endif
