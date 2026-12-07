# Diagnostics: hardware probe, machine reports, Full Check, hardware test, RAM log

HWProbe, the report files on the HFS partition, the Full Check, the hardware test and the RAM log of
development builds. Index: ../README.md.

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
| `CART` | handoff page, boot settings, INTENA/INTREQ/DMACON/ADKCON, custom register cells, both copper lists decoded, CIA cells, the extension's counters and state per part (blitter, renderer, MMU, CIAs, Paula, audio.device, serial.device, ADB, joystick layer, SCSI), the trapped custom-register writes by register and site (development builds), the interrupts per Mac level that no source of the extension claimed ("Unexpected interrupts by level": [0] the spurious interrupt, [1] and [6] VIA1 without its shift register or timer 1 flag, [2] and [3] every one, [4] the SCC without serial.device, [5] the sound chip without a status bit, [7] the level 7 autovector, passed on to the Amiga table), RAM chunks and reserved ranges, MMU translation ranges; the RAM log to S:Probe/RAMLog.txt | none |
| `RAMLOG` | the RAM log ring to S:Probe/RAMLog.txt | none |
| `SYSTEM` | exec (tasks with stack use, libraries, devices, resources, interrupt vectors and servers, memory), DOS list, screens, ChipRevBits0, display database, Picasso96 boards and modes | none |
| `TEST [SIZE=KB]` | blitter patterns against a reference (copy, descending copy, minterm, fills, five lines), copper COPER timing (native display only), CIA timers against VIA1 T2, audio.device tone, Paula DMA tone with its interrupt rate, channel A loopback, free fast RAM test, SCSI read verify (two reads, READ(10) against CMD_READ) | tones; COP2LC restored; serial as SERIAL |
| `SOFTWARE` | resident modules (address, version, priority, owner), trap and exception code of every task, the CPU vectors through the vector layer (CPU table and Amiga table, owner of each slot), memory lists with free-chunk sizes, the crash report log | none |
| `REPORTS` | the report table and the Mac profile, diagnostics and crash report files of the boot disk, copied into S:Probe (text with LF line ends) | none |
| `SNAPSHOT` | levels 1 and 2 as recorded on the boot disk, then SYSTEM, SOFTWARE, CART, CPU, REGS ALL, TIMERS, ADB, SCSI, DAYNA and FLOPPY (no motor); also written to Snapshot.txt on the HFS partition ("Machine reports") | Snapshot.txt on the boot disk |
| `PROFILE [ALWAYS\|KEY] [WRITE]` | when stage 2 collects the Mac profile: at every Mac startup or with P held | `WRITE`: the report table's flag |
| `VALIDATE [WRITE] [KEYS=n] [POWEROFF] [PENDING]` | the Full Check's AmigaOS part ("Full check"): one PASS / FAIL / CHECK line per item with the measured value and the expected range, into S:Probe/Validate.txt and slot 1 of Full check.txt; the Mac part appended as recorded | `WRITE`: the scratch area; `POWEROFF`: switches the Mac off |
| `SPEED [TICK] [WRITES] [RENDER] [MACCARD] [SCSI] [PAULA] [WORKBENCH] [VBR0] [FORMS] [BLITTER] [CPU] [UNIT=id] [ICON=x,y] [WRITE] [FORCE]` | the costs of the extension's chip set emulation and of the Mac drivers, the write forms, the blitter, exceptions, flushes and VIA accesses ("Speed set"), into S:Probe/Speed.txt | screens and windows opened and closed; Paula level set per measurement and restored; caches off for some measurements and restored; the write forms' cells and page 0's vectors 252-255 written and restored; `WRITE`: SCSI writes to unit `UNIT=`; `FORCE`: the write forms a 68040 does not survive before P1a; VBR 0 last |
| `DAFB` | the DAFB and Swatch registers as found, decoded; the current line; the three Swatch interrupts (assertion, clear address, period); colour registers, page mode and the block write map on a saved VRAM area; VRAM timing with page mode off and on; the CLUT read, compared and written back without NOP ("DAFB set") | at IPL 7, each part put back: VRAM test area, colour registers, page mode, block write, interrupt mask, cursor and animation lines; CLUT rewritten with the values read, only when they are the palette in use |
| `DISPLAY50 [SECS=n]` | the opt-in 50 Hz trial: 512 active lines at 50 Hz with the running line timing, into S:Probe/Display50.txt ("DAFB set"); not part of ALL | Swatch VHLINE, VSYNC, VFP, VFPEQ; put back at once when the frame period does not become 20 ms, else after n seconds (10) unless Return confirms; a confirmed timing stays until the next restart |
| `ALL [FLOPPY]` | SYSTEM, CART, CPU, REGS ALL, TIMERS, SOUND, SERIAL, ADB, SCSI, DAYNA, FLOPPY, CACHE, DAFB, TEST in S:Probe/All.txt, then RAMLOG; `FLOPPY` adds the floppy motor, seek and reads | as the sets |

