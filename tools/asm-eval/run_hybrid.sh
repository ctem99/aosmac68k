#!/bin/sh
# CAPE + vasm hybrid over the 16 machine-independent exec sources, then compare with hx68 objects.
# usage: run_hybrid.sh <workdir> <outname> [prefix-line]
W=$1; OUT=$2; PFX=$3
VENV=/Volumes/osport/common/venv
[ "$(uname -m)" = arm64 ] && VENV=$VENV-arm64   # this host's amitools
INC=/Volumes/osport/resources/os/src/amigaos/amiga-os-src-3.1/v40/include
D=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$W/$OUT"
for f in lists tasks memory ports resources semaphores libraries devices interrupts initializers exceptions dofmt execlib copymem offsets sad; do
  $VENV/bin/python -I $D/cape_assist.py "$W/src" $f.asm ../$OUT/$f.o $INC "$PFX" | grep -v 'clean on first pass' || true
done
cd "$W" && $VENV/bin/python -I $D/cmp.py src "$OUT" lists tasks memory ports resources semaphores libraries devices interrupts initializers exceptions dofmt execlib copymem offsets sad | tail -17
