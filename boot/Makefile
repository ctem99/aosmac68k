# aosmac68k real-Mac boot image (BlueSCSI). See README.md.
CC      = m68k-elf-gcc
LD      = m68k-elf-ld
OBJCOPY = m68k-elf-objcopy
# -fno-delete-null-pointer-checks: address 0 is memory here (vectors, page 0). Without it -O2 drops a null
# test that follows a dereference and puts a trap (TRAP #7) on a path that reads through a null pointer
# (-fisolate-erroneous-paths-dereference needs -fdelete-null-pointer-checks; analysis/pitfalls.md T2).
CFLAGS  = -mcpu=68040 -O2 -ffreestanding -fno-builtin -fno-tree-loop-distribute-patterns -fno-delete-null-pointer-checks \
          -nostdlib -Wall -Wno-array-bounds
# driver partition: our driver (macdrv/macdrv.S); DRIVER=$(DONOR) builds the image with the A/UX 3.1 driver
DONOR   = /Volumes/osport/resources/os/hddump/appleaux/AUX31/AUX31.img
DRIVER  ?= $(O)/macdrv.bin
PY      = python3 -I
# net/chkops.py: every compiled binary is checked, in its functions only (ELF symbol table), for the
# m68k-elf-gcc 16.2 -O2 auto-increment miscompile ("move.b (a0)+,0(a0,a5.l)", net/chkautoinc.py) and for
# MOVE16, TAS, CAS, CAS2, ILLEGAL and gcc's TRAP #7; --fpu (the cartridge) also for FPU instructions;
# --allow function:RULE for a test program's deliberate instruction
CHKBIN  = $(PY) net/chkops.py
# make RELEASE=1: no diagnostic log text in stage 2, the cartridge and Mac.card (-DRELEASE), neutral
# RomTag and partition names, no RAM log (cart/bootlog.c); output in out/release/, checked by "make scan"
RELEASE ?=
RELFLAGS = $(if $(filter 1,$(RELEASE)),-DRELEASE)
# release builds scan what they produce (tests/scan.py, "Trace scan" below); a hit fails the build
SCAN     = $(if $(filter 1,$(RELEASE)),$(PY) tests/scan.py,@true)
CFLAGS += $(RELFLAGS)
# make KEYLOG=1 O=out/keylog: test build that logs every ADB key and mouse-button change (cart/adb.c)
CFLAGS += $(if $(filter 1,$(KEYLOG)),-DKEYLOG)
# make AKIKO=1 O=out/akiko1 (no Akiko) or AKIKO=2 O=out/akiko2 (Akiko ID and C2P): test build that traces
# every access to the CD32 Akiko registers at $B80000 on the console (cart/akiko.c)
AKIKO ?=
CFLAGS += $(if $(AKIKO),-DAKIKO=$(AKIKO))
# Output directory and chip set. "make" = $(O)/ with the AGA chip set presented (Alice/Lisa ids,
# -DCHIPSET_AGA); "make ocs" = the same sources with the OCS chip set: a separate BlueSCSI image,
# out/ocs/HD00_512.hda (and out/ocs/vecs.elf).
O       ?= $(if $(filter 1,$(RELEASE)),out/release,out)
CHIPSET ?= aga
CHIPFLAGS = $(if $(filter ocs,$(CHIPSET)),,-DCHIPSET_AGA)
OUT     = $(O)/HD00_512.hda
# single-disk image: boot pieces + the Workbench partition (like an A/UX install disk)
AMIGA_PART ?= $(HOME)/Documents/WinUAE/HDF/WB31-CLEAN.hdf
SINGLE  = $(O)/HD0_512-single.hda

all: $(OUT) $(O)/vecs.elf
	$(SCAN) $(O)/macdrv.bin $(O)/stage2.bin $(O)/cart.bin $(O)/bootmenu.mod $(HWT) $(OUT)

ocs:
	$(MAKE) O=out/ocs CHIPSET=ocs all
.PHONY: ocs

$(O):
	mkdir -p $(O)

# Mac disk driver of the driver partition (docs/loader.md "Disk driver"): position independent, entered at 0;
# the ROM of every 68k Mac enters it, so it is assembled for the 68000
$(O)/macdrv.bin: CF = $(M68000)
$(O)/macdrv.bin: macdrv/macdrv.S $(O)/macdrv.bin.cmd | $(O)
	$(CCMD) $(DEP) -c macdrv/macdrv.S -o $(O)/macdrv.o
	$(LD) -Ttext=0 -o $(O)/macdrv.elf $(O)/macdrv.o
	$(OBJCOPY) -O binary $(O)/macdrv.elf $@

$(O)/stage1.bin: stage1.S $(O)/stage1.bin.cmd | $(O)
	$(CCMD) $(DEP) -c stage1.S -o $(O)/stage1.o
	$(LD) -Ttext=0 -o $(O)/stage1.elf $(O)/stage1.o
	$(OBJCOPY) -O binary $(O)/stage1.elf $@
	test $$(wc -c < $@) -eq 1024

# make S2FLAGS=-DHWINFO48=0x0101 O=out/s48: test build, the loader hands over a serial configuration
# word (HWINFO[48], layout in cart/devices/serial.c) whatever the saved settings say;
# make S2FLAGS=-DRAMCAP=0x01400000 O=out/r20: the loader hands over that many bytes of RAM (stage2.c)
S2FLAGS ?=
$(O)/stage2.o: CF = $(CHIPFLAGS) $(S2FLAGS) -mpcrel
$(O)/stage2.o: stage2.c $(O)/stage2.o.cmd | $(O)
	$(CCMD) $(DEP) -c stage2.c -o $@
# boot settings (bootcfg.c, bootcfg.h): the settings block of the boot disk -> HWINFO
$(O)/bootcfg.o: CF = -mpcrel
$(O)/bootcfg.o: bootcfg.c $(O)/bootcfg.o.cmd | $(O)
	$(CCMD) $(DEP) -c bootcfg.c -o $@
$(O)/stage2s.o: stage2.S $(O)/stage2s.o.cmd | $(O)
	$(CCMD) $(DEP) -c stage2.S -o $@