Switches: `WRITE` (monitor writes, Toolbox settings, file write test, PROFILE), `FORCE` (Toolbox commands
without page `$31`), `TO=<file>`, `QUIET`, `UNIT=<id>`, `SIZE=<KB>`, `SECS=<n>`, `CYL=<n>`, `HEAD=<n>`, `MODE=<n>`, `TRACKS`;
VALIDATE: `KEYS=<n>` (key window, 10 s), `POWEROFF`, `PENDING` (only when stage 2 ran the Mac part at this Mac
startup: HWINFO[22] bit 2, cleared; bench/hwprobe/install.py puts `C:HWProbe VALIDATE PENDING` into
S:User-Startup).

### Speed set

`HWProbe SPEED` writes one line per value, `<item>: <value> <unit>`, timed on VIA1 timer 2 and the extension's
tick count (bench/hwprobe/speed.c, its header lists the method per part). Parts named on the command line run alone;
none named: all, VBR 0 last (the Amiga vector table stays at page 0 afterwards). Values: the tick's cost and share (the cost also with both caches off),
one trapped custom-register and CIA write, a BLTAFWM write through the cells' writable alias $DFE000 (no trap; timed at
IPL 7), the CPU time per word of an emulated blit (A to D copy, A, B and C to D cookie-cut), at IPL 7 an A-line
exception with RTE through a private vector table, PFLUSHA and PFLUSH (An) each with the table walk after it, CPUSHA BC
with clean caches and after 4 KB written, a VIA1 register read and write, the
renderer per display mode (an unchanged frame with its copper run and signatures, its rolling band and the band's
rows; a redrawn row, a full frame; on the lores screen an unchanged and a full frame with both caches off), on the
lores screen the frames until a change the CPU draws into a bitplane shows on the Mac screen, Mac.card
fill, copy, scroll, planar blit, text and pixel, macscsi.device CMD_READ and CMD_WRITE of 64 KB and 512 bytes, the
Paula mixer per level, a Workbench window drag, 64 pointer moves and a drawer opening (`ICON=x,y`: the volume icon;
the first opening, then the later ones), the trapped custom-register writes per second on the idle Workbench and in
a window drag; the write forms: one byte, word, long, long at an odd address and MOVEM.L write into the custom page
($DFF040-$DFF04F) and into page 0 (vectors 252-255), each "right" or "wrong" against the bytes expected, with the
extension's fault count (`FORCE`: also a long across the custom page's start, MOVE16 and TAS, which the extension does
not complete on a 68040 with write-back slots before analysis/gap-plan.md P1a: it hangs or crashes there, so on the
Quadra they run only after P1a); CIA-A PRA and VHPOSR reads on VBR 0. The real-machine figures of these values answer
analysis/gap-plan.md H1 (Q6, R2, R5); the reference holds qemu's. Last, the section "Trapped custom-register writes" of a
development build: the writes since the extension's start per register, and its most frequent writing sites
from one write in 7 (PC, samples, form, register, the five words at the PC when the report is written;
cart/chip.c trap_note). In qemu the PC is the
writing instruction's (its 68040 restarts the instruction); a write completed from the frame's write-backs (a
real 68040) carries "+write-back" and the PC of the instruction executing when the fault was detected, a later
one (M68040 UM 8.2.1, 8.4.6). `python3 -I tests/sites.py <report>... [--rom cart/ks.rom]` turns the section of
Speed.txt or Extension.txt (CART) into a site list (Kickstart offset or program address); the speed test writes
out/tests/speed/sites.txt. Each value is the median of
repeated measurements started at a vertical blank (five for most; speed.c header); the Workbench values are busy time, without the time the system waits.
The report text stays in memory until the last measurement, so no file write falls between them. The test speed (docs/tests.md "Test suite") compares them with
tests/ref/speed.txt.

The extension state comes from its diagnostic table (cart/diag.h; address in RTGINFO[15]): numbered
cells only, the labels are in the probe's string table. ADB requests go through the extension's
one-shot request byte; the replies come from its transaction log (cart/adb.c), so the probe never
drives the VIA1 shift register itself. Reports hold numbers as read: under qemu the floppy status lines,
the SCC loopback rate, the cache timings and the sound chip status bits do not show Quadra 800 behaviour.

### DAFB set

`HWProbe DAFB` (bench/hwprobe/dafb.c; analysis/gap-plan.md H2) answers the DAFB and Swatch questions of
analysis/possibilities.md section 5 (1, 2, 3, 10) and pitfalls.md R8 and H11 on the real Quadra; in qemu it
checks the function only. Sources: Apple's DAFB II specification 343S0128-A (bitsavers DAFBII_ACDC.pdf,
"[DAFB2]"), HardwarePrivateEqu.a, DAFBDriver.a and DepVideoEqu.a of System 7.1. The report:

