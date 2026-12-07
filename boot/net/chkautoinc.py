#!/usr/bin/env python3
"""chkautoinc.py file.elf...: fail when compiled code uses an address register with (An)+ / -(An) and the same
register again in the other operand (e.g. "move.b (a0)+,0(a0,a5.l)"): the destination then sees the updated
register (68000 PRM, effective address evaluation order), which m68k-elf-gcc 16.2 -O2 does not expect.
Checked: the instructions inside the function symbols of the ELF symbol table (STT_FUNC with a size: every C
function, libgcc's routines); objdump starts decoding afresh at every symbol, so each function is decoded from
its first byte. The linked images keep code, strings and tables in one section; data between the functions
(string literals, which have no symbols) is not read as instructions. Switch tables inside a function
(m68k-elf-gcc: the dispatch "jmp (2,pc,Xn.w)", $4EFB with a brief extension word $x002, then the table of
word offsets from its own start, the word after the jmp) are not read as code: the code after a table begins
with an instruction that a branch or one of the table's entries reaches, so the table ends at the nearest
such address. The code from its end to the next table or the function's end is decoded again from its
own first byte, and from every branch target found in that range, until no new target turns up (a linear
decode runs across a table into the code misaligned). A file without function symbols (stripped) fails:
nothing in it was checked."""
import bisect, re, subprocess, sys

PAT = re.compile(r'%(a[0-7]|sp)@[+-],.*%\1\b')
ADDR = re.compile(r'\s*([0-9a-f]+):$')
BRT = re.compile(r'(?:b[a-z]+|db[a-z]+|jmp|jsr|lea|pea)\s.*?\b([0-9a-f]+) <')


def objdump(elf, start=None, stop=None):
    # decoded as 68040 code: the instruction set of every binary checked here, and a superset of the 68000
    # code of the loader's gate (an ELF that links 68000 objects first would otherwise be read as 68000)
    cmd = ['m68k-elf-objdump', '-d', '-m', 'm68k:68040', elf]
    if start is not None: cmd += ['--start-address=0x%x' % start, '--stop-address=0x%x' % stop]
    return subprocess.run(cmd, capture_output=True, text=True, check=True).stdout.splitlines()


def insns(lines):
    """(address, hex words, text) of the instruction lines of an objdump listing"""
    for line in lines:
        f = line.split('\t')
        m = ADDR.match(f[0])
        if m and len(f) >= 3: yield int(m.group(1), 16), f[1].split(), f[-1]


def tables(lines, targets):
    """[(start, end)] of the switch tables: the word after each "jmp (2,pc,Xn.w)" ($4EFB, brief extension word
    with displacement 2, word index, scale 1) starts a table of word offsets from that word. The code after
    the table begins with an instruction some other instruction reaches: the table ends at the nearest
    address after its start that a branch (targets) or one of its entries read so far points to"""
    words, jt = {}, []
    for line in lines:
        f = line.split('\t')
        m = ADDR.match(f[0])
        if not m or len(f) < 2: continue
        a = int(m.group(1), 16)
        ws = f[1].split()
        for k, w in enumerate(ws):
            if len(w) == 4 and all(ch in '0123456789abcdef' for ch in w): words[a + 2 * k] = int(w, 16)
        if len(f) >= 3 and len(ws) >= 2 and ws[0] == '4efb' and (int(ws[1], 16) & 0x0FFF) == 0x0002:
            jt.append(a + 4)
    out = []
    for t in jt:
        nt = [x for x in targets if x > t]
        end, a = (min(nt) if nt else None), t
        while a in words and (end is None or a < end):
            off = words[a] - 0x10000 if words[a] & 0x8000 else words[a]
            if t + off > a and not off & 1 and (end is None or t + off < end): end = t + off
            a += 2
        out.append((t, end if end is not None else a))
    return out


def branch_targets(lines, skip):
    """even addresses that instructions outside the ranges skip branch to, call or take with pc-relative LEA/PEA"""
    out = set()
    for pc, _, text in insns(lines):
        if any(s <= pc < e for s, e in skip): continue
        b = BRT.match(text)
        if b and not int(b.group(1), 16) & 1: out.add(int(b.group(1), 16))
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


def decoded(elf):
    """(functions, instructions): the STT_FUNC symbols with a size (functions()) and [(address, text, function
    name)] of every instruction decoded inside them, each address once, switch tables left out (module
    docstring). chkops.py checks the same instructions for opcodes."""
    fns = functions(elf)
    if not fns: return fns, []
    starts = [a for a, _, _ in fns]
    lines = objdump(elf)
    skip, after = [], []                  # tables to the next table or the function's end; the code after each
    # tables and branch targets depend on each other (instructions read inside a table give no targets):
    # from all targets, then from the targets outside the tables found, until the tables stay the same
    tabs, prev = sorted(tables(lines, branch_targets(lines, []))), None
    while tabs != prev:
        prev = tabs
        tabs = sorted(tables(lines, branch_targets(lines, prev)))
    for s, e in tabs:
        k = bisect.bisect_right(starts, s) - 1
        if k < 0 or s >= fns[k][1]: continue
        nxt = [t for t, _ in tabs if s < t < fns[k][1]]
        stop = min(nxt) if nxt else fns[k][1]
        skip.append((s, stop))
        if e < stop: after.append((e, stop))
    texts, done = [(lines, True)], set()
    todo = list(after)
    main_targets = branch_targets(lines, skip)
    while todo:
        s, e = todo.pop()
        if (s, e) in done: continue
        done.add((s, e))
        t = objdump(elf, s, e)
        texts.append((t, False))
        for r in branch_targets(t, []) | main_targets:
            for te, stop in after:
                if te <= r < stop and (r, stop) not in done: todo.append((r, stop))
    seen, out = set(), []
    for text, main in texts:
        for pc, _, ins in insns(text):
            if pc in seen: continue
            if main and any(s <= pc < e for s, e in skip): continue
            k = bisect.bisect_right(starts, pc) - 1
            if k >= 0 and pc < fns[k][1]:
                seen.add(pc)
                out.append((pc, ins, fns[k][2]))
    return fns, out


def check(elf):
    fns, ins = decoded(elf)
    if not fns:
        return ['Not checked: %s (no function symbols with a size)' % elf], 0
    return ['%x: %s (%s)' % (pc, t, name) for pc, t, name in ins if PAT.search(t)], len(fns)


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
