# Loader: boot path, other Macs, disk driver

Stage 1, the gate and stage 2, the behaviour on other Macs, the Mac disk driver, the expected serial
output and Shut Down. Index: ../README.md.

## Boot path

| Step | What runs | Source |
|---|---|---|
| ROM | Loads the driver partition (the disk driver, macdrv/macdrv.S) and runs the boot blocks of the Apple_HFS partition through it; when they return, goes on to the next startup device | Mac ROM (SuperMario StartBoot.a, SCSIBoot.a) |
| stage 1 | Boot blocks: NewPtr, READ CAPACITY(10) of the boot drive (2048-byte CD blocks served as 512), SCSI READ(10) of the payload (SCSI Manager, EMILE method); when that fails, stage 2 alone from the invisible file "Loader" of the HFS volume through the boot drive's driver; JSR to stage 2, return to the ROM when it returns | stage1.S |
| gate | 68000 code, first in stage 2: the model (Gestalt or the ROM checksum), CPU, MMU and ROM checksum from low memory, the ROM header and Gestalt. Supported family: 32-bit addressing set (PRAM, restart) when needed, then stage 2 goes on. Any other Mac or emulator: message on the screen, Mac profile when asked, return to the ROM ("Other Macs") | gate.c, stage2.S |
| stage 2 | Serial banner and machine facts, PTEST identity checks, physical RAM chunks (PTESTR per page, HWINFO[24..40]), memory layout and boot tables (memmap.h), CLUT, then takeover: interrupts off, VIA1/VIA2 quiet, GLUE A/UX mapping, caches and MMU off, copy into the block, MMU on, jump $F800D2 | stage2.c, stage2.S, memmap.h |

The parts that run after the takeover: cartridge.md "Cartridge".

## Use

- Requirements: a Quadra 800, Quadra 610 or 650, or Centris 610 or 650 (Gestalt machine types 35, 53, 36, 52,
  30), at least 8 MB of RAM (chip RAM, the 1 MB block and fast RAM; see memory.md "Memory layout"). Every other Mac
  stops cleanly ("Other Macs").
- File name: HD00_512.hda = SCSI ID 0, LUN 0, 512-byte sectors (BlueSCSI naming).
- Leave the floppy drive empty.
- If the Mac is in 24-bit mode, the gate sets 32-bit addressing in PRAM ($8A |= 5, as EMILE does)
  and restarts once (ROMBase+$0A ReStart at interrupt level 7, analysis/machines.md section 8); only on the
  supported family.
- Serial: 9600 8N1, the same text on both mini-DIN-8 ports (modem = SCC A, printer = SCC B).
- Screen: stage 2 paints black bands near the top as it progresses (1: screen found, 2: checks
  passed, 3: takeover; a fourth band below them: Mac profile written, diagnostics.md "Machine reports"). A failed
  precondition (less than 8 MB of RAM, a memory map without identity-mapped RAM, a damaged payload)
  shows a message box ("Not started: Kickstart (...)"); the Mac then starts from its next disk and
  serial says why.
- Keys held at the Mac startup or during stage 2's 3 s countdown: P the Mac profile ("Machine
  reports"), F the Full Check's Mac part (diagnostics.md "Full check"), D the hardware test (diagnostics.md "Hardware test").

## Other Macs

The disk is safe on every 68k Mac and emulator that starts from it. The gate (gate.c) runs before any
68020 instruction and before any hardware access: it reads low memory, the ROM and Gestalt (only where
the ROM has the trap), and writes RAM and the frame buffer the ROM set up. On a machine outside the
supported family it draws, in Kickstart's topaz 8 (fontgen.py), a box in the middle of the screen:

    Macintosh IIci is not supported yet.
    Startup continues with the next disk.

A third line, "The ROM differs from its checksum.", appears where the ROM in memory does not match its
checksum (an emulator that patches the ROM). With P held at the Mac startup or the report table's flag
set, the Mac profile is written first (diagnostics.md "Machine reports"; 68000 code as well). The message stays 5 s, or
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
- Results per model: tests/models.py (tests.md "Test suite") and analysis/machines.md section 6.4.

## Disk driver

macdrv/macdrv.S (out/macdrv.bin, 1214 bytes) is the driver in the driver partition. The Mac ROM loads it
from the boot disk and from every other disk whose map names it, and the ROM, stage 2's Mac profile and
Mac OS read and write the disk's Apple_HFS partition through it.

- Driver partition: blocks 64-95 hold out/macdrv.bin as the "Macintosh" Apple_Driver. `make DRIVER=<disk image>` copies
  the driver partition of a disk image instead (DONOR = the A/UX 3.1 disk in
  resources/os/hddump/appleaux/AUX31).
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
| Size | 4994 bytes (10 blocks) | 1214 bytes (3 blocks) |
| Mac startup to stage 2 (Ticks) | 39 | 39 |
| Reads of 64 KB (16 MB) | 2254-2313 KB/s | 4915-5067 KB/s |
| Reads of 512 bytes (1 MB) | 1204-1228 KB/s | 1498-1536 KB/s |

macdrv with polled transfers (SCSIRead) reads 2254 KB/s in 64 KB requests and 1059 KB/s in 512-byte
requests: the A/UX driver's figures match polled transfers. Not measured on a Quadra 800.

## Expected serial output

    ==== aosmac68k stage 2 loader v0 ...
    [s2] ... machine facts ...
    [s2] taking over in 3 s ......
    [vecs] cartridge early hook (exec coldstart), boot #01
    [vecs] ICR reads rewritten to read-clear stubs: 02, DISABLE/ENABLE to stubs: a1, plain-register writes to the alias: dd
    [vecs] resident init: fb ...
    [vecs] MMU on: custom-chip writes trapped (D2), blitter emulated
    [vecs] first VIA1 tick via vector offset 078 (level 6: GLUE A/UX mapping)
    [vecs] frame ... cop2 00035fe8 ...         (strap's insert-disk view)
    [hb] t ... frame ... wr ... blit ...       (every 5 s)

The screen then shows Kickstart 3.1's insert-disk picture (purple background, rainbow checkmark,
disk going into the drive).

A boot # that keeps counting up means exec is rebooting itself; [exc] / [alert] lines say why.

## Shut Down

`make shutdown` builds out/ShutDown; `python3 -I amiga/install.py <hdf>` puts it on a Workbench
volume as C:ShutDown and as the Workbench tool "Shut Down" in the root drawer. It flushes and
inhibits every disk filesystem, then switches the Mac off through VIA2 port B bit 2 (soft power,
as Linux via_shutdown and qemu's q800). A Mac without soft power shows a plain screen with
"The Macintosh is ready to be switched off." after 2 s.
