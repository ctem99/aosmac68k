# aosmac68k networking over the BlueSCSI DaynaPORT (Wi-Fi):
#   ../out/net/daynaport.device   SANA-II driver (DEVS:Networks), linked like p96/Mac.card (one hunk + RELOC32)
#   ../out/net/dhcpc, httpget     AmiTCP tools (position independent, one code hunk each, as bench/)
# Installed with install.py (AmiTCP/IP 3.0b2 comes from its Aminet archive).
CC      = m68k-elf-gcc
LD      = m68k-elf-ld
OBJCOPY = m68k-elf-objcopy
# -fno-auto-inc-dec: m68k-elf-gcc 16.2 -O2 emits "move.b (a0)+,0(a0,a5.l)" for byte-copy loops and computes
# the destination as if a0 were not yet incremented; the CPU evaluates the source operand (with the increment)
# before the destination (qemu target/m68k get_areg() returns the pending write-back), so every byte lands one
# too far. chkautoinc.py rejects any such instruction in the output (run by chkops.py, which also checks opcodes).
CFLAGS  = -mcpu=68040 -O2 -ffreestanding -fno-builtin -fno-tree-loop-distribute-patterns -fno-auto-inc-dec -fno-delete-null-pointer-checks -nostdlib -Wall -Wno-array-bounds -fomit-frame-pointer
PIC     = -mpcrel
O       = ../out/net

all: $(O)/daynaport.device $(O)/dhcpc $(O)/httpget

$(O)/rt.o: CF =
$(O)/rt.o: rt.S $(O)/rt.o.cmd
	mkdir -p $(O)
	$(CCMD) $(DEP) -c rt.S -o $@
$(O)/daynas.o: dayna.S $(O)/daynas.o.cmd
	$(CCMD) $(DEP) -c dayna.S -o $@
$(O)/daynac.o: dayna.c $(O)/daynac.o.cmd
	$(CCMD) $(DEP) -c dayna.c -o $@

$(O)/daynaport.device: $(O)/daynas.o $(O)/daynac.o $(O)/rt.o ../p96/card.ld ../p96/elf2hunk.py
	$(LD) -q -T ../p96/card.ld -o $(O)/dayna.elf $(O)/daynas.o $(O)/daynac.o $(O)/rt.o $$($(CC) -mcpu=68040 -print-libgcc-file-name)
	python3 -I chkops.py $(O)/dayna.elf
	python3 -I ../p96/elf2hunk.py $(O)/dayna.elf $@

# position independent: any absolute (R_68K_32) relocation would be wrong after mkhunk
$(O)/dhcpc $(O)/httpget: CF = $(PIC)
$(O)/%: %.c $(O)/%.cmd $(O)/rt.o ../bench/mkhunk.py ../stage2.ld
	$(CCMD) $(DEP) -c $< -o $(O)/$*.o
	! m68k-elf-objdump -r $(O)/$*.o | grep -q 'R_68K_32 '
	$(LD) --defsym BASE=0 -T ../stage2.ld -o $(O)/$*.elf $(O)/$*.o $(O)/rt.o
	python3 -I chkops.py $(O)/$*.elf
	$(OBJCOPY) -O binary $(O)/$*.elf $(O)/$*.bin
	python3 -I ../bench/mkhunk.py $(O)/$*.bin $@

clean:
	rm -rf $(O)

# build dependencies (../deps.mk): each compile's flag record and the headers it read
include ../deps.mk
-include $(wildcard $(O)/*.d)