# 68000 code of the loader: everything that runs before the machine is known to be supported (gate.c,
# the machine gate; s2prof.c, the Mac profile, which also runs on machines that are not supported;
# divmul.c, their 32-bit multiply and divide). -mcpu=68000 after CFLAGS' -mcpu=68040: the last one counts.
# -fno-merge-constants: their strings stay in their own .rodata next to their code (stage2.ld); as
# mergeable strings the linker gave stage2.o's equal strings their copies, which lie more than 32 KB
# from stage2.o's code (16-bit PC offsets, -mpcrel).
M68000  = -mcpu=68000 -fno-merge-constants
# The ROM: your Kickstart 3.1 (40.063) as cart/ks.rom; without it the AROS ROM of rom/aros/ (rom/aros/NOTICE.md), whose
# aros-rom.bin goes to $F80000 and its extension image aros-ext.bin to $E00000 (KSEXT; stage 2 maps it, memmap.h
# MMX_ROMX). topaz.font may lie in the extension image (fontgen.py --ext).
KSROM   ?= $(if $(wildcard cart/ks.rom),cart/ks.rom,rom/aros/aros-rom.bin)
KSEXT   ?= $(if $(filter rom/aros/aros-rom.bin,$(KSROM)),rom/aros/aros-ext.bin)
KSEXTARG = $(if $(KSEXT),--ext $(KSEXT))
# the ROM chosen, rewritten only when the choice changes: what is made from the ROM follows a switch to an older file
KSSEL    = $(O)/rom.sel
$(KSSEL): FORCE | $(O)
	@c='$(KSROM) $(KSEXT)'; [ "$$(cat $@ 2>/dev/null)" = "$$c" ] || printf '%s\n' "$$c" > $@
# the message font: Kickstart's topaz 8 (fontgen.py)
$(O)/gatefont.h: fontgen.py $(KSROM) $(KSEXT) $(KSSEL) | $(O)
	$(PY) fontgen.py $(KSROM) $@ $(KSEXTARG)
$(O)/gate.o: CF = $(M68000) -Os -mpcrel -I$(O)
$(O)/gate.o: gate.c $(O)/gatefont.h $(O)/gate.o.cmd | $(O)
	$(CCMD) $(DEP) -c gate.c -o $@
$(O)/divmul.o: CF = $(M68000) -O2 -mpcrel
$(O)/divmul.o: divmul.c $(O)/divmul.o.cmd | $(O)
	$(CCMD) $(DEP) -c divmul.c -o $@
# Mac profile (s2prof.c, report.h): level 1 of the machine reports
$(O)/s2prof.o: CF = $(M68000) -Os -mpcrel
$(O)/s2prof.o: s2prof.c $(O)/s2prof.o.cmd | $(O)
	$(CCMD) $(DEP) -c s2prof.c -o $@

# PIC check: link at 0 and at 0x10000; the binaries must be identical
S2OBJ = stage2s.o gate.o s2prof.o divmul.o stage2.o bootcfg.o
$(O)/stage2.bin: $(O)/stage2.o $(O)/bootcfg.o $(O)/s2prof.o $(O)/stage2s.o $(O)/gate.o $(O)/divmul.o stage2.ld
	cd $(O) && $(LD) --defsym BASE=0 -T $(CURDIR)/stage2.ld -o stage2.elf $(S2OBJ) && \
	  $(LD) --defsym BASE=0x10000 -T $(CURDIR)/stage2.ld -o stage2b.elf $(S2OBJ)
	$(CHKBIN) $(O)/stage2.elf
	$(OBJCOPY) -O binary $(O)/stage2.elf $@
	$(OBJCOPY) -O binary $(O)/stage2b.elf $(O)/stage2b.bin
	cmp $@ $(O)/stage2b.bin
	m68k-elf-nm $(O)/stage2.elf | awk '/ _alloc_end$$/ {print "0x"$$1}' > $(O)/alloc.txt

# Mac-native replacements of Kickstart modules (cart/devices/)
DEVOBJ  = romdev.o battclock.o romtags.o audio.o serial.o parallel.o selftest.o bm_stub.o bm_tag.o bootlog.o
# make DEVFLAGS=-DDEV_SELFTEST: boot-time self test of the devices (cart/devices/selftest.c)
# make DEVFLAGS=-DFD_TRACE: every trackdisk.device command and disk DMA start on the console (cart/floppy/)
# make DEVFLAGS=-DDEV_SNDTEST: four boot beeps, one per sound chip set-up (selftest.c dev_sndtest)
DEVFLAGS ?=
# floppy drives without floppy hardware (cart/floppy/): trackdisk.device, drive lines, disk DMA, MFM
FDOBJ   = fd_drive.o fd_mfm.o fd_td.o fd_adf.o fd_tag.o
DEVOBJ += $(FDOBJ)
# Early Startup Control fork (cart/bootmenu/): the 3.1 source's headers (NDK v40 include, internal/)
OS31SRC ?= /Volumes/osport/resources/os/src/amigaos/amiga-os-src-3.1
BMFLAGS = -I$(OS31SRC)/v40/include -I$(OS31SRC)/v40_src/include -fomit-frame-pointer -Wno-int-conversion \
          -Wno-parentheses -Wno-pointer-sign -Wno-unused-variable -Wno-unused-function -Wno-incompatible-pointer-types \
          -Wno-return-type -Wno-implicit-function-declaration -Wno-missing-braces

# cart.bin: -Os for the code that runs once or seldom (crash records, diagnostics, the RomTag patch,
# the RTC, the ADF file search), so the cartridge fits below $F4DC00 (cart/link.ld)
# the Kickstart write sites to plain custom registers that vecs.c patch_plain rewrites (analysis/gap-plan.md G4)
$(O)/kssites.h: tests/kssites.py $(KSROM) $(KSSEL) | $(O)
	$(PY) tests/kssites.py --rom $(KSROM) -o $@
