#!/usr/bin/env python3
"""kssites.py: the Kickstart 40.063 write sites to plain custom registers that cart/vecs.c patch_plain rewrites to the
cells' writable alias $DFE000 (analysis/gap-plan.md G4), and the write sites to the custom page that vecs.c ks_aline makes
Line-A sites (G5b), as the C tables of out/kssites.h.

usage: python3 -I tests/kssites.py [--rom cart/ks.rom] [-o cart/kssites.h] [--list]
  --rom   the Kickstart image (cart/ks.rom, Kickstart 40.063)
  -o      the header to write (default: standard output)
  --list  the sites as text instead of the header (kind abs, d16 or al)

A plain register is one that custom_write (cart/chip.c) only stores: its cell is the whole write, so a write through
the alias $DFE000 does what the trapped write does, with no trap. The set here is the complement of custom_write's
cases (SIDE, colours $180-$1BE, sprite CTL/DATA); at boot patch_plain checks each site again against chip.c's
cus_plain, which custom_write itself uses, so a register that gets a meaning there leaves the rewrite.

Two forms, each a change of one word, the instruction's last (same length, flags and timing; no stub):
- abs.l: "move/clr ..., $00DFFxxx": the address's low word $Fxxx becomes $Exxx. Found by decoding every occurrence
  of 00DF Fxxx in the image as the end of a MOVE or CLR.
- d16(An): "move/clr ..., d16(An)" where An is the custom base on every path to the instruction: d16 becomes
  d16 - $1000. Found by following the code (branches both ways, calls that keep An) from each "lea $DFF000,An" until
  An is written; only the regions in REGIONS, each read in the disassembly (m68k-elf-objdump), are taken.
Line-A sites (the opcode word becomes an A-line word at each start, cart/vbr.c aline_ks; cart.S aline_hook carries the
write out): "move.w/move.l Dn/An/#imm/d16(As),..." (cart/vbr.c al_word) that the alias rewrite leaves on the trap:
- to $00DFFxxx, a register with side effects (the DISABLE and ENABLE sites excepted: patch_intena makes them stubs);
- to d16(An), a custom register, An unchanged from a root: in the REGIONS and CALLS the registers with side effects,
  from AL_ROOTS every register. The handler takes the address at each write and completes a write elsewhere too, so
  these need no proof of An, only the evidence that the writes go to the custom page.
Not taken: an opcode word that is the last word of a page (aline_site refuses it), the other forms (CLR, (An) source).
Needs m68k-elf-objdump."""
import argparse, re, subprocess, sys

BASE = 0x00F80000
SIDE = {0x024, 0x030, 0x032, 0x058, 0x05A, 0x05E, 0x096, 0x09A, 0x09C, 0x09E,
        0x0A6, 0x0B6, 0x0C6, 0x0D6, 0x0A8, 0x0B8, 0x0C8, 0x0D8, 0x0AA, 0x0BA, 0x0CA, 0x0DA}
