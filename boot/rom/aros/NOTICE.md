# AROS ROM

The two ROM images in this directory are the AROS Kickstart replacement ROM for m68k Amigas, made by
the AROS Development Team (https://aros.sourceforge.io, https://github.com/aros-development-team/AROS).
They are AROS Research Operating System software, Copyright (C) 1995-2026 The AROS Development Team,
licensed under the AROS Public License version 1.1: the file LICENSE here, also at
https://aros.sourceforge.io/license.html. The AROS distribution's acknowledgements of third-party code
are in ACKNOWLEDGEMENTS.

The images are not part of aosmac68k and are not covered by its terms. They are distributed here as
executables, unmodified, as the AROS project published them.

## Where they come from

| File | sha256 |
|---|---|
| aros-rom.bin (main ROM, mapped at $F80000) | f765a8b82a558d25b46a2da9a86606d62f9403dee6d614df71bc0cbcb84b7146 |
| aros-ext.bin (extension ROM, mapped at $E00000) | e943b5c56ff8c8d2a638282af1bd625a9c2950b7f786894e2a9df70839674f84 |
| LICENSE, ACKNOWLEDGEMENTS | as in the package below |

- Package: AROS nightly build 20261210, AROS-20261210-amiga-m68k-boot-iso.zip
  (https://sourceforge.net/projects/aros/files/nightly2/20261210/Binaries/AROS-20261210-amiga-m68k-boot-iso.zip/download;
  sha256 1870d621b927cd2ebd2ad5c2eddba2b585bd890a4d9a05da8d8ace4e9022de2f). The images are
  boot/amiga/aros-rom.bin and boot/amiga/aros-ext.bin of the package's aros-amiga-m68k.iso; LICENSE and
  ACKNOWLEDGEMENTS are at the top of the package.
- Source code: the Source Code of these executables is available under the terms of the AROS Public
  License from the AROS project's repository, https://github.com/aros-development-team/AROS, at commit
  79f9976d5b1ae5303d9dc292329456253b0acae1 (2026-12-09), the revision the ROM names ("Version Git
  79f9976d5b"). The m68k Amiga parts are in arch/m68k-amiga/.

## What aosmac68k does with them at run time

The files stay unmodified. When aosmac68k starts the AROS ROM on a Macintosh, its loader reads the two
images into RAM, changes these words of that copy (boot/stage2.c aros_patch, in this repository) and copies
it to the ROM's addresses; its cartridge (boot/cart/devices/romdev.c) disables trackdisk.device there. The
changes are made because the Mac has no Amiga chipset:

- arch/m68k-amiga/boot/cpu_detect.S: the four MOVECs to the transparent translation registers become
  NOPs (the cartridge's MMU set-up keeps its own);
- arch/m68k-amiga/kernel/kernel_timer.c: the two waits for the CIA-A TOD tick lose their branch;
- arch/m68k-amiga/kernel debug output: its character routine jumps to the cartridge's console;
- arch/m68k-amiga/expansion/configchain.c: no Zorro III configuration read at $FF000000 and no
  motherboard RAM scan above 16 MB;
- the RomTags of mmu, trackdisk.device, audio.device and battclock.resource are disabled; the
  cartridge's own modules replace the last three.

The code that makes these changes is in this repository (first written 2026-12-10).

## Warranty

The AROS Public License, section 7: the Covered Code is provided "AS IS", without warranty of any kind.