- the Mac ROM checksum, the video RAM size (RTGINFO[10] or HWINFO[43]) and the frame buffer (RTGINFO);
- DAFB registers +$00-$2C and Swatch registers +$100-$16C as found (bits 11-0 and the long as read; the clear
  addresses +$10C, +$110, +$114 are not read, an access clears), the video base against the frame buffer
  base, the Configuration register decoded ([DAFB2] 6.6.1: bit 0 word interleave, 1 row interleave, 2
  interlace, 3 convolution, 4 video refresh, 7-5 refresh cycles minus 1, 8-11 the added clocks of CAS width,
  RAS width, RAS precharge and page mode writes), and the vertical registers as a field ([DAFB2] 6.6.2.3:
  half-lines from a zero point inside sync; VBPEQ < VBP < VAL < VFP < VFPEQ < VSYNC < VHLINE);
- the current line (+$16C) read for 25 ms: range, changes, lines a second;
- the Swatch interrupts by bit ([DAFB2] 6.6.2.1: bit 0 VBL, cleared by an access to +$114; bit 1 animation
  line, +$110; bit 2 cursor line, +$10C): the status 25 ms after a clear with every bit masked, then per bit
  with the cursor line at VAL / 2 + 100 and the animation line at VAL / 2 + 200: the time to the first
  assertion and the current line then, which clear address clears it, the period to the next one; mask and
  lines put back. The Mac OS driver's slot interrupt is the cursor line interrupt (DAFBDriver.a: CrsrLine =
  VFP / 2 + 1, mask `$4`, cleared through +$10C), and that is the bit qemu models (a 16.6258 ms timer); the
  DAFB's interrupt reaches no CPU level here (VIA2's IER is cleared), so every test polls the status;
- colour registers (+$30-$3C: written, read back, put back), page mode enable (written to the other value and
  read back, unless word interleave is on: DAFBDriver.a keeps page mode off then) and the block write map:
  32 longs, one data bit set each, written to 16-byte blocks of `$A5` with block write enabled; the result is
  "as the specification" (data bit 8n+m, m 0-3, writes colour register byte n into byte n of longword m;
  [DAFB2] 6.5.5), "none" (plain writes) or the changed bytes per bit; also which bytes a MOVE16 line of
  enable masks changes;
- VRAM timing on the 8 KB test area (the end of the video RAM, else below the picture), page mode off and on:
  long writes and reads in sequence, long writes each in another 1 KB row (a page miss each, [DAFB2] 6.5.4),
  MOVE16 lines RAM to VRAM and VRAM to RAM, and with block write the 16-byte block writes and MOVE16 lines of
  them; ns per access and MB/s ([DAFB2] Table 12 gives the DAFB II's clocks);
- the CLUT (AC842, index +$200, data +$213) read twice from index 0, against a linear ramp and the front RTG
  screen's colours (GetRGB32); when the read is the palette in use, written back as read without NOP between
  the bytes, as Mac.card writes it, and read again (on a difference, once more with a NOP).

Everything that writes VRAM or a DAFB register runs at IPL 7, below 60 ms a span, and puts back what it
found. Mac.card has one mode, the depth of Display Mode (Hardware Options), so the palette and video base
of every depth come from one run per depth.

`HWProbe DISPLAY50 [SECS=n]` reads the vertical registers (a consistent, non-interlaced field) and the frame
period (bit 0, else bit 2), sets VHLINE to the even value nearest VHLINE x 20 ms / period, VFP to VAL + 1024
(512 lines), VFPEQ and VSYNC at their distances, and measures the period again: not 20 ms within 2 %, the
registers go back at once; else the Shell asks for Return within n seconds (10) and puts them back without
it. The 50 Hz timing of analysis/possibilities.md BN3 route 2 at VGA's 31.47 kHz is VHLINE 1258-1260; in qemu,
which takes no Swatch timing, the registers go back at once.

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
hwtest); the VIA1 tick runs slower than 3917 Hz there. What else differs under qemu: "Hardware probe" (last
paragraph) and "Hardware test" (qemu).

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

## RAM log (development builds)

The cartridge keeps its console text (without CRs, whether or not the serial console is on) in a
32 KB ring at blog_buf (cart/link.ld: after the data copy, outside the loaded image). The RomTag
"bootlog" (cart/bootlog.c, RTF_AFTERDOS, priority -125) is initialised by dos.library's boot process
before the startup-sequence; it starts the process "Boot log", which rewrites S:Boot.log every 2 s
while the log grows, until 10 s after the Workbench process exists (at most 180 s). No requester
while S: is not there (pr_WindowPtr -1). No script or file on the disk is needed. Ring overflow
keeps the last 32 KB.