# where Kickstart's topaz 8 glyphs lie at run time: the status overlay's font (cart/vecs.c ovl_draw)
$(O)/topaz8.h: fontgen.py $(KSROM) $(KSEXT) $(KSSEL) | $(O)
	$(PY) fontgen.py --where $(KSROM) $@ $(KSEXTARG)
# the cartridge's objects in link order; each one's flags after $(CFLAGS) in CF (deps.mk)
CARTOBJ = cart.o vecs.o chip.o sprite.o paula.o scsi.o adb.o vbr.o m68k.o akiko.o crash.o diagrun.o $(DEVOBJ)
$(O)/vecs.o: CF = $(CHIPFLAGS) -I$(O)
$(O)/vecs.o: $(O)/kssites.h $(O)/topaz8.h
$(O)/chip.o: CF = $(CHIPFLAGS)
$(O)/crash.o $(O)/diagrun.o $(O)/romdev.o $(O)/battclock.o $(O)/fd_adf.o: CF = -Os
$(O)/romtags.o $(O)/selftest.o $(O)/fd_drive.o $(O)/fd_td.o: CF = $(DEVFLAGS)
$(O)/bm_stub.o: CF = $(CHIPFLAGS) $(BMFLAGS)
$(O)/bootlog.o: CF = -fomit-frame-pointer
$(O)/%.o: cart/%.c $(O)/%.o.cmd | $(O)
	$(CCMD) $(DEP) -c $< -o $@
$(O)/%.o: cart/%.S $(O)/%.o.cmd | $(O)
	$(CCMD) $(DEP) -c $< -o $@
$(O)/%.o: cart/devices/%.c $(O)/%.o.cmd | $(O)
	$(CCMD) $(DEP) -c $< -o $@
$(O)/%.o: cart/devices/%.S $(O)/%.o.cmd | $(O)
	$(CCMD) $(DEP) -c $< -o $@
$(O)/%.o: cart/bootmenu/%.c $(O)/%.o.cmd | $(O)
	$(CCMD) $(DEP) -c $< -o $@
$(O)/%.o: cart/bootmenu/%.S $(O)/%.o.cmd | $(O)
	$(CCMD) $(DEP) -c $< -o $@
$(O)/fd_%.o: cart/floppy/%.c $(O)/fd_%.o.cmd | $(O)
	$(CCMD) $(DEP) -c $< -o $@
$(O)/fd_td.o: cart/floppy/trackdisk.c $(O)/fd_td.o.cmd | $(O)
	$(CCMD) $(DEP) -c $< -o $@
$(O)/fd_adf.o: cart/floppy/adffile.c $(O)/fd_adf.o.cmd | $(O)
	$(CCMD) $(DEP) -c $< -o $@
$(O)/fd_tag.o: cart/floppy/fd_tag.S $(O)/fd_tag.o.cmd | $(O)
	$(CCMD) $(DEP) -c $< -o $@
$(O)/cart.bin: $(addprefix $(O)/,$(CARTOBJ)) cart/link.ld
	cd $(O) && $(LD) -T $(CURDIR)/cart/link.ld -o cart.elf $(CARTOBJ) $$($(CC) -mcpu=68040 -print-libgcc-file-name)
	$(CHKBIN) --fpu --allow m16_lines:MOVE16,m16_fill:MOVE16 $(O)/cart.elf
	$(OBJCOPY) -O binary -j .cart $(O)/cart.elf $@
	@echo "cartridge: $$(( 0x$$(m68k-elf-nm $(O)/cart.elf | awk '/ cart_room$$/ {print $$1}') )) bytes free before the pages at \$$BFF000 and vbr_tab reach \$$F4DC00 (cart/link.ld cart_room)"

# Early Startup Control module (cart/bootmenu/): an AmigaDOS load file of one hunk on the payload
# partition (mkimage.py --menu), loaded by the stub bm_stub.c only when the menu is wanted.
# -fno-auto-inc-dec: the m68k-elf-gcc 16.2 -O2 auto-increment miscompile (net/chkautoinc.py) showed up
# in EventLoop of the release build
$(O)/bootmenu.o: CF = $(BMFLAGS) -fno-auto-inc-dec
$(O)/bootmenu.mod: $(O)/bootmenu.o $(O)/bm_mod.o cart/bootmenu/bm_mod.ld p96/elf2hunk.py
	$(LD) -q -T cart/bootmenu/bm_mod.ld -o $(O)/bootmenu.elf $(O)/bootmenu.o $(O)/bm_mod.o $$($(CC) -mcpu=68040 -print-libgcc-file-name)
	$(CHKBIN) $(O)/bootmenu.elf
	$(PY) p96/elf2hunk.py $(O)/bootmenu.elf $@ > /dev/null

# qemu -kernel bench ELF of the same cartridge (no Mac ROM boot; bootinfo path)
$(O)/vecs.elf: $(O)/cart.bin cart/link_kernel.ld $(KSROM) $(KSSEL)
	cp $(KSROM) $(O)/ks.rom
	cd $(O) && $(OBJCOPY) -I binary -O elf32-m68k -B m68k ks.rom ks.o && \
	  $(LD) -T $(CURDIR)/cart/link_kernel.ld -o vecs.elf $(CARTOBJ) ks.o $$($(CC) -mcpu=68040 -print-libgcc-file-name)

