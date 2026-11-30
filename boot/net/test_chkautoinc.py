#!/usr/bin/env python3
"""test_chkautoinc.py: self test of chkautoinc.py on two small programs built with m68k-elf-gcc -O2. Each has a
switch whose dispatch is "jmp (2,pc,d0.w)" and whose table holds the word $2060 ("movea.l -(a0),a0" when
read as an instruction): the table is not read as code (no report); in the second program one case holds
"move.b (a0)+,0(a0,d0.l)", which is reported. Exit status 1 on a wrong result. Run: make chkautoinc-test."""
import os, re, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
CASE = '__asm__ volatile("move.b (%%a0)+,0(%%a0,%%d0.l)" ::: "memory");'
SRC = '''void f(int x, volatile int *p)
{
	switch (x) {
	case 0: p[0] = 1; break;
	case 1: __asm__ volatile(".space %d, 0x4e"); p[1] = 2; break;
	case 2: p[2] = 3; break;
	case 3: p[3] = 4; break;
	case 4: p[4] = 7; break;
	case 5: p[9] = 5; %s break;
	}
}
int _start(int x, volatile int *p) { f(x, p); return 0; }
'''


def build(d, pad, extra):
    c, o, e = os.path.join(d, 't.c'), os.path.join(d, 't.o'), os.path.join(d, 't.elf')
    open(c, 'w').write(SRC % (pad, extra))
    subprocess.run(['m68k-elf-gcc', '-mcpu=68040', '-O2', '-ffreestanding', '-nostdlib', '-c', c, '-o', o], check=True)
    subprocess.run(['m68k-elf-ld', '-Ttext=0', '-o', e, o], check=True)
    return e


def case2_word(elf):
    """the table entry of case 2: the third word after the dispatch "jmp (2,pc,d0.w)" ($4EFB $0002)"""
    dis = subprocess.run(['m68k-elf-objdump', '-d', elf], capture_output=True, text=True, check=True).stdout
    words, jmp = {}, None
    for line in dis.splitlines():
        f = line.split('\t')
        m = re.match(r'\s*([0-9a-f]+):$', f[0])
        if not m or len(f) < 2: continue
        a = int(m.group(1), 16)
        ws = [w for w in f[1].split() if len(w) == 4]
        for k, w in enumerate(ws): words[a + 2 * k] = int(w, 16)
        if ws[:2] == ['4efb', '0002'] and jmp is None: jmp = a
    return words.get(jmp + 8) if jmp is not None else None


def run(elf):
    return subprocess.run([sys.executable, '-I', os.path.join(HERE, 'chkautoinc.py'), elf], capture_output=True, text=True)


def main():
    fails = []
    with tempfile.TemporaryDirectory() as d:
        for extra, want in (('', 0), (CASE, 1)):
            pad = 16
            for _ in range(4):                                  # the table entry of case 2 is pad + const
                elf = build(d, pad, extra)
                v = case2_word(elf)
                if v == 0x2060 or v is None: break
                pad += 0x2060 - v
            r = run(elf)
            got = 1 if r.returncode else 0
            if v != 0x2060: fails.append('Not built: a table word $2060 (got %s)' % (hex(v) if v is not None else 'no table'))
            elif got != want:
                fails.append('Not %s: %s (%s)' % ('reported' if want else 'accepted', 'case with a real instruction' if want else
                             'table word $2060', r.stderr.strip()[:300]))
    for f in fails: print(f)
    print('chkautoinc self test: %s' % ('failed' if fails else 'passed'))
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main())
