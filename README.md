# aosmac68k

AmigaOS 3.1 on the Macintosh Quadra 800: a 68040 Mac with no Amiga chipset boots stock Kickstart 3.1
(40.063) from a SCSI disk (a BlueSCSI card), and the port supplies what the Amiga hardware would.

- The custom chips and CIAs are emulated at their Amiga addresses under the 68040 MMU: reads are plain
  memory, writes trap into the cartridge, which gives them their hardware meaning (DESIGN.md D2).
- Native Amiga screens are drawn from the emulated chipset into the Mac's frame buffer; Picasso96 2.0
  with the port's Mac.card draws RTG screens directly (DESIGN.md D1, D5).
- Devices for the Mac's own hardware: SCSI, floppy, sound, serial and MIDI, Ethernet over the BlueSCSI's
  DaynaPORT, CD (boot/README.md, "Parts").

Status: in development. The target is the Quadra 800 only; the test suite runs in a patched qemu
(boot/docs/tests.md).

## The ROM

The port is made for Kickstart 3.1 (40.063), and its compatibility work is measured on it: the test suite, the
Kickstart write-site rewrites (DESIGN.md D4) and every game and program result. No Kickstart is in this
repository. With your own image as `boot/cart/ks.rom`, the build uses it.

Without `boot/cart/ks.rom`, the build boots the AROS ROM in `boot/rom/aros/`: the AROS Kickstart replacement
ROM by the AROS Development Team (https://aros.sourceforge.io), unmodified, under the AROS Public License 1.1;
its licence, source and the changes the port makes to its RAM copy at run time are in
`boot/rom/aros/NOTICE.md`. On it the port reaches AROS's Workbench; it is not what the port's compatibility is
measured on.

## Not included

No Kickstart, Workbench or Mac ROM image is in this repository; the build takes your own:

- a Kickstart 3.1 (40.063) image as `boot/cart/ks.rom` (else the AROS ROM above);
- a Workbench 3.1 hard-disk image (`AMIGA_PART=<hdf>` for the single-disk image);
- the Mac ROM is the one in the Quadra; qemu tests take a Quadra 800 ROM image (`MAC_ROM`).

## Build and test

`boot/README.md` is the index: the parts, the build targets (`make`, `make p96`, `make net`, ...), the
test suite (`make test TEST_HDF=<hdf>`) and the release build. The topic files are in `boot/docs/`.
