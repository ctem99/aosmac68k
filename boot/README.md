# boot/: real-Mac boot image (BlueSCSI)

Builds out/HD00_512.hda, an Apple Partition Map disk that a 68040 Mac ROM boots from SCSI. Its boot
blocks load stock Kickstart 3.1 (40.063) plus the aosmac68k cartridge and hand the machine to
exec (DESIGN.md D3, D4).

| Step | What runs | Source |
|---|---|---|
| ROM | Loads the driver partition (the disk driver, macdrv/macdrv.S) and runs the boot blocks of the Apple_HFS partition through it; when they return, goes on to the next startup device | Mac ROM (SuperMario StartBoot.a, SCSIBoot.a) |
| stage 1 | Boot blocks: NewPtr, READ CAPACITY(10) of the boot drive (2048-byte CD blocks served as 512), SCSI READ(10) of the payload (SCSI Manager, EMILE method); when that fails, stage 2 alone from the invisible file "Loader" of the HFS volume through the boot drive's driver; JSR to stage 2, return to the ROM when it returns | stage1.S |
| gate | 68000 code, first in stage 2: the model (Gestalt or the ROM checksum), CPU, MMU and ROM checksum from low memory, the ROM header and Gestalt. Supported family: 32-bit addressing set (PRAM, restart) when needed, then stage 2 goes on. Any other Mac or emulator: message on the screen, Mac profile when asked, return to the ROM ("Other Macs") | gate.c, stage2.S |
| stage 2 | Serial banner and machine facts, PTEST identity checks, physical RAM chunks (PTESTR per page, HWINFO[24..40]), memory layout and boot tables (memmap.h), CLUT, then takeover: interrupts off, VIA1/VIA2 quiet, GLUE A/UX mapping, caches and MMU off, copy into the block, MMU on, jump $F800D2 | stage2.c, stage2.S, memmap.h |
| trackdisk.device | Floppy drives DF0:-DF3: on ADF images in RAM, the drive lines and Paula's disk DMA for trackloaders (see "Floppy drives") | cart/floppy/ |
| macscsi.device | Second RomTag in the cartridge: 53C96 driver (block data by blind transfer, the rest polled), device task, mounts "DOS" disks as DHn for booting; CD-ROM units (unit 7 = first CD-ROM drive) for a CD filesystem | cart/scsi.c |
| cartridge | $F00000: virtual ECS/CIA (VIA1 T1 tick, T2 real-time clock), 040 MMU tables of the memory layout (memmap.h), all fast RAM of the layout on exec's list, custom-page write trap through the 040 MMU, blitter, copper interpreter and renderer, diagnostics (exceptions, Alert(), Mac interrupts, 5 s heartbeat) | cart/ (vecs.c, chip.c, cart.S) |

## Build

    make            # needs m68k-elf-gcc/binutils and hfsutils (hformat); AGA chip set (Alice/Lisa)
    make ocs        # the same with the OCS chip set: out/ocs/HD00_512.hda, out/ocs/vecs.elf

- The driver partition (blocks 64-95) holds out/macdrv.bin, the disk driver ("Disk driver" below), as
  the "Macintosh" Apple_Driver. `make DRIVER=<disk image>` copies the driver partition of a disk image
  instead (DONOR = the A/UX 3.1 disk in resources/os/hddump/appleaux/AUX31, the driver of earlier builds).
- Stage 2 must be position independent. The Makefile links it at two addresses and the two
  binaries must be identical.

## Use

- Requirements: a Quadra 800, Quadra 610 or 650, or Centris 610 or 650 (Gestalt machine types 35, 53, 36, 52,
  30), at least 8 MB of RAM (chip RAM, the 1 MB block and fast RAM; see "Memory layout"). Every other Mac
  stops cleanly ("Other Macs").
- File name: HD00_512.hda = SCSI ID 0, LUN 0, 512-byte sectors (BlueSCSI naming).
- Leave the floppy drive empty.
- If the Mac is in 24-bit mode, the gate sets 32-bit addressing in PRAM ($8A |= 5, as EMILE does)
  and restarts once (ROMBase+$90); only on the supported family.
- Serial: 9600 8N1, the same text on both mini-DIN-8 ports (modem = SCC A, printer = SCC B).
- Screen: stage 2 paints black bands near the top as it progresses (1: screen found, 2: checks
  passed, 3: takeover; a fourth band below them: Mac profile written, "Machine reports"). A failed
  precondition (less than 8 MB of RAM, a memory map without identity-mapped RAM, a damaged payload)
  shows a message box ("Not started: Kickstart (...)"); the Mac then starts from its next disk and
  serial says why.
- Keys held at the Mac startup or during stage 2's 3 s countdown: P the Mac profile ("Machine
  reports"), F the Full Check's Mac part ("Full check"), D the hardware test ("Hardware test").

## Other Macs

The disk is safe on every 68k Mac and emulator that starts from it. The gate (gate.c) runs before any
68020 instruction and before any hardware access: it reads low memory, the ROM and Gestalt (only where
the ROM has the trap), and writes RAM and the frame buffer the ROM set up. On a machine outside the
supported family it draws, in Kickstart's topaz 8 (fontgen.py), a box in the middle of the screen:

    Macintosh IIci is not supported yet.
    Startup continues with the next disk.

A third line, "The ROM differs from its checksum.", appears where the ROM in memory does not match its
checksum (an emulator that patches the ROM). With P held at the Mac startup or the report table's flag
set, the Mac profile is written first ("Machine reports"; 68000 code as well). The message stays 5 s, or
until a key or the mouse button goes down (KeyMap, MBState); then the boot blocks return to the ROM, which gives up this disk (no System file on its HFS volume) and starts from the next startup
device, as with a disk that does not start.

