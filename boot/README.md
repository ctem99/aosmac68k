# boot/: real-Mac boot image (BlueSCSI)

Builds out/HD00_512.hda, an Apple Partition Map disk that a 68040 Mac ROM boots from SCSI. Its boot
blocks load stock Kickstart 3.1 (40.063) plus the aos31mac68k cartridge and hand the machine to
exec (DESIGN.md D3, D4).

| Step | What runs | Source |
|---|---|---|
| ROM | Loads the driver partition and runs the boot blocks of the Apple_HFS partition | Mac ROM (SuperMario StartBoot.a) |
| stage 1 | Boot blocks: 32-bit mode check, NewPtr, SCSI READ(10) of the payload (SCSI Manager, EMILE method) | stage1.S |
| stage 2 | Serial banner and machine facts, PTEST identity checks, physical RAM chunks (PTESTR per page, HWINFO[24..40]), CLUT, then takeover: interrupts off, VIA1/VIA2 quiet, GLUE A/UX mapping, caches and MMU off, copy, jump $F800D2 | stage2.c, stage2.S |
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
disk/misc/diskimage.m68k-aos.tar.bz2, BSD licence): DEVS:diskimage.device and plugins, LIBS:z.library and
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
Maximum/8 MB/Chip Only, Picasso96 Enabled/Disabled), Joystick Options (keyboard joystick on port 2:
layer, Layout 1 Button/2 Buttons/CD32, keys, presets; Command-Control-J toggles it in AmigaOS;
lowlevel.library ReadJoyPort is redirected for port 1) and Serial Options (debug console, default
baud). Use keeps them in the handoff page HWINFO; Boot ends with ColdReboot as before, which applies
them. Save also writes them to the reserved last block of the AOS31_Payload partition (bootcfg.h),
which stage 2 reads at every Mac startup. With the debug console disabled, stage 2 and the
cartridge print nothing.

ColdReboot works: the early hook enters exec like a cold boot and refits the Kickstart checksum;
the cartridge rebuilds its own data (vecs.c cart_state). Not covered: starting Mac OS from another
disk (would need the Mac's SCSI probing and xPRAM startup device written from the Amiga side, then
a jump back into the Mac ROM), CD32 pad serial protocol (programs clocking the pad themselves).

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

## Releases

- release/v0.1: boot path and takeover only.
- release/v0.2: Kickstart 3.1 insert-disk screen (see its NOTES.md).
- release/v0.3: v0.2 plus the serial give-up fix.
- release/v0.4: Workbench 3.1 from a second SCSI disk (an HDF image as HD10_512.hda); see its NOTES.md.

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
