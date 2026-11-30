# boot/: real-Mac boot image (BlueSCSI)

Builds out/HD00_512.hda, an Apple Partition Map disk that a 68040 Mac ROM boots from SCSI. Its boot
blocks load stock Kickstart 3.1 (40.063) plus the aos31mac68k cartridge and hand the machine to
exec (DESIGN.md D3, D4).

| Step | What runs | Source |
|---|---|---|
| ROM | Loads the driver partition and runs the boot blocks of the Apple_HFS partition | Mac ROM (SuperMario StartBoot.a) |
| stage 1 | Boot blocks: 32-bit mode check, NewPtr, SCSI READ(10) of the payload (SCSI Manager, EMILE method) | stage1.S |
| stage 2 | Serial banner and machine facts, PTEST identity checks, physical RAM chunks (PTESTR per page, HWINFO[24..40]), CLUT, then takeover: interrupts off, VIA1/VIA2 quiet, GLUE A/UX mapping, caches and MMU off, copy, jump $F800D2 | stage2.c, stage2.S |
| trackdisk.device | Floppy drives DF0:-DF3: on ADF images in RAM, the drive lines and Paula's disk DMA for trackloaders (see "Floppy drives") | cart/floppy/ |
| macscsi.device | Second RomTag in the cartridge: polled 53C96 driver, device task, mounts "DOS" disks as DHn for booting; CD-ROM units (unit 7 = first CD-ROM drive) for a CD filesystem | cart/scsi.c |
| cartridge | $F00000: virtual ECS/CIA (VIA1 T1 tick, T2 real-time clock), 040 MMU tables for the low 16 MB and every RAM chunk, all RAM outside the reserved ranges as fast RAM, custom-page write trap through the 040 MMU, blitter, copper interpreter and renderer, diagnostics (exceptions, Alert(), Mac interrupts, 5 s heartbeat) | cart/ (vecs.c, chip.c, cart.S) |

## Build

    make            # needs m68k-elf-gcc/binutils and hfsutils (hformat); AGA chip set (Alice/Lisa)
    make ocs        # the same with the OCS chip set: out/ocs/HD00_512.hda, out/ocs/vecs.elf

- The driver partition (blocks 64-95) is copied from the A/UX 3.1 disk in
  resources/os/hddump/appleaux/AUX31; that is the "Macintosh" Apple_Driver.
- Stage 2 must be position independent. The Makefile links it at two addresses and the two
  binaries must be identical.

## Use

- Requirements: a 68040 Mac with at least 16 MB of RAM (Kickstart sits at $F80000).
- File name: HD00_512.hda = SCSI ID 0, LUN 0, 512-byte sectors (BlueSCSI naming).
- Leave the floppy drive empty.
- If the Mac is in 24-bit mode, stage 1 sets 32-bit addressing in PRAM ($8A |= 5, as EMILE does)
  and restarts once.
- Serial: 9600 8N1, the same text on both mini-DIN-8 ports (modem = SCC A, printer = SCC B).
- Screen: stage 2 paints black bands near the top as it progresses (1: screen found, 2: checks
  passed, 3: takeover; a fourth band below them: Mac profile written, "Machine reports"). Three bands
  lower down mean it stopped before the takeover; serial says why.
- Keys held at the Mac startup or during stage 2's 3 s countdown: P the Mac profile ("Machine
  reports"), F the Full Check's Mac part ("Full check"), D the hardware test ("Hardware test").
- SysError IDs from stage 1: 101 NewPtr, 102 SCSIGet, 103 SCSISelect, 104 SCSI command/read,
  105 SCSI status, 106 payload magic.

## Keyboard and mouse (ADB)

Command = Right Amiga, Option = Alt, F11 = Left Amiga (ADB keyboards send one code for both
Command keys), Help = Help, Del (forward delete) = Del, F1-F10 and the keypad as on an Amiga.
Control-click = right mouse button; a second mouse button (two-button ADB mice, qemu) is the right
button too. `make KEYLOG=1 O=out/keylog` builds a test cartridge that logs every key and
mouse-button change on the console (cart/adb.c).

## CD-ROM

macscsi.device serves CD-ROM drives (peripheral device type 5) but never mounts them as AmigaDOS
volumes; a CD filesystem does that.

- Units: 0-6 = SCSI IDs; unit 7 = the first CD-ROM drive on the bus (lowest ID). Without a CD-ROM
  drive unit 7 opens as an empty drive, so a mounted CD0: stays empty and silent.
- Removable media: 2048-byte logical blocks from READ CAPACITY; medium state from TEST UNIT READY and
  the sense data; TD_CHANGENUM, TD_CHANGESTATE, TD_PROTSTATUS (CD-ROM: write protected), TD_EJECT
  (io_Length 1 = eject, 0 = load), TD_ADDCHANGEINT/TD_REMCHANGEINT (medium checked every 2 s while a
  change interrupt is registered), HD_SCSICMD with SCSIF_AUTOSENSE for audio/TOC commands. Blocks past
  the end of a disc read as zeros (CD filesystems read ahead in 32 KB chunks).
- Filesystem: `python3 -I cdfs/install.py <hdf>` puts AmiCDROM 1.15 (Aminet disk/cdrom; ISO 9660, Rock
  Ridge, Mac HFS) on a Workbench volume image as L:cdrom-handler with DEVS:DOSDrivers/CD0 (macscsi.device
  unit 7, Activate = 1), mounted at every boot by the stock Startup-Sequence. Joliet discs show their
  ISO 9660 names.
- `--cdvdfs`: CD0 with CDVDFS 1.10 (Joliet names) instead; its HFS code hangs or crashes on HFS discs,
  and its handler needs an entry hunk in front (cdfs/entryhunk.py: the archive's first hunk begins with
  its version string, which DOS would run as code).
- `--system`: CD0 with the CD filesystem that comes with the system: Workbench 3.1 has
  L:CDFileSystem 40.11 (ISO 9660, 8.3 names); OS 3.5/3.9 use CacheCDFS 42.x (L:CacheCDFS on ClassicWB
  3.9). Mapping: the values of SYS:Storage/DOSDrivers/CD0 with Device = macscsi.device, Unit = 7,
  Activate = 1; for CacheCDFS also Control = "MD=0 LC=1 DC=8" (required) and StackSize = 8192.
- BlueSCSI v2: an image named "CD3 <name>.iso" (or .bin/.cue) on the SD card is a CD-ROM drive at ID 3;
  a folder CD3 with several images switches to the next image on eject.
- qemu: `-device scsi-cd,scsi-id=3,drive=cd0 -drive if=none,id=cd0,file=<iso>,media=cdrom,readonly=on`;
  monitor `eject -f cd0`, `change cd0 <iso> raw`.

## CD32 programs

`make cd32` builds out/cd32/cd.device, out/cd32/freeanim.library and out/cdtest; `python3 -I cd32/install.py <hdf>`
(after cdfs/install.py) puts them on a Workbench volume image as DEVS:cd.device, LIBS:freeanim.library and
C:cdtest and reports LIBS:lowlevel.library and LIBS:nonvolatile.library (both on the Workbench 3.1 disks).
A CD32 disc in the first CD-ROM drive then runs from CD0:: its S:Startup-Sequence executed from a Shell, or
its program started directly with the assigns that script makes. The CD32 boot itself (the disc started at
power-on, the CD32 boot animation) is not covered.

- cd.device: the commands of devices/cd.h (CD32 cd.device V40) on macscsi.device unit 7, carried out by a
  device task. CD_READ at any byte offset (whole sectors straight into the buffer, the rest through a
  16-sector read-ahead); CD_READXL (each CDXL node filled in turn, its IntCode called with a1 = IntData and
  a2 = the node, paced at the CD_CONFIG XL speed, 75 or 150 sectors per second); CD_INFO; CD_CONFIG;
  CD_TOCLSN and CD_TOCMSF (READ TOC); CD_PLAYTRACK, CD_PLAYMSF and CD_PLAYLSN (PLAY AUDIO(12) to the drive's
  analogue output); CD_PAUSE; CD_QCODELSN and CD_QCODEMSF (READ SUB-CHANNEL); CD_CHANGENUM and
  CD_CHANGESTATE (macscsi.device's); CD_GETGEOMETRY; CD_GETNUMTRACKS. A drive that refuses PLAY AUDIO gets a
  timed play: the request completes after the tracks' length, and CD_QCODE reports the position from the
  elapsed time, without sound. CD_ATTENUATE, CD_SEARCH, CD_MOTOR, CD_SEEK and CD_EJECT are accepted
  without effect; CD_ADDCHANGEINT and CD_ADDFRAMEINT are held until removed and never called.
  `make -C cd32 CDDEBUG=1 O=../out/cd32dbg`: every command (CD_READ: the first 16) on the serial console.
- freeanim.library 40.1: the CD32 library a program opens to release the boot animation's memory; no
  functions.
- bench/cdtest: CD_INFO, the TOC, CD_READ of the primary volume descriptor and of 100 bytes at an odd
  offset, CD_READXL over three nodes, CD_PLAYTRACK with CD_QCODELSN, CD_PAUSE and AbortIO, on the console.
- qemu's scsi-cd serves one data track (an ISO image): CD audio tracks are on a BlueSCSI "CD3 <name>.cue"
  image or a real disc only.
- Akiko trace (test builds): `make AKIKO=1 O=out/akiko1` (no Akiko: the ID reads 0) or
  `make AKIKO=2 O=out/akiko2` (ID $C0CACAFE, the chunky-to-planar register at $B80038, NVRAM I2C lines
  reading high, CD registers without interrupts) make the page $B80000 invalid: every access by a program
  is logged ("[akiko] read/write", then counts per register) and carried out once on the page made valid,
  traced (cart/akiko.c).
- Not covered: Akiko in normal builds; the CD32 controller's serial protocol (programs that clock the pad
  through CIA-A PRA bit 7 and POTGO, WHDLoad CD32 installs among them); CD audio as digital samples.

