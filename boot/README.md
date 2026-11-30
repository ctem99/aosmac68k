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
  passed, 3: takeover). Three bands lower down mean it stopped before the takeover; serial says why.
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
button state over in HWINFO[22]): the cartridge's fork of Kickstart 3.1's Early Startup Control
(cart/bootmenu/, built from the v40 bootmenu.c with GCC, replacing the ROM's "bootmenu" module)
opens. Its own pages are unchanged; added: Hardware Options (Chip Set Original/ECS/AGA, Memory
Maximum/8 MB/Chip Only, Picasso96 Enabled/Disabled, Display Mode: Mac Default or one of the Mac
video driver's resolution x depth modes with 8, 16 or 32 bits that fit in the video RAM, CPU Caches
Copyback/Write-Through/Data Only: see "68000 compatibility"), Joystick Options (keyboard joystick on port 2:
layer, Layout 1 Button/2 Buttons/CD32, keys, presets; Command-Control-J toggles it in AmigaOS;
lowlevel.library ReadJoyPort is redirected for port 1) and Serial Options (debug console, default
baud). Use keeps them in the handoff page HWINFO; Boot ends with ColdReboot as before, which applies
them. Save also writes them to the reserved last block of the AOS31_Payload partition (bootcfg.h),
which stage 2 reads at every Mac startup. Display Mode takes effect there: stage 2 sets the depth
through the video driver (cscSetMode); another resolution of the display's mode family (e.g. VGA /
SuperVGA) is set as the driver's default (cscSetDefaultMode) and the Mac restarts once into it. A mode
the driver does not offer, or a restart that did not select it, leaves the Mac's mode as it is.
Mac.card offers the mode the Mac runs in to Picasso96: 8 bits CLUT, 16 bits R5G5B5 or 32 bits
A8R8G8B8. With the debug console disabled, stage 2 and the
cartridge print nothing. The mouse button held through a ColdReboot (Boot included) opens the
menu again, as at any reset of an Amiga. Memory Chip Only leaves exec no $C00000 memory either;
8 MB counts it.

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
- Drives: DF0: and DF1: (HWINFO[17] bits 20-22: 1-4 drives; 0 = 2).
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

Before DOS runs there is no filesystem to read an ADF file from, so an image reaches the drives
in one of two ways:

- A SCSI disk of exactly 1760 blocks of 512 bytes is an ADF image: on a BlueSCSI the ADF file itself
  under an image name of the SCSI ID (a fixed drive HDn or a removable drive REn; the BlueSCSI Toolbox
  can switch the images of removable drives between starts). macscsi.device does not mount such
  disks. At a Mac startup the RomTag "trackdisk images" (priority 5, after macscsi.device and before
  strap mounts DFn:) reads them into the drives from DF0: on, in SCSI ID order.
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
- The Mac's own floppy drive is not used. The Quadra's SWIM reads MFM in its ISM mode only as IBM
  sector formats (PC disks, 720 KB and 1.44 MB), which a CrossDOS-style device could offer; an Amiga
  disk (one sync and sector header per sector, no IBM address marks) needs a raw read of the bit
  stream, which the SWIM's ISM mode does not give. Its IWM mode reads raw GCR at Apple's rates; whether
  an Amiga track can be sampled that way is for the on-target probe tool to measure.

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
- Hooks for programs that manage vectors themselves (cart/vecs.h): vbr_amiga (the Amiga table),
  vbr_adopt(table), vbr_ours(slot, value), vbr_tab.
- The interrupt and exception handlers run their C code on a 16 KB stack of their own (cart.S
  ISTACK); only the exception frame and 16 bytes of registers go on the interrupted stack.
- Limits: a handler entered through a frame a program builds by hand for a 68000 (6 bytes, then RTE)
  fails on this CPU as on any 68010 or later; chaining to a value read from vbr_tab, from a handler
  installed through vbr_tab, loops.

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
- CPU Caches (Early Startup Control ▸ Hardware Options): Copyback (default, fastest), Write-Through
  (RAM pages write-through: code a program writes is fetched as written once the instruction cache
  misses) or Data Only (write-through and the instruction cache off: self-modifying code as on a
  68000). The caches are pushed at the end of every disk DMA, where a loader brings in code. Exec's
  CacheControl can switch the caches on again later; Kickstart's own Boot Options ▸ Disable CPU
  Caches switches both caches off.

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
tests/run.py builds everything (make all p96 audtest sertest joytest reboot hwprobe cputest fdhw fdtest floppy; the release test also
make RELEASE=1), runs the tests in visible qemu windows (3 at a time, -j), compares each with its
expected result, prints a summary table (also out/tests/summary.txt) and exits 1 on a failure.
Per test: out/tests/<test>/ with A.log, B.log, cmdline.txt, qemu.txt and screenshots.

