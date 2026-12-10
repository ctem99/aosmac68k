#!/bin/sh
# Assemble AmigaOS 3.1 exec sources with an Amiga assembler under vamos and compare the code/data
# hunks with Commodore's hx68 objects that ship in the 3.1 tree.
# usage: run.sh <workdir> <outname> [assembler options...]
#   <workdir>/src must hold copies of v40_src/kickstart/exec/*.asm *.i *.o (never assemble in resources/)
# Requires the venv /Volumes/osport/common/venv (venv-arm64 on arm64 hosts; amitools[vamos]) and the vasm OS3 build.
W=$1; OUT=$2; shift 2
VENV=/Volumes/osport/common/venv
[ "$(uname -m)" = arm64 ] && VENV=$VENV-arm64   # this host's amitools
VASM=/Volumes/osport/resources/tools/amiga/vasm/vasmm68k_mot_os3
INC=/Volumes/osport/resources/os/src/amigaos/amiga-os-src-3.1/v40/include
mkdir -p "$W/$OUT"; cd "$W/src" || exit 1
for f in lists tasks memory ports resources semaphores libraries devices interrupts initializers exceptions dofmt execlib copymem offsets sad; do
  $VENV/bin/vamos -C 68020 -m 8192 -V tools:$VASM -V inc:$INC -- tools:vasmm68k_mot -quiet -Fhunk -I inc: "$@" -o ../$OUT/$f.o $f.asm > ../$OUT/$f.log 2>&1 || echo "$f: assembler exit $?"
done
cd "$W" && $VENV/bin/python -I "$(dirname "$0")/cmp.py" src "$OUT" lists tasks memory ports resources semaphores libraries devices interrupts initializers exceptions dofmt execlib copymem offsets sad
