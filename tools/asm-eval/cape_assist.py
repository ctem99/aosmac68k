#!/usr/bin/env python3
"""CAPE + vasm hybrid ("CAPE forked to 68040 by vasm"), with hx68 encoding rules.

1. Optional prefix line (e.g. OPTIMON/NOOPTIM) is inserted before the source.
2. With HX68_ENC=1: 'cmp/and/or/sub/add[.s] #expr,Dn' lines (not the *I forms) are rewritten into hx68 V.81's
   encoding (the <ea>,Dn form with immediate: B0xx / C0xx) as dc.w opcode + dc.w/dc.l expr,
   so CAPE still evaluates expr. CAPE V69 itself always emits CMPI/ANDI for these.
3. CAPE (CASM 2.52, a 68010 assembler) runs; each line it rejects with 'Undefined mnemonic or macro'
   (7) or 'Undefined Symbol' (3) is assembled alone by vasm (-m68040) and replaced by dc.w words
   (original kept as a comment); 'opt' lines (hx68 CPU-mode directive) are commented out.
4. CAPE runs again on the result.
Only lines without relocatable/label operands are safe for step 3 (cache, FPU-state and control-
register instructions in exec); others are reported and left alone.

usage: cape_assist.py <src_dir> <file.asm> <out.o> <include_dir> [prefix-line]
"""
import os, platform, re, subprocess, sys
VENV = '/Volumes/osport/common/venv' + ('-arm64' if platform.machine() == 'arm64' else '')  # this host's amitools
VAMOS = VENV + '/bin/vamos'
CAPE = '/Volumes/osport/resources/tools/amiga/cape/CAPE2.5'
VASM = '/Volumes/osport/resources/tools/amiga/vasm/vasmm68k_mot_os3'

HX68_RULE = re.compile(r'^(?P<lab>\S*)\s+(?P<op>cmp|and|or|sub|add)(?:\.(?P<sz>[bwl]))?\s+#(?P<expr>[^,;*]+?)\s*,\s*[dD](?P<n>[0-7])(\s+.*|\s*;.*)?$', re.I)
BASE = {}
for _op, _b in (('cmp', 0xB03C), ('and', 0xC03C), ('or', 0x803C), ('sub', 0x903C), ('add', 0xD03C)):
    BASE[(_op, 'b')], BASE[(_op, 'w')], BASE[(_op, 'l')] = _b, _b | 0x40, _b | 0x80


ALIAS_RULE = re.compile(r'^(?P<name>\w+)\s+(?:EQUR|REG)\s+(?P<reg>[dD][0-7])\b', re.I)


def hx68_encode(lines):
    n = 0
    aliases = {}
    for raw in lines:
        a = ALIAS_RULE.match(raw)
        if a:
            aliases[a.group('name').lower()] = a.group('reg')[1]
    alias_rx = re.compile(r'(,\s*)(%s)\b' % '|'.join(map(re.escape, aliases)), re.I) if aliases else None
    for i, raw in enumerate(lines):
        probe = raw
        if alias_rx:  # resolve register aliases (EQUR/REG) for matching only
            probe = alias_rx.sub(lambda mm: mm.group(1) + 'd' + aliases[mm.group(2).lower()], raw, count=1)
        m = HX68_RULE.match(probe)
        if not m:
            continue
        sz = (m.group('sz') or 'w').lower()
        e0 = m.group('expr').strip()
        if m.group('op').lower() in ('add', 'sub') and re.fullmatch(r'[1-8]', e0):
            continue                          # both assemblers emit ADDQ/SUBQ here
        op = BASE[(m.group('op').lower(), sz)] | (int(m.group('n')) << 9)
        e = m.group('expr').strip()
        imm = '\tdc.w\t(%s)&$ff' % e if sz == 'b' else ('\tdc.w\t%s' % e if sz == 'w' else '\tdc.l\t%s' % e)
        enc = '\tdc.w\t$%04x\t;[hx68-enc] %s\n%s' % (op, raw.strip(), imm)
        if m.group('op').lower() in ('add', 'sub'):
            # value may be a small symbol: keep CAPE's ADDQ/SUBQ choice (same as hx68) for 1..8
            body = raw[len(m.group('lab')):]
            enc = '\tIFGT\t(%s)-8\n%s\n\tENDC\n\tIFLE\t(%s)-8\n%s\n\tENDC' % (e0, enc, e0, body)
        lines[i] = (m.group('lab') + '\n' if m.group('lab') else '') + enc
        n += 1
    return n


def cape(src_dir, f, out, inc):
    r = subprocess.run([VAMOS, '-C', '68020', '-m', '8192', '-V', 'tools:' + CAPE, '-V', 'include:' + inc, '--',
                        'tools:CASM', '-a', f, '-cqs', '-i', 'include:', '-o', out], cwd=src_dir,
                       capture_output=True, text=True, errors='replace')
    return r.returncode, r.stdout + r.stderr


def vasm_bytes(line, work):
    with open(os.path.join(work, '_one.s'), 'w') as fh:
        fh.write('\tmachine 68040\n\tfpu 1\n' + line + '\n')
    r = subprocess.run([VAMOS, '-C', '68020', '-m', '8192', '-V', 'tools:' + VASM, '--', 'tools:vasmm68k_mot',
                        '-quiet', '-Fbin', '-m68040', '-o', '_one.bin', '_one.s'], cwd=work, capture_output=True, text=True)
    p = os.path.join(work, '_one.bin')
    if r.returncode != 0 or not os.path.exists(p):
        return None
    b = open(p, 'rb').read()
    os.remove(p)
    return b


def write(src_dir, name, lines):
    open(os.path.join(src_dir, name), 'w', encoding='latin-1').write('\n'.join(lines))


def main():
    src_dir, f, out, inc = sys.argv[1:5]
    prefix = sys.argv[5] if len(sys.argv) > 5 else ''
    lines = open(os.path.join(src_dir, f), encoding='latin-1').read().split('\n')
    if prefix:
        lines = [prefix.replace('\\t', '\t')] + lines
    k = hx68_encode(lines) if os.environ.get('HX68_ENC') == '1' else 0
    lines = '\n'.join(lines).split('\n')        # re-split: rewritten lines contain newlines
    tmp = '_ca_' + f
    write(src_dir, tmp, lines)
    rc, log = cape(src_dir, tmp, out, inc)
    bad = sorted({int(m.group(1)) for m in re.finditer(r'Line\s+(\d+)\s+Error\s+(?:7|3):', log)})
    fixed = 0
    for n in bad:
        raw = lines[n - 1]
        code = raw.split(';')[0].rstrip()
        if re.match(r'^\s*opt\b', code, re.I):
            lines[n - 1] = ';[cape_assist] ' + raw
            fixed += 1
            continue
        b = vasm_bytes(code, src_dir)
        if not b or len(b) % 2:
            print('  line %d: vasm could not encode alone: %s' % (n, raw.strip()))
            continue
        words = ','.join('$%04x' % int.from_bytes(b[i:i + 2], 'big') for i in range(0, len(b), 2))
        lines[n - 1] = '\tdc.w\t%s\t;[cape_assist] %s' % (words, raw.strip())
        fixed += 1
    if bad:
        write(src_dir, tmp, lines)
        rc, log = cape(src_dir, tmp, out, inc)
    errs = re.findall(r'(\d+) Errors? detected', log)
    print('%s: hx68-enc %d, CAPE-rejected %d, substituted %d, final rc %d, errors %s' %
          (f, k, len(bad), fixed, rc, errs[-1] if errs else '0'))


if __name__ == '__main__':
    main()