- Frame buffer: MainDevice's PixMap with Color QuickDraw, else ScrnBase. In 24-bit mode the address is
  drawn through its low 24 bits when they lie above 24-bit RAM (SE/30, Classic II, IIci, IIcx, IIsi, LC
  II: QuickDraw's own 24-bit address), through the slot's 24-bit window for $Fs000000-$Fs0FFFFF (Quadra
  700/900/950, IIfx), and otherwise after _SwapMMUMode to 32-bit with interrupts off, back to 24-bit
  before the wait.
- Model name: Gestalt machine type (gate.c table), or the ROM checksum on ROMs without Gestalt
  (Plus, SE, Classic, II, IIx/IIcx/SE/30, Portable).
- Stage 1 fallback: when the SCSI Manager read of the payload fails (an emulator without SCSI, a disk
  on another bus), stage 1 reads only stage 2 from "Loader" through the boot drive's driver; on the
  supported family the gate then shows "Not read: Kickstart (SCSI Manager error n)." with n: 101
  NewPtr, 102 SCSIGet, 103 SCSISelect, 104 SCSI command/read, 105 SCSI status, 106 payload magic.
- Status for test beds: ApplScratch $A78 holds 'S1' and stage 1's error, then 'S2' and the gate's
  status (1 identified, 2 supported, 3 restart for 32-bit addressing, 4 message, 5 Kickstart not read,
  6 returned, 7 returned with the Mac profile, 8 precondition failed, 9 takeover); $A7C the Gestalt
  machine type ($FFFFFFFF without Gestalt), $A80 CPUFlag and the ROM version word.
- Results per model: tests/models.py ("Test suite") and analysis/machines.md section 6.4.

## Disk driver

macdrv/macdrv.S (out/macdrv.bin, 1214 bytes) is the driver in the driver partition. The Mac ROM loads it
from the boot disk and from every other disk whose map names it, and the ROM, stage 2's Mac profile and
Mac OS read and write the disk's Apple_HFS partition through it.

- Entry (SuperMario OS/SCSIMgr/SCSIBoot.a OpenIt, OS/SCSIMgr4pt3/BootItt.c LoadDriver): an old-style
  "Apple_Driver" named "Macintosh", entered at its first byte with D5 = SCSI ID and A0 = the first
  Apple_HFS map entry. The Plus ROM passes the map's first entry instead (its buffer of block 1): an entry of
  another type makes the driver read the map (blocks 1 to pmMapBlkCnt) for the first Apple_HFS entry. Its
  checksum is in the map entry (pmBootSize, pmBootCksum; mkimage.py drv_checksum). Assembled for the 68000
  (the Plus, SE and Classic ROMs enter it too).
- Installation: _DrvrInstall at refNum ~(32 + ID), the DCE pointing at the driver in the system heap,
  opened; the HFS partition added to the drive queue (_AddDrive) with a drive number above every one in
  use (at least 5), write protected on a CD-ROM drive (INQUIRY peripheral type 5).
- Block size: READ CAPACITY(10). Drives with 1024-, 2048- or 4096-byte blocks (CD-ROM, magneto-optical)
  are served in 512-byte blocks: whole blocks straight to the caller's buffer, parts of a block through a
  bounce buffer (a write reads, changes and writes back the block). The map entry the ROM passes is in the
  drive's own blocks.
- Transfers: READ(10)/WRITE(10) of up to 128 logical blocks per command; SCSIRBlind/SCSIWBlind with a
  transfer instruction block of one scInc per logical block and scLoop, so the SCSI Manager waits for the
  target at every block boundary. A failing blind transfer switches the drive to SCSIRead/SCSIWrite, with
  one scInc of the whole count. The Plus ROM ($0075) gets polled transfers from the start: the Plus has no
  blind-transfer handshake, and in MAME's macplus a blind read loses a byte at the block boundary and the
  polled scLoop ends one byte short.
  CHECK CONDITION: REQUEST SENSE, then the command again (3 attempts).
- Device Manager calls: Prime (read, write; 512-byte aligned positions and counts), Control killIO,
  Status drvStsCode; everything else answers controlErr/statusErr.

Measured against the A/UX 3.1 driver (qemu 11.1.2, Quadra 800 ROM, 64 MB; two runs each;
`make S2FLAGS=-DDRVBENCH O=out/drvbench`: stage 2 reads the HFS partition through the boot drive's
driver, timed with Ticks):

| | A/UX 3.1 driver | macdrv |
|---|---|---|
| Size | 4994 bytes (10 blocks) | 1052 bytes (3 blocks) |
| Mac startup to stage 2 (Ticks) | 39 | 39 |
| Reads of 64 KB (16 MB) | 2254-2313 KB/s | 4915-5067 KB/s |
| Reads of 512 bytes (1 MB) | 1204-1228 KB/s | 1498-1536 KB/s |

macdrv with polled transfers (SCSIRead) reads 2254 KB/s in 64 KB requests and 1059 KB/s in 512-byte
requests: the A/UX driver's figures match polled transfers. Not measured on a Quadra 800.

## Install CD

mkcd.py builds the install CD (the install CD route of LATER.md, "Distribution"): an image with an Apple
partition map that a 68040 Mac boots like a Mac OS CD, and one read-only AmigaOS partition per system,
each sized to its files. It needs amitools (the venv python) and a build of the boot pieces:

    make RELEASE=1 cd CD_ADFS=<drawer of the six ADFs> [CD_ADVSP=<volume image>] [CD_OS39=<volume image>]
    # = <venv>/python -I mkcd.py --build out/release --out out/release/Install.iso --adfs ... --scan

Python callers (the host tool): `mkcd.build_cd(out, build, ks, systems, work, adfs=..., images={...},
installer=...)` returns the layout; `mkcd.repack()` makes a volume of a system's used size.

| Offset | Contents |
|---|---|
| 0 | driver descriptor map: sbBlkSize 512, one driver at block 64 |
| 512 | partition map of 512-byte blocks, entries 1-3: map, driver (block 64), Apple_HFS |
| 2048 | partition map of 2048-byte blocks, entry k at byte 2048 k (up to 15): map, driver (block 64), Apple_HFS, AOS31_Payload, one AOS31_FFS per system |
| 32768 | the driver at 512-byte block 64 |
| 131072 | the driver at 2048-byte block 64 |
| 163840 | Apple_HFS boot volume (4 MB, boot blocks = stage 1), then the payload and the AmigaOS partitions, each on a 2048-byte block |

- The ROM reads ddSize blocks of sbBlkSize bytes from block ddBlock in the drive's own blocks and drops
  the rest of a larger block (SCSIBoot.a SRead ignores SCSIComplete's phase error, BootItt.c ScRead the
  data run error), and reads the map at the drive's own block numbers. So a drive with 2048-byte blocks
  finds the driver at byte 131072 and the map of 2048-byte blocks, a drive set to 512-byte blocks the
  driver at byte 32768 and the map of 512-byte blocks: CD-ROM drives of any make boot it, as do Apple's.
- Stage 1 reads the drive's block size with READ CAPACITY(10) and the payload in whole logical blocks;
  stage 2 reads the settings and report table blocks as 512-byte parts of a logical block (bootcfg.c
  blk512). On the CD nothing can be saved: Save of the Early Startup Control and the machine reports
  answer as for a write-protected disk.
- macscsi.device reads the map of 2048-byte blocks on a CD-ROM drive (on a disk: the drive's own blocks)
  and mounts every AOS31_FFS partition with 512-byte blocks; requests of 512-byte blocks on a drive with
  larger blocks go through a bounce buffer (scsi.c rw512). The partitions of the boot CD are mounted first,
  so DH0:, the install system, boots.
- Systems: Workbench 3.1 installed from the six ADFs (tools/wb31_hdf_install.py, as on the test volume),
  ClassicWB ADVSP and ClassicWB OS 3.9 from volume images (volume name System). Each gets Picasso96 2.0
  with the build's Mac.card, ShutDown and Floppy; Workbench 3.1 also the CD filesystems and
  diskimage.device. The install system is Workbench 3.1 with the drawer Install (the installer, Mac Boot,
  Systems) and the installer in WBStartup (tool type DONOTWAIT). Every partition is the system copied file
  by file (amitools Repacker: names, protection bits, comments and dates) into a volume of its used size
  plus 1 % and 256 blocks, in whole MB.
- AmigaOS partitions start on a whole MB and have a size in whole MB: macscsi.device mounts every
  partition with cylinders of the largest power of two up to 2048 blocks that divides its start and size
  (tracks of up to 32 blocks), and FFS of Kickstart 3.1 takes at most 65535 cylinders (fs/init.asm
  multiplies the cylinder count with MULU.W: a 640 MB partition with 16-block cylinders has 78096 of them
  and reads as "Not a DOS disk").
- `--wb31 <volume image>` takes an installed Workbench 3.1 instead of the ADFs (tests); `--autorun <args>`
  makes the install system run `Install <args>` from S:User-Startup with its output on SER: (tests).
- `--scan` runs the trace scan (tests/scan.py) on the CD up to the first ClassicWB partition: the
  ClassicWB file trees carry third-party text that the word list matches (Directory Opus, the gcc guides,
  source code), 6266 hits in the trees of the test build, none in the boot pieces, the install system or
  Workbench 3.1.

Size (release build, the test inputs):

| Partition | MB |
|---|---|
| Maps, driver, HFS boot volume, payload | 5.2 |
| Install | 10.5 |
| Workbench 3.1 | 5.2 |
| ClassicWB ADVSP | 133.2 |
| ClassicWB OS 3.9 | 640.7 |
| Total | 794.8 |

A 700 MB disc (703 MiB) holds everything except ClassicWB OS 3.9 (154.1 MB without it). With ClassicWB
OS 3.9 the image is 758.0 MiB: a CD image on the BlueSCSI (no size limit) or an 800 MB (90 minute) disc.

## Installer

Install (amiga/installer.c, `make installer`; on the CD SYS:Install/Install, started from WBStartup) puts
the systems of the CD on a disk:

- Window "Install": Disk: the disks of macscsi.device units 0-6 with 512-byte blocks (SCSI ID, INQUIRY
  name, size); a checkbox per system with Size (MB): and its files; Free:; Status:; Install... (requester
  "All data on SCSI ID n (name) is to be erased.", Install|Cancel) and Cancel. Default size: twice the
  files plus 100 MB, in 10 MB steps, for the systems that fit in order.
- Partitioning: the Mac part (SYS:Install/Mac Boot: driver descriptor map, partition map, driver, HFS
  boot volume, payload, as mkimage.py builds a boot disk) to blocks 0..; the map grown by one AOS31_FFS
  entry per system (named after the system), sbBlkCount set to the disk. The partitions start at the first
  1 MB boundary after the Mac part, each a whole number of MB, all below 4 GB (FFS of Kickstart 3.1 uses
  32-bit byte offsets). AmigaDOS devices of the disk as it was are inhibited first.
- Each partition: mounted as INSTn: (MakeDosNode, AddDosNode; the DosEnvec macscsi.device uses at boot),
  formatted (dos.library Format, FFS, the system's volume name), then
  `Copy <partition on the CD>: TO INSTn: ALL CLONE QUIET` (names, dates, protection bits, comments).
  The source partitions are found among the macscsi.device DOS devices by their first block (SYS:Install/
  Systems).
- Bootable: the Mac ROM loads the driver and stage 1 from the disk, and the first AmigaDOS partition
  boots (DH0:). The CD is to be removed (or the disk chosen in the Startup Disk control panel) before the
  restart; Restart in the last requester calls ColdReboot.
- Shell: `Install DISK=<SCSI ID> SYSTEMS=<n>[,<n>...] [SIZES=<MB>[,<MB>...]] [RESTART]` (SYSTEMS: lines
  of SYS:Install/Systems, 1 = the first; output in the Shell, return code 20 on a failure).
- Failures: `Not installed: <system> (<reason>)` in a requester or the Shell.

Tests in qemu (dev build with all three systems on the CD at SCSI ID 3, an empty disk at ID 0, Install DISK=0
SYSTEMS=n from S:User-Startup with the default size; then the disk alone; Workbench 3.1 on a 1 GB disk,
the others on 2 GB):

| System | Partition | Install (from the Mac startup) | The disk alone |
|---|---|---|---|
| Workbench 3.1 | 110 MB | 2 min, 5 MB copied | Workbench 3.1 with Picasso96 |
| ClassicWB ADVSP | 360 MB | 24 min, 133 MB copied | the Scalos desktop with Picasso96 |
| ClassicWB OS 3.9 | 1330 MB | 84 min, 633 MB copied | the ClassicWB OS 3.9 desktop with Picasso96 |

macscsi.device moves block data by blind transfer (cart/scsi.c esp_blind: the 53C96's pseudo-DMA port
at $50F10100, a wait for the target at every 512-byte boundary, as macdrv's SCSIRBlind/SCSIWBlind).
Odd lengths, phase changes, non-block devices and every other phase stay polled; a block command that
fails blind is sent again polled and the drive stays polled; HD_SCSICMD is sent once either way (blind
only for READ/WRITE (6), (10), (12) to a block device with scsi_Length equal to the blocks named).
Measured in qemu at 64 MB (polled, then blind): HWProbe SCSI READ(10) at 512 bytes 120-141 to 200-211 KB/s,
8 KB 232-268 to 1580 KB/s, 64 KB 255-291 to 2467-2659 KB/s, CMD_READ 64 KB 256-278 to 2479-2868 KB/s; the
cdinstall test (Workbench 3.1 from the CD, 512 MB disk) 111 s to 58-61 s from qemu start to the return
code, boot to the CD's DH0 9 s in both.

### OS 3.9

OS 3.9 itself is installed by its own installer from the OS 3.9 CD, as on an Amiga:

1. Install Workbench 3.1 with Install, on a partition with room for OS 3.9 (Size 300 MB or more).
2. Start that disk. Put the OS 3.9 CD in the CD-ROM drive (on a BlueSCSI: an image "CD3 <name>.iso"); it
   mounts as CD0: (cdfs/install.py: macscsi.device unit 7, the first CD-ROM drive).
3. Start the OS 3.9 installer in the drawer OS-Version3.9 of CD0: and choose the Workbench 3.1 partition
   as the target.
4. Restart. Picasso96 2.0 and Mac.card stay in LIBS:Picasso96 and DEVS:Monitors.

Not tested here: no OS 3.9 CD among the inputs.

## Keyboard and mouse (ADB)

Command = Right Amiga, Option = Alt, F11 = Left Amiga (ADB keyboards send one code for both
Command keys), Help = Help, Del (forward delete) = Del, F1-F10 and the keypad as on an Amiga.
Control-click = right mouse button; a second mouse button (two-button ADB mice, qemu) is the right
button too. `make KEYLOG=1 O=out/keylog` builds a test cartridge that logs every key and
mouse-button change on the console (cart/adb.c).

## CD-ROM

macscsi.device serves CD-ROM drives (peripheral device type 5) and mounts only the AOS31_FFS partitions
of a CD with an Apple partition map (the install CD, "Install CD" above); a CD filesystem mounts other
discs.

- Units: 0-6 = SCSI IDs; unit 7 = the first CD-ROM drive on the bus (lowest ID). Without a CD-ROM
  drive unit 7 opens as an empty drive, so a mounted CD0: stays empty and silent.
- Removable media: 2048-byte logical blocks from READ CAPACITY; medium state from TEST UNIT READY and
  the sense data; TD_CHANGENUM, TD_CHANGESTATE, TD_PROTSTATUS (CD-ROM: write protected), TD_EJECT
  (io_Length 1 = eject, 0 = load), TD_ADDCHANGEINT/TD_REMCHANGEINT (medium checked every 2 s while a
  change interrupt is registered), HD_SCSICMD with SCSIF_AUTOSENSE for audio/TOC commands. Blocks past
  the end of a disc read as zeros (CD filesystems read ahead in 32 KB chunks).
- Filesystem: `python3 -I cdfs/install.py <hdf>` puts the filesystem handler ("Filesystem handler" below)
  on a Workbench volume image as L:MacFileSystem with DEVS:DOSDrivers/CD0 (macscsi.device unit 7,
  Control = "LOWER", Activate = 1), mounted at every boot by the stock Startup-Sequence: ISO 9660 discs
  with Rock Ridge or Joliet names, HFS and HFS+ discs.
- `--amicdrom`: CD0 and MAC0-MAC3 with AmiCDROM 1.15 (Aminet disk/cdrom; ISO 9660, Rock Ridge, HFS) as
  L:cdrom-handler instead, for comparison.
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

## Mac volumes

macscsi.device scans the partition maps at boot: every Apple_HFS or Apple_HFSX partition with an HFS master
directory block or an HFS+ volume header, and every disk that is one bare volume, becomes a Mac partition
unit 8..15 (SCSI ID order, the boot disk first; listed on the serial console). A Mac partition unit is a
view of its disk whose block 1 is a one-entry partition map for that volume, so a handler that looks for
the first Apple_HFS entry finds each volume; it takes writes inside that volume only. cdfs/install.py
mounts units 8..11 as MAC0:..MAC3: with the filesystem handler (Control = "HFSFIRST"); units without a
volume stay empty. HFS volumes are read, and written when the mount entry has the WRITE option
(`cdfs/install.py <hdf> --write`); HFS+ volumes are read. HFS and HFS+ CD-ROMs mount on CD0:.

## Filesystem handler

L:MacFileSystem (macfs/, `make macfs`: out/macfs/MacFileSystem, 136 KB, loaded from the disk: nothing of it
is in the cartridge) is one AmigaDOS handler for CD-ROMs and Mac volumes on macscsi.device units (and on any
device with CMD_READ and TD_GETGEOMETRY: diskimage.device's ICD0:). It is built on ported code:

| Volume | Code | Access |
|---|---|---|
| HFS | libhfs of hfsutils 3.2.6 (Robert Leslie), macfs/libhfs/, with the fixes below | read, write (option) |
| HFS+, HFSX, HFS wrapper | the NetBSD HFS+ library (sys/fs/hfs/libhfs.c, Yevgeny Binder, Dieter Baron) as hfsfuse carries it, macfs/hfsplus/ | read |
| ISO 9660 | macfs/be_iso.c after FreeBSD stand/libsa/cd9660.c: Rock Ridge (NM with continuation areas, PX, TF, CL, RE, SL), the Amiga entry AS, Joliet | read |

macfs/vfs.c is the volume layer over the three (volume search, AmigaDOS paths, known objects, metadata
files), macfs/handler.c the packet side, macfs/libc.c the C library subset the ported code needs.

- Mount entry: FileSystem = L:MacFileSystem, Device, Unit, GlobVec = -1, Control = options:

  | Option | Effect |
  |---|---|
  | WRITE | HFS volumes take writes (a write-protected medium stays read only) |
  | HFSFIRST | HFS and HFS+ are looked for before ISO 9660 (the Mac side of a hybrid disc) |
  | LOWER | plain ISO 9660 names without a lower-case letter are shown in lower case |
  | NORR, NOJOLIET | Rock Ridge names, Joliet names not used |
  | PART=n | the n-th Apple_HFS partition of a disk opened by SCSI ID (units 0-6); 1 = the first |

- Volume search: the Apple partition map (512-byte or 2048-byte entries) or a bare volume for HFS and HFS+,
  the volume descriptors from sector 16 for ISO 9660. Names of an ISO 9660 disc: Rock Ridge when the root
  directory has NM entries; the ISO 9660 names as written when it has Amiga AS entries (Amiga mastering
  programs keep mixed-case names there); else Joliet; else ISO 9660 (without ";1").
- Names are shown in ISO Latin-1: Mac Roman (HFS), decomposed UTF-16 (HFS+), UCS-2 (Joliet), UTF-8 or ISO
  Latin-1 (Rock Ridge). A character without an ISO Latin-1 code gets a look-alike or "_", "/" and ":" in a
  name become "_"; such an object is found by its shown name. Names on an HFS volume: up to 31 characters,
  every one with a Mac Roman code (else "invalid component name").
- Mac attributes: the resource fork of a file "name" is the file "name.rsrc", not listed, found when no
  object of that name exists; on a writable HFS volume it is written the same way, and deleting it empties
  it. Type and creator are the comment "TTTT/CCCC" of a file without a comment of its own (none for
  "????/????"); a comment of that form set on a file (Filenote) sets type and creator, so Copy ... CLONE
  carries them between two such volumes. A resource fork is copied by its own name.
- AmigaDOS attributes: protection bits and comments are kept in UAE metadata files, one "_UAEFSDB.___" per
  directory in the form WinUAE writes on a volume without file streams (fsdb.cpp): 600-byte records of
  valid (1 byte), protection bits (4 bytes, big-endian), AmigaDOS name (257), name in the directory (257),
  comment (81). A record exists only for an object whose bits are not 0, whose comment is not empty or
  whose two names differ; the file is not listed and goes with the last record. Dates are the volume's own
  modification dates (1 s), as WinUAE takes them from the host. A written file loses its archive bit. A
  metadata file on a read-only volume (a WinUAE directory on a CD or an HFS+ volume) is read as well;
  an Amiga CD's Rock Ridge AS entries give protection bits and comments.
- Packets: locks, Examine, ExNext and ExAll (from a snapshot of the directory, so deleting while listing
  loses no entry), files (read, write, seek, SetFileSize, the lock and handle conversions, ChangeMode),
  delete, rename (across directories, case changes), CreateDir, SetProtect, SetComment, SetDate, Info,
  Relabel, Flush, Inhibit, notification (StartNotify on a file or a directory), ACTION_GET_DISK_FSSM.
  Links and record locks are not served.
- Medium changes: the volume leaves the DOS list with its medium; while locks refer to it, its entry stays
  and its locks are valid again when the same volume (name and creation date) returns. A symbolic link of a
  Rock Ridge disc is an empty file with its target in the comment.
- Writing HFS: changes are flushed within a second of a write and by Flush, Inhibit and ShutDown; a
  flushed volume is marked unmounted (drAtrb bit 8), so a medium taken away between two writes is clean.
  The last allocation block of a volume is not used (below).
- libhfs fixes (found by the random operation test and macOS fsck_hfs): a record that became the first of
  a B*-tree while splitting the first node got its new node's index record in front of record 0 (keys out
  of order, the new node's records unreachable: btree.c insertx); freed nodes and the nodes of a grown tree
  file are erased ("Unused node is not erased"); filStBlk and filRStBlk stay 0 ("Reserved fields in the
  catalog record have incorrect data"); the last allocation block is not given out, because fsck_hfs
  rejects an extent that ends at the volume's last block (dfalib/SVerify2.c ChkExtRec, "Invalid extent
  entry"); a rename reserves its catalog node first and puts the old record back when the new one is not
  inserted.
- Not covered: writing HFS+; files compressed by the Mac file system (decmpfs: an empty data fork); a
  journal with pending changes is not replayed (console line); ISO 9660 files of several extents (the
  first extent), High Sierra, UDF, sessions after the first; raw 2352-byte CD images.
- Tests: macfs/host/fstool (`make macfs-host`: out/macfs/fstool) runs the volume layer and the back ends
  on a disk image of the host: `fstool <image> [-o <options>] tree|cat|check|script|stress`. bench/fstest
  does the same through dos.library on the Amiga side: STRESS (random create, write, append, SetFileSize,
  rename, delete, CreateDir, SetProtection, SetComment, SetFileDate against a model in memory, every object
  verified at the end, a manifest written), TREE (every object with CRC-32, size, protection bits, date and
  comment), READ (timing), WAIT, NOTIFY. Suite tests cdfs and macvol ("Test suite").
- Write test: a round is a new HFS volume (hformat), some thousand random operations on it, then on the
  host fsck_hfs (the volume attached with hdiutil, not mounted), a listing by hfsutils, the manifest
  against the volume as machfs reads it (a Python HFS reader independent of libhfs: content, dates, and
  the metadata files' protection bits and comments) and against fstool. Rounds run with fstool on the
  host: 120 (3000 to 5000 operations each on volumes of 3, 4, 10 and 40 MB; the small ones run full some
  hundred times a round), every one clean. Rounds run in qemu with bench/fstest: 4 of 3000 operations on
  10 MB, 2 more of 3000 after the last change, and 5 of 4000 operations on 4 MB (500 to 660 writes into a
  full volume each), every one clean and with the same file and byte counts as the host's round of the
  same seed; the suite's macvol adds 600.
- Read test: images made by hdiutil (ISO 9660 with Joliet; HFS+ with a partition map, bare and journaled,
  HFSX; an HFS+ and ISO 9660 hybrid) and by xorriso (ISO 9660 level 1, Rock Ridge, Rock Ridge with
  Joliet, Joliet, a symbolic link) from one tree, every name, size and CRC-32 equal to the tree's, the
  resource fork included on HFS+; 26 disc images of the resource folders (AmigaOS 3.2 to 4.1, AROS, CD32
  titles, Mac OS 7.6 to 8.6 HFS discs and hybrids) read in full without an error.
- Speed against AmiCDROM 1.15 in qemu (-kernel bench, the same images, bench/fstest; two runs each):

  | Read | AmiCDROM 1.15 | Handler |
  |---|---|---|
  | ISO 9660 with Rock Ridge, a 24 MB file | 14.1 s, 12.3 s (1.7 to 2.0 MB/s) | 10.0 s, 9.4 s (2.4 to 2.6 MB/s) |
  | ISO 9660 with Rock Ridge, 323 files of 31.6 MB (TREE) | 42.8 s, 38.8 s | 16.9 s, 16.1 s |
  | HFS, a 24 MB file | 14.9 s, 13.5 s | 9.0 s, 8.7 s (2.7 MB/s) |
  | HFS, 323 files of 31.6 MB (TREE) | 48.1 s, 44.3 s | 16.5 s, 15.7 s |

  Writing HFS in qemu: 3000 random operations (5.6 MB of files left, about 30 MB written) in 220 to 290 s.

## Disk image files

`python3 -I diskimage/install.py <hdf>` (after cdfs/install.py) installs diskimage.device 52.35 (Aminet
disk/misc/diskimage.m68k-aos.tar.bz2): DEVS:diskimage.device and plugins, LIBS:z.library and
bzip2.library, C:MountDiskImage and C:MountHDF, and two entries mounted at boot, empty until an image is
inserted: IDF0: (unit 0, floppy-sized FFS images) and ICD0: (unit 4, CD images with the filesystem handler).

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
baud, MIDI Clock, Paula Serial: see "MIDI and the serial ports"). Use keeps them in the handoff page HWINFO; Boot ends with ColdReboot as before, which applies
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
- Settings block version 5 (bootcfg.h): [48] automatic mask, [49] Paula level, [50] their check sum
  (version 4), and [9] bits 16-20, MIDI Clock and Paula Serial (version 5). Versions 1-4 stay valid;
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
of that RAM by physical address, from the extension's own accounting (cart/vecs.c add_fast_ram, struct
mem_info): chip RAM, the block (Extension, MMU Tables, Handoff Block, Kickstart), fast RAM and fast RAM
not used, a frame buffer in RAM, RAM the MMU does not map. Memory choices:

| Choice | Fast RAM limit (HWINFO[18]) |
|---|---|
| Maximum (size) | all ($FFFFFFFF) |
| Two tiers | the largest power of two not above half, and not above a quarter, of the maximum; each at least 1 MB, equal tiers merged (64 MB of RAM: 16 MB and 8 MB; 20 MB: 4 MB and 2 MB) |
| Custom | the Custom Size slider: 512 KB steps below 4 MB, 1 MB steps above, the maximum as its last step |
| Chip Only | 0 |

Chip RAM (cycle gadget below the list; HWINFO[17] bits 29-31, settings block [14] bits 13-15):
Automatic (2 MB), 512 KB, 1 MB, 2 MB, 4 MB, 8 MB. Sizes that leave less than the 1 MB block and 1 MB
of fast RAM are ghosted. The next ColdReboot lays the memory out again around the block where it is
(cart/vecs.c relayout; floppy images kept across that ColdReboot come back from their SCSI disks);
a saved size places the block above it at the next Mac startup. Below 2 MB chip RAM is mirrored up to
2 MB, as Agnus wraps chip addresses, and exec's sizing stops at the mirror; above 2 MB the cartridge
raises exec's sizing bound (coldstart.asm LOC_MEM_UPPER) and the custom chips' DMA pointers address
the whole chip RAM (vecs.h chip_mask). Test build: `make S2FLAGS=-DMMCHIP=<bytes>`.

Picasso96 Memory (cycle gadget; HWX[7] bits 0-2, settings block [53]): Automatic (Video RAM),
Video RAM, + 1 MB, + 2 MB, + 4 MB, + 8 MB. With RAM added, the whole board
memory (the video RAM's size plus the RAM chosen) lies in system RAM at $3E000000 (memmap.h
MM_P96_WIN), and the video RAM only shows the bitmap in front: Mac.card's SetPanning names it
(RTGINFO[13], [14]), and each VIA1 tick of an RTG display copies the pages of it the CPU wrote since the
last tick, found by the 68040's modified bits in the page descriptors (cart/chip.c rtg_shadow; the
whole bitmap when another one comes to the front or the RTG display is switched in). The chipset
renderer then never draws over board memory, so SetSwitch keeps no save buffer. Ghosted without a
video chip, with 24-bit addressing, and where less than 4 MB of RAM would be left. The next ColdReboot
lays the memory out again, as for Chip RAM.

Picasso96 2.0 itself keeps a bitmap off the board (in system RAM, rendered by the CPU) until it is
displayed, and moves bitmaps onto the board and off it again by copying when the board memory runs
short (boardinfo.h BitMapExtra, BMEF_ONBOARD). With the video RAM alone, every screen that fits goes on
the board, at its own address; SetPanning gives that address, and Mac.card sets the DAFB's video base
to it (p96/card.c dafb_base: byte offset from the video RAM, bits 20:9 and 8:5, Apple
HardwarePrivateEqu.a DAFB_VidBaseHi/Lo; steps of 32 bytes at every depth). Mac.card's AllocCardMem
wrapper rounds every board memory chunk up to 32 bytes, so each bitmap starts on such a step.
SetSwitch(off) and every cold start or ColdReboot (cart/vecs.c) set the base back to the frame buffer,
where the chipset renderer draws. bench/p96swap reads the pixel the DAFB shows: 0 errors at 64 MB in
qemu with the video RAM alone (3 screens on the board at 8 bits) and with + 2 MB; at 32 bits one screen
fits the 2 MB of video RAM and the others are copied in by Picasso96.

24-bit addressing (HWX[7] bit 8, settings block [53] bit 8; set by the CPU Options page with a
68000, 68010 or 68EC020 choice): the user-mode tables map every 16 MB of the address space onto the
low 16 MB, so programs that keep flags in the top byte of addresses run as on those CPUs (cart/chip.c
mmu_user_tables). Supervisor mode keeps the full tables; the TT registers become supervisor only. The
Mac I/O and video pages the task-level drivers use ($50F00000-$50F3FFFF, $F9000000-$F91FFFFF,
$F9800000-$F983FFFF) keep their own addresses in user mode; fast RAM above 16 MB is not used. Test
build: `make S2FLAGS=-DMMA24`.

The limit counts exec's $C00000 memory first: below the size of that memory the extension sets the
upper bound of exec's sizing of it to the limit in whole 256 KB blocks, and Chip Only skips the
sizing (cart/vecs.c patch_extmem).

## Memory layout

AmigaOS's memory lies in the Mac's physical RAM as memmap.h lays it out, and the 68040 MMU presents it
at the Amiga addresses (stage 2 at the cold start, the cartridge at a ColdReboot and on the -kernel
bench):

| Physical (low placement) | Amiga address | Contents |
|---|---|---|
| $000000 | $000000-$1FFFFF | chip RAM (2 MB) |
| $300000 | $F00000-$FFFFFF, and $300000-$3FFFFF read only | the block: cartridge $F00000, custom chip cells $F4E000, CIA-A cells $F4F000, CIA-B cells $F50000, zero page $F51000, scratch page $F52000, boot tables $F53000, full tables $F57000-$F7EFFF, handoff page $F7F000, Kickstart $F80000 |
| $200000, $400000 up | $200000-$2FFFFF and $400000-$9FFFFF, then $C00000-$DBFFFF, then 16 MB up | fast RAM; the second range is exec's $C00000 memory (whole 256 KB blocks), only when RAM is left after the first |

- The custom chip page $DFF000 and the CIA pages $BFE000/$BFD000 map the cells in the block, with
  writable aliases $DFE000, $DFD000, $DFC000 ($DFA000: page 0; $DFB000: the cartridge's vector table).
- The block also lies at its own physical address ($300000-$3FFFFF; memmap.h MMX_VIEW; low placement,
  block below $A00000), with the attributes it has at $F00000, read only in the full tables. Programs
  that walk the MMU tables from the physical addresses in SRP and the table descriptors read them
  there: WHDLoad with NoMMU checks the tables so, and without the view it stopped with "the current
  MMU setup does contain invalid descriptors" (James Pond 3 CD32). The block lies 1 MB above the end
  of chip RAM and its mirror (2 MB at the least), and that 1 MB is fast RAM: exec's chip RAM sizing
  writes at that end (coldstart.asm 862-879), which wrote over the cartridge's first long through a
  view there, and the next ColdReboot no longer found the cartridge.
- Every other page below 16 MB maps the zero page: it reads as 0, and the full tables make it read
  only; the cartridge drops writes to it (cart/chip.c). Kickstart's probes of the Gayle, clock and
  autoconfig addresses read zeros there, as before. Exception: $BFF000-$BFFFFF, which neither CIA
  decodes (CIA-A is selected while A12 is low, CIA-B while A13 is low), is a page of RAM in the block
  (cart/link.ld cia_none_page): a supervisor stack that reaches it (Turrican 3 under WHDLoad 18.2,
  SSP $BFF008) takes exception frames there.
- The cold start: stage 2 builds the layout record (handoff page $F7FC00) and the boot tables, and
  takeover copies cartridge, tables, handoff page and Kickstart into the block (the payload buffer
  first moves out of the way when it overlaps the block), switches translation on from the handoff
  page at its own physical address (the boot tables map that page there too) and jumps to $F800D2.
  exec's TypeOfCPU would set the TT registers over the whole address space (exceptions.asm 518-530):
  the cartridge's early hook makes those MOVECs NOPs before TypeOfCPU runs.
- The boot tables (no write protection) run exec's cold start up to the cartridge's resident init,
  which builds the full tables and switches to them. A ColdReboot goes back to the boot tables
  (cart.S goaway), so the mapping stays.
- Placement is a parameter of memmap.h mm_layout: low (above), top of RAM (chip RAM, the block and the
  fast RAM asked for at the top of the highest RAM range; test build `make S2FLAGS=-DMMTOP=<fast
  bytes>`), or fixed (the block where it is: a ColdReboot, and the -kernel bench, where qemu loads it at
  $F00000 and the cartridge keeps a copy of the bootinfo at $F7FA00).
- Table room: the full tables take 512 bytes per 32 MB and 256 bytes per 256 KB touched; the 160 KB
  area holds about 140 MB of RAM. RAM past that stays unmapped (logged; "Not Mapped" on Memory
  Options). The settings block keeps the old values (0 all, 1 8 MB, 2 Chip Only) and
holds any other limit in bytes.

ColdReboot works: the early hook enters exec like a cold boot and refits the Kickstart checksum;
the cartridge rebuilds its own data (vecs.c cart_state). Not covered: starting Mac OS from another
disk (would need the Mac's SCSI probing and xPRAM startup device written from the Amiga side, then
a jump back into the Mac ROM), CD32 pad serial protocol (programs clocking the pad themselves).

## MIDI and the serial ports

Mac MIDI interfaces clock the SCC from outside: they drive a clock on HSKi (pin 2), which the Mac
wires to the channel's CTS and TRxC inputs (Guide to the Macintosh Family Hardware, "Serial I/O
Ports"). Most drive 1 MHz (x32 = 31250 baud), some 0.5 MHz (x16) or 2 MHz (x64).

- Serial Options ▸ MIDI Clock: Automatic, None, 0.5 MHz, 1 MHz, 2 MHz (gadget 160; HWINFO[48] bits
  16-17 modem port, 18-19 printer port; a manual choice sets both). Automatic takes, per port, the
  clock stage 2 measured at the Mac startup (sccclk.h): CTS sampled 4000 times with uneven spacing
  (fewer than 100 changes: no clock, nothing sent), then 64 characters of all ones sent in monosync
  mode with the x1 clock from TRxC and 64 with the baud rate generator at 921.6 kHz; the ratio of the
  RR0 polls while the Tx buffer is full is the ratio of the clocks. TxD stays at mark throughout. A
  clock within 10 % of 0.5, 1 or 2 MHz counts; anything else is None. Log line:
  `[s2] TRxC clock: modem port <kHz> kHz (<n> CTS changes), printer port ...`.
- serial.device MIDI mode: io_Baud 31250 (within 2.5 %) on a port with a MIDI Clock takes receive and
  transmit clock from TRxC (WR11 $28, baud rate generator off) in the clock mode that divides it to
  31250 (WR4 x16, x32 or x64). Without a clock 31250 is refused (SerErr_BaudMismatch): the baud rate
  generator cannot make 31250 within 2.5 % from 3.6864 MHz.
- Serial Options ▸ Paula Serial: Automatic, Modem Port, Printer Port (gadget 161; HWINFO[48] bit 20):
  the SCC channel behind Paula's serial registers ("Paula's serial port" below).
- The debug console (printer port) sends text a MIDI interface would pass to the MIDI devices: with
  a MIDI interface measured on the printer port, Debug Console Automatic resolves to Disabled.

### Paula's serial port

Programs that drive the Amiga serial port themselves (MIDI sequencers, terminal programs, exec's
RawPutChar) find Paula's serial registers on the SCC channel that Serial Options ▸ Paula Serial names
(cart/devices/serial.c, "Paula's serial port"; chip.c custom_write):

- The first SERPER or SERDAT write takes the channel while serial.device has that unit closed; while
  serial.device has it open the writes are dropped (counted in the diagnostic table), and
  serial.device's first open takes the channel back.
- SERPER: 3546895 / (period + 1) baud (PAL colour clock), made by the baud rate generator (nearest
  rate, at most 57600); 31250 within 3 % (periods 109-115, PAL and NTSC values) on a port with a MIDI
  Clock comes from the TRxC clock, as in serial.device's MIDI mode. 8 data bits and 1 stop bit:
  SERDAT's low 8 bits go out (a 7-bit frame then has bit 7 set, a second stop bit); LONG sends 8 bits.
- SERDAT clears SERDATR TBE and TSRE; the SCC's Tx interrupt sets TBE in SERDATR and INTREQ (level 1)
  when the Tx buffer is empty again, as Paula does when the character moves to its shift register.
  TSRE follows RR1 "all sent".
- Received characters wait in a queue of 64 (Paula holds one): SERDATR shows the first with RBF and
  INTREQ RBF (level 5); clearing INTREQ RBF loads the next one. OVRUN comes with the character after
  a loss (SCC overrun or a full queue). RXD reads low while the SCC sees a break.
- ADKCON UARTBRK sends a break (WR5 bit 4).
- TBE and RBF are dispatched by the SCC interrupt itself when the interrupted code is below their
  level, else by the next VIA tick.
- The debug console shares the printer port: Paula Serial on Printer Port with Debug Console Enabled
  mixes the two.

### CAMD driver

`make macmidi` builds out/macmidi, a CAMD driver (amiga/macmidi.c) for MIDI interfaces on the Mac
serial ports, on top of serial.device's MIDI mode. `python3 -I amiga/midi_install.py <hdf>` puts it on
a Workbench volume image as DEVS:Midi/macmidi together with LIBS:camd.library 40.5 (Aminet
mus/midi/camd40; CAMD_LHA = the archive). camd.library loads it when it is first opened; programs
link to the clusters macmidi.out.<n> and macmidi.in.<n>:

| Port | Interface |
|---|---|
| 0 | modem port, bytes as they are |
| 1 | printer port, bytes as they are (serial.device unit 1: Debug Console Disabled) |
| 2-9 | MIDI Timepiece on the modem port, its MIDI ports 1-8 |
| 10 | MIDI Timepiece on the modem port: output to all its ports; input from its other sources |
| 11-18, 19 | the same on the printer port |

- A serial port runs either one plain interface or a MIDI Timepiece; opening the other kind while one
  is open fails. Opening a port without a MIDI Clock for its serial port fails (31250 refused).
- MIDI Timepiece addressing as in Linux sound/drivers/mtpav.c: $F5 n selects port n for the bytes that
  follow, in both directions; a data byte after a port change gets the port's last status byte
  again; real-time bytes go to the current input port. The first open sends $F5 p $FE for p = 0-7
  (the interface's smart routing mode).
- One exec task per serial port in use (priority 20) keeps a read on serial.device and writes what
  ActivateXmit announces; camd.library's transmit and receive functions are called inside
  Disable()/Enable(), as from an interrupt.

### Other serial uses

Modem port = serial.device unit 0; printer port = unit 1 with Debug Console Disabled (Serial Options).
Bit rates 110-57600; 7-wire handshake: HSKo (DTR) out, HSKi (CTS) in, GPi (DCD) as carrier detect.

- AmiTCP/IP over SLIP (a dialled modem, or a null-modem cable to another computer):
  `python3 -I net/slip_install.py <hdf> --local <IP> --peer <IP> [--baud N] [--unit N] [--7wire] [--dns IP]`
  installs AmiTCP/IP 3.0b2 (Aminet comm/net/AmiTCP-bin-30b2.lha) with the archive's rhslip.device
  (`--cslip`: rhcslip.device, header compression), ENVARC:Sana2/rhslip0.config and AmiTCP:bin/startslip,
  started from S:User-Startup. rhslip.device does not dial: the modem gets its dial command first
  (`Echo >SER: "ATDT<number>"` at the line's rate, or a terminal program), then startslip takes the
  line. 7WIRE for a hardware-handshake modem cable above 9600 baud; CD makes the driver follow the
  carrier on GPi. PPP: a SANA-II PPP driver (Aminet comm/net/PPP1_45, ppp.device) takes serial.device
  and the unit the same way and replaces slip0 in startslip; not verified here (the host side of a
  test would need a PPP peer).
- Null-modem file transfer: C-Kermit 5A for the Amiga (Aminet comm/misc/C-Kermit-5A,
  kermit/bin/ckiker.exe as C:kermit; serial.device unit 0, shared): `kermit -i -b 9600 -s <file>` and
  `kermit -i -b 9600 -r` against Kermit on the other computer (`-i`: binary; without it line ends are
  converted).
- Printing: `python3 -I amiga/printer_prefs.py <hdf> --driver ImagewriterII --unit 1` copies Workbench
  3.1's ImagewriterII driver from Storage/Printers to DEVS:Printers and writes ENVARC:Sys/printer.prefs
  (serial port, the unit in the PUNT chunk, which the Printer preferences editor of 3.1 does not show);
  printer.device then prints through serial.device at its default rate (Serial Options ▸ Baud Rate;
  9600 for an ImageWriter II). An ImageWriter on the printer port needs Debug Console Disabled.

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
  levels: 4 (SCC: serial.device's receive interrupt), 5 (sound chip), 6 (VIA1 tick) and, on the real
  Mac, 1-3. Every other slot jumps to the same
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
- VBR 0 under WHDLoad is virtual (vbr.c vbr_movec): the first time the cartridge finds VBR 0 set by
  WHDLoad (its process clearing the program's memory above the vectors, a write into page 0 on VBR 0,
  or the tick), the MOVEC to and from VBR of WHDLoad's code within 96 KB of that point get control
  register $FFF, which the 68040 rejects as an illegal instruction; cart.S movec_hook carries them out.
  The CPU stays on vbr_tab, MOVEC VBR,Rn gives 0, and page 0 is the program's own vector table and
  memory, writable (exception frames on a supervisor stack in page 0 and code at $18-$80 work). A MOVEC
  of another value to VBR returns to the Amiga table the system had. WHDLoad's files are not changed.
- Hooks for programs that manage vectors themselves (cart/vecs.h): vbr_amiga (the Amiga table),
  vbr_adopt(table), vbr_ours(slot, value), vbr_get/vbr_put(slot), vbr_tab.
- The interrupt and exception handlers run their C code on a 16 KB stack of their own (cart.S ISTACK);
  the access fault, trace, VIA1 and SCC handlers put only the exception frame on the interrupted
  stack (ISTACKM), the others the frame and 16 bytes of registers. A trapped custom-chip or CIA
  access puts its format 7 frame (60 bytes) there, where a 68000 stacks nothing: Turrican 3's sound
  mixer points sp at a volume table with its saved sp 148 bytes below, and its level 6 handler uses
  80 of them.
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

While VBR is 0 the custom page and the two CIA pages are invalid instead of write protected, so reads
trap as well. A read of CIA-A ICR ($BFED01) or CIA-B ICR ($BFDD00) clears the flags it read, as an
8520 does (WHDLoad's Kickstart emulation runs cia.resource from RAM, whose level 2 server reads ICR
until no enabled flag is left; the Kickstart's own reads go through the read-clear stubs). A read of
the custom page gives VPOSR/VHPOSR as the beam stands at that moment (WHDLoad's kernel waits for display lines with
interrupts masked, when no VIA1 tick moves the counter), and the copper's writes to INTREQ up to that
line take effect (WHDLoad restores the display through a copper list ending in MOVE $8004,INTREQ and
waits for that bit). In the tick, copper writes to INTREQ take effect when the beam passes their line
(COPER interrupts). A trapped read costs an access fault and a trace exception, as does a write into
page 0 on qemu; on a 68040 the handler completes a write from the write-back buffer.

Not covered: WHDLoad without these options; WHDLoad's MMU features (Snoop, memory protection,
ChipNoCache); programs that poll the beam with interrupts masked without setting VBR 0; programs
other than WHDLoad that set VBR 0 themselves and keep code or their supervisor stack in page 0.

## 68000 compatibility

Programs written for a 68000 (games from floppies) meet a 68040 here. Each rule below applies only
while the Amiga vector table holds exec's handler for that exception; a program's own handler gets
its exceptions as on any 68040 (cart/m68k.c).

- MOVE from SR in user mode (allowed on a 68000, a privilege violation from the 68010 on): carried out,
  the program goes on after the instruction.
- RTE of a frame a program built for a 68000 (SR and PC, 6 bytes): when the word a 68040 reads as the
  format is invalid (format error, vector 14), the RTE is finished as a 68000 does it.
- The same frame with a word that reads as format 0 is taken without an exception and leaves the stack
  2 bytes off. The usual way to build it in an interrupt handler (pea d16(pc) / move.w sr,-(sp) and a
  jump: Laser Squad's keyboard interrupt calls its music routine so) is rewritten when the cartridge
  first enters a program's interrupt handler: a JSR to a stub that pushes a format 0 word first. The
  console says "68000 interrupt frame built by hand at $...".
- Vectors at address 0: a 68000 program writes its handlers there. When a program has moved VBR
  (SetPatch or 68040.library on Workbench 3.1: the cartridge then uses that table as the Amiga
  table), an exception whose slot at address 0 a program wrote since goes to that handler. Last
  Ninja 3 (CD32) sets $20 and enters supervisor mode with MOVE #$2700,SR in user mode; it then
  drives the CD32's Akiko NVRAM (I2C at $B80030), which the Mac does not have: that belongs to the
  CD32 profile work.

### CPU Options

Early Startup Control ▸ CPU Options... (cart/m68k.c, chip.c; HWINFO[17] bits 24-27 and HWX[6],
settings block [14] bits 0-3 and 8-10, Automatic bits AUTO_CPUSEL, AUTO_CACHES, AUTO_COMPAT in
autocfg.h):

- CPU: Automatic (the CPU equipped), 68000, 68010, 68EC020, 68020, 68030, 68040; the CPUs above the
  one equipped are ghosted. A CPU below the 68040 changes exec's AttnFlags to that CPU's flags (no FPU
  flags below the 68030; bit 15, exec's private FPU flag, stays). Exec itself still needs the real
  flags (exception frames, CacheControl, FPU context switch): its reads of AttnFlags in its own code
  (10 places in Kickstart 40.068) are pointed at a copy of the real flags in ExecBase->ex_Reserved2
  at resident init, and set back before every reset (cart.S goaway; exec's ColdStart calls
  CacheControl before the cartridge's early hook) and at the early hook. Other modules
  (utility.library, mathieeesingbas.library) and programs see the chosen CPU. Not emulated: the
  instructions a 68000 lacks still run, and the timing stays the 68040's.
- CPU Caches: Automatic (by CPU: 68000/68010 Disabled, 68EC020/68020 Instruction Only, 68030
  Write-Through, 68040 Copyback), Copyback, Write-Through (RAM pages write-through: code a program
  writes is fetched as written once the instruction cache misses), Data Only (write-through, the
  instruction cache off: self-modifying code as on a 68000), Instruction Only, Disabled. The full
  tables give every RAM page of the layout the mode (memmap.h mm_build). The caches are
  pushed at the end of every disk DMA, where a loader brings in code; exec's CacheControl cannot switch
  on what the setting leaves off. Kickstart's own Boot Options ▸ Disable CPU Caches still switches
  both caches off.
- 68000 Compatibility: Automatic (Enabled), Disabled, Enabled: the rules above.
- Choosing a CPU puts CPU Caches and 68000 Compatibility back on Automatic, which then shows that
  CPU's values. A 68000, 68010 or 68EC020 also turns on 24-bit addressing ("Memory Options",
  HWX[7] bit 8); Automatic and the other CPUs turn it off. The settings take effect at the next start.

## Shut Down

`make shutdown` builds out/ShutDown; `python3 -I amiga/install.py <hdf>` puts it on a Workbench
volume as C:ShutDown and as the Workbench tool "Shut Down" in the root drawer. It flushes and
inhibits every disk filesystem, then switches the Mac off through VIA2 port B bit 2 (soft power,
as Linux via_shutdown and qemu's q800). A Mac without soft power shows a plain screen with
"The Macintosh is ready to be switched off." after 2 s.

## Expected serial output

    ==== aosmac68k stage 2 loader v0 ...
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
    python3 -I tests/run.py --hdf <hdf> --mem 8 --only wb_rom   # every qemu run with that many MB of RAM (default 64)

<hdf>: a Workbench 3.1 volume image with Picasso96 2.0 (copied for each test, never modified).
tests/run.py builds everything (make all p96 macfs macfs-host audtest sertest paulaser camdtest macmidi joytest reboot hwprobe crashtest fdhw fdtest floppy sprtest paulatest traptest cputest shutdown installer wintest vbrtest chkautoinc-test; the release test also
make RELEASE=1), runs the tests in visible qemu windows (3 at a time, -j), compares each with its
expected result, prints a summary table (also out/tests/summary.txt) and exits 1 on a failure.
Per test: out/tests/<test>/ with A.log, B.log, cmdline.txt, qemu.txt and screenshots.

| Test | Path | Expected |
|---|---|---|
| wb_rom | Mac ROM, single image | "SetSwitch on", no [alert]/[exc], screen = tests/ref/wb_rom.ppm.gz (1 % of the pixels, title bar masked), S:Boot.log starts with the cartridge's first line and holds every console line |
| wb_bench | -kernel out/vecs.elf | "SetSwitch on", no [alert]/[exc], screen = tests/ref/wb_bench.ppm.gz |
| menu | Mac ROM | mouse button held: Early Startup Control; Hardware Options..., Picasso96 Disabled, Memory Options..., 16 MB, Use, Use, Boot (pointer placed by screendumps); after the ColdReboot the settings line says Mac.card off and a 16 MB fast RAM limit, fast RAM total 16 MB, no SetSwitch |
| sound | -kernel | bench/audtest: 998.6 Hz for 1.00 s on qemu's WAV output (-audiodev wav), pitch within 2 %, duration within 15 % |
| serial | Mac ROM | bench/sertest (task priority 5) + bench/sertest_host.py (modem port on TCP, bytes to the Mac paced at the baud rate), scenario main: every check PASS; a quarter of the characters or more taken by the receive interrupt (the rest by the VIA tick), fewer interrupts than twice the characters |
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
| auto | Mac ROM | a settings block written as if saved on another machine (all manual, Picasso96 Enabled, 512 MB fast RAM limit, 1024x768 Display Mode, Paula Maximum): stage 2 takes memory and display mode back to Automatic (mask $0A; with $3000, MIDI Clock and Paula Serial, which a version 4 block does not hold); the menu shows Automatic (AGA), (Enabled), (Mac Default), (Maximum); Joystick Layer Enabled, Use, Optimal Settings, Boot: after the ColdReboot the layer is off and fast RAM all |
| profiles | Mac ROM | Joystick Options Layer Enabled, Use; Profiles...: Save As "game" and "gamex", Delete profile 2, Rename profile 1 to "games"; Optimal Settings, Boot: layer off; a new qemu run on the same disk with key 1 held through the countdown: profile 1 in effect without the menu, layer on |
| paula | Mac ROM | one boot per Paula level (settings block written by the test): bench/paulatest with the WAV capture; Disabled silent on the left, Minimum/Standard/Maximum at 554.2 Hz (2 %) with the high-frequency ratio falling from level to level; each level's CPU cost from the cartridge log |
| fpu | Mac ROM | stage 2: FRESTORE of a null frame, then FSAVE: a null frame ("[s2] FPU reset state: FSAVE frame 00000000"), as on a 68040 |
| traps | Mac ROM | bench/traptest: VBR 0, then "move.w $DFF006,$3FC.w" (a custom-page read, trapped on VBR 0, and a write into page 0, trapped again): the IPL after it is the one before it (0); then BPLCON0 with LACE: VPOSR LOF takes both values; a trapped custom-register write at IPL 7 writes at most 60 bytes below sp (its format 7 frame); CIA-B timer B one-shot: TB seen in ICR, gone at the next read; at task level SERPER written, then 50 frames counted (no SCC interrupt storm with the console on channel B); Workbench, no [alert]/[exc] |
| cpu | -kernel | bench/cputest from S:User-Startup: MOVE from SR in user mode, 68000 RTE after a format error (entered through vector 14: qemu's RTE takes any format), vectors written at VBR (TRAP #15, level 4), every check ok, no [alert]/[exc] |
| cpumenu | Mac ROM | Early Startup Control, CPU Options...: 68000 (CPU Caches and 68000 Compatibility follow on Automatic), Use, Boot: the settings line, AttnFlags $8000 set by the cartridge, and "cputest INFO REBOOT" on Workbench reports AttnFlags with no CPU or FPU bit and CacheControl with no cache on, then ColdReboot; with the mouse button held the menu opens again: CPU Automatic (68040), Use, Boot: the CPU equipped with Copyback, AttnFlags of a 68040 and both caches on |
| midi | Mac ROM | stage 2 measures no TRxC clock on qemu's SCC; Serial Options shows MIDI Clock Automatic (None) and Paula Serial Automatic (Modem Port); MIDI Clock 1 MHz, Save, Boot; after the ColdReboot serial.device has the clock for both ports and sertest_host.py scenario midi passes (31250 accepted, 30000 refused, 2048 bytes each way and MIDI messages at 31250: qemu ignores the clock source, so the data path at the nominal rate); the saved block is version 5 and the next Mac startup hands the setting over |
| paulaser | Mac ROM | bench/paulaser (Paula's serial registers on the modem port) against bench/paulaser_host.py, with a version 5 settings block that sets MIDI Clock 1 MHz: polled SERDAT/SERDATR at 9600, 1024 bytes in through the RBF interrupt (CRC-32) and echoed through the TBE interrupt, ADKCON UARTBRK on WR5, SERPER 112 in MIDI mode with a MIDI stream echoed, 100 bytes into the 64-character queue (the rest lost, OVRUN) |
| camd | Mac ROM | amiga/midi_install.py (camd.library 40.5, DEVS:Midi/macmidi), MIDI Clock 1 MHz in a version 5 settings block; bench/camdtest against bench/camdtest_host.py: plain interface (note on, note off and SysEx out, a note on in), MIDI Timepiece (smart routing mode at the first open; $F5 port selection with the status byte again after a change; input from ports 1 and 3 into separate links, a timing clock included) |
| print | Mac ROM | amiga/printer_prefs.py (ImagewriterII, serial port, unit 0); `Copy S:print.txt PRT:` with ANSI sequences: the host receives the driver's initialisation (ESC c ESC l0 ESC A), underline (ESC X / ESC Y), bold (ESC ! / ESC ") and the text |
| xfer | Mac ROM | C-Kermit 5A on the Amiga: 6 KB to the host (bench/kermit_rx.py; the host's C-Kermit 9.0.302 refuses received files on macOS) and 6 KB from the host's C-Kermit over a raw TCP socket; both files equal |
| slip | Mac ROM | net/slip_install.py --test (AmiTCP/IP 3.0b2, rhslip.device, unit 0 at 38400): ping -c 3 to the far end played by bench/slip_peer.py; 3 of 3 answered in SYS:slip-ping.txt |
| cdinstall | Mac ROM, CD | the install CD (mkcd.py: the test volume as Workbench 3.1 and install system) at SCSI ID 3 with an empty 512 MB disk at ID 0: Install DISK=0 SYSTEMS=1 from S:User-Startup returns 0 (on SER:); the disk alone then boots Workbench (SetSwitch on, DH0 on unit 0), no [alert]/[exc] |
| cdgui | Mac ROM, CD | the same CD with the installer from WBStartup: its window = tests/ref/cdgui.ppm.gz; Install..., Install in the requester; the last requester = tests/ref/cdgui_done.ppm.gz; the disk alone boots Workbench |
| cdfs | -kernel, CD | CD0: on the filesystem handler: an ISO 9660 disc with Joliet names made by hdiutil (a tree with long and accented names, a directory nine levels deep, files around the sector size) read in full by bench/fstest TREE, names and CRC-32 equal to the host's tree; a second disc and an HFS disc (hfsutils) after medium changes through the monitor; a Mac volume read and a write to it refused (error 214) without the WRITE option |
| macvol | -kernel | an HFS+ volume made by hdiutil (Apple partition map) read with names, CRC-32 and the resource fork equal to the host's tree; an HFS volume (hfsutils) with the WRITE option: StartNotify on a file and on its directory (bench/fstest NOTIFY), Copy SYS:C ALL CLONE to it and back equal in content, dates and protection bits, Protect, Filenote (a comment; "TEXT/ttxt" sets type and creator, seen by hfsutils), Rename, a resource fork written as "Sort.rsrc", Relabel, then 600 random operations (bench/fstest STRESS) without a mismatch; on the host fsck_hfs finds the volume clean and macfs/host/fstool reads the manifest's objects back equal |
| windows | -kernel | bench/wintest: a 5-line hires bar whose DIWHIGH window ends at line $23, then a lores view in a second window (lines $2A-$121): the view fills the screen (green at the centre and the sides); past line 255: WAIT $FF07 then WAIT $FE,$DF (passed at once) and colour 1 blue, WAIT $FF,$DF then WAIT $10,$07 (line $110) and colour 1 magenta, both at the bottom of the screen; no [alert]/[exc] |
| vbr0 | -kernel | bench/vbrtest installed as C:WHDLoad: after a write into page 0 above the vectors, its MOVEC to VBR is rerouted (control register $FFF), MOVEC 0 to VBR then VBR read back gives 0 with the CPU on the cartridge's table, a TRAP #0 with its handler at $80 and the supervisor stack at $600 is taken, VBR set back; Workbench, no [alert]/[exc] |
| fullcheck | Mac ROM | Early Startup Control ▸ Full Check..., Restart: the Mac restarts, stage 2 runs the Mac part, AmigaOS starts and S:User-Startup's `HWProbe VALIDATE PENDING` the AmigaOS part; both parts' items in Full check.txt (reports.py --summary, 14 Mac and 38 AmigaOS items with their expected status), the one-shot flag cleared |
| validate | Mac ROM | F held: the Mac part; `HWProbe VALIDATE PENDING KEYS=20 WRITE POWEROFF` with F11 and Shift sent: F11, key-up loss and the scratch write test pass, left-only 440 Hz and right-only 880 Hz on qemu's WAV output (±10 %), qemu ends (soft power off) |
| hwtest | Mac ROM | D held: the hardware test; Hardware test.txt with 32 items passing, the tones per channel on the WAV output, a key restarts the Mac (a second stage 2 start) |

qemu: the project's build, `sh tests/build_qemu.sh`: qemu 11.1.2 with the patches of tests/ (list in the
script's header) in /Volumes/osport/common/qemu-aos/bin/qemu-system-m68k. tests/qemu.py runs it when it
exists; the QEMU environment variable overrides it. tests/qemu-m68k-fsave.patch (test fpu): stock qemu writes an idle FSAVE frame in the
FPU reset state; exec then stores the FPU registers at every task switch of every task, and the ROM
FastFileSystem's 512-byte coroutine stacks overflow: access faults at $FAEA60, $FAEA12 or $FAAB14 in
the task "DH0" (8 of 18 boots with file activity; 0 of 36 with the patch).
tests/qemu-m68k-movec-68040.patch: WHDLoad's CPU probe. tests/qemu-macfb-dafb-base.patch: the DAFB video
base registers move the displayed picture (Mac.card SetPanning, bench/p96swap). tests/qemu-darwin-poll.patch (optional, macOS
hosts): the main loop waits in whole milliseconds there, so the VIA1 tick reaches the guest at about
22 % of its 3916.8 Hz; with the patch 97 %. tests/qemu-scsi-daynaport.patch: device scsi-daynaport
(net/). tests/qemu-bluescsi-toolbox.patch: the BlueSCSI Toolbox commands (bench/hwprobe SCSI).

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

Model test bed: `python3 -I tests/models.py [--sys <Mac OS disk>] [--hdf <hdf>] [--db]` boots the image on every
68k Mac ROM in qemu's q800 machine and on every 68k Mac set of MAME 0.289 (tests/models_mame.lua reads
the status long and takes the screens), three at a time in visible windows, with the report table's
flag set (Mac profile at every start). It records how far each run gets (ROM, stage 1, stage 2,
message, returned to the ROM, takeover, Kickstart, Workbench), a screen per status change, the Mac
profile, and whether the Mac OS disk at the next SCSI ID starts after the return. Output:
out/models/summary.md, out/models/sheet.png and out/models/<run>/; --db writes the Mac profiles to
analysis/machines-db/ as emulated data. MAME ROM sets: MAME_ROMPATH (the non-merged sets of the Mac
drivers, device ROMs included).

Build checks: net/chkautoinc.py checks every compiled binary (cartridge, stage 2, Mac.card, the net and bench
programs) for the m68k-elf-gcc 16.2 -O2 auto-increment miscompile, in the functions of its symbol table only.
Switch tables (after gcc's dispatch "jmp (2,pc,Xn.w)") are not read as code: a table ends at the nearest
address a branch or one of its entries reaches, and the code after it is decoded from there. Self test:
`make chkautoinc-test` (part of the suite's build): a table word $2060 ("movea.l -(a0),a0") is not reported,
the same pattern in real code is.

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
them in the block at $F4DC00 (memmap.h MM_ROMVEC), the hardware test keeps its own copy. From AmigaOS the
MMU goes off as stage 2 turned it on, backwards: tables built in the boot tables' area map the handoff
page at $F7F000 and at its physical address; the switch copied to $F7FF00 loads them, goes on at the
physical address and turns translation off there. VIA1 PB6 is set back to the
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

Serial: cart/devices/serial.c is serial.device (receive through the SCC interrupt, Mac level 4: the
FIFOs are drained at once, and by every VIA tick as a fallback; the renderer draws at IPL 3 so the
interrupt gets through, and a long blit drains the FIFOs every 32 lines; unit 0 = modem port; unit 1 = printer port when the
debug console is off; the HWINFO[48] boot-selector word is described there). Test: `make sertest`,
copy out/sertest to the Workbench disk and run it, then on the host
`python3 bench/sertest_host.py tcp:127.0.0.1:PORT` (qemu: `-chardev socket,id=sa,host=127.0.0.1,port=PORT,server=on,wait=off
-serial chardev:sa -serial file:B.log`) or `python3 bench/sertest_host.py /dev/cu.usbserial-X` (a
serial adapter on the Mac's modem port, 9600 8N1).
