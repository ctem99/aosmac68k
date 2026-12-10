# CD32 parts for disk installation (install.py): freeanim.library and cd.device on macscsi.device.
# Output: ../out/cd32/
CC     = m68k-elf-gcc
LD     = m68k-elf-ld
CFLAGS = -mcpu=68020 -O2 -ffreestanding -fno-builtin -fno-tree-loop-distribute-patterns -fno-delete-null-pointer-checks -fomit-frame-pointer -nostdlib -Wall -Wno-array-bounds -fno-auto-inc-dec
O     ?= ../out/cd32
H2E    = python3 -I ../p96/elf2hunk.py
# make CDDEBUG=1 O=../out/cd32dbg: cd.device with every command on the serial console (test builds)
CFLAGS += $(if $(filter 1,$(CDDEBUG)),-DCDDEBUG)

all: $(O)/freeanim.library $(O)/cd.device

$(O):
	mkdir -p $(O)

$(O)/%.o: %.S $(O)/%.o.cmd | $(O)
	$(CCMD) $(DEP) -c $< -o $@
$(O)/cdds.o: cdd.S $(O)/cdds.o.cmd | $(O)
	$(CCMD) $(DEP) -c $< -o $@
$(O)/cddc.o: cdd.c $(O)/cddc.o.cmd | $(O)
	$(CCMD) $(DEP) -c $< -o $@

$(O)/freeanim.library: $(O)/freeanim.o cd32.ld
	$(LD) -q -T cd32.ld -o $(O)/freeanim.elf $(O)/freeanim.o
	$(H2E) $(O)/freeanim.elf $@

$(O)/cd.device: $(O)/cdds.o $(O)/cddc.o cd32.ld
	$(LD) -q -T cd32.ld -o $(O)/cdd.elf $(O)/cdds.o $(O)/cddc.o $$($(CC) -mcpu=68020 -print-libgcc-file-name)
	python3 -I ../net/chkops.py $(O)/cdd.elf
	$(H2E) $(O)/cdd.elf $@

# build dependencies (../deps.mk): each compile's flag record and the headers it read
include ../deps.mk
-include $(wildcard $(O)/*.d)
