# aosmac68k

AmigaOS 3.1 for 68k Macintosh computers. A 68040 Mac with no Amiga chipset boots stock Kickstart 3.1
(40.063) from a SCSI disk (a BlueSCSI card). The port stands in for the Amiga hardware:

- The custom chips and CIAs are emulated at their Amiga addresses under the 68040 MMU. A read is a plain
  memory access; a write traps into the cartridge, which gives it its hardware meaning (DESIGN.md D2).
- Native Amiga screens are drawn from the emulated chipset into the Mac's frame buffer. Picasso96 2.0
  with the port's Mac.card draws RTG screens directly (DESIGN.md D1, D5).
- Devices on the Mac's own hardware: SCSI, sound, serial and MIDI, Ethernet over the BlueSCSI's DaynaPORT,
  CD-ROM. Floppy drives DF0:-DF3: on ADF images in RAM (boot/README.md "Parts").

Status: in development. The current target is the Quadra 800. The loader also starts on the Quadra and
Centris 610 and 650, which have the same ROM and are not tested on their own; every other Mac is turned
back to its ROM (boot/docs/loader.md "Other Macs"). Other 68k Macs follow, in this order: the 610/650
family, the Quadra 700, the Quadra 605 and LC 475, 68030 Macs (the SE/30 first), the IIci and IIsi, then
68020 and 68000 Macs. The test suite runs in a patched qemu (boot/docs/tests.md).

## The ROM

The port is made for Kickstart 3.1 (40.063). Its compatibility work is measured on that ROM: the test
suite, the Kickstart write-site rewrites (DESIGN.md D4) and every game and program result. No Kickstart
image is in this repository. A Kickstart 3.1 image placed as `boot/cart/ks.rom` is used by the build.

Without `boot/cart/ks.rom`, the build boots the AROS ROM in `boot/rom/aros/`: the AROS Kickstart
replacement ROM by the AROS Development Team (https://aros.sourceforge.io), unmodified, under the AROS
Public License 1.1. Its licence, its source and the changes the port makes to its RAM copy at run time are
in `boot/rom/aros/NOTICE.md`. On the AROS ROM the port reaches AROS's Workbook desktop. The port's
compatibility is not measured on it.

## Not included

No Kickstart, Workbench or Mac ROM image is in this repository. The build takes them from the builder:

- a Kickstart 3.1 (40.063) image as `boot/cart/ks.rom` (without it, the AROS ROM above);
- a Workbench 3.1 hard-disk image (`AMIGA_PART=<hdf>` for the single-disk image);
- the Mac ROM: the one in the Mac; qemu tests take a Quadra 800 ROM image (`MAC_ROM`).

## Build and test

`boot/README.md` is the index: the parts, the build targets (`make`, `make p96`, `make net`, ...), the
test suite (`make test TEST_HDF=<hdf>`) and the release build. The topic files are in `boot/docs/`.
