# Filesystem handler for Mac and CD volumes (README.md "Filesystem handler"): ../out/macfs/MacFileSystem,
# one hunk with RELOC32 (macfs.ld, p96/elf2hunk.py). "make host": ../out/macfs/host-<arch>/fstool, the same volume layer
# and back ends on disk images of the host (tests).
CC      = m68k-elf-gcc
LD      = m68k-elf-ld
O      ?= ../out/macfs
OS31SRC ?= /Volumes/osport/resources/os/src/amigaos/amiga-os-src-3.1
# -fno-auto-inc-dec: the m68k-elf-gcc 16.2 -O2 auto-increment miscompile (net/chkautoinc.py)
CFLAGS  = -mcpu=68040 -O2 -ffreestanding -fno-builtin -fno-tree-loop-distribute-patterns -fno-auto-inc-dec \
          -fno-delete-null-pointer-checks -fomit-frame-pointer -nostdlib -Wall -Wno-array-bounds -Ilibc -I. $(if $(filter 1,$(RELEASE)),-DRELEASE)
NDK     = -I$(OS31SRC)/v40/include -Wno-int-conversion -Wno-pointer-sign -Wno-incompatible-pointer-types
# the ported libraries are built as they come: their warnings are not this project's
LHFS    = block btree data file hfs low medium node record volume version
LHFSFL  = -Ilibhfs -w
HFSPFL  = -Ihfsplus -w '-D__KERNEL_RCSID(a,b)='
OBJ     = $(O)/start.o $(O)/handler.o $(O)/vfs.o $(O)/charset.o $(O)/be_hfs.o $(O)/be_hfsp.o $(O)/be_iso.o $(O)/libc.o \
          $(patsubst %,$(O)/lh_%.o,$(LHFS)) $(O)/hp_libhfs.o $(O)/hp_unicode.o
HDR     = macfs.h amiga.h Makefile

all: $(O)/MacFileSystem

$(O):
	mkdir -p $(O)

$(O)/start.o: start.S | $(O)
	$(CC) $(CFLAGS) -c $< -o $@
$(O)/handler.o: handler.c $(HDR) | $(O)
	$(CC) $(CFLAGS) $(NDK) -c $< -o $@
$(O)/be_hfs.o: be_hfs.c $(HDR) | $(O)
	$(CC) $(CFLAGS) -Ilibhfs -Wno-unused-label -c $< -o $@
$(O)/be_hfsp.o: be_hfsp.c $(HDR) | $(O)
	$(CC) $(CFLAGS) '-D__KERNEL_RCSID(a,b)=' -c $< -o $@
$(O)/%.o: %.c $(HDR) | $(O)
	$(CC) $(CFLAGS) -c $< -o $@
$(O)/lh_%.o: libhfs/%.c libhfs/libhfs.h Makefile | $(O)
	$(CC) $(CFLAGS) $(LHFSFL) -c $< -o $@
$(O)/hp_%.o: hfsplus/%.c hfsplus/libhfs.h Makefile | $(O)
	$(CC) $(CFLAGS) $(HFSPFL) -c $< -o $@

$(O)/MacFileSystem: $(OBJ) macfs.ld ../p96/elf2hunk.py
	$(LD) -q -T macfs.ld -o $(O)/macfs.elf $(OBJ) $$($(CC) -mcpu=68040 -print-libgcc-file-name)
	python3 -I ../net/chkops.py $(O)/macfs.elf
	python3 -I ../p96/elf2hunk.py $(O)/macfs.elf $@ > /dev/null

# host tool: cc of the host, its own C library; objects and fstool in host-<arch>, one per host architecture
HOSTCF = -O2 -Wall -Wno-pointer-sign -I. -Ilibhfs
H = $(O)/host-$(shell uname -m)
host: $(H)/fstool
$(H)/fstool: host/fstool.c vfs.c charset.c be_hfs.c be_hfsp.c be_iso.c stress.h macfs.h $(wildcard libhfs/*.c hfsplus/*.c) | $(O)
	mkdir -p $(H)
	for f in $(LHFS); do cc $(HOSTCF) -w -c libhfs/$$f.c -o $(H)/lh_$$f.o || exit 1; done
	cc $(HOSTCF) -w -Ihfsplus -DHAVE_OSBYTEORDER_H=1 '-D__KERNEL_RCSID(a,b)=' -c hfsplus/libhfs.c -o $(H)/hp_libhfs.o
	cc $(HOSTCF) -w -Ihfsplus -DHAVE_OSBYTEORDER_H=1 '-D__KERNEL_RCSID(a,b)=' -c hfsplus/unicode.c -o $(H)/hp_unicode.o
	for f in vfs charset be_hfs be_iso; do cc $(HOSTCF) -c $$f.c -o $(H)/$$f.o || exit 1; done
	cc $(HOSTCF) -DHAVE_OSBYTEORDER_H=1 '-D__KERNEL_RCSID(a,b)=' -c be_hfsp.c -o $(H)/be_hfsp.o
	cc $(HOSTCF) -c host/fstool.c -o $(H)/fstool.o
	cc -o $@ $(H)/*.o
.PHONY: all host

clean:
	rm -rf $(O)
