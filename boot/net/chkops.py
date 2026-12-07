#!/usr/bin/env python3
"""chkops.py [--fpu] [--allow function:RULE,...] file.elf...: the build check of every compiled binary, on one decode of its functions
(chkautoinc.decoded: the instructions inside the STT_FUNC symbols with a size, switch tables left out):
- the auto-increment miscompile of m68k-elf-gcc 16.2 -O2 (chkautoinc.py);
- MOVE16: a MOVE16 into a write-protected page (custom, CIA, guarded page 0, vbr page, void page) is not
  handled by the cartridge's access fault path (analysis/pitfalls.md X1);
- TAS, CAS, CAS2: the read of a read-modify-write is reported with RW = 1 and LK = 1 and faults on a
  write-protected page, which the access fault path does not treat as a write (pitfalls.md X2);
- TRAP #7: m68k-elf-gcc's trap (__builtin_trap), which -O2 also puts on a path it proves dereferences a
  null pointer (-fisolate-erroneous-paths-dereference, on only with -fdelete-null-pointer-checks; address 0
  is memory here, pitfalls.md T2);
- ILLEGAL: no compiled code needs it; a RomTag's match word, the same $4AFC, is data outside the functions
  and is not read here;
- with --fpu, FPU instructions (objdump's mnemonics starting with f): code that runs in an exception or
  interrupt (the cartridge) would change the FPU state of the task it interrupted (pitfalls.md F3);
  m68k-elf-gcc -mcpu=68040 uses the FPU for float and double.
--allow function:RULE: an instruction a test program uses on purpose (RULE as in the report, e.g.
child_illegal:ILLEGAL), accepted in that function only. Assembler code outside function symbols (no
.type/.size) is not read. A file without function symbols
(stripped) fails: nothing in it was checked. Exit status 1 on a finding."""
import os, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))   # python3 -I leaves the script's directory out
import chkautoinc

OPS = {'move16': 'MOVE16', 'tas': 'TAS', 'casb': 'CAS', 'casw': 'CAS', 'casl': 'CAS', 'cas2w': 'CAS2',
       'cas2l': 'CAS2', 'illegal': 'ILLEGAL'}


def rule(text, fpu):
    """the name of the rule an instruction (objdump text) breaks, or None"""
    m = text.split(None, 1)[0] if text.strip() else ''
    if chkautoinc.PAT.search(text): return 'auto-increment register used again'
    if m in OPS: return OPS[m]
    if m == 'trap' and text.split()[1:2] == ['#7']: return 'TRAP #7'
    if fpu and m.startswith('f'): return 'FPU'
    return None


def check(elf, fpu=False, allow=()):
    """(findings, functions checked); allow: (function, rule) pairs accepted"""
    fns, ins = chkautoinc.decoded(elf)
    if not fns: return ['Not checked: %s (no function symbols with a size)' % elf], 0
    out = []
    for pc, text, name in ins:
        r = rule(text, fpu)
        if r and (name, r) not in allow: out.append('%x: %s (%s): %s' % (pc, text, name, r))
    return out, len(fns)


def main(argv):
    fpu, allow, files = False, set(), []
    it = iter(argv)
    for a in it:
        if a == '--fpu': fpu = True
        elif a == '--allow': allow |= {tuple(x.split(':', 1)) for x in next(it).split(',')}
        else: files.append(a)
    fail = 0
    for elf in files:
        bad, n = check(elf, fpu, allow)
        if n == 0:
            print(bad[0], file=sys.stderr); fail = 1
        elif bad:
            print('Not accepted: %s (%d instruction(s), %d functions checked):\n  %s' % (elf, len(bad), n, '\n  '.join(bad)),
                  file=sys.stderr)
            fail = 1
    return fail


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
