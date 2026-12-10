#!/bin/sh
# Same comparison as run.sh, with CAPE 2.52 (CASM, HoweSoft V69) using hx68's invocation from exec/lmkfile:
#   hx68 -a <file>.asm -cqs -i include: -o <file>.o
# usage: run_casm.sh <workdir> <outname> [extra options...]
W=$1; OUT=$2; shift 2
VENV=/Volumes/osport/common/venv
[ "$(uname -m)" = arm64 ] && VENV=$VENV-arm64   # this host's amitools
CAPE=/Volumes/osport/resources/tools/amiga/cape/CAPE2.5
INC=/Volumes/osport/resources/os/src/amigaos/amiga-os-src-3.1/v40/include
mkdir -p "$W/$OUT"; cd "$W/src" || exit 1
for f in lists tasks memory ports resources semaphores libraries devices interrupts initializers exceptions dofmt execlib copymem offsets sad; do
  $VENV/bin/vamos -C 68020 -m 8192 -V tools:$CAPE -V include:$INC -- tools:CASM -a $f.asm -cqs -i include: "$@" -o ../$OUT/$f.o > ../$OUT/$f.log 2>&1 || echo "$f: assembler exit $?"
done
cd "$W" && $VENV/bin/python -I "$(dirname "$0")/cmp.py" src "$OUT" lists tasks memory ports resources semaphores libraries devices interrupts initializers exceptions dofmt execlib copymem offsets sad
