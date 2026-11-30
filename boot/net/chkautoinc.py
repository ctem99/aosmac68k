#!/usr/bin/env python3
"""chkautoinc.py file.elf...: fail when compiled code uses an address register with (An)+ / -(An) and the same
register again in the other operand (e.g. "move.b (a0)+,0(a0,a5.l)"): the destination then sees the updated
register (68000 PRM, effective address evaluation order), which m68k-elf-gcc 16.2 -O2 does not expect.
Checked: the instructions inside the function symbols of the ELF symbol table (STT_FUNC with a size: every C
function, libgcc's routines); objdump starts decoding afresh at every symbol, so each function is decoded from
its first byte. The linked images keep code, strings and tables in one section; data between the functions
(string literals, which have no symbols) is not read as instructions. A file without function symbols
(stripped) fails: nothing in it was checked."""
import bisect, re, subprocess, sys

PAT = re.compile(r'%(a[0-7]|sp)@[+-],.*%\1\b')


def functions(elf):
    """[(start, end, name)] of the STT_FUNC symbols with a size"""
    out = subprocess.run(['m68k-elf-readelf', '-sW', elf], capture_output=True, text=True, check=True).stdout
    fns = set()
    for l in out.splitlines():
        f = l.split()
        if len(f) >= 8 and f[3] == 'FUNC' and f[6] != 'UND' and f[2].isdigit() and int(f[2]) > 0:
            a = int(f[1], 16)
            fns.add((a, a + int(f[2]), f[7]))
    return sorted(fns)


def check(elf):
    fns = functions(elf)
    if not fns:
        return ['Not checked: %s (no function symbols with a size)' % elf], 0
    starts = [a for a, _, _ in fns]
    bad = []
    # decoded as 68040 code: the instruction set of every binary checked here, and a superset of the 68000
    # code of the loader's gate (an ELF that links 68000 objects first would otherwise be read as 68000)
    dis = subprocess.run(['m68k-elf-objdump', '-d', '-m', 'm68k:68040', elf], capture_output=True, text=True, check=True).stdout
    for line in dis.splitlines():
        f = line.split('\t')
        m = re.match(r'\s*([0-9a-f]+):$', f[0])
        if len(f) < 3 or not m or not PAT.search(f[-1]): continue
        pc = int(m.group(1), 16)
        k = bisect.bisect_right(starts, pc) - 1
        if k >= 0 and pc < fns[k][1]:
            bad.append('%s (%s)' % (line.strip(), fns[k][2]))
    return bad, len(fns)


def main():
    fail = 0
    for elf in sys.argv[1:]:
        bad, n = check(elf)
        if n == 0:
            print(bad[0], file=sys.stderr); fail = 1
        elif bad:
            print('Not accepted: %s (auto-increment register used again in the same instruction: %d instruction(s), %d functions checked):\n  %s'
                  % (elf, len(bad), n, '\n  '.join(bad)), file=sys.stderr)
            fail = 1
    return fail


if __name__ == '__main__':
    sys.exit(main())
