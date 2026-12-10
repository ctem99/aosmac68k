#!/usr/bin/env python3
"""check_sprtest.py ppm phase [clxdat ...]: compares a qemu screendump (PPM, 640x480, 8-bit Mac mode,
AGA build: exact colours) of bench/sprtest phase 1-4 with the expected colour of every display pixel
(lores 320x256 shown 2x wide, 256 -> 480 lines), and the CLXDAT values the program printed with the
expected ones (phase 1: CLXCON 0 and $1082; phases 2-4: CLXCON 0). Prints the mismatch count and the
first examples; exit status 1 on a mismatch.

The model follows the rules of the Amiga Hardware Reference Manual ("Sprite Hardware", "Interactions
Among Playfields and Sprites", "Collision Detection", "Dual-Playfield Mode") and the AGA additions
(BPLCON4 ESPRM/OSPRM, FMODE sprite width): it is written apart from cart/sprite.c on purpose. Sprite
positions are display pixels: the program writes HSTART $80 + x (HRM "Horizontal Position")."""
import sys

S16 = ([0xF0F0], [0x0FF0])


def col12(n):
    return (n & 15) << 8 | ((n >> 4) * 8 + 3) << 4 | (15 - (n & 15))


def rgb(ph, i):
    if ph == 4:
        return (i, 255 - i, (i * 7) & 255)
    c = col12(i)
    return (((c >> 8) & 15) * 17, ((c >> 4) & 15) * 17, (c & 15) * 17)


def pf(ph, x, y):
    """plane bits (plane n = bit n - 1) at display pixel (x, y)"""
    if ph == 3:
        p1 = (x >> 4) & 3
        xs = x - 4                         # playfield 2 scrolled 4 pixels right (BPLCON1 PF2H 4)
        p2 = ((xs >> 5) & 3) if ((y >> 3) & 1) and xs >= 0 else 0
        return (p1 & 1) | (p2 & 1) << 1 | (p1 & 2) << 1 | (p2 & 2) << 2
    return 5 if (x >> 3) & 1 else 0


def sprites(ph):
    """per sprite: list of (x, y0, y1, A words, B words), attach bit of the odd sprite"""
    L = [[] for _ in range(8)]
    att = [False] * 8
    if ph == 1:
        for n, x in enumerate((16, 24, 56, 96, 60, 136)):
            L[n] = [(x, y, y + 20) + S16 for y in (20, 100, 180)]
        L[6] = [(176, y, y + 20, [0x5555], [0x3333]) for y in (20, 100, 180)]
        L[7] = [(176, y, y + 20, [0x0F0F], [0x00FF]) for y in (20, 100, 180)]
        att[7] = True
    elif ph == 2:
        L[3] = [(100, 40, 60) + S16]
        L[5] = [(200, 0, 256) + S16]
    elif ph == 3:
        for n in range(8):
            L[n] = [(8 + 38 * n, y, y + 20) + S16 for y in (40, 170)]
    else:
        xs = (16, 24, 80, 80, 140, 190, 230, 270)
        for n in range(8):
            a, b = ([0x5555] * 2, [0x3333] * 2) if n == 2 else ([0x0F0F] * 2, [0x00FF] * 2) if n == 3 else ([0xF0F0] * 2, [0x0FF0] * 2)
            L[n] = [(xs[n], y, y + 30, a, b) for y in (30, 150)]
        att[3] = True
    return L, att


def con2(ph, y):
    if ph == 1:
        return 0x0024 if y < 80 else 0x0000 if y < 160 else 0x0010
    if ph == 3:
        return 0x0019 if y < 128 else 0x004B
    return 0x0024


