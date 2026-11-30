#!/usr/bin/env python3
"""entryhunk.py <in> <out> <entry-offset-hex>: copy of an AmigaDOS load file (HUNK_HEADER) with one
extra code hunk in front that jumps to <entry-offset> in the original first hunk.

Why: CDVDFS 1.10 (Aminet disk/cdrom/CDVDFS-1.10-AmigaOS.lha, l/cdrom-handler) starts its first code
hunk with the version string "\0$VER: CDVDFS 1.10 (31.12.2024)\r\n\0"; the code (move.l 4.w,-(sp);
jsr ...) begins at hunk offset $22. DOS starts a handler at the first byte of its first hunk
(dos.library CreateProc/RunHandler: seglist + 4), so the string runs as instructions: ori.b #$45,-(a4)
with a4 = 0 reads and writes address $FFFFFFFF (an access fault on a 68040 with the MMU on) and the
next word ($523A, addq to a PC-relative address) is an illegal instruction.
The original hunks stay byte for byte (Version still finds $VER); the new hunk 0 is "jmp <hunk 1 +
entry>" (4EF9 + a HUNK_RELOC32 entry), and every hunk number in the original relocations moves up by 1.
Hunk format: The AmigaDOS Manual (3rd ed.), "The AmigaDOS Binary File Structure"."""
import struct, sys

HUNK_HEADER, HUNK_CODE, HUNK_DATA, HUNK_BSS, HUNK_RELOC32, HUNK_SYMBOL, HUNK_DEBUG, HUNK_END = \
    0x3F3, 0x3E9, 0x3EA, 0x3EB, 0x3EC, 0x3F0, 0x3F1, 0x3F2

def main():
    src, dst, entry = sys.argv[1], sys.argv[2], int(sys.argv[3], 16)
    d = open(src, 'rb').read()
    L = lambda p: struct.unpack_from('>I', d, p)[0]
    assert L(0) == HUNK_HEADER and L(4) == 0, 'not a load file without resident library names'
    n, first, last = L(8), L(12), L(16)
    assert first == 0 and last == n - 1
    sizes = [L(20 + 4 * i) for i in range(n)]
    out = bytearray(struct.pack('>IIIII', HUNK_HEADER, 0, n + 1, 0, n))
    out += struct.pack('>I', 2)
    for s in sizes: out += struct.pack('>I', s)
    out += struct.pack('>II', HUNK_CODE, 2) + struct.pack('>HIH', 0x4EF9, entry, 0x4E71)
    out += struct.pack('>IIII', HUNK_RELOC32, 1, 1, 2) + struct.pack('>I', 0) + struct.pack('>I', HUNK_END)
    p = 20 + 4 * n
    while p < len(d):
        t = L(p) & 0x3FFFFFFF
        if t in (HUNK_CODE, HUNK_DATA):
            k = L(p + 4) & 0x3FFFFFFF
            out += d[p:p + 8 + 4 * k]; p += 8 + 4 * k
        elif t == HUNK_BSS:
            out += d[p:p + 8]; p += 8
        elif t == HUNK_RELOC32:
            out += struct.pack('>I', HUNK_RELOC32); p += 4
            while True:
                cnt = L(p)
                if cnt == 0: out += struct.pack('>I', 0); p += 4; break
                out += struct.pack('>II', cnt, L(p + 4) + 1) + d[p + 8:p + 8 + 4 * cnt]
                p += 8 + 4 * cnt
        elif t == HUNK_SYMBOL:
            q = p + 4
            while L(q): q += 4 + 4 * (L(q) & 0xFFFFFF) + 4
            out += d[p:q + 4]; p = q + 4
        elif t == HUNK_DEBUG:
            k = L(p + 4); out += d[p:p + 8 + 4 * k]; p += 8 + 4 * k
        elif t == HUNK_END:
            out += d[p:p + 4]; p += 4
        else:
            sys.exit('unhandled hunk type %#x at %#x' % (t, p))
    open(dst, 'wb').write(out)

main()
