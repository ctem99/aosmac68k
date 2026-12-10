# Early Startup Control

The menu module, the capability table, ghosting and Automatic, Paula levels, profiles. Memory Options and
24-bit addressing: memory.md. Picasso96 Memory: p96.md. CPU Options: cartridge.md. Floppy Options:
floppy.md. Serial Options: serial-midi.md. Index: ../README.md.

## Early Startup Control and boot settings

Hold the mouse button while Kickstart starts (from the loader's countdown on; stage 2 hands the
button state over in HWINFO[22]): the fork of Kickstart 3.1's Early Startup Control (cart/bootmenu/,
built from the v40 bootmenu.c with GCC, replacing the ROM's "bootmenu" module) opens. Its own pages are unchanged; added: Hardware Options (Chip Set OCS/ECS/AGA, Memory: the
setting in effect and Memory Options..., Floppy Options..., Picasso96 Enabled/Disabled, Paula (see "Paula levels"), Display Updates (Every Frame or Every Second Frame: how
often the Amiga display is drawn onto the Mac screen, HWINFO[14], the cartridge's render divisor; the program's
frames, interrupts and beam position stay at 50 Hz), Display Mode: Mac Default or one of the Mac
video driver's resolution x depth modes with 8, 16 or 32 bits that fit in the video RAM), Memory Options
(reached from Hardware Options; Use and Save return there), Joystick Options (keyboard joystick on port 2:
layer, Layout 1 Button/2 Buttons/CD32, keys, presets; Command-Control-J toggles it in AmigaOS;
lowlevel.library ReadJoyPort is redirected for port 1) and Serial Options (debug console, default
baud, MIDI Clock, Paula Serial: see serial-midi.md "MIDI and the serial ports"). Use keeps them in the handoff page HWINFO; Boot ends with ColdReboot as before, which applies
them. Full Check... (left column) opens the Full Check page, whose Restart restarts the Mac into the
Full Check (diagnostics.md "Full check"). Save also writes them to the reserved last block of the AOS31_Payload partition (bootcfg.h),
which stage 2 reads at every Mac startup. Display Mode takes effect there: stage 2 sets the depth
through the video driver (cscSetMode); another resolution of the display's mode family (e.g. VGA /
SuperVGA) is set as the driver's default (cscSetDefaultMode) and the Mac restarts once into it. A mode
the driver does not offer, or a restart that did not select it, leaves the Mac's mode as it is.
Mac.card offers the mode the Mac runs in to Picasso96: 8 bits CLUT, 16 bits R5G5B5 or 32 bits
A8R8G8B8. With the debug console disabled, stage 2 and the
cartridge print nothing. The mouse button held through a ColdReboot (Boot included) opens the
menu again, as at any reset of an Amiga.

The menu is a module on the boot disk, not part of the cartridge:

