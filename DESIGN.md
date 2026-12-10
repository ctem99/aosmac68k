# aosmac68k: design decisions

Each entry states what holds now and why. How it works in detail: the code named, and boot/README.md.

## D1. AmigaOS 3.1 with no Amiga chipset; the display from the Mac's video hardware

- A 68k Mac has no OCS/ECS/AGA chipset. AmigaOS 3.1 runs without it, and its display comes from the Mac's
  own video hardware.
- The MacroSystem DraCo is an analogy (AmigaOS on 68k hardware that is not an Amiga), not a template. None
  of its choices binds the design: its extension ROM makes graphics.library's blitter, copper and sprite
  calls no-ops and shows everything through an RTG system.
- Chosen: two display paths side by side (D5). Native Amiga screens come from the emulated chipset;
  Picasso96 2.0 with the port's Mac.card draws RTG screens in the Mac frame buffer.

## D2. Custom chips and CIAs as read-only pages under the 68040 MMU

- Why: exec's interrupt model is Paula's INTENA/INTREQ (exec/interrupts.asm). DISABLE/ENABLE write $DFF09A
  directly (exec/ables.i 33-61) and are compiled into ROM modules and applications. Cause() works through an
  INTREQ bit (tasks.asm 822). Interrupt servers expect A0 = $DFF000 (interrupts.asm 1115). The registers
  therefore exist at their Amiga addresses, and no code is patched. tools/hwscan.py and hwscan2.py list
  where the 3.1 Kickstart source touches the custom chips and CIAs, per module.
- The custom page $DFF000 and the CIA pages $BFE000/$BFD000 are RAM cells mapped read only. A read is a
  plain memory access. A write raises an access fault (format $7 frame); the handler completes the pending
  write-backs through custom_write() and cia_write(), which give the registers their hardware meaning
  (boot/cart/chip.c, vecs.c). A MOVEM to a page runs once with the page writable under trace, and the
  changed cells are replayed.
- Interrupts: the Mac sources (VIA1 tick, SCC, sound chip) arrive on the cartridge's own vector
  table (boot/cart/vbr.c) and set bits of a software INTREQ. Enabled bits are delivered through exec's
  IntVects as Amiga interrupt levels. exec is the stock one; there is no Mac variant of exec.
- INTENA and INTREQ writes take the trap, except Kickstart's: DISABLE and ENABLE, which the early hook rewrites
  to stubs, and the others, which are Line-A sites (D4).

## D3. The Mac layer as a cartridge at $F00000, Kickstart at $F80000, both in RAM

- Why: exec scans $F00000-$F7FFFF for RomTags (romconstants.i CART_LOWER/CART_UPPER, coldstart.asm
  1043-1059) and, when the word at $F00000 is $1111, jumps to $F00002 early in its cold start
  (coldstart.asm 428-441). The Mac layer needs no change to exec: it is $1111, a JMP to the early hook and
  residents with RomTags (boot/cart/cart.S).
- Kickstart is the stock 3.1 image (40.063), copied to RAM at $F80000. Changes at load time only: the
  RomTags of modules replaced by Mac-native ones are disabled by name (boot/cart/devices/romdev.c:
  battclock.resource, audio.device, bootmenu, trackdisk.device), exec's MOVECs to the TT registers are made
  NOPs by the early hook, register write sites are rewritten (D4), and the checksum is refitted at a ColdReboot.
- Mac-native modules are residents of the cartridge (boot/cart/devices/, scsi.c, floppy/), under the
  Kickstart module's name where they replace one.
- $F00000-$FFFFFF is one 1 MB block of physical RAM: cartridge, register cells, MMU tables, handoff page and
  Kickstart. Layout and placement: boot/memmap.h. Mac I/O and video are reached through the TT registers,
  noncachable serialized.
- Toolchain: m68k-elf-gcc and GNU as for everything, the Early Startup Control fork of the v40 bootmenu.c
  included. No 3.1 module is rebuilt with Commodore's tools. For a byte-exact rebuild of a 3.1 assembler
  module, tools/asm-eval/ holds the route: CAPE 2.52 with hx68's immediate encodings as a source pre-pass,
  and vasm for the lines CAPE rejects. Of the 16 machine-independent exec sources, 11 come out identical to
  Commodore's hx68 objects; the other 5 shipped objects (memory, sad, semaphores, devices, interrupts) come
  from another source revision. hx68 itself is not available.

