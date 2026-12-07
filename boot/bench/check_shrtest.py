#!/usr/bin/env python3
"""check_shrtest.py ppm chip phase [clxdat ...]: compares a qemu screendump (PPM, 640x480, 8-bit Mac
mode) of bench/shrtest phase 1-5 on the chip set chip (ecs or aga) with the expected colour of every
pixel of the Mac screen, and the CLXDAT values the program printed with the expected ones (phase 2:
CLXCON 0 and $1041; the others: CLXCON 0). Prints the mismatch count and the first examples; exit
status 1 on a mismatch.

The model is written apart from cart/vecs.c and cart/sprite.c on purpose. Its rules:
- Amiga Hardware Reference Manual, 3rd edition, Appendix C "SuperHires Mode" (2 planes at most),
  "SuperHires Mode and Denise Color Registers" (two bits a gun; colour register 4b + a holds the upper
  bits of colour a and the lower bits of colour b; sprites the same in registers 16-31) and
  "SuperHires 70ns Sprite Positioning" (SPRxCTL bit 4).
- What the manual leaves open is taken from WinUAE's Denise (drawing.cpp, linetoscr_ecs_shres.cpp,
  mainline of 2026-11-29): the pixels 0 and 2 of a lores pixel share one register lookup, pixels 1 and
  3 another (get_shres_pix, lts_ecs_shres_dshres); sprites, their priority and the playfield pixels
  they clear (denise_sprite_colour_ecsshres, denise_ecsshres_pixel, denise_ecsshres_pixel_sprite);
  sprites 4-7 lores wide and not shown (denise_render_sprites_ecs_shres); the border in the lower bits
  of COLOR00 (update_bordercolor); DBLPF without effect (setbplmode); collisions from the first pixel
  of a lores pixel (do_shres_pix); no bitplanes with more planes than bitplane DMA slots
  (update_fmode; custom.cpp create_cycle_diagram_table).
- A sprite with the horizontal position H is shown one lores pixel right of the display window
  position H (HRM "Sprite Hardware", "Horizontal Position": the window from DIWSTRT $81 starts at sprite
  pixel 64, position $80; WinUAE drawing.cpp spr_arms).
- AGA (Lisa): the colour registers as they are, BPLCON4 BPLAM, ESPRM and OSPRM, BPLCON3 SPRES and
  PF2OF, sprite positions in 35 ns steps, every pixel in the collisions (as bench/check_sprtest.py).
Mac screen (cart/vecs.c vecs_render): 256 lines on the screen's rows; a window of up to 640
super-hires pixels 1:1 and centred, a wider one with every other pixel; the border colour beside it.
ECS chip set in 8-bit mode: the colours through the RGB332 colour table."""
import sys

S = (0xF0F0, 0x0FF0)
PEN = (0x159, 0xE63, 0x5DB, 0xFE7)
SPEN = (0x000, 0xF26, 0x2B1, 0x9F9)
PHASES = {False: (1, 2, 3, 4), True: (1, 2, 3, 4, 5)}


def col_a(n):
    up, lo = (2 * n + 1) & 63, 2 * ((7 * n + 3) & 31)
    return (((up >> 4) & 3) << 2 | ((lo >> 4) & 3)) << 8 | (((up >> 2) & 3) << 2 | ((lo >> 2) & 3)) << 4 | ((up & 3) << 2 | (lo & 3))


def rgb12(c):
    return (((c >> 8) & 15) * 17, ((c >> 4) & 15) * 17, (c & 15) * 17)


def upper(c):
    """the colour of the upper two bits of each gun of a 12-bit register"""
    v = c & 0xCCC
    return rgb12(v | v >> 2)


def lower(c):
    v = (c & 0x333) << 2
    return rgb12(v | v >> 2)


def registers(ph, aga):
    """the colour registers as the program loads them: 12-bit values (phase 5: 256 colours of 24 bits)"""
    if ph == 5:
        return [(n, 255 - n, (n * 7) & 255) for n in range(256)]
    r = [col_a(n) for n in range(32)]
    if ph == 3:
        for n in range(32):
            t = PEN if n < 16 else SPEN
            if not aga:
                r[n] = (t[n & 3] & 0xCCC) | ((t[(n >> 2) & 3] & 0xCCC) >> 2)
            elif (n & 15) < 4:
                r[n] = t[n & 3]
    if ph == 4:
        r[0] = 0xFFF
    return r