# the "lea $DFF000,An" whose regions are rewritten, as read in the disassembly (graphics.library unless named)
REGIONS = {
    0xF862AA: 'blitter setup (BltClear)', 0xF863EE: 'line draw, shares code with F864D4 (A0 set in both)',
    0xF864D4: 'line draw', 0xF86E0C: 'blitter', 0xF86EE4: 'blitter', 0xF87080: 'rectangle fill',
    0xF87180: 'blitter; A0 kept on the stack around the calls in its loops (move.l a0,-(sp) / move.l (sp)+,a0)',
    0xF88038: 'blitter, sites before the calls', 0xF8FF82: 'vertical blank server (beam registers, COP2LC), sites before A0 becomes a list pointer',
    0xF9BE2E: 'blitter', 0xF9BEE6: 'blitter', 0xF9C334: 'blitter (A4); the branches in end at its RTS',
    0xF9C436: 'blitter (A4)', 0xF9C522: 'blitter (A4)', 0xF9C588: 'blitter (A4)',
    0xFC53B2: 'trackdisk DSKPT', 0xFC54A6: 'trackdisk DSKPT',
}
# calls to a subroutine that returns with An the custom base (sets()): the code after them, as read in the disassembly
CALLS = {0xF9C2AC: 'bsr $F9C51E (A4)', 0xF9C3A6: 'bsr $F9C584 (A4)', 0xF9C4BE: 'bsr $F9C51E (A4)', 0xF9C4F0: 'bsr $F9C584 (A4)'}
# not taken: F80174, F80408 (exec's cold start and its alert path: before the cartridge's hook); the others hold no
# plain-register site. Sites of the G1 site log left: F9C1D6-F9C242 (A4 from $F9C26C, which returns without setting it
# when its allocation fails), F8DE24/F8DE2A, F8DF68 (A0 from a structure).
# Each region is checked: a word anywhere in the image that, read as a branch, leads into a region (other than from a
# region with the same An) must lead to no site; else the generation stops.
# Line-A roots: the instruction after which An is taken as pointing into the custom page, as read in the disassembly and
# seen in G1's site log of the speed set (out/tests/speed/sites.txt); An is followed as in a region, until written
AL_ROOTS = {
    0xF8BF94: ('a3', 'sprite setup: lea $DFF000,a3, then SPRxPOS/SPRxCTL through a3 stepping by 8 (site log $F8BFA2, $F8BFA8)'),
    0xF9C182: ('a4', 'blitter: A4 from $F9C26C, which returns without setting it when its allocation fails (site log $F9C1D6-$F9C242)'),
}
# graphics.library's display setup at $F8DC84 (link a5,#-36): its local -20(a5) is set to $DFF000 at $F8DC98 and written
# nowhere else in it; each "movea.l -20(a5),a0" is a root (site log $F8DCD6, $F8DE0C-$F8DE70, $F8DF18, $F8DF70)
AL_FRAME = (0xF8DC84, 0xF8DF8C, 0xF8DC98)
for _a in (0xF8DCD2, 0xF8DDE4, 0xF8DDEC, 0xF8DE20, 0xF8DE3E, 0xF8DE6C, 0xF8DE9C, 0xF8DF14, 0xF8DF64, 0xF8DF6C):
    AL_ROOTS[_a] = ('a0', 'movea.l -20(a5),a0 in the display setup at $F8DC84')
LINE = re.compile(r'^\s*([0-9a-f]+):\t([0-9a-f ]+?)\s*\t(\S+)\s*(.*)$')
CC = ('cc', 'cs', 'eq', 'ne', 'ge', 'gt', 'le', 'lt', 'hi', 'ls', 'mi', 'pl', 'vc', 'vs')


def plain1(o):
    return 0 <= o < 0x200 and not o & 1 and o not in SIDE and not 0x180 <= o < 0x1C0 \
        and not (0x140 <= o < 0x180 and (o & 6) in (2, 4))


def plain(o, size):
    return plain1(o) and plain1(o + 2) if size == 'l' else plain1(o & ~1)


class Dis:
    def __init__(self, rom, path):
        self.rom, self.path, self.ins = rom, path, {}

    def run(self, a, b):
        out = subprocess.run(['m68k-elf-objdump', '-b', 'binary', '-m', 'm68k:68040', '-D', '--insn-width=12',
                              '--adjust-vma=0x%x' % BASE, '--start-address=0x%x' % a, '--stop-address=0x%x' % b,
                              self.path], capture_output=True, text=True, check=True).stdout
        for line in out.split('\n'):
            m = LINE.match(line)
            if m:
                x = int(m.group(1), 16)
                if x + 12 > b and b < BASE + len(self.rom): break    # may be cut at the window's end
                self.ins.setdefault(x, (2 * len(m.group(2).split()), m.group(3), m.group(4).strip()))

    def get(self, a):
        if a is None or a & 1 or not BASE <= a < BASE + len(self.rom): return None
        if a not in self.ins: self.run(a, min(a + 0x100, BASE + len(self.rom)))
        return self.ins.get(a)