## Mac HFS volumes

macscsi.device scans the partition maps at boot: every Apple_HFS partition with an HFS master directory
block, and every disk that is one bare HFS volume, becomes a Mac partition unit 8..15 (SCSI ID order,
the boot disk first; listed on the serial console). A Mac partition unit is a read-only view of its
disk whose block 1 is a one-entry partition map for that volume, so a handler that looks for the first
Apple_HFS entry finds each volume. cdfs/install.py mounts units 8..11 as MAC0:..MAC3: with AmiCDROM
("T F MI HF": Mac names converted to ISO-Latin-1); units without a volume stay empty. HFS+ is not
readable. Read only: no free read/write HFS filesystem for AmigaOS 3.x exists on Aminet (xfs 2.17 reads
Mac disks only; CrossMAC and MaxDOS are commercial). HFS CD-ROMs mount on CD0: (a bare HFS disc gets the
same one-entry map at block 1).

## Disk image files

`python3 -I diskimage/install.py <hdf>` (after cdfs/install.py) installs diskimage.device 52.35 (Aminet
disk/misc/diskimage.m68k-aos.tar.bz2): DEVS:diskimage.device and plugins, LIBS:z.library and
bzip2.library, C:MountDiskImage and C:MountHDF, and two entries mounted at boot, empty until an image is
inserted: IDF0: (unit 0, floppy-sized FFS images) and ICD0: (unit 4, CD images with AmiCDROM).

    MountDiskImage DRIVE IDF0: Work:disk.adf
    MountHDF UNIT 8 HDF Work:partition.hdf      (mounts IHD8:, geometry from the file size)
    MountDiskImage UNIT 4 Work:disc.iso

## Early Startup Control and boot settings

Hold the mouse button while Kickstart starts (from the loader's countdown on; stage 2 hands the
button state over in HWINFO[22]): the fork of Kickstart 3.1's Early Startup Control (cart/bootmenu/,
built from the v40 bootmenu.c with GCC, replacing the ROM's "bootmenu" module) opens. Its own pages are unchanged; added: Hardware Options (Chip Set OCS/ECS/AGA, Memory: the
setting in effect and Memory Options..., Floppy Options..., Picasso96 Enabled/Disabled, Paula (see "Paula levels"), Display Mode: Mac Default or one of the Mac
video driver's resolution x depth modes with 8, 16 or 32 bits that fit in the video RAM), Memory Options
(reached from Hardware Options; Use and Save return there), Joystick Options (keyboard joystick on port 2:
layer, Layout 1 Button/2 Buttons/CD32, keys, presets; Command-Control-J toggles it in AmigaOS;
lowlevel.library ReadJoyPort is redirected for port 1) and Serial Options (debug console, default
baud). Use keeps them in the handoff page HWINFO; Boot ends with ColdReboot as before, which applies
them. Full Check... (left column) opens the Full Check page, whose Restart restarts the Mac into the
Full Check ("Full check"). Save also writes them to the reserved last block of the AOS31_Payload partition (bootcfg.h),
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
"aos31mac68k: ghosting"). Helpers, for every page including later ones:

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
| Debug Console, Baud Rate | Enabled, 9600 |
| Paula | the highest level within the CPU budget (Paula below) |

- State: the automatic mask in HWX[2] (handoff page $F7F900, autocfg.h: one bit per setting, AUTO_*;
  bits 16-23 for CPU Options). HWINFO and HWX hold the resolved values, so the cartridge needs no
  knowledge of Automatic. Stage 2 resolves at every Mac startup, the menu on Use and Optimal Settings.
- Settings that do not fit this machine fall back to Automatic (auto_fit, stage 2): Picasso96 Enabled
  without a video chip, a fast RAM limit above the RAM, a Display Mode the video driver does not
  offer, a Paula level the machine cannot take. Stage 2 logs the mask
  (`[s2] automatic settings <mask>, Paula level <n>`).
- Measurements (stage 2, capability table [22..24], over 6 Ticks each): CPU index (iterations of a
  3-cycle subq/bne loop, 100 = a 25 MHz 68040), RAM read KB/s (64 KB summed), video RAM KB/s (64 KB
  read and written back).
- Settings block version 4 (bootcfg.h): [48] automatic mask, [49] Paula level, [50] their check sum.
  Versions 1-3 stay valid; their settings are manual choices, and the settings added since are
  Automatic.

| Helper (bootmenu.c, "aos31mac68k: Automatic") | Use |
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
- Cost: audio.c counts the VIA clocks spent in paula_render (and paula_filter) while a channel plays
  and logs it after each stretch of at least 2 s (`[paula] level <name>: <n> per mille of the CPU over
  <samples> samples`), on qemu and on the Mac. On qemu (test "paula", bench/paulatest): Disabled 4-5,
  Minimum 5-7, Standard 4-7, Maximum 7-10 per mille of qemu's CPU, whose CPU index (about 4000) makes
  them unusable as 25 MHz figures. The cost table (autocfg.h paula_cost: 50, 60, 85 per mille of a 25 MHz
  68040) takes paula.c's estimate for Minimum and the measured ratios for the others; on a Quadra 800
  every level is within the Automatic budget, so Automatic resolves to Maximum. A measurement on the Mac
  is part of the real-hardware campaign.
- Test "paula": one boot per level; qemu's WAV output of paulatest's segment A (554.2 Hz) is silent
  on the left at Disabled, at 554.3 Hz otherwise, and the high-frequency ratio (first-difference energy
  against a pure sine's) falls Minimum 1.20, Standard 1.03, Maximum 1.01.

### Profiles

Early Startup Control ▸ Profiles...: up to 8 named full configurations per disk (every setting of
every page, the automatic mask and the Paula level included), stored next to the settings block.

- Disk: profile n (1-8) is the block at the settings block's LBA - 2 - n (mkimage.py reserves 8 blocks
  before the module table). Each is a settings block of version 4 with its name at byte 128; a block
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

Memory Options shows the installed RAM in a list: every RAM range the Mac reported (HWINFO[24..40]),
the totals (chip RAM, fast RAM in use, fast RAM not used under the limit, reserved), then every part
of that RAM by address: chip RAM $0-$1FFFFF, the fast RAM ranges, and the reserved ranges (CIA space
$A00000-$BFFFFF, clock and custom chips $DC0000-$DFFFFF, reserved $E00000-$E7FFFF, autoconfig space
$E80000-$EFFFFF, the cartridge $F00000-$F3FFFF (shown as Extension), MMU tables $F40000-$F7EFFF, handoff block
$F7F000-$F7FFFF, Kickstart $F80000-$FFFFFF, a frame buffer in RAM, RAM the MMU does not map). Fast RAM
is all RAM outside those ranges, exec's $C00000 memory ($C00000-$DBFFFF) included; the figures come
from the extension's own accounting (cart/vecs.c add_fast_ram, struct mem_info). Memory choices:

| Choice | Fast RAM limit (HWINFO[18]) |
|---|---|
| Maximum (size) | all ($FFFFFFFF) |
| Two tiers | the largest power of two not above half, and not above a quarter, of the maximum; each at least 1 MB, equal tiers merged (64 MB of RAM: 16 MB and 8 MB; 20 MB: 4 MB and 2 MB) |
| Custom | the Custom Size slider: 512 KB steps below 4 MB, 1 MB steps above, the maximum as its last step |
| Chip Only | 0 |

The limit counts exec's $C00000 memory first: below 1792 KB the extension sets the upper bound of
exec's sizing of that memory to the limit in whole 256 KB blocks, and Chip Only skips the sizing
(cart/vecs.c patch_extmem). The settings block keeps the old values (0 all, 1 8 MB, 2 Chip Only) and
holds any other limit in bytes.

