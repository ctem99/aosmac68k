/* Capability table: what the machine has, for the Early Startup Control's ghosting and Automatic
 * settings (cart/bootmenu/bootmenu.c). Stage 2 fills it under the Mac ROM at every Mac startup
 * (s2prof.c caps_fill: Gestalt, Slot Manager, the drive queue, the sound chip's version register) and
 * the takeover copies it to the handoff page at CAPS_ADDR, which ColdReboot keeps; the cartridge adds
 * the SCSI bus as macscsi.device finds it (cart/scsi.c), since stage 2 does not select every ID at
 * each start. Absent (no magic) on the qemu -kernel bench. Plain C types: stage 2, the cartridge and
 * the menu module include it. Longs:
 *   [0] 'CAPS', [1] version 1;
 *   [2] machine (Gestalt 'mach'; 35 = Quadra 800), [3] CPU (Gestalt 'proc': 1 68000 .. 5 68040),
 *   [4] FPU (Gestalt 'fpu ': 0 none, 1 68881, 2 68882, 3 68040 built-in), [5] MMU (Gestalt 'mmu ':
 *   0 none .. 4 68040 built-in), [6] RAM in bytes (Gestalt 'ram '), [7] video RAM in bytes (MinorLength
 *   of the enabled video sResource; 0 unknown);
 *   [8] sound chip: bit 31 present (Gestalt 'hdwr' gestaltHasASC), bits 0-7 its version register
 *   ($50F14800: $00 ASC, $B0 EASC, ...), [9] Gestalt 'snd ', [10] sound output bits (16 with
 *   gestalt16BitSoundIO, else 8; 0 no sound chip);
 *   [11] video chip: bits 0-15 DrHW of the enabled video sResource (ROMEqu.a: $1C DAFB), bits 16-23
 *   its slot, 0 none; [12] video depths: bit n set when a mode of 2^n bits per pixel exists (bit 3
 *   8-bit, bit 4 16-bit, bit 5 32-bit); [13] the largest mode, width << 16 | height;
 *   [14] network: bits 0-15 DrHW of the first network sResource (ROMEqu.a: $0110 SONIC), bits 16-23
 *   the number of network sResources;
 *   [15] serial ports (2 with gestaltHasSCC), [16] floppy drives (.Sony entries in the drive queue,
 *   dQRefNum -5), [17] Gestalt 'hdwr';
 *   [18] SCSI devices (cartridge): bit 31 filled, bits 0-7 the IDs with a device; [19] their
 *   peripheral types, 4 bits per ID (ID n at bit 4n; $F none); [20] bits 0-7 the IDs answering as a
 *   DaynaPORT network device (INQUIRY type 3, vendor "Dayna");
 *   [21] the monitor: the enabled video sResource's id, which the ROM chose from the sense lines;
 *   [22..31] measurements (stage 2, CAPS_M_*): [22] CPU index, [23] RAM read KB/s, [24] video RAM KB/s,
 *   [25] external clock on the TRxC pin of the modem port, [26] of the printer port, in kHz (sccclk.h;
 *   0 none: a MIDI interface's clock, autocfg.h midi_clk_class); [32..63] reserved, zero. */
#ifndef CAPS_H
#define CAPS_H
#define CAPS_ADDR    0x00F7F800
#define CAPS_LONGS   64
#define CAPS_MAGIC   0x43415053              /* 'CAPS' */
#define CAPS_VERSION 1
enum { CAPS_ID, CAPS_VER, CAPS_MACH, CAPS_CPU, CAPS_FPU, CAPS_MMU, CAPS_RAM, CAPS_VRAM, CAPS_SND,
       CAPS_SNDATTR, CAPS_SNDBITS, CAPS_VIDEO, CAPS_DEPTHS, CAPS_MAXMODE, CAPS_NET, CAPS_SERIAL,
       CAPS_FLOPPY, CAPS_HDWR, CAPS_SCSI, CAPS_SCSITYPES, CAPS_SCSINET, CAPS_MONITOR, CAPS_M0 };
#define CAPS_EXTCLK  25                      /* [25] modem port, [26] printer port */
#define CAPS_SND_PRESENT  0x80000000u
#define CAPS_SCSI_FILLED  0x80000000u
#endif