def split_ops(ops):
    depth, cur, res = 0, '', []
    for ch in ops:
        depth += ch == '('
        depth -= ch == ')'
        if ch == ',' and not depth: res.append(cur); cur = ''
        else: cur += ch
    return res + [cur] if cur else res


def reg(r): return {'fp': 'a6', 'sp': 'a7'}.get(r.strip('%'), r.strip('%'))


def reglist(s):
    out = set()
    for part in s.split('/'):
        if '-' in part:
            x, y = (reg(p) for p in part.split('-'))
            if x and y and x[0] == y[0]: out.update(x[0] + str(k) for k in range(int(x[1]), int(y[1]) + 1))
        else: out.add(reg(part))
    return out


def target(ops):
    m = re.search(r'0x([0-9a-f]+)$', ops)
    return int(m.group(1), 16) if m else None


def isbcc(mn): return mn[0] == 'b' and mn[1:3] in CC and len(mn) <= 4


def writes(ins, An):
    """the instruction changes An"""
    n, mn, ops = ins
    o, rn = split_ops(ops), '%fp' if An == 'a6' else '%' + An
    if mn.startswith('cmp') or mn.startswith('tst'): return False
    if mn.startswith('movem') and len(o) == 2 and '@' not in o[1] and re.match(r'^%(a|d|fp|sp)', o[1]):
        return An in reglist(o[1])
    if (mn == 'exg' or mn.startswith('link') or mn.startswith('unlk')) and rn in ops: return True
    return bool(o) and o[-1].strip() == rn or rn + '@+' in ops or rn + '@-' in ops


def keeps(d, t, An, seen):
    """the subroutine at t returns with An unchanged: it never writes An, or it saves An with its first MOVEM and
    every RTS follows a MOVEM that restores it"""
    if (t, An) in seen: return seen[(t, An)]
    seen[(t, An)] = False
    first = d.get(t)
    if not first: return False
    o0 = split_ops(first[2])
    saved = first[1].startswith('movem') and len(o0) == 2 and o0[1] == '%sp@-' and '@' not in o0[0] and An in reglist(o0[0])
    S, work, ok, rets = set(), [t], True, 0
    while work and ok:
        a = work.pop()
        if a in S: continue
        i = d.get(a)
        if not i: ok = False; break
        S.add(a)
        n, mn, ops = i
        if mn == 'rts':
            rets += 1
            if saved and not any(p + d.ins[p][0] == a and d.ins[p][1].startswith('movem') and d.ins[p][2].startswith('%sp@+,')
                                 and An in reglist(split_ops(d.ins[p][2])[1]) for p in S):
                ok = False
            continue
        if not saved and writes(i, An): ok = False; break
        if mn.startswith('jmp') and ops.startswith('0x'): work.append(target(ops)); continue     # a tail call
        if mn in ('rte', 'rtr', 'illegal') or mn.startswith('jmp'): ok = False; break
        if mn.startswith('bra'): work.append(target(ops)); continue
        if isbcc(mn) or mn.startswith('db'): work += [target(ops), a + n]; continue
        if not saved and (mn.startswith('bsr') or mn.startswith('jsr')):
            t2 = target(ops)
            if mn.startswith('jsr') and not ops.startswith('0x'):
                if An in ('a0', 'a1'): ok = False; break
            elif t2 is None or not keeps(d, t2, An, seen): ok = False; break
        work.append(a + n)
    seen[(t, An)] = ok and rets > 0
    return seen[(t, An)]