ColdReboot works: the early hook enters exec like a cold boot and refits the Kickstart checksum;
the cartridge rebuilds its own data (vecs.c cart_state). Not covered: starting Mac OS from another
disk (would need the Mac's SCSI probing and xPRAM startup device written from the Amiga side, then
a jump back into the Mac ROM), CD32 pad serial protocol (programs clocking the pad themselves).

## Floppy drives

There is no floppy hardware; DF0:-DF3: are disk images of 880 KB (ADF, 901120 bytes) in RAM
(cart/floppy/).

- trackdisk.device (cart/floppy/trackdisk.c) replaces Kickstart's: the same commands, errors and public
  unit structure (CMD_READ/WRITE, TD_FORMAT, TD_RAWREAD/TD_RAWWRITE with MFM, TD_MOTOR, TD_SEEK,
  TD_CHANGENUM, TD_CHANGESTATE, TD_PROTSTATUS, TD_GETDRIVETYPE, TD_GETNUMTRACKS, TD_GETGEOMETRY,
  TD_REMOVE, TD_ADDCHANGEINT/TD_REMCHANGEINT, TD_EJECT, the ETD_ forms, TD_READ64 etc. and
  NSCMD_DEVICEQUERY). Sector I/O is a copy from or to the image. A disk change (insert, eject, write
  protection) counts the change counter and runs the change interrupts at once.
- Kickstart's disk.resource stays. It reads the drive IDs from the emulated lines, strap mounts DFn:
  for each drive, and trackdisk.device allocates a unit with AllocUnit as Kickstart's does.
- Drives: DF0: and DF1: unless Floppy Options says otherwise (HWINFO[17] bits 20-22: 1-4 drives;
  0 = 2; settings block version 3 [14] bits 4-6).
- Programs that drive the hardware themselves (trackloaders) find the lines and Paula's disk DMA
  (cart/floppy/drive.c). CIA-B PRB /MTR, /SELn, /SIDE, DIR and /STEP move the heads; CIA-A PRA /RDY
  (with the drive ID), /TK0, /WPRO and /CHNG answer, also at the PRA address mirrors. CIA-B FLG is the
  index pulse, once a revolution (200 ms). DSKLEN (two writes), DSKPT, DSKSYNC, ADKCON WORDSYNC, DSKBYTR,
  DSKBLK and DSKSYN work on AmigaDOS MFM tracks generated from the image: sync $4489, headers and
  sums as trackdisk writes them, 6250 words a track. A DMA write is decoded back into the image
  (every sector with correct sums). DMA runs at about 60 times a real drive's speed (2048 words per
  VIA tick), because loaders time out on CPU loops tuned for a 7 MHz 68000. The rotation position
  moves on in real time between transfers, so a read without WORDSYNC starts wherever the disk is.

### Disks at run time

`Floppy` (amiga/floppy.c; C:Floppy and the Workbench tool Tools/Floppy by amiga/install.py):

    Floppy                         lists the drives and their disks
    Floppy DF0: Work:game.adf      inserts a copy of the file (PROTECT: write protected)
    Floppy DF0: EJECT              ejects the disk
    Floppy DF0: SAVE [file]        writes the disk to its file (or to the file named)
    Floppy DF0: PROTECT|UNPROTECT  sets the write protection of the disk in the drive
    Floppy ... BOOT                restarts the machine afterwards (ColdReboot); the disks stay

A disk that was written to goes back to its file before it leaves the drive (EJECT or another
image), unless NOSAVE; the drive's filesystem is flushed first. From Workbench, icons selected
together with the tool go into DF0:, DF1:, ...; started alone, the tool opens a file requester for
DF0:.

### Disks at startup

Before DOS runs there is no filesystem, so an image reaches the drives in one of these ways:

- A SCSI disk of exactly 1760 blocks of 512 bytes is an ADF image: on a BlueSCSI the ADF file itself
  under an image name of the SCSI ID (a fixed drive HDn or a removable drive REn; the BlueSCSI Toolbox
  can switch the images of removable drives between starts). macscsi.device does not mount such
  disks. At a Mac startup the RomTag "trackdisk images" (priority 5, after macscsi.device and before
  strap mounts DFn:) reads them into the drives from DF0: on, in SCSI ID order.
- Early Startup Control ▸ Hardware Options ▸ Floppy Options...: Drives (1-4, used at the next start;
  saved with Save) and per drive DF0:-DF3: the disk in it, No Disk, the image of a SCSI disk of 1760
  blocks, or Image File..., which opens the file picker "Floppy Disk Images". The picker lists files
  named .adf or of 901120 bytes (name, size, the volume and drawer) on the boot partition (the first
  macscsi.device partition, DH0:, OFS or FFS) and on the Mac's HFS boot partition (the first Apple_HFS
  partition of the boot disk; ADFs can be copied there from Mac OS). Search: Whole Disk, or Folder (a
  path from the root such as Floppies or Floppies/Games, default Floppies; ghosted with Whole Disk)
  with or without Subdirectories. A search ends after 10 seconds, 50000 block reads or 500 files and
  the page says so ("choose a Folder"). The search choice stays across ColdReboot and Save writes it
  into the settings block (bootcfg.h). The cartridge reads the partitions itself (cart/floppy/
  adffile.c: AmigaDOS root block, hash tables and drawers; HFS master directory block and catalog leaf
  nodes; an HFS file in at most 3 extents). The picker (FilePick in cart/bootmenu/bootmenu.c) takes a
  title, a default folder and a file test, for other lists of files later. Write Protected. A disk
  from a file that was written to goes back into its file in place (the same blocks): on HFS whenever
  it leaves the drive, on FFS while DOS does not run (Floppy Options, the next start after a
  ColdReboot); afterwards C:Floppy writes it back through DOS (its name is the DOS path, e.g.
  DH0:Floppies/game.adf). OFS files are read only. fdf_blocks() gives a file's block list in file
  order for block I/O on files in place.
- The disks in the drives stay across a ColdReboot (Floppy ... BOOT, Early Startup Control Boot,
  Ctrl-Amiga-Amiga): a record in the handoff page ($F7F400, zeroed by the loader at every Mac
  startup) keeps each drive's image buffer, which the next start leaves out of exec's memory. Images
  are allocated in the Mac's fast RAM for this; an image whose buffer was not kept comes back from its
  SCSI disk, one read from a file is lost.

Strap boots DF0: before the hard disk (boot priority 5 against 0), as on an Amiga: a disk with a
valid boot block boots (games), a data disk falls through to DH0:. Considered and not used: a
reserved area on the boot disk (each disk change would write the boot disk).

### Limits

- Only what an ADF holds: tracks a program writes in another format (copy protection, custom save
  disks) keep only their valid AmigaDOS sectors; long tracks, weak bits and exact timing of the index
  against the data are not there. 3.5" DD only (no HD images, no 5.25" drives).
- DSKBYTR is set once a VIA tick (255 us): loaders that read the disk byte by byte through DSKBYTR
  instead of DMA do not work.
- The Mac's own floppy drive is not used. Whether its SWIM can read Amiga disks is open: the ISM
  reads IBM MFM sectors (PC disks), and it flags the $A1 mark an Amiga sync carries, but an Amiga
  sector has a shorter preamble than the ISM's start condition (see "Machine reports", floppy research,
  and HWProbe FLOPPY captures). If it reads them, a driver could fill the images here from real disks.

## Vector table and interrupts of programs

The CPU runs on the cartridge's own vector table (VBR = vbr_tab, cart/vbr.c); programs see "the Amiga
table", at address 0 as on a 68000.

- Slots of the cartridge: access fault (2) and trace (9) for the custom-chip and CIA write trap, the
  error vectors 3-8, 10, 11, 14 and 24 (an exception is reported on the console while the Amiga table
  still holds exec's handler for it, then goes on to the Amiga table's handler), and the Mac interrupt
  levels: 5 (sound chip), 6 (VIA1 tick) and, on the real Mac, 1-4. Every other slot jumps to the same
  slot of the Amiga table, with the exception frame unchanged.