## D4. Loading by boot blocks under the Mac ROM; interrupt switches stay on the trap

- The Mac ROM boots the disk as it boots a Mac OS disk: the driver partition, then the boot blocks
  (stage 1), which load stage 2. Stage 2 reads the machine facts through the ROM, turns unsupported Macs
  back to the ROM, builds the memory layout and the boot tables, takes the machine over, copies the
  cartridge and Kickstart into the block and jumps to $F800D2 (boot/stage1.S, gate.c, stage2.c). Why: no
  Mac OS is needed on the disk.
- A Mac OS application as loader is not built. It is planned as an installation route that needs no
  repartitioning: a System 7 application that starts the loader and Kickstart from its folder.
- The qemu q800 -kernel bench stays the fast path for development.
- Kickstart's write sites are rewritten at load time by the early hook (boot/cart/vecs.c vecs_early), so that
  they take no trap (D2). Stock Kickstart 40.063 holds 171 `move.w #imm,$DFF09A` sites: the 75 DISABLE
  (`33FC 4000 00DF F09A`) and 86 ENABLE (`33FC C000 00DF F09A`) become `jsr intena_off.l` or
  `jsr intena_on.l` and a NOP (cart.S). 221 MOVE and CLR sites to plain registers (those custom_write only
  stores: chip.c cus_plain) write through the register cells' alias $DFE000 instead, one word changed each: 75
  with an absolute address, 146 through an address register that holds $DFF000 on every path to them
  (boot/tests/kssites.py). 134 other MOVE sites to the custom page (83 with an absolute address to a register with
  side effects, among them the other INTENA writes and the $DFF09C sites, and 51 through an address register)
  become Line-A sites at each start (vecs.c ks_aline, cart.S aline_hook): one word each. The A-line exception
  carries the write out. Kickstart's CLR sites to such registers and a "(An)"
  source stay on the trap.
- Open as speed measures: lazy masking (the cell's page write protected only while a Mac interrupt is pending),
  and the same rewrites for loaded programs through a LoadSeg hook (per-game Line-A lists).

## D5. The chipset in software, Picasso96 for speed, no chipset hardware

1. Virtual chipset (boot/cart/): register writes are emulated at the D2 trap. Blits run at once in software,
   the copper list is interpreted per frame, and the renderer converts the bitplanes in chip RAM to the Mac
   frame buffer. OCS, ECS and AGA are presented; the choice is made in Hardware Options, and AGA is the
   build default.
   - Chip RAM is ordinary Mac RAM and VRAM holds only the converted frame, so VRAM size does not limit the
     Amiga modes. The limits are CPU time per converted pixel and VRAM write bandwidth.
   - The OS offers AGA screen modes only after SetPatch has called SetChipRev (graphics/c/great.c); a
     program that drives the AGA registers itself needs no SetPatch.
   - Cycle-exact raster timing is not reproduced.
2. RTG: Picasso96 2.0 with Mac.card (boot/p96/) in the Mac's own display modes, 8, 16 and 32 bits.
   graphics.library is not patched to draw into the frame buffer.
3. A real chipset on an FPGA card in the processor direct slot: an idea only, not planned.

## D6. The Workbench 3.1 volume from the six ADFs

- tools/wb31_hdf_install.py follows the hard disk path of Install3.1:Install/Install with the defaults
  (English, no printer drivers, no keymaps, NTSC monitor in Devs/Monitors). Two deviations: the whole Locale
  disk and the whole Storage disk are copied. Protection bits, dates and comments are those of the ADFs.
- tools/wb31_hdf_prep.py first puts on the formatted volume what Format and the Installer leave and no ADF
  holds: the Trashcan drawer, Trashcan.info and Storage.info. Their bytes come from the volume image of an
  earlier Install3.1 run, taken before any disk was copied (not in this repository).
- Check values of the result: 572 files, 92 directories, 3335024 bytes of file data; `verify` matches all
  571 manifest files, and `xdftool fsck` is clean.