def frame(ph, clxcon=0):
    """expected colour register of every display pixel (256 rows of 320) and CLXDAT"""
    L, att = sprites(ph)
    eb, ob = (128, 192) if ph == 4 else (16, 16)
    dpf = ph == 3
    en, mv = (clxcon >> 6) & 63, clxcon & 63
    mv &= en
    colmask = 0x55 | (0x80 if clxcon & 0x8000 else 0) | (0x20 if clxcon & 0x4000 else 0) | \
        (0x08 if clxcon & 0x2000 else 0) | (0x02 if clxcon & 0x1000 else 0)
    clx = 0x8000
    img = []
    for y in range(256):
        row = []
        c2 = con2(ph, y)
        p1, p2, pri2 = min(c2 & 7, 4), min((c2 >> 3) & 7, 4), bool(c2 & 0x40)
        for x in range(320):
            ap = pf(ph, x, y)
            if (ap & en) == mv:
                clx |= 1
            # playfield colour
            if dpf:
                a = (ap & 1) | ((ap >> 1) & 2)
                b = ((ap >> 1) & 1) | ((ap >> 2) & 2)
                f2 = b != 0 if pri2 else (a == 0 and b != 0)
                pcol = (8 + b) if f2 else a
                code = 4 if ap == 0 else (p2 if f2 else p1)
            else:
                pcol = ap
                code = p2 if ap else 4
            # sprite values
            sv = [0] * 8
            for n in range(8):
                for (sx, y0, y1, A, B) in L[n]:
                    if y0 <= y < y1 and 0 <= x - sx < 16 * len(A):
                        d = x - sx
                        bit = 15 - (d & 15)
                        sv[n] = ((A[d >> 4] >> bit) & 1) | (((B[d >> 4] >> bit) & 1) << 1)
            c = sum(1 << n for n in range(8) if sv[n]) & colmask
            if c:
                g = [bool(c & (3 << (2 * k))) for k in range(4)]
                for (i, j, bit) in ((0, 1, 9), (0, 2, 10), (0, 3, 11), (1, 2, 12), (1, 3, 13), (2, 3, 14)):
                    if g[i] and g[j]:
                        clx |= 1 << bit
                grp = sum(1 << (k + 1) for k in range(4) if g[k])
                ev = (ap & en & 0xAA) == (mv & 0xAA)
                od = (ap & en & 0x55) == (mv & 0x55)
                if ev:
                    clx |= grp << 4
                if od and (ev or dpf):
                    clx |= grp
            out = pcol
            for k in range(4):
                pv = sv[2 * k] | (sv[2 * k + 1] << 2)
                if not pv:
                    continue
                if k < code:
                    if att[2 * k + 1]:
                        out = ob + pv
                    elif sv[2 * k]:
                        out = eb + 4 * k + sv[2 * k]
                    else:
                        out = ob + 4 * k + sv[2 * k + 1]
                break
            row.append(out)
        img.append(row)
    return img, clx


def check(path, ph, rows=None):
    """the pixels of display lines whose middle Mac row lies above rows (default: all) that differ from the model"""
    b = open(path, 'rb').read()
    parts = b.split(b'\n', 3)
    w, h = map(int, parts[1].split())
    d = parts[3]
    img, _ = frame(ph)
    bad, n = [], 0
    for y in range(256):
        Y = ((2 * y + 1) * h) // 512
        if rows is not None and Y >= rows: continue
        for x in range(320):
            e = rgb(ph, img[y][x])
            for X in (2 * x, 2 * x + 1):
                o = (Y * w + X) * 3
                got = tuple(d[o:o + 3])
                n += 1
                if got != e:
                    bad.append((x, y, X, Y, img[y][x], e, got))
    return bad, n


def expected_clx(ph):
    if ph == 1:
        return [frame(1, 0)[1], frame(1, 0x1082)[1]]
    return [frame(ph, 0)[1]]


if __name__ == '__main__':
    p, ph = sys.argv[1], int(sys.argv[2])
    bad, n = check(p, ph)
    print('%s phase %d: %d/%d pixels differ' % (p.split('/')[-1], ph, len(bad), n))
    for e in bad[:8]:
        print('  x %d y %d (X %d Y %d) colour %d want %s got %s' % e)
    fail = bool(bad)
    if len(sys.argv) > 3:
        got = [int(v, 16) for v in sys.argv[3:]]
        want = expected_clx(ph)
        print('CLXDAT got %s want %s' % (' '.join('%04x' % v for v in got), ' '.join('%04x' % v for v in want)))
        fail = fail or got != want
    sys.exit(1 if fail else 0)
