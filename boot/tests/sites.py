#!/usr/bin/env python3
"""sites.py: the site list of trapped custom-register writes (analysis/gap-plan.md G1) from HWProbe reports.

usage: python3 -I tests/sites.py REPORT... [--rom ks.rom] [-o FILE]
  REPORT  S:Probe/Speed.txt (HWProbe SPEED) or S:Probe/Extension.txt (HWProbe CART) of a development build:
          their section "Trapped custom-register writes" (bench/hwprobe/cart.c trap_sites; the table is
          cart/diag.h struct dx_traps, filled by cart/chip.c trap_note)
  --rom   the Kickstart image loaded at $F80000 (cart/ks.rom): a Kickstart site's words compared with it
  -o      output file (default: standard output)

Output: one line per site, most samples first (the extension looks up one write in 7 as a site, diag.h
DX_SITE_SMP), sites of several reports added by PC: where (Kickstart offset for a PC in $F80000-$FFFFFF, else
the program address), samples, form (SSW size; +MOVEM; +write-back: the
write was completed from the frame and the PC is a later instruction's, M68040 UM 8.2.1), the register of
the site's first write, the five words at the PC when the report was written, and with --rom whether they are the ROM's
("rom" or "changed": a site the extension rewrote, or not Kickstart's code). In qemu the PC is the writing
instruction's (its 68040 restarts the instruction), so a list from a qemu run names the writing instructions.
Then the writes per register over all reports (every write counted)."""
import argparse, re, sys

KS_BASE, KS_END = 0x00F80000, 0x01000000
SITE = re.compile(r'^  \$([0-9A-F]{8}) +(\d+) (\S+) +(\S+) +\$([0-9A-F]{3})  ((?:[0-9A-F]{4} ?){5})$')
REG = re.compile(r'^  (\S+) +\$([0-9A-F]{3}) +(\d+)$')
HEAD = 'Trapped custom-register writes'


def parse(text):
    """the trap section of one report -> (sites {pc: [samples, form, register, offset, words]}, registers {(name, offset): writes})"""
    sites, regs, on = {}, {}, False
    for line in text.replace('\r', '').split('\n'):
        if HEAD in line and not line.startswith(' '):
            on, sites, regs = True, {}, {}      # the last section of the file counts
            continue
        if not on: continue
        m = SITE.match(line)
        if m:
            pc = int(m.group(1), 16)
            sites[pc] = [int(m.group(2)), m.group(3), m.group(4), int(m.group(5), 16), m.group(6).split()]
            continue
        m = REG.match(line)
        if m:
            regs[(m.group(1), int(m.group(2), 16))] = int(m.group(3))
            continue
        if line and not line.startswith(' ') and not line[0].isdigit() and not line.startswith('Sites'): on = False
    return sites, regs


def site_list(texts, rom=None):
    """the site list text of the reports' texts (rom: the Kickstart image's bytes, or None)"""
    sites, regs = {}, {}
    for t in texts:
        s, r = parse(t)
        for pc, v in s.items():
            if pc in sites: sites[pc][0] += v[0]
            else: sites[pc] = list(v)
        for k, n in r.items(): regs[k] = regs.get(k, 0) + n
    out = ['# where              samples  form              register      words at the PC' + ('  ROM' if rom else '')]
    for pc, (n, form, reg, off, words) in sorted(sites.items(), key=lambda kv: -kv[1][0]):
        if KS_BASE <= pc < KS_END:
            where = 'Kickstart +$%05X' % (pc - KS_BASE)
            chk = ''
            if rom:
                o = pc - KS_BASE
                b = bytes.fromhex(''.join(words))
                chk = '  ' + ('rom' if rom[o:o + len(b)] == b else 'changed')
        else:
            where, chk = 'program $%08X' % pc, ''
        out.append('%-20s %8d  %-16s  %-8s $%03X  %s%s' % (where, n, form, reg, off, ' '.join(words), chk))
    out.append('')
    out.append('# writes per register')
    for (name, off), n in sorted(regs.items(), key=lambda kv: -kv[1]):
        out.append('%-8s $%03X %10d' % (name, off, n))
    return '\n'.join(out) + '\n', len(sites)


def main():
    ap = argparse.ArgumentParser(description='site list of trapped custom-register writes from HWProbe reports')
    ap.add_argument('reports', nargs='+')
    ap.add_argument('--rom')
    ap.add_argument('-o')
    a = ap.parse_args()
    rom = open(a.rom, 'rb').read() if a.rom else None
    texts = [open(p, encoding='latin-1').read() for p in a.reports]
    text, n = site_list(texts, rom)
    if not n: sys.exit('No trap section with sites in %s (a development build of the extension writes it)' % ', '.join(a.reports))
    if a.o:
        with open(a.o, 'w') as f: f.write(text)
    else: sys.stdout.write(text)


if __name__ == '__main__':
    main()
