#!/usr/bin/env python3
"""chkautoinc.py file.elf: fail when an instruction uses an address register with (An)+ / -(An) and the same
register again in the other operand (e.g. "move.b (a0)+,0(a0,a5.l)"): the destination then sees the updated
register (68000 PRM, effective address evaluation order), which m68k-elf-gcc 16.2 -O2 does not expect."""
import re, subprocess, sys
pat = re.compile(r'%(a[0-7]|sp)@[+-],.*%\1\b')
bad = []
for line in subprocess.run(['m68k-elf-objdump', '-d', sys.argv[1]], capture_output=True, text=True).stdout.splitlines():
    f = line.split('\t')
    if len(f) >= 3 and re.match(r'\s*[0-9a-f]+:$', f[0]) and pat.search(f[-1]):
        bad.append(line.strip())
if bad:
    sys.exit('%s: auto-increment register reused in the same instruction:\n  %s' % (sys.argv[1], '\n  '.join(bad)))