def sets(d, t, An, seen):
    """the subroutine at t returns with An the custom base on every path: a "lea $DFF000,An" not followed by a write
    to An before its RTS"""
    key = ('sets', t, An)
    if key in seen: return seen[key]
    seen[key] = False
    lea, S, work = 'lea', set(), [(t, False)]
    while work:
        a, cus = work.pop()
        if (a, cus) in S: continue
        i = d.get(a)
        if not i: return False
        S.add((a, cus))
        n, mn, ops = i
        if mn == lea and ops == '0xdff000,' + ('%fp' if An == 'a6' else '%' + An): work.append((a + n, True)); continue
        if writes(i, An): cus = False
        if mn == 'rts':
            if not cus: return False
            continue
        if mn in ('rte', 'rtr', 'illegal'): return False
        if mn.startswith('jmp'):
            if not ops.startswith('0x'): return False
            work.append((target(ops), cus)); continue
        if mn.startswith('bra'): work.append((target(ops), cus)); continue
        if isbcc(mn) or mn.startswith('db'): work += [(target(ops), cus), (a + n, cus)]; continue
        if mn.startswith('bsr') or mn.startswith('jsr'):
            t2 = target(ops)
            if mn.startswith('jsr') and not ops.startswith('0x'):
                if An in ('a0', 'a1'): cus = False
            elif t2 is None: cus = False
            elif not keeps(d, t2, An, seen): cus = sets(d, t2, An, seen)
        work.append((a + n, cus))
    seen[key] = True
    return True


def region(d, start, An, seen):
    """the d16(An) MOVE/CLR sites to plain registers reached from start with An unchanged. A library call (JSR
    d16(An)) is taken to keep A2-A7 and change A0, A1 (the calling convention); a subroutine as keeps() finds."""
    S, kills, work, sites, rn = set(), set(), [start], [], '%fp' if An == 'a6' else '%' + An
    while work:
        a = work.pop()
        if a in S: continue
        i = d.get(a)
        if not i: raise SystemExit('kssites: no instruction at $%X' % (a or 0))
        S.add(a)
        n, mn, ops = i
        if writes(i, An): kills.add(a); continue
        o = split_ops(ops)
        if mn[:-1] in ('move', 'clr') and mn[-1] in 'bwl' and o:
            m = re.match(re.escape(rn) + r'@\((-?\d+)\)$', o[-1].strip())
            if m and plain(int(m.group(1)), mn[-1]):
                w = int.from_bytes(d.rom[a - BASE + n - 2:a - BASE + n], 'big')
                assert w == int(m.group(1)) & 0xFFFF, hex(a)
                sites.append((a + n - 2, mn, ops, 'd16'))
        if mn in ('rts', 'rte', 'rtr', 'illegal'): continue
        if mn.startswith('jmp'):
            if not ops.startswith('0x'): raise SystemExit('kssites: computed jump at $%X' % a)
            work.append(target(ops)); continue
        if mn.startswith('bra'): work.append(target(ops)); continue
        if isbcc(mn) or mn.startswith('db'): work += [target(ops), a + n]; continue
        if mn.startswith('bsr') or mn.startswith('jsr'):
            t = target(ops)
            if mn.startswith('jsr') and not ops.startswith('0x'):
                if An in ('a0', 'a1'): kills.add(a); continue
            elif t is None or not (keeps(d, t, An, seen) or sets(d, t, An, seen)): kills.add(a); continue
        work.append(a + n)
    return sites, S, kills


def branch_words(rom):
    """target -> addresses of the words in the image that, read as a branch, a DBcc, a JSR/JMP abs.l or a PC-relative
    JSR/JMP/LEA/PEA, lead there (data words included: the check below is the stricter for them)"""
    src = {}
    W = lambda x: int.from_bytes(rom[x:x + 2], 'big')
    S16 = lambda v: v - 0x10000 if v & 0x8000 else v
    for x in range(0, len(rom) - 6, 2):
        w, a = W(x), BASE + x
        if w & 0xF000 == 0x6000:
            d8 = w & 0xFF
            if d8 == 0: src.setdefault(a + 2 + S16(W(x + 2)), []).append(a)
            elif d8 != 0xFF: src.setdefault(a + 2 + (d8 - 0x100 if d8 & 0x80 else d8), []).append(a)
        elif w & 0xF0F8 == 0x50C8: src.setdefault(a + 2 + S16(W(x + 2)), []).append(a)
        elif w in (0x4EB9, 0x4EF9): src.setdefault(int.from_bytes(rom[x + 2:x + 6], 'big'), []).append(a)
        elif w in (0x4EBA, 0x4EFA, 0x487A) or w & 0xF1FF == 0x41FA: src.setdefault(a + 2 + S16(W(x + 2)), []).append(a)
    return src


