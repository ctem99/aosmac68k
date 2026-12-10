# boot/: real-Mac boot image (BlueSCSI)

Builds out/HD00_512.hda, an Apple Partition Map disk that a 68040 Mac ROM boots from SCSI. Its boot
blocks load stock Kickstart 3.1 (40.063) plus the aosmac68k cartridge and hand the machine to
exec (DESIGN.md D3, D4).

This file is the index. The topic files in docs/ hold the details; only the one a task needs is to be read.

## Parts

| Part | Contents |
|---|---|
| stage1.S | boot blocks: reads the payload, calls stage 2 |
| gate.c, divmul.c, fontgen.py | 68000 code first in stage 2: model check, message on other Macs |
| stage2.c, stage2.S, stage2.ld, bootcfg.c, s2prof.c, mactrap.inc | stage 2: machine facts, boot settings, Mac profile, memory layout, takeover |
| memmap.h, autocfg.h, bootcfg.h, caps.h, report.h, hwctx.h, sccclk.h | shared formats: memory layout, Automatic settings, settings block, capability table, report table, hardware test hand-over, TRxC clock measurement |
| macdrv/ | Mac disk driver of the driver partition |
| cart/ | the cartridge at $F00000: virtual chips, MMU tables, devices, diagnostics |
| cart/bootmenu/ | Early Startup Control (menu module and resident stub) |
| cart/floppy/ | trackdisk.device, drive lines, disk DMA, image file reader |
| cart/devices/ | audio.device, serial.device and other devices of the cartridge |
| p96/ | Mac.card, the Picasso96 board driver |
| net/ | daynaport.device, dhcpc, httpget, the AmiTCP/IP installs, the build checks chkautoinc.py and chkops.py |
| amiga/ | AmigaOS programs and installs: Floppy, ShutDown, Install, macmidi, printer and WHDLoad settings |
| cd32/, cdfs/, diskimage/ | cd.device and freeanim.library, CD filesystem install, diskimage.device install |
| hwtest/ | hardware test and the Full Check's Mac part, without AmigaOS |
| bench/, bench/hwprobe/ | test programs with their host scripts, HWProbe |
| tests/ | test suite, qemu helpers and patches, trace scan, model test bed |
| mkimage.py, mkcd.py, reports.py, serialcap.py | boot disk image, install CD, report reader, capture of USB serial adapters |

## Build

    make            # needs m68k-elf-gcc/binutils and hfsutils (hformat); AGA chip set (Alice/Lisa)
    make ocs        # the same with the OCS chip set: out/ocs/HD00_512.hda, out/ocs/vecs.elf
    make p96        # out/p96/Mac.card (install: p96/install.py <hdf>)
    make net        # out/net/daynaport.device, dhcpc, httpget (install: net/install.py <hdf> --id <SCSI ID>)

Further targets (hwprobe, installer, shutdown, floppy, macmidi, cd32, cd, the bench programs) and the
build variables (O=, S2FLAGS=, DRIVER=, KEYLOG=, AKIKO=, HTFLAGS=) are named in the topic file of their
area and in the Makefile.

A changed header, compile flag, build variable or compiler rebuilds exactly the outputs that use it: each
compile records its flags and the headers it read, so no "make clean" is needed (deps.mk, which also says
how a compile rule is written).

## Test

    make test TEST_HDF=<hdf>        # the whole suite in qemu: docs/tests.md "Test suite"
    make layouttest TEST_HDF=<hdf>  # the suite on perturbed memory layouts

## Release

    make RELEASE=1 && make RELEASE=1 p96          # out/release/, Mac.card in out/release/p96/
    make RELEASE=1 single AMIGA_PART=<hdf>        # out/release/HD0_512-single.hda
    make RELEASE=1 scan                           # trace scan of out/release again
    make RELEASE=1 cd CD_ADFS=<drawer>            # install CD: docs/install.md "Install CD"

A release build scans what it produces; a hit fails the build (docs/release.md).

## Rules for every change

- Stage 2 must be position independent. The Makefile links it at two addresses and the two
  binaries must be identical.
- Every text follows ../LANGUAGE.md.
- Rules of one area stand in its topic file: the menu's call table (docs/bootmenu.md), the report files
  (docs/diagnostics.md "Machine reports"), release builds and the scan lists (docs/release.md), the test
  volume image (docs/tests.md).
- A fact stands in one topic file; other files cite it as `<file>.md "Section"`. Section names that
  code comments cite keep their names.

## Topic files

| File | Covers | To be read for work on |
|---|---|---|
| docs/loader.md | boot path (ROM, stage 1, gate, stage 2), use and requirements, other Macs, disk driver, expected serial output, Shut Down | stage1.S, gate.c, stage2.*, macdrv/, startup keys, startup failures |
| docs/cartridge.md | parts of the cartridge, vector table and interrupts of programs, WHDLoad, 68000 compatibility, CPU Options | cart/vbr.c, cart/m68k.c, cart.S, exceptions, games and WHDLoad |
| docs/memory.md | memory layout, MMU tables, ColdReboot, Memory Options, chip RAM size, 24-bit addressing | memmap.h, the MMU, the handoff page, RAM sizes |
| docs/bootmenu.md | Early Startup Control, menu module and call table, capability table, ghosting, Automatic, settings block, Paula levels, profiles | cart/bootmenu/, autocfg.h, bootcfg.h, caps.h, a new setting or page, sound output |
| docs/p96.md | Picasso96 Memory, board memory, DAFB video base | p96/, RTG display |
| docs/devices.md | ADB keyboard and mouse, SCSI block transfers of macscsi.device, diskimage.device | cart/adb.c, cart/scsi.c transfers, disk image files |
| docs/cd-hfs.md | CD-ROM units, CD32 programs (cd.device, Akiko trace), Mac volumes, the filesystem handler (HFS read/write, HFS+, ISO 9660) | cart/scsi.c units, macfs/, cdfs/, cd32/ |
| docs/floppy.md | trackdisk.device, drive lines and disk DMA, Floppy command, disks at startup, limits | cart/floppy/, amiga/floppy.c, Floppy Options, trackloaders |
| docs/serial-midi.md | MIDI Clock, serial.device, Paula's serial port, CAMD driver, SLIP, Kermit, printing | cart/devices/serial.c, sccclk.h, amiga/macmidi.c, net/slip_install.py |
| docs/install.md | install CD layout (mkcd.py), installer, OS 3.9 | mkcd.py, amiga/installer.c |
| docs/diagnostics.md | HWProbe, machine reports (Mac profile, crash capture, diagnostic run, snapshot), Full Check, hardware test, status overlay, RAM log | bench/hwprobe/, s2prof.c, cart/crash.c, cart/diagrun.c, hwtest/, report.h, reports.py |
| docs/tests.md | test suite and its tests, qemu build and patches, layout test, model test bed, build checks, bench command | tests/, a new test, a failing test |
| docs/release.md | -DRELEASE, trace scan, releases | a release, tests/scan.py and its lists |