| Test | Path | Expected |
|---|---|---|
| wb_rom | Mac ROM, single image | "SetSwitch on", no [alert]/[exc], screen = tests/ref/wb_rom.ppm.gz (1 % of the pixels, title bar masked), S:Boot.log starts with the cartridge's first line and holds every console line |
| wb_bench | -kernel out/vecs.elf | "SetSwitch on", no [alert]/[exc], screen = tests/ref/wb_bench.ppm.gz |
| menu | Mac ROM | mouse button held: Early Startup Control; Hardware Options..., Picasso96 Disabled, Use, Boot (pointer placed by screendumps); after the ColdReboot the settings line says Mac.card off, no SetSwitch |
| sound | -kernel | bench/audtest: 998.6 Hz for 1.00 s on qemu's WAV output (-audiodev wav), pitch within 2 %, duration within 15 % |
| serial | Mac ROM | bench/sertest + bench/sertest_host.py (modem port on TCP), scenario main: every check PASS |
| joystick | -kernel | bench/joytest; Command-Control-J; keypad 8/5/4/6 and Space: ReadJoyPort(1) up, down, left, right, red |
| multiview | Mac ROM | MultiView with an IFF ILBM (generated) from S:User-Startup: its green and blue bars on the screen, no [alert]/[exc] |
| reboot | Mac ROM | bench/reboot: ColdReboot, boot #02, "[reboot] later boot", Workbench |
| release | Mac ROM, single image | make RELEASE=1 with the trace scan clean (binaries and image), Workbench screen = tests/ref/release.ppm.gz, no serial output |
| hwprobe | Mac ROM | bench/hwprobe SYSTEM, CART, TEST and SCSI from S:User-Startup: the four reports in S:Probe, all 10 blitter patterns pass, serial.device answers afterwards, no [alert]/[exc] |
| cpu | -kernel | bench/cputest from S:User-Startup: MOVE from SR in user mode, 68000 RTE after a format error (entered through vector 14: qemu's RTE takes any format), vectors written at VBR (TRAP #15, level 4), every check ok, no [alert]/[exc] |
| floppy | Mac ROM | an ADF on SCSI ID 4 boots: its boot block loads bench/fdhw (drive lines, index, WORDSYNC DMA reads, DMA write, read back through trackdisk.device; then TD_EJECT and ColdReboot); Workbench runs C:Floppy and bench/fdtest (trackdisk.device commands on DF0:, DOS on DF1:), the disk written back to its ADF file on the volume, Floppy ... BOOT: the kept image boots after the ColdReboot; every check ok, no [alert]/[exc] |

The qemu helpers (start with -display cocoa, monitor kept busy with 'info status' every 0.3 s,
screendump and PPM comparison, pointer placement, key and mouse input, log waiting, stop) are in
tests/qemu.py. A failed test runs once more (--retries; the Mac ROM boot on qemu stops at the
happy Mac now and then, more often with several Mac ROM runs starting together); the failed run's
files stay in out/tests/<test>.run1/. --update-refs stores new reference screens.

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
| `FLOPPY MOTOR [CYL=n] [HEAD=n]` | also: motor on, tacho rate, recalibration, seek, MFM reads at setup `$28`/`$20` with HDSEL off/on (mark bytes, Amiga sector header or IBM ID after the first marks), capture in S:Probe/track_<cyl>_<head>.bin | moves the drive; never writes, never ejects |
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
| `ALL [FLOPPY]` | SYSTEM, CART, CPU, REGS ALL, TIMERS, SOUND, SERIAL, ADB, SCSI, DAYNA, FLOPPY, CACHE, TEST in S:Probe/All.txt, then RAMLOG; `FLOPPY` adds the floppy motor, seek and reads | as the sets |

Switches: `WRITE` (monitor writes, Toolbox settings, file write test), `FORCE` (Toolbox commands
without page `$31`), `TO=<file>`, `QUIET`, `UNIT=<id>`, `SIZE=<KB>`, `SECS=<n>`, `CYL=<n>`, `HEAD=<n>`.

The extension state comes from its diagnostic table (cart/diag.h; address in RTGINFO[15]): numbered
cells only, the labels are in the probe's string table. ADB requests go through the extension's
one-shot request byte; the replies come from its transaction log (cart/adb.c), so the probe never
drives the VIA1 shift register itself. Reports hold numbers as read: under qemu the floppy status lines,
the SCC loopback rate, the cache timings and the sound chip status bits do not show Quadra 800 behaviour.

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