- Amiga interrupt level n: while the Amiga table holds exec's handler at $60 + 4n, the interrupt goes
  through exec's IntVects; when a program put its own handler there, that handler is entered as the
  CPU enters an autovector (format 0 frame, vector offset $60 + 4n, the SR of the interrupted code
  stacked, the level's IPL; EXTER at IPL 5 so the VIA1 tick can nest).
- Writes into vbr_tab (a program that reads VBR with MOVEC and writes, say, $6C(VBR)): the page is
  write protected; each long written goes into the same slot of the Amiga table and vbr_tab keeps its
  value. Writing back a value read from vbr_tab restores the handler the Amiga table had at start.
- A program that moves VBR to a table of its own (MOVEC to VBR, e.g. 68040.library): the next VIA1
  tick adopts that table as the Amiga table and sets VBR back to vbr_tab; slots of the new table that
  hold the cartridge's values get the previous Amiga table's handlers. This needs the new table to send
  level 6 to the cartridge (a copy of the table found does); a new table with its own handler at $78
  cannot be caught (MOVEC is not trapped).
- VBR 0 (a program running on the table at address 0 itself, as WHDLoad's installed program does with
  NoVBRMove): page 0 is write protected and the cartridge's slots there (access fault, trace, the Mac
  interrupt levels) keep its handlers, so the CPU reaches the cartridge on that table too. A long a
  program writes into such a slot becomes the Amiga table's value of the slot for the state it was
  written in (VBR on vbr_tab, or VBR 0); writing the cartridge's own value back changes nothing (WHDLoad
  swaps low chip memory between the operating system and the installed program and writes back what
  it read). Other cells of page 0 take writes as they come. A tick that finds VBR 0 leaves it there.
- Hooks for programs that manage vectors themselves (cart/vecs.h): vbr_amiga (the Amiga table),
  vbr_adopt(table), vbr_ours(slot, value), vbr_get/vbr_put(slot), vbr_tab.
- The interrupt and exception handlers run their C code on a 16 KB stack of their own (cart.S
  ISTACK); only the exception frame and 16 bytes of registers go on the interrupted stack.
- Limits: a handler entered through a frame a program builds by hand for a 68000 (6 bytes, then RTE)
  fails on this CPU as on any 68010 or later; chaining to a value read from vbr_tab, from a handler
  installed through vbr_tab, loops.

## WHDLoad

`python3 -I amiga/whdload.py <hdf>` sets two WHDLoad options on a volume image: NoMMU in
S:WHDLoad.prefs (read at every WHDLoad start), and NoMMU and NoVBRMove as tool types of every project
icon whose default tool is WHDLoad (WHDLoad 18.2 rejects NoVBRMove in S:WHDLoad.prefs: "error parsing
global configuration file"). A game started from a Shell needs NoVBRMove on the command line.

- NoMMU: WHDLoad leaves the MMU as it finds it ("ignore MMU"). With its own translation tables
  ("use MMU", the 68040 default) the custom-chip and CIA pages are plain memory and the write trap,
  the blitter and every register with a meaning stop working.
- NoVBRMove: the installed program runs with VBR 0 (see "Vector table and interrupts of programs").
  With a vector table of WHDLoad's own, its level 5 and 6 entries pass the interrupt on to the vector
  at $74 / $78 of the program's memory, which WHDLoad fills with $CCCCCCCC: the first Mac interrupt
  jumped there, WHDLoad ended with an access fault (its exit code 24) and then waited at IPL 7 for a
  display line that never came.

While VBR is 0 the custom page is invalid instead of write protected, so reads trap as well: a read
gives VPOSR/VHPOSR as the beam stands at that moment (WHDLoad's kernel waits for display lines with
interrupts masked, when no VIA1 tick moves the counter), and the copper's writes to INTREQ up to that
line take effect (WHDLoad restores the display through a copper list ending in MOVE $8004,INTREQ and
waits for that bit). In the tick, copper writes to INTREQ take effect when the beam passes their line
(COPER interrupts). A trapped read costs an access fault and a trace exception, as does a write into
page 0 on qemu; on a 68040 the handler completes a write from the write-back buffer.

Not covered: WHDLoad without these options; WHDLoad's MMU features (Snoop, memory protection,
ChipNoCache); programs that poll the beam with interrupts masked without setting VBR 0; programs
whose code or supervisor stack is in page 0 while VBR is 0: the guarded slots hold the cartridge's
handlers whatever the program wrote there (Shadow of the Beast keeps code at $18-$80 and runs into
those values), and an exception frame stacked into the write-protected page is a double fault (Shadow of
the Beast III, supervisor stack at $256).

## Shut Down