def abs_sites(d):
    """MOVE/CLR to $00DFFxxx, plain register: decoded at each occurrence of the address in the image"""
    rom, out = d.rom, []
    for x in range(0, len(rom) - 4, 2):
        if rom[x] == 0x00 and rom[x + 1] == 0xDF and rom[x + 2] & 0xF0 == 0xF0:
            off = int.from_bytes(rom[x + 2:x + 4], 'big') & 0xFFF
            for back in (2, 4, 6, 8):
                i = d.get(BASE + x - back)
                if i and i[0] == back + 4 and i[1][:-1] in ('move', 'clr') and i[1][-1] in 'bwl' \
                        and i[2].endswith('0xdff%03x' % off) and plain(off, i[1][-1]):
                    out.append((BASE + x + 2, i[1], i[2], 'abs'))
    return out


def al_word(op):
    """the A-line word of a MOVE (cart/vbr.c al_word): bits 2-0 Am, 6-3 the source register (D0-D7 0-7, A0-A7 8-15) or
    5-3 As, 7 an immediate source, 8 long, 9 abs.l, 10 a d16(As) source; 0: not a form"""
    w, dm, dr, sm, sr = 0x100 if op >> 12 == 2 else 0, (op >> 6) & 7, (op >> 9) & 7, (op >> 3) & 7, op & 7
    if op >> 12 not in (2, 3): return 0
    if dm == 5: w |= dr
    elif dm == 7 and dr == 1: w |= 0x200
    else: return 0
    if sm <= 1: w |= (sm * 8 + sr) << 3
    elif sm == 5: w |= 0x400 | sr << 3
    elif sm == 7 and sr == 4: w |= 0x80
    else: return 0
    return 0xA000 | w


def al_sites(d, roots, seen, g4):
    """the Line-A sites {pc: (mn, ops, kind)}: abs.l to a register with side effects, d16(An) from the roots (root,
    start, An, every register); g4: the alias rewrite's sites (their last words), left to it"""
    rom, out = d.rom, {}
    W = lambda a: int.from_bytes(rom[a - BASE:a - BASE + 2], 'big')
    for x in range(0, len(rom) - 4, 2):          # abs.l: decoded at each occurrence of the address
        if rom[x] == 0x00 and rom[x + 1] == 0xDF and rom[x + 2] & 0xF0 == 0xF0:
            off = int.from_bytes(rom[x + 2:x + 4], 'big') & 0xFFF
            for back in (2, 4, 6):
                a = BASE + x - back
                i = d.get(a)
                if not i or i[0] != back + 4 or not al_word(W(a)) & 0x200: continue
                if plain(off, 'l' if al_word(W(a)) & 0x100 else 'w'): continue
                if rom[x - back:x + 4] in (bytes.fromhex('33FC400000DFF09A'), bytes.fromhex('33FCC00000DFF09A')): continue
                out[a] = (i[1], i[2], 'abs')
    for root, start, An, every in roots:
        S = region(d, start, An, seen)[1]
        for a in S:
            n, mn, ops = d.ins[a]
            w = al_word(W(a))
            if not w or w & 0x200 or 'a%d' % (w & 7) != An or a + n - 2 in g4: continue
            off = W(a + n - 2)
            if off >= 0x200 or off & 1: continue
            if every or not plain(off, 'l' if w & 0x100 else 'w'): out[a] = (mn, ops, 'd16')
    return {a: v for a, v in out.items() if a & 0xFFE != 0xFFE}


