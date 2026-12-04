#!/usr/bin/env python3
"""chkautoinc.py file.elf...: fail when compiled code uses an address register with (An)+ / -(An) and the same
register again in the other operand (e.g. "move.b (a0)+,0(a0,a5.l)"): the destination then sees the updated
register (68000 PRM, effective address evaluation order), which m68k-elf-gcc 16.2 -O2 does not expect.
Checked: the instructions inside the function symbols of the ELF symbol table (STT_FUNC with a size: every C
function, libgcc's routines); objdump starts decoding afresh at every symbol, so each function is decoded from
its first byte. The linked images keep code, strings and tables in one section; data between the functions
(string literals, which have no symbols) is not read as instructions. Switch tables inside a function
(m68k-elf-gcc: a bounds check "moveq #N,dX; cmp.l dI,dX; bcs" or "cmpi #N,dI" (.b, .w, .l), then "movea.w
(T,pc,dI.l*2),aM; jmp (T,pc,aM.w)", or the offset in a data register: "move.w (T,pc,dI.l*2),dM; jmp (T,pc,dM.w)" and a table of N + 1 word offsets from T) are skipped; without a
bound found, the table runs from T up to the nearest case. The code after a table is decoded again from the
table's end (a linear decode runs across the table's last words into it misaligned). A file without function symbols
(stripped) fails: nothing in it was checked."""
import bisect, re, subprocess, sys

PAT = re.compile(r'%(a[0-7]|sp)@[+-],.*%\1\b')
JMPT = re.compile(r'jmp %pc@\(([0-9a-f]+) <[^>]*>,%[ad][0-7]:w\)')


def tables(lines):
    """[(start, end)] of the switch tables: word offsets from the table start; the table ends where the
    nearest case begins"""
    words, jt, last = {}, [], []
    for line in lines:
        f = line.split('\t')
        m = re.match(r'\s*([0-9a-f]+):$', f[0])
        if not m or len(f) < 2: continue
        a = int(m.group(1), 16)
        for k, w in enumerate(f[1].split()):
            if len(w) == 4 and all(ch in '0123456789abcdef' for ch in w): words[a + 2 * k] = int(w, 16)
        if len(f) >= 3:
            j = JMPT.search(f[-1])
            if j:
                n = None
                for ins in reversed(last[-4:]):
                    b = re.match(r'(moveq|cmpi[lwb]?) #(-?\d+),', ins)
                    if b: n = int(b.group(2)) + 1; break
                jt.append((int(j.group(1), 16), n))
            last.append(f[-1])
    out = []
    for t, n in jt:
        if n and 0 < n < 4096:
            out.append((t, t + 2 * n)); continue
        end, a = None, t
        while a in words and (end is None or a < end):
            off = words[a] - 0x10000 if words[a] & 0x8000 else words[a]
            if off > 0 and (end is None or t + off < end): end = t + off
            a += 2
        if end: out.append((t, end))
    return out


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
    tabs = sorted(tables(dis.splitlines()))
    skip, redo = [], []
    for s, e in tabs:
        k = bisect.bisect_right(starts, s) - 1
        if k < 0 or s >= fns[k][1]: continue
        nxt = [t for t, _ in tabs if e <= t < fns[k][1]]
        stop = min(nxt) if nxt else fns[k][1]
        skip.append((s, stop))
        if e < stop: redo.append((e, stop))
    texts = [dis]
    for s, e in redo:
        texts.append(subprocess.run(['m68k-elf-objdump', '-d', '-m', 'm68k:68040', '--start-address=0x%x' % s, '--stop-address=0x%x' % e, elf],
                                    capture_output=True, text=True, check=True).stdout)
    for n, text in enumerate(texts):
        for line in text.splitlines():
            f = line.split('\t')
            m = re.match(r'\s*([0-9a-f]+):$', f[0])
            if len(f) < 3 or not m or not PAT.search(f[-1]): continue
            pc = int(m.group(1), 16)
            if n == 0 and any(s <= pc < e for s, e in skip): continue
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
