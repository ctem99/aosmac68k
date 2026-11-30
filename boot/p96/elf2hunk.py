#!/usr/bin/env python3
"""elf2hunk.py in.elf out: m68k ELF linked at 0 with --emit-relocs -> AmigaOS hunk executable.
One HUNK_CODE (the .text output section, bss already zero-filled inside it by the linker script),
HUNK_RELOC32 for every R_68K_32, HUNK_END. PC-relative relocations need nothing; any other
absolute relocation is an error. Hunk layout: dos/doshunks.h (HUNK_HEADER $3F3, HUNK_CODE $3E9,
HUNK_RELOC32 $3EC, HUNK_END $3F2)."""
import struct, sys

R_68K_32 = 1
PCREL = {4, 5, 6}            # R_68K_PC32, PC16, PC8

def main():
    src, dst = sys.argv[1], sys.argv[2]
    e = open(src, 'rb').read()
    assert e[:6] == b'\x7fELF\x01\x02', 'not a big-endian ELF32'
    shoff, = struct.unpack_from('>I', e, 32)
    shentsize, shnum, shstrndx = struct.unpack_from('>HHH', e, 46)
    sh = [struct.unpack_from('>10I', e, shoff + i * shentsize) for i in range(shnum)]
    stroff = sh[shstrndx][4]
    name = lambda s: e[stroff + s[0]:e.index(b'\0', stroff + s[0])].decode()
    text = next(i for i, s in enumerate(sh) if name(s) == '.text')
    _, _, _, addr, off, size = sh[text][:6]
    assert addr == 0, '.text must be linked at 0'
    code = bytearray(e[off:off + size])
    code += b'\0' * (-len(code) % 4)
    relocs = []
    for s in sh:
        if s[1] == 4 and s[7] == text:          # SHT_RELA for .text
            for o in range(s[4], s[4] + s[5], 12):
                r_off, r_info, r_add = struct.unpack_from('>IIi', e, o)
                t = r_info & 0xff
                if t == R_68K_32: relocs.append(r_off)
                elif t not in PCREL and t != 0: sys.exit('unsupported relocation type %d at %#x' % (t, r_off))
    relocs.sort()
    n = len(code) // 4
    out = struct.pack('>6I', 0x3F3, 0, 1, 0, 0, n) + struct.pack('>2I', 0x3E9, n) + bytes(code)
    if relocs:
        out += struct.pack('>3I', 0x3EC, len(relocs), 0) + b''.join(struct.pack('>I', r) for r in relocs) + struct.pack('>I', 0)
    out += struct.pack('>I', 0x3F2)
    open(dst, 'wb').write(out)
    print('%s: %d bytes code, %d reloc32' % (dst, len(code), len(relocs)))

main()
