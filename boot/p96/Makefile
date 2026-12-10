# Mac.card (Picasso96 board driver for the Mac framebuffer). Output: ../out/p96/Mac.card
CC     = m68k-elf-gcc
LD     = m68k-elf-ld
CFLAGS = -mcpu=68040 -O2 -ffreestanding -fno-builtin -fno-tree-loop-distribute-patterns -fno-delete-null-pointer-checks -fomit-frame-pointer -nostdlib -Wall -Wno-array-bounds
O     ?= ../out/p96
RELEASE ?=
CFLAGS += $(if $(filter 1,$(RELEASE)),-DRELEASE)
CFLAGS += $(if $(filter 1,$(CHECK)),-DCHECK)
CFLAGS += $(if $(filter 1,$(FAKE16)),-DFAKE16)

all: $(O)/Mac.card

$(O)/offs.h: CF =
$(O)/offs.h: offs.c $(O)/offs.h.cmd
	mkdir -p $(O)
	$(CCMD) $(DEP) -S offs.c -o - | grep '^#define' > $@

$(O)/cards.o: CF = -include $(O)/offs.h
$(O)/cards.o: card.S $(O)/offs.h $(O)/cards.o.cmd
	$(CCMD) $(DEP) -c card.S -o $@
$(O)/cardc.o: card.c $(O)/cardc.o.cmd
	$(CCMD) $(DEP) -c card.c -o $@
$(O)/Mac.card: $(O)/cards.o $(O)/cardc.o card.ld elf2hunk.py
	$(LD) -q -T card.ld -o $(O)/card.elf $(O)/cards.o $(O)/cardc.o $$($(CC) -mcpu=68040 -print-libgcc-file-name)
	python3 -I ../net/chkops.py --allow m16_lines:MOVE16,m16_fill:MOVE16 $(O)/card.elf
	python3 -I elf2hunk.py $(O)/card.elf $@

# build dependencies (../deps.mk): each compile's flag record and the headers it read
include ../deps.mk
-include $(wildcard $(O)/*.d)
