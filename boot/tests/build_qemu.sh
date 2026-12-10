#!/bin/sh
# build_qemu.sh [PREFIX]: builds qemu 11.1.2 (m68k-softmmu, Cocoa display, user networking) with the
# project's patches into PREFIX (default /Volumes/osport/common/qemu-aos on x86_64 hosts, qemu-aos-arm64 on
# arm64 hosts): PREFIX/bin/qemu-system-m68k.
# tests/qemu.py runs that binary when it exists (the QEMU environment variable overrides it).
# Patches, in order (each one's header says what it changes):
#   qemu-m68k-movec-68040.patch   MOVEC with a control register the 68040 lacks: illegal instruction
#   qemu-m68k-fsave.patch         FSAVE writes a null frame in the FPU reset state
#   qemu-darwin-poll.patch        main-loop timeouts below 1 ms on hosts without ppoll (macOS)
#   qemu-scsi-daynaport.patch     device scsi-daynaport (BlueSCSI DaynaPORT emulation)
#   qemu-bluescsi-toolbox.patch   BlueSCSI Toolbox commands on scsi-hd (toolbox-dir)
#   qemu-macfb-dafb-base.patch    the display starts at the DAFB video base registers (Mac.card SetPanning)
#   qemu-coreaudio-volume.patch   sound output at QEMU_AUDIO_VOLUME per cent (default 0: silent; sound is checked from WAV captures)
#   qemu-esp-pdma-stall.patch     pseudo-DMA stalls with bus errors (sysbus-esp.pdma-stall; test pdmafault); bus error SSW from 0
#   qemu-m68k-tlb-modified.patch  68040: a write after a read sets the page descriptor's M bit (issue 3486; test traps)
# The source tarball is fetched once into PREFIX/src and checked against SHA below. Build tree:
# PREFIX/build; the record of the build (version, tarball, patches with their sha256, the binary's sha256):
# PREFIX/BUILD.txt, which tests/pins.py checks at every start of tests/run.py.
# Needs: Xcode command line tools, glib, pixman, pkg-config, ninja (Homebrew), Python 3.11 or later
# (configure reads TOML with tomllib): PYTHON, else the newest python3.x on PATH that has tomllib
# (macOS's /usr/bin/python3 is 3.9).
set -eu
VER=11.1.2
SHA=731b5681e4bb18be313231579b8efd0296c5b015fa36dc533874b639ba838016
URL=https://download.qemu.org/qemu-$VER.tar.xz
PATCHES="qemu-m68k-movec-68040.patch qemu-m68k-fsave.patch qemu-darwin-poll.patch qemu-scsi-daynaport.patch qemu-bluescsi-toolbox.patch qemu-macfb-dafb-base.patch qemu-coreaudio-volume.patch qemu-esp-pdma-stall.patch qemu-m68k-tlb-modified.patch"
case $(uname -m) in arm64) DEFPREFIX=/Volumes/osport/common/qemu-aos-arm64 ;; *) DEFPREFIX=/Volumes/osport/common/qemu-aos ;; esac
PREFIX=${1:-$DEFPREFIX}
HERE=$(cd "$(dirname "$0")" && pwd)
JOBS=$(sysctl -n hw.ncpu 2>/dev/null || echo 4)
if [ -z "${PYTHON:-}" ]; then
	for p in python3.15 python3.14 python3.13 python3.12 python3.11 python3; do
		if command -v "$p" >/dev/null 2>&1 && "$p" -c 'import tomllib' 2>/dev/null; then PYTHON=$(command -v "$p"); break; fi
	done
fi
export PYTHON

mkdir -p "$PREFIX/src"
TAR=$PREFIX/src/qemu-$VER.tar.xz
if [ ! -f "$TAR" ]; then
	curl -fL -o "$TAR.part" "$URL"
	mv "$TAR.part" "$TAR"
fi
GOT=$(shasum -a 256 "$TAR" | cut -d' ' -f1)
if [ "$GOT" != "$SHA" ]; then
	echo "Not built: qemu-$VER.tar.xz sha256 $GOT, expected $SHA" >&2
	exit 1
fi

SRC=$PREFIX/src/qemu-$VER
rm -rf "$SRC" "$PREFIX/build"
tar -xJf "$TAR" -C "$PREFIX/src"
for p in $PATCHES; do
	echo "patch: $p"
	patch -d "$SRC" -p1 -s < "$HERE/$p"
done

mkdir -p "$PREFIX/build"
cd "$PREFIX/build"
"$SRC/configure" --prefix="$PREFIX" --target-list=m68k-softmmu --enable-cocoa --enable-slirp \
	--disable-docs --disable-tools --disable-guest-agent --disable-werror
make -j"$JOBS"
make install

{
	echo "qemu $VER, built by aosmac68k boot/tests/build_qemu.sh"
	echo "tarball sha256 $SHA"
	for p in $PATCHES; do echo "$p sha256 $(shasum -a 256 "$HERE/$p" | cut -d' ' -f1)"; done
	"$PREFIX/bin/qemu-system-m68k" --version | head -1
	echo "binary sha256 $(shasum -a 256 "$PREFIX/bin/qemu-system-m68k" | cut -d' ' -f1)"
} > "$PREFIX/BUILD.txt"
echo "built: $PREFIX/bin/qemu-system-m68k"