def geometry(ph):
    """horizontal start of the display window, its width in super-hires pixels, DDFSTRT, FMODE"""
    if ph == 3:
        return 0x81, (0x1BD - 0x81) * 4, 0x3C, 0
    if ph == 5:
        return 0xA1, 512, 0x38, 3
    return 0xA1, 512, 0x3C, 0


def first_pixel(ddfstrt, fmode):
    """horizontal position of the first fetched pixel: one fetch (its width in colour clocks, 8 at
    most) and half a colour clock after DDFSTRT (HRM "Data-Fetch Start and Stop": 8.5 colour clocks
    in lores, 4.5 in hires; super-hires 16-bit fetches: 2.5)"""
    period = min(8, (16, 32, 32, 64)[fmode & 3] // 8)
    return 2 * (ddfstrt + period) + 1


def pf_value(ph, x, y):
    if ph == 5:
        return (x + 3 * y) & 255
    return ((((x >> 2) + 41 * (y >> 3)) & 255) >> (2 * (x & 3))) & 3


def con0(ph, y):
    if ph == 5:
        return 0x0250
    if ph == 4:
        return 0x2240 if y < 64 else 0x2640 if y < 128 else 0x3240 if y < 160 else 0xD200 if y < 192 else 0x1240
    return 0x2240


def con2(ph, y):
    if ph in (2, 5):
        return 0x0024 if y < 80 else 0x0000 if y < 160 else 0x0008
    return 0x0024


def sprites(ph):
    """per sprite: appearances (x, y0, y1, DATA, DATB); attach bit per pair"""
    L = [[] for _ in range(8)]
    att = [False] * 4
    Y = (20, 100, 180)
    if ph == 2:
        L[0] = [(40, y, y + 20) + S for y in Y] + [(-14, 225, 245) + S]
        L[1] = [(58, y, y + 20) + S for y in Y] + [(498, 225, 245) + S]
        L[2] = [(130, y, y + 20, 0x5555, 0x3333) for y in Y]
        L[3] = [(130, y, y + 20, 0x0F0F, 0x00FF) for y in Y]
        att[1] = True
        for n, x in ((4, -12), (5, 500), (6, 152), (7, 264)):
            L[n] = [(x, y, y + 20) + S for y in Y]
    elif ph == 3:
        L[0] = [(402, 60, 90) + S]
    elif ph == 5:
        for n, x in enumerate((41, 50, 131, 131, 201, 210, 300, 307)):
            a, b = (0x5555, 0x3333) if n == 2 else (0x0F0F, 0x00FF) if n == 3 else S
            L[n] = [(x, y, y + 20, a, b) for y in Y]
        att[1] = True
    return L, att


def planes_shown(c0, fmode, aga):
    """planes with bitplane DMA: none when BPU asks for more than the DMA slots of the resolution
    (FMODE 0: 4 in hires, 2 in super-hires; FMODE 1/2: 4 in super-hires)"""
    n = (c0 >> 12) & 7
    if aga and c0 & 0x10:
        n = 0 if n else 8
    res = 2 if c0 & 0x40 else 1 if c0 & 0x8000 else 0
    bw = (0, 1, 1, 2)[fmode & 3] if aga else 0
    limit = min(8, 8 >> (res - bw)) if res > bw else 8
    return (n if n <= limit else 0), res


def sprite_rows(ph, aga, y, hs, W, c3):
    """sv[n][x]: the 2-bit value of sprite n at window pixel x of line y"""
    L, att = sprites(ph)
    sres = (c3 >> 6) & 3 if aga else 0
    sv = [None] * 8
    for n in range(8):
        for (sx, y0, y1, A, B) in L[n]:
            if not y0 <= y < y1:
                continue
            hp = (hs - 1) * 4 + sx                                  # as bench/shrtest.c spr_list writes it
            if aga:
                pw = 1 if sres == 3 else 4 if sres == 1 else 2      # SPRES 0: 70 ns in super-hires
            else:
                pw = 2 if n < 4 else 4                              # ECS Denise: sprites 4-7 lores
                hp &= ~1 if n < 4 else ~3
            x0 = hp + 4 - hs * 4                                    # shown one lores pixel after the position
            row = [0] * W
            for d in range(16):
                v = ((A >> (15 - d)) & 1) | (((B >> (15 - d)) & 1) << 1)
                if v:
                    for x in range(max(0, x0 + d * pw), min(W, x0 + (d + 1) * pw)):
                        row[x] = v
            sv[n] = row
    return sv, att


def clx_sprites(c, ap, en, mv, dpf):
    """CLXDAT bits of a pixel with the sprites of mask c (after ENSPx) on playfield bits ap"""
    clx = 0
    if not c:
        return 0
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
    return clx


def frame(ph, aga, clxcon=0):
    """expected colours of the display window (256 rows of W (r, g, b)), border colour, CLXDAT"""
    hs, W, ddfstrt, fmode = geometry(ph)
    reg = registers(ph, aga)
    bx0 = (hs - first_pixel(ddfstrt, fmode)) * 4
    c3 = 0x0CC0 if ph == 5 else 0x0C00
    c4 = 0xA58C if ph == 5 else 0x0011
    en, mv = (clxcon >> 6) & 63, clxcon & 63
    mv &= en
    colmask = 0x55 | (0x80 if clxcon & 0x8000 else 0) | (0x20 if clxcon & 0x4000 else 0) | \
        (0x08 if clxcon & 0x2000 else 0) | (0x02 if clxcon & 0x1000 else 0)
    ecs_shres0 = not aga and con0(ph, 0) & 0x40
    if ph == 5:
        border = reg[0]
    else:
        border = lower(reg[0]) if ecs_shres0 else rgb12(reg[0])
    col = (lambda i: reg[i]) if ph == 5 else (lambda i: rgb12(reg[i]))
    clx = 0x8000
    img = []
    brow = 0                                   # bitmap row: the pointers move on lines with bitplane DMA
    for y in range(256):
        c0, c2 = con0(ph, y), con2(ph, y)
        np, res = planes_shown(c0, fmode, aga)
        if not np:
            img.append([border] * W)
            continue
        pfrow = [pf_value(ph, bx0 + x, brow) & ((1 << np) - 1) for x in range(W)]
        brow += 1
        sv, att = sprite_rows(ph, aga, y, hs, W, c3)
        p2 = min((c2 >> 3) & 7, 4)
        p1 = min(c2 & 7, 4)
        row = []
        if not aga:
            # ECS Denise super-hires: the four pixels of a lores pixel together
            for B in range(W // 4):
                pf = pfrow[4 * B:4 * B + 4]
                s0 = [sv[n][4 * B] if sv[n] else 0 for n in range(8)]
                s1 = [sv[n][4 * B + 2] if sv[n] else 0 for n in range(8)]

                def sprcol(pfv, s):
                    for k in (0, 1):                   # sprites 4-7 show nothing
                        if pfv and k >= p2:
                            continue
                        v = s[2 * k] | s[2 * k + 1] << 2
                        if v:
                            return v, att[k]
                    return 0, False
                q0, a0 = sprcol(pf[0], s0)
                q1, a = sprcol(pf[1], s0)
                a0 = a0 or a
                q2, a1 = sprcol(pf[2], s1)
                q3, a = sprcol(pf[3], s1)
                a1 = a1 or a
                c = sum(1 << n for n in range(8) if s0[n]) & colmask
                clx |= clx_sprites(c, pf[0], en, mv, False)
                if any(s0):
                    pf[0] = pf[1] = 0
                if any(s1):
                    pf = [0, 0, 0, 0]
                if (pf[0] & en) == mv:
                    clx |= 1
                ra, rb = reg[pf[2] << 2 | pf[0]], reg[pf[3] << 2 | pf[1]]
                px = [upper(ra), upper(rb), lower(ra), lower(rb)]
                h0, h1 = q0 or q1, q2 or q3
                if h0 or h1:
                    e1, o1, e2, o2 = h0 & 3, h0 >> 2, h1 & 3, h1 >> 2
                    i1 = e1 or o1
                    if a0 or a1:
                        i1 |= o1
                    rs = reg[16 + ((e2 or o2) << 2) + i1]
                    if q0:
                        px[0] = upper(rs)
                    if q1:
                        px[1] = upper(rs)
                    if q2:
                        px[2] = lower(rs)
                    if q3:
                        px[3] = lower(rs)
                row += px
        else:
            dpf = bool(c0 & 0x400) and not c0 & 0x800
            am = 0 if dpf else c4 >> 8
            eb, ob = ((c4 >> 4) & 15) << 4, (c4 & 15) << 4
            of2 = (0, 2, 4, 8, 16, 32, 64, 128)[(c3 >> 10) & 7]
            for x in range(W):
                ap = pfrow[x]
                if (ap & en) == mv:
                    clx |= 1
                if dpf:
                    a = (ap & 1) | ((ap >> 1) & 2) | ((ap >> 2) & 4) | ((ap >> 3) & 8)
                    b = ((ap >> 1) & 1) | ((ap >> 2) & 2) | ((ap >> 3) & 4) | ((ap >> 4) & 8)
                    f2 = b != 0 if c2 & 0x40 else (a == 0 and b != 0)
                    out = (of2 + b) if f2 else a
                    code = 4 if ap == 0 else (p2 if f2 else p1)
                else:
                    out = ap ^ am
                    code = p2 if ap else 4
                s = [sv[n][x] if sv[n] else 0 for n in range(8)]
                c = sum(1 << n for n in range(8) if s[n]) & colmask
                clx |= clx_sprites(c, ap, en, mv, dpf)
                for k in range(4):
                    pv = s[2 * k] | (s[2 * k + 1] << 2)
                    if not pv:
                        continue
                    if k < code:
                        if att[k]:
                            out = ob + pv
                        elif s[2 * k]:
                            out = eb + 4 * k + s[2 * k]
                        else:
                            out = ob + 4 * k + s[2 * k + 1]
                    break
                row.append(col(out))
        img.append(row)
    return img, border, clx


def rgb332(c):
    """a colour through the RGB332 colour table of the 8-bit Mac modes (cart/vecs.c pix24, clut_rgb332)"""
    return ((c[0] >> 5) * 255 // 7, (c[1] >> 5) * 255 // 7, (c[2] >> 6) * 85)


def screen(ph, aga, w, h):
    """expected Mac screen: h rows of w colours"""
    img, border, _ = frame(ph, aga)
    W = len(img[0])
    step = 2 if W > w else 1
    wd = W // step
    ox = (w - wd) // 2
    m = (lambda c: c) if aga else rgb332
    rows = []
    for y in range(256):
        line = [m(border)] * ox + [m(img[y][x * step]) for x in range(wd)] + [m(border)] * (w - ox - wd)
        rows += [line] * ((y + 1) * h // 256 - y * h // 256)
    return rows


def check(path, aga, ph):
    b = open(path, 'rb').read()
    parts = b.split(b'\n', 3)
    w, h = map(int, parts[1].split())
    d = parts[3]
    rows = screen(ph, aga, w, h)
    bad, n = [], 0
    for Y in range(h):
        line = rows[Y]
        o = Y * w * 3
        for X in range(w):
            got = (d[o], d[o + 1], d[o + 2])
            o += 3
            n += 1
            if got != line[X]:
                bad.append((X, Y, line[X], got))
    return bad, n


def expected_clx(ph, aga):
    if ph == 2:
        return [frame(2, aga, 0)[2], frame(2, aga, 0x1041)[2]]
    return [frame(ph, aga, 0)[2]]


if __name__ == '__main__':
    p, aga, ph = sys.argv[1], sys.argv[2] == 'aga', int(sys.argv[3])
    bad, n = check(p, aga, ph)
    print('%s %s phase %d: %d/%d pixels differ' % (p.split('/')[-1], sys.argv[2], ph, len(bad), n))
    for e in bad[:8]:
        print('  X %d Y %d want %s got %s' % e)
    fail = bool(bad)
    if len(sys.argv) > 4:
        got = [int(v, 16) for v in sys.argv[4:]]
        want = expected_clx(ph, aga)
        print('CLXDAT got %s want %s' % (' '.join('%04x' % v for v in got), ' '.join('%04x' % v for v in want)))
        fail = fail or got != want
    sys.exit(1 if fail else 0)
