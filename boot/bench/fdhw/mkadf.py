#!/usr/bin/env python3
"""mkadf.py bb.bin fdhw.bin out-dir: the disk images of the floppy test (tests/run.py "floppy"):
  fdhw.adf   boot block bb.bin (mode 1) + the program fdhw.bin from block 2 (at most 40 blocks), the
             blocks from 44 on the pattern byte i of block b = (b * 7 + i) & 255 (bench/fdhw/fdhw.c)
  fdhw2.adf  the same with mode 2 (the program reports a kept image and restarts)
  fdhw3.adf  the same with mode 3 (write-back into a Floppies drawer file across a restart)
  blank.adf  zeros (an unformatted disk for the trackdisk.device tests, bench/fdtest.c)
The boot block checksum: the 1024 bytes summed as longs with carry wraparound give $FFFFFFFF
(strap/boot.asm SMBootBlocks)."""
import os, struct, sys

SIZE = 901120

def image(bb, prog, mode):
    d = bytearray(SIZE)
    for b in range(44, 1760):
        d[b * 512:(b + 1) * 512] = bytes((b * 7 + i) & 255 for i in range(512))
    assert len(bb) <= 1024 and len(prog) <= 40 * 512, 'boot block or program too big'
    d[0:len(bb)] = bb
    i = bb.find(b'\x00\x00\x00\x01', len(bb) - 4)
    struct.pack_into('>I', d, len(bb) - 4, mode)
    d[1024:1024 + len(prog)] = prog
    struct.pack_into('>I', d, 4, 0)
    s = 0
    for k in range(0, 1024, 4):
        s += struct.unpack_from('>I', d, k)[0]
        if s > 0xFFFFFFFF: s = (s & 0xFFFFFFFF) + 1
    struct.pack_into('>I', d, 4, (~s) & 0xFFFFFFFF)
    return bytes(d)

def main():
    bb, prog, out = open(sys.argv[1], 'rb').read(), open(sys.argv[2], 'rb').read(), sys.argv[3]
    assert bb[-4:] == b'\x00\x00\x00\x01', 'mode long not last in the boot block'
    os.makedirs(out, exist_ok=True)
    for name, mode in (('fdhw.adf', 1), ('fdhw2.adf', 2), ('fdhw3.adf', 3)):
        open(os.path.join(out, name), 'wb').write(image(bb, prog, mode))
    open(os.path.join(out, 'blank.adf'), 'wb').write(bytes(SIZE))

main()