def main():
    ap = argparse.ArgumentParser(description='Kickstart plain-register write sites for cart/vecs.c patch_plain')
    ap.add_argument('--rom', default='cart/ks.rom')
    ap.add_argument('-o')
    ap.add_argument('--list', action='store_true')
    a = ap.parse_args()
    rom = open(a.rom, 'rb').read()
    if len(rom) != 0x80000 or rom[12:16] != bytes([0, 0x28, 0, 0x3F]):
        if a.list or not a.o: raise SystemExit('kssites: not Kickstart 40.063 (version 40, revision 63 at $F8000C)')
        # another ROM (the AROS ROM): no sites; patch_plain and ks_aline change nothing (N 0, sums that no 40.063
        # image has)
        open(a.o, 'w').write('/* Generated by tests/kssites.py: cart/ks.rom is not Kickstart 40.063, no sites. */\n'
                             '#define KS_SITE_N   0\n#define KS_SITE_SUM 0x00000000u\nstatic const u8 ks_site[1] = { 0 };\n'
                             '#define KS_AL_N   0\n#define KS_AL_SUM 0x00000000u\nstatic const u8 ks_al[1] = { 0 };\n')
        print('kssites: not Kickstart 40.063, no sites -> %s' % a.o)
        return
    d, seen, sites, roots = Dis(rom, a.rom), {}, {}, []
    for lea in REGIONS:
        i = d.get(lea)
        if not i or i[1] != 'lea' or not i[2].startswith('0xdff000,'): raise SystemExit('kssites: no lea $DFF000 at $%X' % lea)
        roots.append((lea, lea + i[0], reg(i[2].split(',')[1])))
    for call in CALLS:
        i = d.get(call)
        An = reg(CALLS[call].split('(')[1].rstrip(')').lower())
        if not i or not i[1].startswith('bsr') or not sets(d, target(i[2]), An, seen): raise SystemExit('kssites: $%X: no call that sets %s' % (call, An))
        roots.append((call, call + i[0], An))
    walked = []
    for root, start, An in roots:
        s, S, kills = region(d, start, An, seen)
        walked.append((root, start, An, S, kills))
        for x in s: sites[x[0]] = x
    bw = branch_words(rom)
    inner = {}
    for root, start, An, S, kills in walked: inner.setdefault(An, set()).update(S - kills)
    # the words inside the walked instructions (extension words) start no instruction
    covered = {s + k for root, start, An, S, kills in walked for s in S | {root} for k in range(2, d.ins[s][0], 2)}
    for root, start, An, S, kills in walked:
        for x in sorted(S - {start}):
            for p in bw.get(x, []):
                if p not in inner[An] and p not in covered and region(d, x, An, seen)[0]:
                    raise SystemExit('kssites: region $%X: the word at $%X leads to $%X, before a site' % (root, p, x))
            for p in range(x - 10, x, 2):              # an instruction that ends at x and goes on into it
                i = d.get(p)
                if i and p + i[0] == x and p not in inner[An] and p not in covered and p != root \
                        and not (i[1] in ('rts', 'rte', 'rtr') or i[1].startswith('bra') or i[1].startswith('jmp')) \
                        and region(d, x, An, seen)[0]:
                    raise SystemExit('kssites: region $%X: $%X (%s %s) runs on into $%X, before a site' % (root, p, i[1], i[2], x))
    for s in abs_sites(d): sites[s[0]] = s
    order = sorted(sites)
    # Line-A sites; the display setup's local holds $DFF000 from AL_FRAME[2] on, written nowhere else in the function
    lo, hi, setter = AL_FRAME
    i = d.get(setter)
    if not i or i[1] != 'movel' or i[2] != '#14675968,%a5@(-20)': raise SystemExit('kssites: no move.l #$DFF000,-20(a5) at $%X' % setter)
    d.run(lo, hi)
    for x in sorted(k for k in d.ins if lo <= k < hi):
        n, mn, ops = d.ins[x]
        if x != setter and (split_ops(ops)[-1:] == ['%a5@(-20)'] or 'a5' in ops and x not in (lo, hi - 4) and (mn.startswith('link') or mn.startswith('unlk'))):
            raise SystemExit('kssites: $%X (%s %s) writes -20(a5) or a5 in the display setup' % (x, mn, ops))
    alroots = [(root, start, An, False) for root, start, An in roots]
    for r in sorted(AL_ROOTS):
        i, An = d.get(r), AL_ROOTS[r][0]
        if not i or not (i[1] == 'lea' and i[2] == '0xdff000,%' + An or i[1].startswith('bsr') or i[1] == 'moveal' and i[2] == '%a5@(-20),%' + An and lo < r < hi):
            raise SystemExit('kssites: Line-A root $%X: %s' % (r, i and i[1] + ' ' + i[2]))
        alroots.append((r, r + i[0], An, True))
    al = al_sites(d, alroots, seen, set(order))
    alo = sorted(al)
    if a.list:
        rows = [(w, sites[w][3], sites[w][1], sites[w][2]) for w in order] + [(w, 'al', al[w][0], al[w][1]) for w in alo]
        text = ''.join('%06X %-4s %-6s %s\n' % (w - BASE, k, mn, ops) for w, k, mn, ops in sorted(rows))
    else:
        enc, prev = [], BASE
        for w in order:
            k = (w - prev) // 2
            assert 2 <= k < 0x10000, hex(w)
            lg = sites[w][1][-1] == 'l'
            enc += [k * 2 + lg] if k < 128 else [lg, k >> 8, k & 0xFF]
            prev = w
        rows = lambda v, fmt, per: ',\n'.join('\t' + ', '.join(fmt % x for x in v[i:i + per]) for i in range(0, len(v), per))
        text = ('/* Generated by tests/kssites.py from cart/ks.rom (Kickstart 40.063): the write sites to plain custom registers\n'
                ' * (analysis/gap-plan.md G4), %d of them (%d abs.l, %d d16(An)), for vecs.c patch_plain. ks_site: per site, in\n'
                ' * address order, the distance in words from the site before (the first from $F80000) to the instruction\'s last\n'
                ' * word, the one rewritten (the address\'s low word, or the displacement), and whether it writes a long: one byte\n'
                ' * distance * 2 + long below 128 words, else the byte long and the distance in two bytes. KS_SITE_SUM: the image\'s\n'
                ' * checksum longword ($FFFFE8). */\n'
                '#define KS_SITE_N   %d\n#define KS_SITE_SUM 0x%08Xu\n'
                'static const u8 ks_site[%d] = {\n%s\n};\n') % (
            len(order), sum(1 for w in order if sites[w][3] == 'abs'), sum(1 for w in order if sites[w][3] == 'd16'),
            len(order), int.from_bytes(rom[0x7FFE8:0x7FFEC], 'big'), len(enc), rows(enc, '0x%02X', 16))
        enc, prev, h = [], BASE, 0
        for w in alo:
            k = (w - prev) // 2
            assert 1 <= k < 0x1000000, hex(w)
            enc += [k] if k < 256 else [0, k >> 16, k >> 8 & 0xFF, k & 0xFF]
            h = (h * 31 + int.from_bytes(rom[w - BASE:w - BASE + 2], 'big')) & 0xFFFFFFFF
            prev = w
        text += ('/* The Line-A sites (analysis/gap-plan.md G5b), %d of them (%d abs.l, %d d16(An)), for vecs.c ks_aline: writes to\n'
                 ' * the custom page in a form of vbr.c al_word that the alias rewrite leaves on the trap. ks_al: per site, in address\n'
                 ' * order, the distance in words from the site before (the first from $F80000) to its opcode word: one byte 1-255,\n'
                 ' * else 0 and the distance in three bytes. KS_AL_SUM: the original opcode words in that order, h = h * 31 + word. */\n'
                 '#define KS_AL_N   %d\n#define KS_AL_SUM 0x%08Xu\n'
                 'static const u8 ks_al[%d] = {\n%s\n};\n') % (
            len(alo), sum(1 for w in alo if al[w][2] == 'abs'), sum(1 for w in alo if al[w][2] == 'd16'),
            len(alo), h, len(enc), rows(enc, '0x%02X', 16))
    if a.o:
        open(a.o, 'w').write(text)
        print('kssites: %d sites, %d Line-A sites -> %s' % (len(order), len(alo), a.o))
    else:
        sys.stdout.write(text)


if __name__ == '__main__':
    main()
