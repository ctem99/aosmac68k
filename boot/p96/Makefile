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

$(O)/offs.h: offs.c card.h
	mkdir -p $(O)
	$(CC) $(CFLAGS) -S offs.c -o - | grep '^#define' > $@

$(O)/Mac.card: card.S card.c card.h card.ld elf2hunk.py $(O)/offs.h
	$(CC) $(CFLAGS) -include $(O)/offs.h -c card.S -o $(O)/cards.o
	$(CC) $(CFLAGS) -c card.c -o $(O)/cardc.o
	$(LD) -q -T card.ld -o $(O)/card.elf $(O)/cards.o $(O)/cardc.o $$($(CC) -mcpu=68040 -print-libgcc-file-name)
	python3 -I ../net/chkops.py $(O)/card.elf
	python3 -I elf2hunk.py $(O)/card.elf $@