- The cartridge keeps a resident stub, RomTag "bootmenu" (cart/bootmenu/bm_stub.c, bm_tag.S; priority
  -50, RTF_COLDSTART, as the ROM's). At cold start it reads the mouse button (CIA-A PRA bit 6) and looks
  for the RomTag the menu leaves for the start after its ColdReboot. With neither it returns, and no
  menu code is loaded.
- Otherwise it reads the module through macscsi.device (no DOS) and relocates it into allocated memory.
  The module is `$(O)/bootmenu.mod`: bootmenu.c linked at 0 (bm_mod.ld), an AmigaDOS load file of one
  HUNK_CODE with HUNK_RELOC32 (p96/elf2hunk.py), about 37 KB with its zeroed data.
- The stub then calls the module's entry (bm_main, the first byte) with a call table and frees the
  module when it returns. The menu's own path ends with ColdReboot.
- `mkimage.py --menu` puts the module into the payload partition after the part stage 1 loads. The
  module table block, 2 blocks before the settings block, records its first block, block count, length
  and checksum (cart/bootmenu/bm_calls.h). A disk without the module boots on, with the log line
  `[bootmenu] Not loaded: menu module (no module table on the boot disk)`.
- Call table (struct bm_calls, bm_calls.h): everything the menu uses from the cartridge goes through it,
  so the module and the cartridge are built separately. It holds the handoff page (HWINFO), the
  RomTag name the menu leaves for the next start, block I/O on the boot disk (settings block), the
  console, the chip set, the joystick layer, the memory figures, Hardware Diagnostic, the floppy
  drives and the file picker's reader (cart/floppy/fdf.h). The table carries a version and its size.
  An entry is only added at the end, and BMC_VERSION counts up with it.
  A module refuses a table older than its own version.

Capability table (caps.h): what the machine has, for ghosting and the Automatic settings. Stage 2
fills it under the Mac ROM at every Mac startup (s2prof.c caps_fill, the Gestalt and Slot Manager code
of the Mac profile): machine, CPU, FPU, MMU, RAM, video RAM, sound chip (version register) and its
output bits, video chip (DrHW of the enabled video sResource), depths and largest mode, network
sResources, serial ports, floppy drives (.Sony drive queue entries), the monitor (the video sResource
the ROM chose from the sense lines). The takeover copies it to the handoff page at $F7F800, which
ColdReboot keeps. The cartridge adds the SCSI bus as macscsi.device finds it (IDs, peripheral types,
DaynaPORT devices). The menu reads it through the call table (version 2) and logs it on the console
when it opens.

### Ghosting and Automatic (helpers for every page)

What this machine or configuration cannot do is ghosted (cart/bootmenu/bootmenu.c, section
"aosmac68k: ghosting"). Helpers, for every page including later ones:

| Helper | Use |
|---|---|
| `GhostGadget(gd, gadget, ghost, label)` | a whole gadget: GA_Disabled, gadtools' own rendering; after CompletePage, or at creation with GA_Disabled |
| `GhostEntries(gd, gadget, kind, &ng, labels, spacing, mask, active)` | single entries of an MX_KIND or CYCLE_KIND gadget: bit n of mask = entry n; ng is the NewGadget the gadget was made from, spacing its GTMX_Spacing, active the entry it shows. Call right after creating the gadget, before CompletePage |
| `GhostEvent(gd, gadget, &code)` | called by EventLoop for every GADGETDOWN/GADGETUP: a ghosted MX entry is refused (the gadget returns to its entry, TRUE), a cycle gadget moves on to the next entry it can take in the direction it was turned (FALSE, code corrected) |
| `capVideo()`, `capSerial()` | capability checks on the capability table (no table: TRUE) |

- Single entries are drawn over with Intuition's ghost pattern ($8888/$2222, pen 1, JAM1). The pattern is
  drawn after every refresh of the page (CompletePage) and after every event on the gadget. PreparePage
  forgets the registrations of the page before (at most 8 per page).
- An entry that cannot be chosen is never shown as the active one: the page shows the entry that
  takes effect instead (Picasso96 without a video chip: Disabled).
- In use: Serial Options... without a serial port (whole gadget), Picasso96 Enabled without a video chip
  (single entry), Display Mode without the video driver's mode list (whole gadget).
- Every ghosting is logged on the console (`[bootmenu] ghosted: <label> (id <gadget id>)`), and every
  refused choice (`[bootmenu] refused: ghosted entry`).
- Test builds with faked capabilities: `make O=out/capsfake S2FLAGS=-DCAPS_FAKE=c[CAPS_SERIAL]=0,c[CAPS_VIDEO]=0`
  (stage 2 changes the table after caps_fill; test "ghost").

Every setting has an "Automatic" entry first, which shows what it resolves to on this machine, for
example "Automatic (AGA)". It is the default on a fresh disk. A manual choice overrides one setting;
Optimal Settings on the main page sets every setting back to Automatic (takes effect with Boot, like
Use). The resolution is one header for stage 2 and the menu (autocfg.h):

| Setting | Automatic resolves to |
|---|---|
| Chip Set | the cartridge build's chip set (AGA; OCS for `make ocs`) |
| Memory | Maximum |
| Picasso96 | Enabled with a video chip and at least 1 MB of video RAM, else Disabled |
| Display Mode | Mac Default: the mode the ROM chose from the monitor sense lines |
| Floppy drives | 2 Drives |
| Joystick Layer, Layout | Disabled, CD32 |
| Debug Console, Baud Rate | Enabled (Disabled with a MIDI interface on the printer port), 9600 |
| MIDI Clock | per port the clock stage 2 measured on the TRxC pin (0.5, 1 or 2 MHz), else None |
| Paula Serial | the printer port when only it has a MIDI interface, else the modem port |
| Paula | the highest level within the CPU budget (Paula below) |
| Display Updates | Every Frame |

- State: the automatic mask in HWX[2] (handoff page $F7F900, autocfg.h: one bit per setting, AUTO_*;
  bits 16-23 for CPU Options). HWINFO and HWX hold the resolved values, so the cartridge needs no
  knowledge of Automatic. Stage 2 resolves at every Mac startup, the menu on Use and Optimal Settings.
- Settings that do not fit this machine fall back to Automatic (auto_fit, stage 2): Picasso96 Enabled
  without a video chip, a fast RAM limit above the RAM, a Display Mode the video driver does not
  offer, a Paula level the machine cannot take. Stage 2 logs the mask
  (`[s2] automatic settings <mask>, Paula level <n>`).
- Measurements (stage 2, capability table [22..24], over 6 Ticks each): CPU index (iterations of a
  3-cycle subq/bne loop, 100 = a 25 MHz 68040), RAM read KB/s (64 KB summed), video RAM KB/s (64 KB
  read and written back); [25..26] the clock on the TRxC pin of the modem and the printer port in kHz
  (sccclk.h, before the first console text; a port with a MIDI interface gets no console text from
  stage 2).
- Settings block version 6 (bootcfg.h): [48] automatic mask, [49] Paula level, [50] their check sum
  (version 4), [9] bits 16-20, MIDI Clock and Paula Serial (version 5), and [14] bit 16, Display Updates
  Every Second Frame (version 6). Versions 1-5 stay valid;
  their settings are manual choices, and the settings added since are Automatic.

| Helper (bootmenu.c, "aosmac68k: Automatic") | Use |
|---|---|
| `AutoLabels(out, labels, resolved, buf)` | label array for an MX or cycle gadget: "Automatic (resolved)" first (text in buf, AUTO_TEXT bytes), then labels |
| `AutoText(buf, resolved)` | the "Automatic (resolved)" text alone (a list built in place, as Memory Options does) |
| `AutoActive(bit, value)` | the entry to show: 0 while the setting is automatic, else value + 1 |
| `AutoTake(bit, active)` | on Use: -1 = Automatic chosen (bit set), else the manual value index (bit cleared) |
| `AutoResolve()` | the resolved values of every automatic setting into HWINFO and HWX; at the end of each Use |
| autocfg.h `auto_apply`, `auto_fit`, `paula_ghost`, `auto_paula` | the resolution itself, shared with stage 2 |

Main page: Kickstart's entries and Hardware Diagnostic... on the left, the port's settings pages and
Profiles... on the right, Optimal Settings below them; row 124 is free in both columns.

### Paula levels

Early Startup Control ▸ Hardware Options ▸ Paula (cart/paula.c, cart/devices/audio.c; HWX[3]; settings
block v4 [49]): Disabled, Minimum, Standard, Maximum, with Automatic first.

| Level | Output |
|---|---|
| Disabled | the channels run (DMA, interrupts, audio.device) and add nothing to the output |
| Minimum | 22254.5 Hz, the Paula sample current at each output sample, summed and cut to 8 bits |
| Standard | DMA channels interpolated linearly between a sample and the next (manual-mode words unchanged), the 8-bit sample times 6-bit volume kept at full precision in the mix, then a triangular dither of one LSB to the sound chip's 8 bits |
| Maximum | Standard, then the Amiga's output filters on Paula's mix: the A500's fixed low-pass (one pole, 4.9 kHz) and the LED filter (two-pole Butterworth, 3.3 kHz) while CIA-A PRA /LED is 0 |

- 16-bit output: every sound chip audio.c drives (ASC, EASC; the capability table's sound output
  bits are 8 on all of them) has 8-bit FIFOs, so Standard and Maximum always dither to 8 bits. A
  16-bit path needs a driver for a 16-bit sound chip (AV Macs: roadmap 3.3, AHI).
- Ghosting (autocfg.h paula_ghost): without a sound chip every level but Disabled; otherwise a level
  whose cost exceeds half the CPU (CPU index from stage 2). Automatic takes the highest level that
  costs at most 20 % (auto_paula).
- Cost: audio.c counts the VIA clocks spent in paula_render (and paula_filter) while a channel plays and
  logs it after each stretch of at least 2 s (`[paula] level <name>: <n> per mille of the CPU over
  <samples> samples`), on qemu and on the Mac; the stretch ends when no channel plays, so a chunk measured
  at 0 clocks (rendered within one VIA tick of 1.277 us) still adds its samples. On qemu (test "paula",
  bench/paulatest; without -icount, so they follow the host): Disabled 4-5, Minimum 5-7, Standard 4-7,
  Maximum 7-10 per mille of qemu's CPU on x86_64 hosts; Disabled 0-1, Minimum 1, Standard 1, Maximum 2-6
  on an arm64 host (2026-12-10); qemu's CPU index (about 4000) makes them unusable as 25 MHz figures. The
  cost table (autocfg.h paula_cost: 50, 60, 85 per mille of a 25 MHz 68040) takes paula.c's estimate for
  Minimum and the measured ratios for the others; on a Quadra 800 every level is within the Automatic
  budget, so Automatic resolves to Maximum. A measurement on the Mac is part of the real-hardware
  campaign.
- Test "paula": one boot per level; qemu's WAV output of paulatest's segment A (554.2 Hz) is silent
  on the left at Disabled, at 554.3 Hz otherwise, and the high-frequency ratio (first-difference energy
  against a pure sine's) falls Minimum 1.20, Standard 1.03, Maximum 1.01.

### Profiles

Early Startup Control ▸ Profiles...: up to 8 named full configurations per disk (every setting of
every page, the automatic mask and the Paula level included), stored next to the settings block.

- Disk: profile n (1-8) is the block at the settings block's LBA - 2 - n (mkimage.py reserves 8 blocks
  before the module table). Each is a settings block of version 4, 5 or 6 with its name at byte 128 (the settings a
  version does not hold are Automatic, as stage 2 reads the settings block); a block
  without 'AOSC' is an empty slot.
- The list shows "Automatic" (built in: every setting automatic; it cannot be renamed or deleted, so
  Rename and Delete are ghosted while it is selected), then the profiles by number. "(Default)" marks
  the profile the settings block was set from, "(In Use)" the one in effect.
- Use: the selected profile's settings in effect, as Use on a settings page (Boot applies them).
  Save As: the settings in effect under the name typed into Name, in the first empty slot. Rename,
  Delete. Set As Default: the profile written into the settings block ([51] its number), which stage 2
  reads at the next Mac startup.
- A profile saved on another machine falls back to Automatic for what does not fit this one
  (autocfg.h auto_fit, as stage 2 does for the settings block).
- Number keys: a key 1-8 held at startup chooses that profile without opening the menu. Stage 2 reads
  the Mac's KeyMap at the takeover and hands the number over in HWX[5]. On a later cold start
  (ColdReboot), the stub reads keyboard.device's matrix. The stub loads the module, which puts the
  profile in effect and restarts with ColdReboot. An empty slot starts as usual, with a log line. The
  mouse button held as well opens the menu instead. A key still held after that ColdReboot is not
  taken again (HWX[4]: the profile in use).