`make shutdown` builds out/ShutDown; `python3 -I amiga/install.py <hdf>` puts it on a Workbench
volume as C:ShutDown and as the Workbench tool "Shut Down" in the root drawer. It flushes and
inhibits every disk filesystem, then switches the Mac off through VIA2 port B bit 2 (soft power,
as Linux via_shutdown and qemu's q800). A Mac without soft power shows a plain screen with
"The Macintosh is ready to be switched off." after 2 s.

## Expected serial output

    ==== aos31mac68k stage 2 loader v0 ...
    [s2] ... machine facts ...
    [s2] taking over in 3 s ......
    [vecs] cartridge early hook (exec coldstart), boot #01
    [vecs] ICR reads rewritten to read-clear stubs: 02
    [vecs] resident init: fb ...
    [vecs] MMU on: custom-chip writes trapped (D2), blitter emulated
    [vecs] first VIA1 tick via vector offset 078 (level 6: GLUE A/UX mapping)
    [vecs] frame ... cop2 00035fe8 ...         (strap's insert-disk view)
    [hb] t ... frame ... wr ... blit ...       (every 5 s)

The screen then shows Kickstart 3.1's insert-disk picture (purple background, rainbow checkmark,
disk going into the drive).

A boot # that keeps counting up means exec is rebooting itself; [exc] / [alert] lines say why.

## Release build and trace scan

    make RELEASE=1 && make RELEASE=1 p96          # out/release/, Mac.card in out/release/p96/
    make RELEASE=1 single AMIGA_PART=<hdf>        # out/release/HD0_512-single.hda

- -DRELEASE: every diagnostic log call of stage 2, the cartridge (vecs.c, chip.c, scsi.c, adb.c,
  cart/devices/, the Early Startup Control glue) and Mac.card reduces to the evaluation of its
  arguments, so no log text is in the binaries; RTGINFO[8]/[9] (console entry points for Mac.card and
  the bench programs) are 0. Kept: RomTag names and IDs, menu texts, device names. Working names are
  replaced: RomTag "machw" for the cartridge, "Mac devices" interrupt, "Fast Memory" memory list
  name, standard boot block names, partition names "AmigaOS" / "AmigaOS Boot" (mkimage.py --release;
  the partition types AOS31_Payload / AOS31_FFS stay, stage 1 and macscsi.device look for them).
  No RAM log.
- Trace scan: tests/scan.py searches raw bytes (all partitions, free blocks included) for the words of
  tests/scan_words.txt (case-insensitive) and allows a hit only inside an entry of
  tests/scan_allow.txt (required names, third-party text). Each hit is printed with offset, block and
  context; a hit fails the build. Release builds scan what they produce (all, p96, single);
  `make RELEASE=1 scan` scans out/release again (SCAN_EXTRA = more files). Both lists are plain
  lines without comments.

## RAM log (development builds)

The cartridge keeps its console text (without CRs, whether or not the serial console is on) in a
32 KB ring at blog_buf (cart/link.ld: after the data copy, outside the loaded image). The RomTag
"bootlog" (cart/bootlog.c, RTF_AFTERDOS, priority -125) is initialised by dos.library's boot process
before the startup-sequence; it starts the process "Boot log", which rewrites S:Boot.log every 2 s
while the log grows, until 10 s after the Workbench process exists (at most 180 s). No requester
while S: is not there (pr_WindowPtr -1). No script or file on the disk is needed. Ring overflow
keeps the last 32 KB.

## Test suite

    make test TEST_HDF=<hdf>              # = python3 -I tests/run.py --hdf <hdf>
    python3 -I tests/run.py --list        # tests and their boot path

<hdf>: a Workbench 3.1 volume image with Picasso96 2.0 (copied for each test, never modified).
tests/run.py builds everything (make all p96 audtest sertest joytest reboot hwprobe crashtest fdhw fdtest floppy sprtest traptest; the release test also
make RELEASE=1), runs the tests in visible qemu windows (3 at a time, -j), compares each with its
expected result, prints a summary table (also out/tests/summary.txt) and exits 1 on a failure.
Per test: out/tests/<test>/ with A.log, B.log, cmdline.txt, qemu.txt and screenshots.

| Test | Path | Expected |
|---|---|---|
| wb_rom | Mac ROM, single image | "SetSwitch on", no [alert]/[exc], screen = tests/ref/wb_rom.ppm.gz (1 % of the pixels, title bar masked), S:Boot.log starts with the cartridge's first line and holds every console line |
| wb_bench | -kernel out/vecs.elf | "SetSwitch on", no [alert]/[exc], screen = tests/ref/wb_bench.ppm.gz |
| menu | Mac ROM | mouse button held: Early Startup Control; Hardware Options..., Picasso96 Disabled, Memory Options..., 16 MB, Use, Use, Boot (pointer placed by screendumps); after the ColdReboot the settings line says Mac.card off and a 16 MB fast RAM limit, fast RAM total 16 MB, no SetSwitch |
| sound | -kernel | bench/audtest: 998.6 Hz for 1.00 s on qemu's WAV output (-audiodev wav), pitch within 2 %, duration within 15 % |
| serial | Mac ROM | bench/sertest (task priority 5) + bench/sertest_host.py (modem port on TCP, bytes to the Mac paced at the baud rate), scenario main: every check PASS |
| joystick | -kernel | bench/joytest; Command-Control-J; keypad 8/5/4/6 and Space: ReadJoyPort(1) up, down, left, right, red |
| multiview | Mac ROM | MultiView with an IFF ILBM (generated) from S:User-Startup: its green and blue bars on the screen, no [alert]/[exc] |
| reboot | Mac ROM | bench/reboot: ColdReboot, boot #02, "[reboot] later boot", Workbench |
| sprites | -kernel | bench/sprtest: all 8 sprites with DMA (reuse in one list) and in manual mode (copper and CPU writes), an attached pair, BPLCON2 priorities in single and dual playfield (PF2H scroll), AGA BPLCON4 colour banks and 32-pixel sprites; every display pixel of each phase and the CLXDAT values equal bench/check_sprtest.py's model |
| release | Mac ROM, single image | make RELEASE=1 with the trace scan clean (binaries and image), Workbench screen = tests/ref/release.ppm.gz, no serial output |
| hwprobe | Mac ROM | bench/hwprobe SYSTEM, CART, TEST and SCSI from S:User-Startup: the four reports in S:Probe, all 10 blitter patterns pass, serial.device answers afterwards, no [alert]/[exc] |
| profile | Mac ROM | P held during the stage 2 countdown: Mac profile.txt with every section (ROM checksum matching), Mac profile.bin records, the HFS volume readable by hfsutils, the takeover after it |
| crash | Mac ROM | bench/crashtest: three crash report entries, written at once (illegal instruction), after 10 s with the SCSI bus held (zero divide) and at the next start (dead-end Alert()) |
| diag | Mac ROM | Early Startup Control, Hardware Diagnostic...: the page, Diagnostics.txt with every section and no RAM test error, Diagnostics.bin records |
| snapshot | Mac ROM | HWProbe SOFTWARE, REPORTS, SNAPSHOT and PROFILE (P held): S:Probe/Software.txt and Snapshot.txt, the level 1 copies, Snapshot.txt on the HFS partition |
| floppy | Mac ROM | an ADF on SCSI ID 4 boots: its boot block loads bench/fdhw (drive lines, index, WORDSYNC DMA reads, DMA write, read back through trackdisk.device; then TD_EJECT and ColdReboot); Workbench runs C:Floppy and bench/fdtest (trackdisk.device commands on DF0:, DOS on DF1:), the disk written back to its ADF file on the volume, Floppy ... BOOT: the kept image boots after the ColdReboot; every check ok, no [alert]/[exc] |
| fdmenu | Mac ROM | Early Startup Control, Hardware Options, Floppy Options...: 4 Drives; DF0: Image File...: the picker finds 2 files in Folder Floppies (DH0: hw.adf, bench/fdhw mode 3; the HFS boot partition's Floppies:blank.adf, made with hfsutils), 3 with Subdirectories (Floppies/Games/sub.adf), 4 with Whole Disk (far.adf); hw.adf chosen; DF1: Image File... searches the Whole Disk again and takes blank.adf; Save (the search choice in the settings block, checked afterwards); after Boot: 4 drives, DF0: boots and runs the hardware test, restarts with the modified disk, which goes back into hw.adf in place (checked in the file afterwards) and boots again; Workbench |
| ghost | Mac ROM | a boot image with faked capabilities (no serial port, no video chip, no sound chip; S2FLAGS=-DCAPS_FAKE=...): Serial Options... ghosted (its click opens nothing), Hardware Options shows Picasso96 Enabled ghosted and Automatic (Disabled) chosen, the Paula levels but Disabled ghosted, the click on Enabled refused; Use, Boot: Mac.card off after the ColdReboot |
| auto | Mac ROM | a settings block written as if saved on another machine (all manual, Picasso96 Enabled, 512 MB fast RAM limit, 1024x768 Display Mode, Paula Maximum): stage 2 takes memory and display mode back to Automatic (mask $0A); the menu shows Automatic (AGA), (Enabled), (Mac Default), (Maximum); Joystick Layer Enabled, Use, Optimal Settings, Boot: after the ColdReboot the layer is off and fast RAM all |
| profiles | Mac ROM | Joystick Options Layer Enabled, Use; Profiles...: Save As "game" and "gamex", Delete profile 2, Rename profile 1 to "games"; Optimal Settings, Boot: layer off; a new qemu run on the same disk with key 1 held through the countdown: profile 1 in effect without the menu, layer on |
| paula | Mac ROM | one boot per Paula level (settings block written by the test): bench/paulatest with the WAV capture; Disabled silent on the left, Minimum/Standard/Maximum at 554.2 Hz (2 %) with the high-frequency ratio falling from level to level; each level's CPU cost from the cartridge log |
| fpu | Mac ROM | stage 2: FRESTORE of a null frame, then FSAVE: a null frame ("[s2] FPU reset state: FSAVE frame 00000000"), as on a 68040 |
| traps | -kernel | bench/traptest: VBR 0, then "move.w $DFF006,$3FC.w" (a custom-page read, trapped on VBR 0, and a write into page 0, trapped again): the IPL after it is the one before it (0); then BPLCON0 with LACE: VPOSR LOF takes both values; Workbench, no [alert]/[exc] |
| fullcheck | Mac ROM | Early Startup Control ▸ Full Check..., Restart: the Mac restarts, stage 2 runs the Mac part, AmigaOS starts and S:User-Startup's `HWProbe VALIDATE PENDING` the AmigaOS part; both parts' items in Full check.txt (reports.py --summary, 14 Mac and 38 AmigaOS items with their expected status), the one-shot flag cleared |
| validate | Mac ROM | F held: the Mac part; `HWProbe VALIDATE PENDING KEYS=20 WRITE POWEROFF` with F11 and Shift sent: F11, key-up loss and the scratch write test pass, left-only 440 Hz and right-only 880 Hz on qemu's WAV output (±10 %), qemu ends (soft power off) |
| hwtest | Mac ROM | D held: the hardware test; Hardware test.txt with 32 items passing, the tones per channel on the WAV output, a key restarts the Mac (a second stage 2 start) |

qemu: 11.1.2 with tests/qemu-m68k-fsave.patch (test fpu). Stock qemu writes an idle FSAVE frame in the
FPU reset state; exec then stores the FPU registers at every task switch of every task, and the ROM
FastFileSystem's 512-byte coroutine stacks overflow: access faults at $FAEA60, $FAEA12 or $FAAB14 in
the task "DH0" (8 of 18 boots with file activity; 0 of 36 with the patch).
tests/qemu-m68k-movec-68040.patch: WHDLoad's CPU probe. tests/qemu-darwin-poll.patch (optional, macOS
hosts): the main loop waits in whole milliseconds there, so the VIA1 tick reaches the guest at about
22 % of its 3916.8 Hz; with the patch 97 %. tests/qemu.py runs the binary in the QEMU environment
variable.

The qemu helpers (start with -display cocoa, monitor kept busy with 'info status' every 0.3 s,
screendump and PPM comparison, pointer placement, key and mouse input, log waiting, stop) are in
tests/qemu.py. A failed test runs once more (--retries; the Mac ROM boot on qemu stops at the
happy Mac now and then, more often with several Mac ROM runs starting together); the failed run's
files stay in out/tests/<test>.run1/. --update-refs stores new reference screens.

Layout test: `make layouttest TEST_HDF=<hdf>` (= python3 -I tests/layout.py) runs tests of the suite (--only,
serial by default) on cartridges with perturbed memory layouts: base, N bytes of code in cart/vecs.c, and an
N-byte array at the end of the cartridge's .bss, N = 16, 32, 64, 4096 (--pads). Each layout is built and
tested in its own copy of boot/ (out/layout/<layout>/); out/layout/summary.txt holds the result and the
addresses of cart_data, vbr_tab, istack and cart_bss_end per layout. A result that differs between layouts
points at a memory fault (a variable on a write-protected page, a stack running into its neighbour, a read
of memory never written) rather than at timing.

Build checks: net/chkautoinc.py checks every compiled binary (cartridge, stage 2, Mac.card, the net and bench
programs) for the m68k-elf-gcc 16.2 -O2 auto-increment miscompile, in the functions of its symbol table only.

## Releases

- release/v0.1: boot path and takeover only.
- release/v0.2: Kickstart 3.1 insert-disk screen (see its NOTES.md).
- release/v0.3: v0.2 plus the serial give-up fix.
- release/v0.4: Workbench 3.1 from a second SCSI disk (an HDF image as HD10_512.hda); see its NOTES.md.

## Hardware probe

bench/hwprobe/ builds HWProbe, an AmigaDOS command that reads, tests and measures the Mac hardware,
the Kickstart extension and AmigaOS from the Shell. Build and install:

    make hwprobe                                   # out/hwp/HWProbe
    python3 -I bench/hwprobe/install.py <hdf>      # C:HWProbe on a Workbench volume image

`HWProbe <command> [arguments] [switches]`. A probe set writes its report to S:Probe/<set>.txt
(`TO=<file>` selects another file) and shows it in the Shell (`QUIET`: headings and failures only).
Monitor commands show their output in the Shell (`TO=<file>`: also in that file). Ctrl-C ends a set.

Monitor:

| Command | Operation |
|---|---|
| `RB|RW|RL <addr> [count]` | Reads bytes, words or longs |
| `WB|WW|WL <addr> <value> WRITE` | Writes a byte, word or long and reads it back |
| `DUMP <addr> [length]` | Shows memory as hex and ASCII (256 bytes by default) |
| `REGS VIA1|VIA2|SCC|ASC|SWIM|SCSI|DAFB|ALL` | Shows named registers |
| `CPU` | Shows CACR, TC, ITT0/1, DTT0/1, URP/SRP, VBR, MMUSR, the stack pointers and SR, decoded |
| `SCRIPT <file>` | Runs the commands of a file, one per line (`;` starts a comment line) |

Addresses and values: decimal, `$hex` or `0xhex`. Every access goes through an access-fault trap
(tc_TrapCode): an address without a device reads as "Not read: $address (access fault)". Registers
whose read changes the chip are listed and not read: VIA T1C-L, T2C-L and SR (interrupt flags, ADB),
the 53C96 FIFO and interrupt registers, the sound chip status `$804`, the SWIM data, mark, error and
parameter registers. SCC read registers go through the WR0 pointer at IPL 7.

Probe sets:

| Set | Contents | Changes |
|---|---|---|
| `FLOPPY` | SWIM mode at entry, IWM-to-ISM switch, SWIM or SWIM2, ISM registers, the 16 status lines of both drives | controller mode, restored |
| `FLOPPY MOTOR [CYL=n] [HEAD=n] [MODE=n]` | also: motor on, tacho rate, SETMFM, recalibration, seek; 450 ms captures (two revolutions) of the track in ten read modes: ISM MFM at setup `$28`, `$38`, `$20` with DD parameters, at `$28` with the HD parameters and with the parameters at entry, at `$28` restarted after each sector; IWM read at mode `$1F`, `$17`, `$0F`, `$07`; per capture bytes, mark bytes, `$A1` mark bytes, error register, first Amiga sector header with its header checksum or IBM ID; files S:Probe/Track_<cyl>_<head>_<capture>.bin (`MODE=n`: capture n only) | moves the drive; setup, parameter RAM and controller mode, restored; never writes, never ejects |
| `FLOPPY MOTOR TRACKS [MODE=n]` | the capture of `MODE=n` (1 by default) on cylinders 0-79, heads 0 and 1 | as above; Ctrl-C ends it |
| `SOUND` | sound chip registers, extension mixer state, `$804` bits per 1 ms while the FIFOs are fed with silence (all at once, 22254, 11127, 44509 bytes/s; extension mixer held), the four set-ups of the extension (tones of 440, 554, 659, 880 Hz) | tones; set-up 1 restored |
| `SERIAL [EXTLOOP]` | SCC read registers and baud rates, serial.device units, channel A internal loopback at 300-57600 baud (characters, errors, measured rate); `EXTLOOP`: the same through a loopback plug | channel A, only while serial.device unit 0 is closed; loader set-up restored |
| `TIMERS` | VIA1 T1 latch, VIA2 T2, the extension tick, timer.device E-clock, CIA TOD, DateStamp over 1 s of VIA1 T2; timer.device requests; clock chip against the system time | none |
| `ADB [SECS=n]` | Talk R3 of addresses 1-15 (handler IDs), then every Talk reply with data for n seconds (5 by default) | none |
| `SCSI [FILES] [WRITETEST=<drawer> WRITE] [SIZE=KB]` | per ID 0-6: INQUIRY (vendor-specific bytes), unit serial number, TEST UNIT READY, REQUEST SENSE in words, READ CAPACITY, MODE SENSE pages (geometry, caching, Apple page `$30`, BlueSCSI page `$31`), READ(10) rate at 512 bytes, 8 KB and 64 KB per command with errors and retries, CMD_READ rate; BlueSCSI Toolbox (after page `$31`): capabilities, device types, working drawer, debug flag, CD images | none; `FILES`: shared file count and list (the firmware creates its shared drawer when absent); `WRITETEST`: writes, reads back and deletes HWProbe.tmp in the drawer |
| `SCSI UNIT=id DEBUGLOG=0|1 NEXTCD=n WRITE` | Toolbox debug flag (`$D6`) and next CD image (`$D8`) of that ID | BlueSCSI settings |
| `DAYNA [SCAN]` | DaynaPORT by INQUIRY (Dayna or AmigaNET, type 3): MAC address and counters (`$09`), current Wi-Fi network, BSSID, RSSI, channel (`$1C`/04), scan state and results (`$1C`/02, 03); `SCAN`: a new scan (`$1C`/01); SANA-II view through daynaport.device (device query, station address, global and type statistics, online state) | `SCAN`: Wi-Fi scan; opening daynaport.device |
| `CACHE` | ALU loop, reads, writes and a copy timed on VIA1 T2: caches as found, data cache off, both off, the test buffer write-through and copyback | CACR and the buffer's page descriptors, restored |
| `CART` | handoff page, boot settings, INTENA/INTREQ/DMACON/ADKCON, custom register cells, both copper lists decoded, CIA cells, the extension's counters and state per part (blitter, renderer, MMU, CIAs, Paula, audio.device, serial.device, ADB, joystick layer, SCSI), RAM chunks and reserved ranges, MMU translation ranges; the RAM log to S:Probe/RAMLog.txt | none |
| `RAMLOG` | the RAM log ring to S:Probe/RAMLog.txt | none |
| `SYSTEM` | exec (tasks with stack use, libraries, devices, resources, interrupt vectors and servers, memory), DOS list, screens, ChipRevBits0, display database, Picasso96 boards and modes | none |
| `TEST [SIZE=KB]` | blitter patterns against a reference (copy, descending copy, minterm, fills, five lines), copper COPER timing (native display only), CIA timers against VIA1 T2, audio.device tone, Paula DMA tone with its interrupt rate, channel A loopback, free fast RAM test, SCSI read verify (two reads, READ(10) against CMD_READ) | tones; COP2LC restored; serial as SERIAL |
| `SOFTWARE` | resident modules (address, version, priority, owner), trap and exception code of every task, the CPU vectors through the vector layer (CPU table and Amiga table, owner of each slot), memory lists with free-chunk sizes, the crash report log | none |
| `REPORTS` | the report table and the Mac profile, diagnostics and crash report files of the boot disk, copied into S:Probe (text with LF line ends) | none |
| `SNAPSHOT` | levels 1 and 2 as recorded on the boot disk, then SYSTEM, SOFTWARE, CART, CPU, REGS ALL, TIMERS, ADB, SCSI, DAYNA and FLOPPY (no motor); also written to Snapshot.txt on the HFS partition ("Machine reports") | Snapshot.txt on the boot disk |
| `PROFILE [ALWAYS\|KEY] [WRITE]` | when stage 2 collects the Mac profile: at every Mac startup or with P held | `WRITE`: the report table's flag |
| `VALIDATE [WRITE] [KEYS=n] [POWEROFF] [PENDING]` | the Full Check's AmigaOS part ("Full check"): one PASS / FAIL / CHECK line per item with the measured value and the expected range, into S:Probe/Validate.txt and slot 1 of Full check.txt; the Mac part appended as recorded | `WRITE`: the scratch area; `POWEROFF`: switches the Mac off |
| `ALL [FLOPPY]` | SYSTEM, CART, CPU, REGS ALL, TIMERS, SOUND, SERIAL, ADB, SCSI, DAYNA, FLOPPY, CACHE, TEST in S:Probe/All.txt, then RAMLOG; `FLOPPY` adds the floppy motor, seek and reads | as the sets |

Switches: `WRITE` (monitor writes, Toolbox settings, file write test, PROFILE), `FORCE` (Toolbox commands
without page `$31`), `TO=<file>`, `QUIET`, `UNIT=<id>`, `SIZE=<KB>`, `SECS=<n>`, `CYL=<n>`, `HEAD=<n>`, `MODE=<n>`, `TRACKS`;
VALIDATE: `KEYS=<n>` (key window, 10 s), `POWEROFF`, `PENDING` (only when stage 2 ran the Mac part at this Mac
startup: HWINFO[22] bit 2, cleared; bench/hwprobe/install.py puts `C:HWProbe VALIDATE PENDING` into
S:User-Startup).

The extension state comes from its diagnostic table (cart/diag.h; address in RTGINFO[15]): numbered
cells only, the labels are in the probe's string table. ADB requests go through the extension's
one-shot request byte; the replies come from its transaction log (cart/adb.c), so the probe never
drives the VIA1 shift register itself. Reports hold numbers as read: under qemu the floppy status lines,
the SCC loopback rate, the cache timings and the sound chip status bits do not show Quadra 800 behaviour.

## Machine reports

Three levels record the connected Mac into files on the HFS partition of the boot disk, which Mac OS
and the host read without AmigaOS: hardware faults, software faults and parts for the build are
traced on a machine that does not reach AmigaOS as well as under it.

| Level | Written by | When | Files on the HFS partition |
|---|---|---|---|
| 1: Mac profile | stage 2 under the Mac ROM (s2prof.c), through the ROM File Manager | P held at the Mac startup or during the 3 s countdown; every Mac startup when the report table's flag is set | Mac profile.txt, Mac profile.bin |
| 2: crash capture | Kickstart extension (cart/crash.c), block writes straight to the 53C96 | every exception that ends a program or the system, every dead-end Alert() | Crash report.txt, Crash report.bin |
| 2: diagnostic run | Kickstart extension (cart/diagrun.c), before DOS | Early Startup Control ▸ Hardware Diagnostic... | Diagnostics.txt, Diagnostics.bin |
| 3: snapshot | HWProbe under AmigaOS | `HWProbe SNAPSHOT` | Snapshot.txt (and S:Probe/Snapshot.txt) |
| Full check, Mac part | the hardware test program (hwtest/check.c) under the Mac ROM | F held at the Mac startup; Early Startup Control ▸ Full Check... | Full check.txt, slot 0 |
| Full check, AmigaOS part | HWProbe under AmigaOS | `HWProbe VALIDATE` | Full check.txt, slot 1 (and S:Probe/Validate.txt) |
| hardware test | the hardware test program (hwtest/), without AmigaOS | D held at the Mac startup | Hardware test.txt |

Files. mkimage.py reserves the nine files (contiguous, fixed length) and writes their table into the
block before the boot settings block (report.h: magic `RPTT`, flags (bit 0 Mac profile at every
startup, bit 1 Full Check at the next startup), the scratch area (1024 blocks of the AOS31_Payload
partition, written only by the write tests of VALIDATE WRITE and the hardware test), then per file its
first block, block count, slots, kind and name). No writer changes a file's length, so its blocks stay where the
table says, and the Kickstart extension and HWProbe write them by block. Text files are Mac text (CR
line ends, type TEXT, creator ttxt), padded with spaces; their first line names the level, sections
start with `== Name ==`. A .bin file holds a 16-byte header (`MPRF`, `CRSD` or `DIAG`, version 1,
bytes used) and records: tag (4 bytes), length (4 bytes), data padded to a long; `END ` ends.

Level 1 (Mac profile). Boot blocks run before the file system is set up (the ROM reads them through
the driver), so stage 2 calls InitFS and MountVol as the System's boot blocks do (Boot1.a), writes the
two files and unmounts the volume again. Sections: Machine (Gestalt machine type, processor, FPU,
MMU, RAM, Mac clock, the key or the flag that started it), Gestalt (36 selectors, "selector not
defined" where the ROM has none), ROM (base, version, size, stored and calculated checksum), Low
memory, Slots (sInfo record and declaration ROM format header of slots 0 and 9-14), sResources (every
sResource, disabled ones too: type, name, driver, hwDevId, flags, minor and major base), Video modes
(each mode of each video sResource), PRAM (256 bytes), ADB devices (the ADB Manager's table), SCSI bus
(INQUIRY, TEST UNIT READY, READ CAPACITY per ID). Records: `GEST`, `ROMH` (ROM header), `ROMC`,
`LOWM` ($0000-$1FFF), `SINF`, `FHDR`, `SRSC`, `VPB `, `PRAM`, `ADB `, `INQ `. The setting:
`HWProbe PROFILE ALWAYS WRITE` (or `KEY`), or `mkimage.py --profile-always`.

Level 2 (crash capture). An exception is recorded when it reaches exec's handler and the task's
trap code ends the task (exec's default, a dead-end alert, or dos.library's "Software Failure"
requester, both in the ROM) or the CPU was in supervisor mode; a program's own trap handler may
resume, so its exceptions are not recorded. Alert() through its vector is recorded when it is a dead
end, unless it repeats the exception just recorded. One entry: Event (vector or alert number, SR, PC,
frame format, access address and SSW), Task (name, CLI command, state, stack, trap code, nesting),
Registers, Segment (program and hunk with offset, a Kickstart module by RomTag, the Kickstart
extension, or the nearest library), Code, Stack, Machine (VBR, CACR, TC, the Amiga table's handler),
RAM log tail; records `HEAD`, `FRAM`, `TASK`, `REGS`, `CODE` (PC ± 256), `STAK` (4 KB), `BLOG`.
The entry goes into the next of 8 slots (entry numbers count up; the oldest slot is reused). The
blocks are written at once when no request holds macscsi.device's semaphore; otherwise the record
waits in RAM outside the image (link.ld crash_buf, kept by ColdReboot and by the reset of a dead-end
alert) and the VIA1 tick writes it when the bus is free, after 10 s by force (the holder is taken as
dead), or at the next start; the entry says which.

Level 2 (diagnostic run). Early Startup Control ▸ Hardware Diagnostic... runs, without DOS:
Hand-off (HWINFO), CPU and MMU registers, Mac chips (SCC RR0, VIA1/VIA2 registers and timer 2, sound
chip version), Memory list (free chunks by size), RAM test (the largest free fast RAM block, up to
8 MB: address in address, $AAAAAAAA, $55555555, caches pushed in between), Timer (VIA1 ticks per
second), ADB (shift register interrupts), SCSI bus, Resident modules, Diagnostic table (every cell
of cart/diag.h by id), Crash report entries, RAM log, Summary. The page lists each part as Working,
Defective or Not Present, and the report as Saved or Not Saved. Records: `HWIN`, `RTGI`, `CPU `,
`VIA1`, `VIA2`, `MEML`, `RAMT`, `TIME`, `INQ `, `RESM`, `DXCE`, `BLOG` (the whole ring).

Level 3 (HWProbe). `SOFTWARE`, `REPORTS`, `SNAPSHOT` and `PROFILE` ("Hardware probe" above).

Reading the files:

    python3 -I reports.py <image>                          # the table
    python3 -I reports.py <image> --show "Mac profile.txt"  # a text file (LF line ends)
    python3 -I reports.py <image> --crash                  # crash entries, oldest first, records decoded
    python3 -I reports.py <image> --dump "Diagnostics.bin" # the records of a .bin file
    python3 -I reports.py <image> --extract <dir>          # every file
    python3 -I reports.py <image> --summary                # the Full Check and hardware test items as a table

`<image>`: out/HD00_512.hda after a qemu run, or the BlueSCSI image file (HD00_512.hda) from the SD
card. hfsutils: `dd if=<image> of=hfs.img bs=512 skip=96 count=8192`, `hmount hfs.img`,
`hcopy -t ":Mac profile.txt" -`. On a Mac: the files on the HFS volume of the boot disk.

Floppy research. An AmigaDOS track is MFM at 250 kbit/s on a drive turning at 300 rpm: 6250 MFM
words per revolution and 11 sectors of 544 words. Each sector opens with the sync `$4489 $4489`, the
IBM MFM address mark `$A1` with a missing clock bit. The SuperDrive turns at 300 rpm in MFM mode, and
the ISM reads and flags this mark (SWIM Chip User's Reference). The ISM starts a read after 64 minimum
cells followed by a mark. An Amiga sector has 16 minimum cells before its sync, and the track gap
has more. Captures 1-3 of `FLOPPY MOTOR` show whether a read started before the gap keeps byte frame
through the following sectors, and capture 6 whether the short sector preamble resynchronises it.
The IWM read path returns groups of 8 cells from a 1 cell and drops the zero cells between them;
captures 7-10 hold the VIA1 T2 time of each byte. `python3 -I bench/hwprobe/mfmscan.py [--adf FILE]
[--out FILE] FILE...` decodes Amiga and IBM sectors from the capture files and from raw MFM bit
streams; `bench/hwprobe/test_mfmscan.py` is its self test on synthetic tracks. Under qemu the SWIM
has register sets only, and every capture is empty.

Under qemu: the Mac profile, the crash capture, the diagnostic run, the snapshot, both Full Check
parts and the hardware test run as on the Mac (tests profile, crash, diag, snapshot, fullcheck, validate,
hwtest); the VIA1 tick runs slower than 3917 Hz there, and the
floppy captures, the SCC and the sound chip timing show no Quadra 800 behaviour.

## Full check

Every check that needs the real machine, in one run; read-only unless a switch says otherwise. Each
item is one line: PASS, FAIL or CHECK (to be judged by the user, or not measurable here), the measured
value and the expected range. The report is Full check.txt on the HFS partition ("Machine reports"):
slot 0 the Mac part, slot 1 the AmigaOS part; `reports.py <image> --summary` prints both as a table.

| Started by | Mac part (before AmigaOS) | AmigaOS part |
|---|---|---|
| F held at the Mac startup | stage 2 loads the hardware test program (hwtest/check.c) and goes on to AmigaOS afterwards | `C:HWProbe VALIDATE PENDING` in S:User-Startup runs it at that startup |
| Early Startup Control ▸ Full Check... ▸ Restart | the report table's one-shot flag; the Mac restarts through its ROM and stage 2 runs the Mac part | as above |
| `HWProbe VALIDATE` from a Shell | as last recorded (appended to S:Probe/Validate.txt) | at once |

Mac part (hwtest/check.c, under the Mac ROM): machine, processor, FPU and MMU (Gestalt), ROM checksum,
RAM layout (stage 2's PTESTR chunks against Gestalt 'ram '), MemTop, VIA1 clock against the clock
chip's one-second edges, clock chip running and its year (battery), parameter RAM validity (NuMc, SPValid
$A8, its sum), soft power off (Gestalt 'hdwr' bit 19), sound chip version, video mode, monitor sense
lines (DAFB $F980001C), the driver's modes and depths, video RAM, ADB keyboard and mouse (ADB
Manager), SCSI bus, floppy controller, drive and disk (DD, HD), Ethernet address PROM and SONIC
revision, slot declaration ROM CRCs.

AmigaOS part (bench/hwprobe/validate.c): RAM layout and exec's memory lists; against the clock chip
over SECS seconds (5): VIA1 clock, the extension's VIA1 tick (3917 Hz), E-clock, CIA-A TOD, system time
drift, and CIA-B TOD within a frame; the cost of one trapped custom-chip write (INTENA written with 0),
frame rate and renderer frame time; data cache speed with copyback, write-through and off; sound chip
status bits and FIFO rate, the tones of the four sound set-ups (440, 554, 659, 880 Hz), left only, right
only, audio.device and Paula's interrupt rate; per SCC port the baud timing at 9600, the loopback plug,
an external clock on HSKi/GPi (line changes, as MIDI interfaces drive them); ADB keyboard and mouse,
a key window (KEYS=, 10 s: F11, Shift, Control, Option pressed and released) for key-up loss and F11
(Left Amiga); display mode, sense lines, Picasso96 depths; SCSI read rate per disk, BlueSCSI Toolbox
(page $31) and its error counter log pages, the scratch area write rate (WRITE), the DaynaPORT Wi-Fi
link (network, RSSI); floppy controller, drive, disk, motor speed from the index (SETMFM), recalibration
and seek, a track 0 capture; trackloader timing on DF0: (index period and first raw read through
trackdisk.device); Ethernet PROM; soft power off (POWEROFF switches the Mac off after the report).

The Mac restart (Full Check..., and the hardware test's end) jumps to ROMBase + $0A as ShutDownMgr.a's
ShutRestart does, with caches, MMU and transparent translation off and VBR 0. The ROM's restart code takes
exceptions through low memory, so the Mac ROM's vectors go back to $0 first: stage 2's takeover keeps
them at $F7FC00 (hwctx.h ROMVEC_ADDR), the hardware test keeps its own copy. VIA1 PB6 is set back to the
Mac interrupt mapping, and one PTEST clears qemu's fault status word (qemu keeps the ATC bit of an
earlier MMU fault for later bus errors, which the ROM's slot probing then misreads).

## Hardware test

A Mac hardware tester that needs neither AmigaOS nor the Kickstart extension: hwtest/, held D at the
Mac startup. mkimage.py puts its image (hwtest/mkimg.py: header, code, relocations) after the payload
in the AOS31_Payload partition; stage 2 reads it from there only when it is asked for, relocates it in
its payload buffer and calls it (hwctx.h), so stage 1, the cartridge and normal starts do not grow.

    make                          # out/hwtest/hwtest.img, in out/HD00_512.hda
    make HTFLAGS=-DHT_ONLY=0x3FFF O=out/htq   # test build: part-2 tests by bit (hwtest/main.c), RAM left out

Start screen: Return starts at once (after 10 s by itself); W adds the floppy write test, and S then
confirms the disk in the drive as a scratch disk. Part 1, under the Mac ROM: video test patterns (colour
bars, grid, grey ramp, read back) in each depth of the current mode family through the video driver, the
video items, FPU results against host-computed tables (FADD, FMUL, FDIV, FSQRT, FSIN, FCOS, FTAN, FATAN,
FETOX, FLOGN, FTWOTOX, FASIN; the transcendental ones through the ROM's FPSP, 4 ulp), the parameter RAM
through ReadXPRam, slot declaration ROM CRCs. Part 2, the ROM left (IPL 7, the test's vector table,
MMU off, I/O non-cachable through DTT0/DTT1, data cache off): video RAM March C-; integer instructions
(MULU.L/MULS.L/DIVU.L/DIVS.L 64-bit, bit fields, ABCD/SBCD, CAS, MOVE16, ADDX, CMP2); MMU table walk
(own tables, PTESTR, an invalid and a write-protected page, U and M bits); instruction and data cache
coherency (CPUSHL, CINVL through a copyback and a non-cachable alias) and cache speed; VIA1/VIA2
registers, VIA2 timer 1, VIA1 timer 2; per SCC port register read-back, internal loopback at 9600,
38400, 57600 baud with the measured rate, a loopback plug, an external clock; sound chip registers and
FIFO rate, 440 Hz on the left only, 880 Hz on the right only, sound input (Gestalt: present or not; the
level is not measured: no record interface of the sound chip is known); the clock chip and parameter RAM
read directly (VIA1 serial lines) against the ROM's view; ADB Talk R3 of addresses 1-15 (polled VIA1
shift register); 53C96 registers, bus scan, selection timeout of a free ID, INQUIRY with parity
checking, read rate, the scratch area write test; floppy controller parameter RAM, drive, disk, motor
speed, recalibration, seek, track 0 capture, the write test on cylinder 79 (only with W and S); SONIC
PROM and MAC loopback; slot ROMs read again; per RAM bank (stage 2's chunks, the payload buffer left
out) data lines, address lines and March C- with two backgrounds, the RAM left zero. Results on the
screen, on both serial ports (9600 8N1) and in Hardware test.txt (written through the 53C96); a key or
the mouse button then restarts the Mac.

qemu (q800, 11.1): every part runs. Not modelled there, so these items fail or stay unmeasured: cache
timing (no cache), the SCC baud rates (characters move at once) and RR15, the 53C96 selection timeout,
the floppy drive (register sets only: no motor, index or data), slot cards (slot 0 only, without a CRC
in its format block), sound input, MMU used and modified bits, the VIA1 tick rate (about 2700 Hz), the
custom-chip write trap's speed, Quadra 800 SCSI rates. The sound chip, the SONIC loopback, ADB, the clock
chip, parameter RAM, video modes and patterns, CPU, FPU, MMU walk and RAM tests behave as on the Mac.

## Bench

The same image on qemu with the real ROM:

    qemu-system-m68k -M q800 -m 32 -bios "<Quadra 800 ROM F1ACAD13>" \
      -device scsi-hd,scsi-id=0,drive=hd0 -drive if=none,id=hd0,file=out/HD00_512.hda,format=raw,snapshot=on \
      -serial file:A.log -serial file:B.log -display cocoa

Runs are in runs/ (drive.py layout).

Serial: cart/devices/serial.c is serial.device (unit 0 = modem port; unit 1 = printer port when the
debug console is off; the HWINFO[48] boot-selector word is described there). Test: `make sertest`,
copy out/sertest to the Workbench disk and run it, then on the host
`python3 bench/sertest_host.py tcp:127.0.0.1:PORT` (qemu: `-chardev socket,id=sa,host=127.0.0.1,port=PORT,server=on,wait=off
-serial chardev:sa -serial file:B.log`) or `python3 bench/sertest_host.py /dev/cu.usbserial-X` (a
serial adapter on the Mac's modem port, 9600 8N1).
