#!/usr/bin/env python3
"""check_agatest.py ppm phase mode: compare a qemu screendump (PPM, 640x480) of bench/agatest phase 1-5
with the expected colours of every display pixel (lores 320x256 shown 2x wide, 256 -> 480 lines).
mode 'exact', or 'rgb332' for the HAM phases (2, 4) in the 8-bit Mac mode, where the cartridge maps
24-bit colours to its RGB332 CLUT. Prints the mismatch count and the first examples."""
import sys
def rd(p):
    b = open(p, 'rb').read(); parts = b.split(b'\n', 3); w, h = map(int, parts[1].split()); return w, h, parts[3]
p, ph, mode = sys.argv[1], int(sys.argv[2]), sys.argv[3]
w, h, d = rd(p)
def pal(i): return (i, 255 - i, ((i << 4) | (i >> 4)) & 255)
def half(c): return tuple(v >> 1 for v in c)
def q(c):
    if mode != 'rgb332': return c
    r, g, b = c; return ((r >> 5) * 255 // 7, (g >> 5) * 255 // 7, (b >> 6) * 85)
def pixel(ph, x, y):
    if ph == 5: return pixel(1, x - 20, y)
    band = 2 if y < 85 else 3 if y < 170 else 0
    if ph == 1: return (y >> 4) * 16 + x // 20
    if ph == 2: return ((x // 5) << 2) | band
    if ph == 3: return (0 if y < 128 else 32) + x // 10
    return (band << 4) | (x // 20)
def spr(x, y):
    if ph in (1, 2, 5) and 64 <= y < 96 and 100 <= x < 164:
        return pal(0xE0 + (1, 2, 3, 1)[(x - 100) // 16])
    return None
bad = []; n = 0
for y in range(256):
    Y = ((2 * y + 1) * 480) // 512
    c = pal(0)
    for x in range(320):
        v = pixel(ph, x, y)
        if ph == 5 and x < 20:
            continue
        if ph in (1, 5):
            e = pal(v ^ 15 if y >= 128 else v)
        elif ph == 3:
            e = pal(v) if v < 32 else half(pal(v - 32))
        elif ph == 2:
            k, dd = v & 3, v >> 2
            r, g, b = c
            if k == 0: c = pal(dd)
            elif k == 1: c = (r, g, (b & 3) | dd << 2)
            elif k == 2: c = ((r & 3) | dd << 2, g, b)
            else: c = (r, (g & 3) | dd << 2, b)
            e = c
        else:
            k, dd = (v >> 4) & 3, v & 15
            r, g, b = c
            if k == 0: c = pal(dd)
            elif k == 1: c = (r, g, dd * 17)
            elif k == 2: c = (dd * 17, g, b)
            else: c = (r, dd * 17, b)
            e = c
        s = spr(x, y)
        if s: e = s
        e = q(e)
        for X in (2 * x, 2 * x + 1):
            o = (Y * w + X) * 3
            got = tuple(d[o:o + 3])
            n += 1
            if got != e:
                bad.append((x, y, X, Y, e, got))
print('%s phase %d %s: %d/%d pixels differ' % (p.split('/')[-1], ph, mode, len(bad), n))
for b in bad[:8]: print('  x %d y %d (X %d Y %d) want %s got %s' % b)
