#!/usr/bin/env python3
"""mkhunk.py in.bin out: wrap position-independent 68k code (entry at offset 0) into an AmigaDOS
load file with one HUNK_CODE and no relocations."""
import struct, sys
code = open(sys.argv[1], 'rb').read()
code += bytes(-len(code) % 4)
n = len(code) // 4
out = struct.pack('>6I', 0x3F3, 0, 1, 0, 0, n) + struct.pack('>2I', 0x3E9, n) + code + struct.pack('>I', 0x3F2)
open(sys.argv[2], 'wb').write(out)