# hardware test (hwtest/, docs/diagnostics.md "Hardware test"): linked at 0, relocated and started by stage 2 when D
# or F is held at the Mac startup; placed after the payload in the AOS31_Payload partition (mkimage.py)
HWT_SRC = $(wildcard hwtest/*.c) hwtest/hwtest.S
HWT_OBJ = $(patsubst hwtest/%,$(O)/hwtest/%.o,$(HWT_SRC)) $(O)/hwtest/font.o
HWT     = $(O)/hwtest/hwtest.img
$(O)/hwtest/font.c: hwtest/mkfont.py $(KSROM) $(KSEXT) $(KSSEL)
	@mkdir -p $(O)/hwtest
	$(PY) hwtest/mkfont.py $(KSROM) $@ $(KSEXTARG)
$(O)/hwtest/font.o: CF = -Os
$(O)/hwtest/font.o: $(O)/hwtest/font.c $(O)/hwtest/font.o.cmd
	$(CCMD) $(DEP) -c $< -o $@
# make HTFLAGS=-DHT_ONLY=0x3FFF O=out/htq: test build of the hardware test with a subset of its part-2 tests
# (hwtest/main.c run_test: bit 14 = RAM)
HTFLAGS ?=
$(O)/hwtest/%.c.o: CF = $(HTFLAGS) -Os -fno-auto-inc-dec
$(O)/hwtest/%.c.o: hwtest/%.c $(O)/hwtest/%.c.o.cmd
	@mkdir -p $(O)/hwtest
	$(CCMD) $(DEP) -c $< -o $@
$(O)/hwtest/%.S.o: hwtest/%.S $(O)/hwtest/%.S.o.cmd
	@mkdir -p $(O)/hwtest
	$(CCMD) $(DEP) -c $< -o $@
$(HWT): $(HWT_OBJ) hwtest/hwtest.ld hwtest/mkimg.py
	$(LD) -q -T hwtest/hwtest.ld -o $(O)/hwtest/hwtest.elf $(HWT_OBJ) $$($(CC) -mcpu=68040 -print-libgcc-file-name)
	$(CHKBIN) --allow t_cpu:CAS $(O)/hwtest/hwtest.elf
	$(PY) hwtest/mkimg.py $(O)/hwtest/hwtest.elf $@

$(OUT): $(O)/stage1.bin $(O)/stage2.bin $(O)/cart.bin $(O)/bootmenu.mod $(DRIVER) $(KSROM) $(KSEXT) $(KSSEL) mkimage.py $(HWT)
	$(PY) mkimage.py $(DRIVER) $(O)/stage1.bin $(O)/stage2.bin $(O)/cart.bin $(KSROM) $$(cat $(O)/alloc.txt) $@ $(MKREL) --menu $(O)/bootmenu.mod --hwtest $(HWT) $(KSEXTARG)

single: $(SINGLE)
	$(SCAN) $(SINGLE)
$(SINGLE): $(O)/stage1.bin $(O)/stage2.bin $(O)/cart.bin $(O)/bootmenu.mod $(DRIVER) $(KSROM) $(KSEXT) $(KSSEL) mkimage.py $(HWT)
	$(PY) mkimage.py $(DRIVER) $(O)/stage1.bin $(O)/stage2.bin $(O)/cart.bin $(KSROM) $$(cat $(O)/alloc.txt) $@ "$(AMIGA_PART)" $(MKREL) --menu $(O)/bootmenu.mod --hwtest $(HWT) $(KSEXTARG)

# Install CD (mkcd.py, docs/install.md "Install CD"): the boot pieces of this build, Workbench 3.1 from the six ADFs in
# CD_ADFS, ClassicWB ADVSP and ClassicWB OS 3.9 from the volume images CD_ADVSP and CD_OS39 when given;
# $(O)/Install.iso, with RELEASE=1 the trace scan up to the first ClassicWB partition. CD_WB31_PRE: the
# pre-install image of tools/wb31_hdf_prep.py (default: analysis/evidence/wb31_hdf_install/)
VENVPY   ?= /Volumes/osport/common/venv$(if $(filter arm64,$(shell uname -m)),-arm64)/bin/python
CD_ADFS  ?=
CD_ADVSP ?=
CD_OS39  ?=
CD_WB31_PRE ?=
comma := ,
CD_SYSTEMS = wb31$(if $(CD_ADVSP),$(comma)advsp)$(if $(CD_OS39),$(comma)os39)
cd: all p96 macfs shutdown floppy installer
	$(VENVPY) -I mkcd.py --build $(O) --out $(O)/Install.iso --adfs "$(CD_ADFS)" --systems $(CD_SYSTEMS) \
	  $(if $(CD_ADVSP),--advsp "$(CD_ADVSP)") $(if $(CD_OS39),--os39 "$(CD_OS39)") \
	  $(if $(CD_WB31_PRE),--wb31-pre "$(CD_WB31_PRE)") $(if $(filter 1,$(RELEASE)),--scan)
.PHONY: cd

# Picasso96 board driver for the Mac framebuffer: $(O)/p96/Mac.card (install: p96/install.py <hdf>)
p96:
	$(MAKE) -C p96 O=$(abspath $(O))/p96 RELEASE=$(RELEASE)
	$(SCAN) $(O)/p96/Mac.card
.PHONY: p96

# mkimage.py --release: partition names without working names
MKREL = $(if $(filter 1,$(RELEASE)),--release)

# Trace scan (tests/scan.py, word list tests/scan_words.txt, allowlist tests/scan_allow.txt): the release
# binaries and images, raw bytes; exit 1 with context lines on a hit. "make RELEASE=1 release" builds
# and scans; SCAN_EXTRA = more files to scan (e.g. a single image built with AMIGA_PART).
release: all p96 macfs
	$(MAKE) scan
scan:
	$(PY) tests/scan.py $(O)/macdrv.bin $(O)/stage2.bin $(O)/cart.bin $(O)/bootmenu.mod $(O)/hwtest/hwtest.img $(O)/HD00_512.hda $(O)/p96/Mac.card \
	  $(wildcard $(O)/macfs/MacFileSystem) $(wildcard $(O)/HD0_512-single.hda) $(wildcard $(O)/Install) $(SCAN_EXTRA)
.PHONY: release scan

# Test suite (tests/run.py; docs/tests.md "Test suite"): make test TEST_HDF=<Workbench 3.1 + Picasso96 2.0 hdf>
test:
	$(PY) tests/run.py $(if $(TEST_HDF),--hdf "$(TEST_HDF)")
.PHONY: test

# Layout test (tests/layout.py; docs/tests.md "Test suite"): tests of the suite (serial by default) on cartridges
# with perturbed memory layouts: make layouttest TEST_HDF=<hdf>
layouttest:
	$(PY) tests/layout.py $(if $(TEST_HDF),--hdf "$(TEST_HDF)")
.PHONY: layouttest

# networking over the BlueSCSI DaynaPORT (Wi-Fi): $(O)/net/daynaport.device, dhcpc, httpget
# (install with AmiTCP/IP 3.0b2: net/install.py <hdf> --id <SCSI ID>)
net:
	$(MAKE) -C net O=$(abspath $(O))/net
.PHONY: net

# bench/agatest: AGA register test (an AmigaDOS load file: copy it to a test disk, run it from a
# CLI or S:User-Startup); position-independent code in one hunk, no relocations
agatest: out/agatest
out/agatest: CF = -mpcrel -fomit-frame-pointer
out/agatest: bench/agatest.c bench/mkhunk.py stage2.ld out/agatest.cmd | out
	$(CCMD) $(DEP) -c bench/agatest.c -o out/agatest.o
	$(LD) --defsym BASE=0 -T stage2.ld -o out/agatest.elf out/agatest.o
	$(CHKBIN) out/agatest.elf
	$(OBJCOPY) -O binary out/agatest.elf out/agatest.bin
	$(PY) bench/mkhunk.py out/agatest.bin $@
.PHONY: agatest

# bench/sprtest: sprite test (all 8 sprites, DMA and manual mode, attached pairs, priorities, dual
# playfield, collisions, AGA colour banks); expected pixels in bench/check_sprtest.py
sprtest: out/sprtest
out/sprtest: CF = -mpcrel -fomit-frame-pointer
out/sprtest: bench/sprtest.c bench/mkhunk.py stage2.ld out/sprtest.cmd | out
	$(CCMD) $(DEP) -c bench/sprtest.c -o out/sprtest.o
	$(LD) --defsym BASE=0 -T stage2.ld -o out/sprtest.elf out/sprtest.o
	$(CHKBIN) out/sprtest.elf
	$(OBJCOPY) -O binary out/sprtest.elf out/sprtest.bin
	$(PY) bench/mkhunk.py out/sprtest.bin $@
.PHONY: sprtest

# bench/shrtest: super-hires test (ECS Denise colour registers, sprites, border, plane limits; AGA 8
# planes and 35 ns sprites); expected pixels in bench/check_shrtest.py
shrtest: out/shrtest
out/shrtest: CF = -mpcrel -fomit-frame-pointer
out/shrtest: bench/shrtest.c bench/mkhunk.py stage2.ld out/shrtest.cmd | out
	$(CCMD) $(DEP) -c bench/shrtest.c -o out/shrtest.o
	$(LD) --defsym BASE=0 -T stage2.ld -o out/shrtest.elf out/shrtest.o
	$(CHKBIN) out/shrtest.elf
	$(OBJCOPY) -O binary out/shrtest.elf out/shrtest.bin
	$(PY) bench/mkhunk.py out/shrtest.bin $@
.PHONY: shrtest

# bench/hwprobe: hardware probe and monitor (docs/diagnostics.md "Hardware probe"); several C files linked at 0,
# one HUNK_CODE with RELOC32 (p96/elf2hunk.py). -fno-auto-inc-dec: m68k-elf-gcc 16.2 -O2 miscompiles
# "move.b (a0)+,0(a0,a5.l)" byte copies (net/chkautoinc.py checks the output).
HWP_SRC = $(wildcard bench/hwprobe/*.c) bench/hwprobe/rt.S
HWP_OBJ = $(patsubst bench/hwprobe/%,out/hwp/%.o,$(HWP_SRC))
hwprobe: out/hwp/HWProbe
out/hwp/%.c.o: CF = -fno-auto-inc-dec -fomit-frame-pointer
out/hwp/%.c.o: bench/hwprobe/%.c out/hwp/%.c.o.cmd
	@mkdir -p out/hwp
	$(CCMD) $(DEP) -c $< -o $@
out/hwp/%.S.o: bench/hwprobe/%.S out/hwp/%.S.o.cmd
	@mkdir -p out/hwp
	$(CCMD) $(DEP) -c $< -o $@
out/hwp/HWProbe: $(HWP_OBJ) bench/hwprobe/hwprobe.ld p96/elf2hunk.py
	$(LD) -q -T bench/hwprobe/hwprobe.ld -o out/hwp/hwprobe.elf $(HWP_OBJ) $$($(CC) -mcpu=68040 -print-libgcc-file-name)
	$(CHKBIN) --allow fm_do:MOVE16,fm_do:TAS,m16_line:MOVE16,m16_run:MOVE16 out/hwp/hwprobe.elf
	$(PY) p96/elf2hunk.py out/hwp/hwprobe.elf $@
.PHONY: hwprobe

# bench/sertest: serial.device test program, remote-controlled by bench/sertest_host.py over unit 0
# (same one-hunk build as agatest)
sertest: out/sertest
out/sertest: CF = -mpcrel -fomit-frame-pointer
out/sertest: bench/sertest.c bench/mkhunk.py stage2.ld out/sertest.cmd | out
	$(CCMD) $(DEP) -c bench/sertest.c -o out/sertest.o
	$(LD) --defsym BASE=0 -T stage2.ld -o out/sertest.elf out/sertest.o
	$(CHKBIN) out/sertest.elf
	$(OBJCOPY) -O binary out/sertest.elf out/sertest.bin
	$(PY) bench/mkhunk.py out/sertest.bin $@
.PHONY: sertest

# bench/paulaser: Paula's serial port on the SCC (SERPER, SERDAT, SERDATR, TBE and RBF interrupts,
# UARTBRK), remote-controlled by bench/paulaser_host.py over the modem port (same one-hunk build)
paulaser: out/paulaser
out/paulaser: CF = -mpcrel -fomit-frame-pointer
out/paulaser: bench/paulaser.c bench/mkhunk.py stage2.ld out/paulaser.cmd | out
	$(CCMD) $(DEP) -c bench/paulaser.c -o out/paulaser.o
	$(LD) --defsym BASE=0 -T stage2.ld -o out/paulaser.elf out/paulaser.o
	$(CHKBIN) out/paulaser.elf
	$(OBJCOPY) -O binary out/paulaser.elf out/paulaser.bin
	$(PY) bench/mkhunk.py out/paulaser.bin $@
.PHONY: paulaser

# bench/camdtest: the CAMD driver amiga/macmidi.c through camd.library, against bench/camdtest_host.py
camdtest: out/camdtest
out/camdtest: CF = -mpcrel -fomit-frame-pointer
out/camdtest: bench/camdtest.c bench/mkhunk.py stage2.ld out/camdtest.cmd | out
	$(CCMD) $(DEP) -c bench/camdtest.c -o out/camdtest.o
	$(LD) --defsym BASE=0 -T stage2.ld -o out/camdtest.elf out/camdtest.o
	$(CHKBIN) out/camdtest.elf
	$(OBJCOPY) -O binary out/camdtest.elf out/camdtest.bin
	$(PY) bench/mkhunk.py out/camdtest.bin $@
.PHONY: camdtest

# bench/clocktest: system time (timer.device GetSysTime) on the console every 2 s, for a drift
# measurement against the host clock; run it from S:User-Startup ("Run >NIL: clocktest")
clocktest: out/clocktest
out/clocktest: CF = -mpcrel -fomit-frame-pointer
out/clocktest: bench/clocktest.c bench/mkhunk.py stage2.ld out/clocktest.cmd | out
	$(CCMD) $(DEP) -c bench/clocktest.c -o out/clocktest.o
	$(LD) --defsym BASE=0 -T stage2.ld -o out/clocktest.elf out/clocktest.o
	$(CHKBIN) out/clocktest.elf
	$(OBJCOPY) -O binary out/clocktest.elf out/clocktest.bin
	$(PY) bench/mkhunk.py out/clocktest.bin $@
.PHONY: clocktest

# bench/joytest: game pad layer test (ReadJoyPort(1), JOY1DAT, CIA-A PRA, POTINP to the serial
# console); copy it to a test disk and run it from S:User-Startup ("Run >NIL: joytest")
joytest: out/joytest
out/joytest: CF = -mpcrel -fomit-frame-pointer
out/joytest: bench/joytest.c bench/mkhunk.py stage2.ld out/joytest.cmd | out
	$(CCMD) $(DEP) -c bench/joytest.c -o out/joytest.o
	$(LD) --defsym BASE=0 -T stage2.ld -o out/joytest.elf out/joytest.o
	$(CHKBIN) out/joytest.elf
	$(OBJCOPY) -O binary out/joytest.elf out/joytest.bin
	$(PY) bench/mkhunk.py out/joytest.bin $@
.PHONY: joytest

# bench/audtest: audio.device test tone (pitch and duration checked by tests/run.py on qemu's WAV output)
audtest: out/audtest
out/audtest: CF = -mpcrel -fomit-frame-pointer
out/audtest: bench/audtest.c bench/mkhunk.py stage2.ld out/audtest.cmd | out
	$(CCMD) $(DEP) -c bench/audtest.c -o out/audtest.o
	$(LD) --defsym BASE=0 -T stage2.ld -o out/audtest.elf out/audtest.o
	$(CHKBIN) out/audtest.elf
	$(OBJCOPY) -O binary out/audtest.elf out/audtest.bin
	$(PY) bench/mkhunk.py out/audtest.bin $@
.PHONY: audtest

# CD32 parts (cd32/): freeanim.library and cd.device for macscsi.device CD-ROM drives, out/cd32/;
# bench/cdtest checks cd.device (install: python3 -I cd32/install.py <hdf>)
cd32: out/cdtest
	$(MAKE) -C cd32 O=$(abspath $(O))/cd32
out/cdtest: CF = -mpcrel -fomit-frame-pointer -fno-auto-inc-dec
out/cdtest: bench/cdtest.c bench/mkhunk.py stage2.ld out/cdtest.cmd | out
	$(CCMD) $(DEP) -c bench/cdtest.c -o out/cdtest.o
	$(LD) --defsym BASE=0 -T stage2.ld -o out/cdtest.elf out/cdtest.o
	$(CHKBIN) out/cdtest.elf
	$(OBJCOPY) -O binary out/cdtest.elf out/cdtest.bin
	$(PY) bench/mkhunk.py out/cdtest.bin $@
.PHONY: cd32

# amiga/shutdown.c: the ShutDown command (flush and inhibit every disk filesystem, switch the Mac off
# through VIA2; same one-hunk build as agatest). amiga/install.py <hdf> puts it on a Workbench volume.
shutdown: out/ShutDown
out/ShutDown: CF = -mpcrel -fomit-frame-pointer
out/ShutDown: amiga/shutdown.c bench/mkhunk.py stage2.ld out/ShutDown.cmd | out
	$(CCMD) $(DEP) -c amiga/shutdown.c -o out/shutdown.o
	$(LD) --defsym BASE=0 -T stage2.ld -o out/shutdown.elf out/shutdown.o
	$(CHKBIN) out/shutdown.elf
	$(OBJCOPY) -O binary out/shutdown.elf out/shutdown.bin
	$(PY) bench/mkhunk.py out/shutdown.bin $@
.PHONY: shutdown

# amiga/macmidi.c: CAMD driver for MIDI interfaces on the Mac serial ports (DEVS:Midi/macmidi; one hunk
# with RELOC32, amiga/macmidi.ld, p96/elf2hunk.py); amiga/midi_install.py <hdf> installs it with camd.library
macmidi: out/macmidi
out/macmidi: CF = -fno-auto-inc-dec -fomit-frame-pointer
out/macmidi: amiga/macmidi.c amiga/macmidi.ld p96/elf2hunk.py out/macmidi.cmd | out
	$(CCMD) $(DEP) -c amiga/macmidi.c -o out/macmidi.o
	$(LD) -q -T amiga/macmidi.ld -o out/macmidi.elf out/macmidi.o $$($(CC) -mcpu=68040 -print-libgcc-file-name)
	$(CHKBIN) out/macmidi.elf
	$(PY) p96/elf2hunk.py out/macmidi.elf $@ > /dev/null
.PHONY: macmidi

# amiga/floppy.c: the Floppy command (disk images into the floppy drives DF0:-DF3:, cart/floppy/);
# amiga/install.py <hdf> puts it on a Workbench volume
floppy: out/Floppy
out/Floppy: CF = -mpcrel -fomit-frame-pointer
out/Floppy: amiga/floppy.c bench/mkhunk.py stage2.ld out/Floppy.cmd | out
	$(CCMD) $(DEP) -c amiga/floppy.c -o out/floppy.o
	$(LD) --defsym BASE=0 -T stage2.ld -o out/floppy.elf out/floppy.o
	$(CHKBIN) out/floppy.elf
	$(OBJCOPY) -O binary out/floppy.elf out/floppy.bin
	$(PY) bench/mkhunk.py out/floppy.bin $@
.PHONY: floppy

# bench/fdhw/: floppy hardware test disks (out/fdhw/fdhw.adf, fdhw2.adf, blank.adf; tests/run.py "floppy")
fdhw: out/fdhw/fdhw.adf
out/fdhw/fdhw.o: CF = -mpcrel -fomit-frame-pointer
out/fdhw/%.o: bench/fdhw/%.S out/fdhw/%.o.cmd
	@mkdir -p out/fdhw
	$(CCMD) $(DEP) -c $< -o $@
out/fdhw/%.o: bench/fdhw/%.c out/fdhw/%.o.cmd
	@mkdir -p out/fdhw
	$(CCMD) $(DEP) -c $< -o $@
out/fdhw/fdhw.adf: out/fdhw/bb.o out/fdhw/fdhw.o bench/fdhw/mkadf.py stage2.ld
	$(LD) -Ttext=0 -o out/fdhw/bb.elf out/fdhw/bb.o
	$(OBJCOPY) -O binary out/fdhw/bb.elf out/fdhw/bb.bin
	$(LD) --defsym BASE=0 -T stage2.ld -o out/fdhw/fdhw.elf out/fdhw/fdhw.o
	$(CHKBIN) out/fdhw/fdhw.elf
	$(OBJCOPY) -O binary out/fdhw/fdhw.elf out/fdhw/fdhw.bin
	$(PY) bench/fdhw/mkadf.py out/fdhw/bb.bin out/fdhw/fdhw.bin out/fdhw
.PHONY: fdhw

# bench/fdtest: trackdisk.device test on disk images (cart/floppy/), run from S:User-Startup
fdtest: out/fdtest
out/fdtest: CF = -mpcrel -fomit-frame-pointer
out/fdtest: bench/fdtest.c bench/mkhunk.py stage2.ld out/fdtest.cmd | out
	$(CCMD) $(DEP) -c bench/fdtest.c -o out/fdtest.o
	$(LD) --defsym BASE=0 -T stage2.ld -o out/fdtest.elf out/fdtest.o
	$(CHKBIN) out/fdtest.elf
	$(OBJCOPY) -O binary out/fdtest.elf out/fdtest.bin
	$(PY) bench/mkhunk.py out/fdtest.bin $@
.PHONY: fdtest

# bench/cputest: private vector table and 68000 compatibility test (cart/vbr.c, cart/m68k.c); run it
# from S:User-Startup, it reports on the serial console
cputest: out/cputest
out/cputest: CF = -mpcrel -fomit-frame-pointer
out/cputest: bench/cputest.c bench/mkhunk.py stage2.ld out/cputest.cmd | out
	$(CCMD) $(DEP) -c bench/cputest.c -o out/cputest.o
	$(LD) --defsym BASE=0 -T stage2.ld -o out/cputest.elf out/cputest.o
	$(CHKBIN) out/cputest.elf
	$(OBJCOPY) -O binary out/cputest.elf out/cputest.bin
	$(PY) bench/mkhunk.py out/cputest.bin $@
.PHONY: cputest

# bench/p96swap: Picasso96 screens beyond the board memory (run it from S:User-Startup)
p96swap: out/p96swap
out/p96swap: CF = -mpcrel -fomit-frame-pointer
out/p96swap: bench/p96swap.c bench/mkhunk.py stage2.ld out/p96swap.cmd | out
	$(CCMD) $(DEP) -c bench/p96swap.c -o out/p96swap.o
	$(LD) --defsym BASE=0 -T stage2.ld -o out/p96swap.elf out/p96swap.o
	$(CHKBIN) out/p96swap.elf
	$(OBJCOPY) -O binary out/p96swap.elf out/p96swap.bin
	$(PY) bench/mkhunk.py out/p96swap.bin $@
.PHONY: p96swap
# amiga/installer.c: the installer of the install CD (Install, mkcd.py); NDK v40 headers for the structures,
# one HUNK_CODE with RELOC32 (p96/elf2hunk.py)
installer: $(O)/Install
$(O)/Install: CF = $(BMFLAGS) -fno-auto-inc-dec
$(O)/Install: amiga/installer.c bench/hwprobe/hwprobe.ld p96/elf2hunk.py $(O)/Install.cmd | $(O)
	$(CCMD) $(DEP) -c amiga/installer.c -o $(O)/installer.o
	$(LD) -q -T bench/hwprobe/hwprobe.ld -o $(O)/installer.elf $(O)/installer.o $$($(CC) -mcpu=68040 -print-libgcc-file-name)
	$(CHKBIN) $(O)/installer.elf
	$(PY) p96/elf2hunk.py $(O)/installer.elf $@ > /dev/null
	$(SCAN) $@
.PHONY: installer

# Filesystem handler for Mac and CD volumes (macfs/, README.md "Filesystem handler"): out/macfs/MacFileSystem;
# install: python3 -I cdfs/install.py <hdf>. bench/fstest: its test program (random operations, tree
# checksums, read timing through dos.library); "make -C macfs host": the host test tool out/macfs/host-<arch>/fstool
macfs: out/fstest
	$(MAKE) -C macfs O=$(abspath $(O))/macfs RELEASE=$(RELEASE)
	$(SCAN) $(O)/macfs/MacFileSystem
out/fstest: CF = -fno-auto-inc-dec -fomit-frame-pointer
out/fstest: bench/fstest.c bench/hwprobe/hwprobe.ld p96/elf2hunk.py out/fstest.cmd | out
	$(CCMD) $(DEP) -c bench/fstest.c -o out/fstest.o
	$(LD) -q -T bench/hwprobe/hwprobe.ld -o out/fstest.elf out/fstest.o $$($(CC) -mcpu=68040 -print-libgcc-file-name)
	$(CHKBIN) out/fstest.elf
	$(PY) p96/elf2hunk.py out/fstest.elf $@ > /dev/null
macfs-host:
	$(MAKE) -C macfs O=$(abspath out)/macfs host
.PHONY: macfs macfs-host

# bench/reboot: ColdReboot test (reboots once per qemu session; run it from S:User-Startup)
reboot: out/reboot
out/reboot: CF = -mpcrel -fomit-frame-pointer
out/reboot: bench/reboot.c bench/mkhunk.py stage2.ld out/reboot.cmd | out
	$(CCMD) $(DEP) -c bench/reboot.c -o out/reboot.o
	$(LD) --defsym BASE=0 -T stage2.ld -o out/reboot.elf out/reboot.o
	$(CHKBIN) out/reboot.elf
	$(OBJCOPY) -O binary out/reboot.elf out/reboot.bin
	$(PY) bench/mkhunk.py out/reboot.bin $@
.PHONY: reboot

# net/chkautoinc.py self test (net/test_chkautoinc.py): a switch table word that reads as an auto-increment
# instruction is not reported, a real one in a case is; net/chkops.py self test (net/test_chkops.py)
chkautoinc-test:
	$(PY) net/test_chkautoinc.py
	$(PY) net/test_chkops.py
.PHONY: chkautoinc-test

# bench/wintest: a frame of two display windows (a DIWHIGH bar, then a view) for the renderer's
# vertical scaling; run it from S:User-Startup (one-hunk build as agatest)
wintest: out/wintest
out/wintest: CF = -mpcrel -fomit-frame-pointer
out/wintest: bench/wintest.c bench/mkhunk.py stage2.ld out/wintest.cmd | out
	$(CCMD) $(DEP) -c bench/wintest.c -o out/wintest.o
	$(LD) --defsym BASE=0 -T stage2.ld -o out/wintest.elf out/wintest.o
	$(CHKBIN) out/wintest.elf
	$(OBJCOPY) -O binary out/wintest.elf out/wintest.bin
	$(PY) bench/mkhunk.py out/wintest.bin $@
.PHONY: wintest

# bench/vbrtest: the virtual VBR 0 of WHDLoad (cart/vbr.c); installed as C:WHDLoad on a test volume
vbrtest: out/vbrtest
out/vbrtest: CF = -mpcrel -fomit-frame-pointer
out/vbrtest: bench/vbrtest.c bench/mkhunk.py stage2.ld out/vbrtest.cmd | out
	$(CCMD) $(DEP) -c bench/vbrtest.c -o out/vbrtest.o
	$(LD) --defsym BASE=0 -T stage2.ld -o out/vbrtest.elf out/vbrtest.o
	$(CHKBIN) out/vbrtest.elf
	$(OBJCOPY) -O binary out/vbrtest.elf out/vbrtest.bin
	$(PY) bench/mkhunk.py out/vbrtest.bin $@
.PHONY: vbrtest

# bench/traptest: an instruction that traps twice in the write trap (cart/chip.c trace_one) on VBR 0;
# run it from S:User-Startup (one-hunk build as crashtest)
traptest: out/traptest
out/traptest: CF = -mpcrel -fomit-frame-pointer
out/traptest: bench/traptest.c bench/mkhunk.py stage2.ld out/traptest.cmd | out
	$(CCMD) $(DEP) -c bench/traptest.c -o out/traptest.o
	$(LD) --defsym BASE=0 -T stage2.ld -o out/traptest.elf out/traptest.o
	$(CHKBIN) --allow p1a:MOVE16,p1a:TAS out/traptest.elf
	$(OBJCOPY) -O binary out/traptest.elf out/traptest.bin
	$(PY) bench/mkhunk.py out/traptest.bin $@
.PHONY: traptest

# bench/crashtest: deliberate crashes for the crash report (cart/crash.c); run it from S:User-Startup
# ("Run >NIL: crashtest"); the three steps in the source header (same one-hunk build as agatest)
crashtest: out/crashtest
out/crashtest: CF = -mpcrel -fomit-frame-pointer
out/crashtest: bench/crashtest.c bench/mkhunk.py stage2.ld out/crashtest.cmd | out
	$(CCMD) $(DEP) -c bench/crashtest.c -o out/crashtest.o
	$(LD) --defsym BASE=0 -T stage2.ld -o out/crashtest.elf out/crashtest.o
	$(CHKBIN) --allow child_illegal:ILLEGAL out/crashtest.elf
	$(OBJCOPY) -O binary out/crashtest.elf out/crashtest.bin
	$(PY) bench/mkhunk.py out/crashtest.bin $@
.PHONY: crashtest

# bench/paulatest: Paula audio test (direct DMA, manual AUDxDAT, attach, with audio.device); run it
# from S:User-Startup with a WAV capture (qemu -audiodev wav); segments in the source header
paulatest: out/paulatest
out/paulatest: CF = -mpcrel -fomit-frame-pointer
out/paulatest: bench/paulatest.c bench/mkhunk.py stage2.ld out/paulatest.cmd | out
	$(CCMD) $(DEP) -c bench/paulatest.c -o out/paulatest.o
	$(LD) --defsym BASE=0 -T stage2.ld -o out/paulatest.elf out/paulatest.o
	$(CHKBIN) out/paulatest.elf
	$(OBJCOPY) -O binary out/paulatest.elf out/paulatest.bin
	$(PY) bench/mkhunk.py out/paulatest.bin $@
.PHONY: paulatest

clean:
	rm -rf out

# build dependencies (deps.mk): each compile's flag record and the headers it read
include deps.mk
-include $(sort $(wildcard $(O)/*.d $(O)/hwtest/*.d out/*.d out/hwp/*.d out/fdhw/*.d))
