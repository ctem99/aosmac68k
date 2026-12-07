#!/usr/bin/env python3
"""test_chkops.py: self test of chkops.py on a small program built with m68k-elf-gcc -O2: one function per
rule (MOVE16, TAS, CAS, ILLEGAL, gcc's TRAP #7 from __builtin_trap, an auto-increment register used again,
double arithmetic for --fpu), a clean function and a RomTag match word $4AFC in .rodata (data outside the
functions: not reported). Checked: the (function, rule) pairs reported without and with --fpu, and with
--allow. Exit status 1 on a wrong result. Run: make chkautoinc-test."""
import os, re, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = r'''
void f_move16(void *a, void *b) { __asm__ volatile("move16 (%0)+,(%1)+" : "+a"(a), "+a"(b) :: "memory"); }
void f_tas(volatile char *p) { __asm__ volatile("tas (%0)" :: "a"(p) : "memory"); }
void f_cas(volatile int *p) { int c = 0; __asm__ volatile("cas.l %0,%1,(%2)" : "+d"(c) : "d"(1), "a"(p) : "memory"); }
void f_illegal(void) { __asm__ volatile("illegal"); }
void f_trap(void) { __builtin_trap(); }
void f_ai(void) { __asm__ volatile("move.b (%%a0)+,0(%%a0,%%d0.l)" ::: "a0", "memory"); }
double f_fpu(double x) { return x * 3.0; }
int f_clean(int x) { return x + 1; }
const unsigned short romtag_word = 0x4afc;
int _start(void) { return 0; }
'''
BASE = {('f_move16', 'MOVE16'), ('f_tas', 'TAS'), ('f_cas', 'CAS'), ('f_illegal', 'ILLEGAL'), ('f_trap', 'TRAP #7'),
        ('f_ai', 'auto-increment register used again')}
LINE = re.compile(r'^  [0-9a-f]+: .* \((\w+)\): (.+)$')


def found(elf, *opts):
    r = subprocess.run([sys.executable, '-I', os.path.join(HERE, 'chkops.py')] + list(opts) + [elf],
                       capture_output=True, text=True)
    pairs = {m.groups() for m in map(LINE.match, r.stderr.splitlines()) if m}
    return r.returncode, pairs


def main():
    fails = []
    with tempfile.TemporaryDirectory() as d:
        c, o, e = os.path.join(d, 't.c'), os.path.join(d, 't.o'), os.path.join(d, 't.elf')
        open(c, 'w').write(SRC)
        subprocess.run(['m68k-elf-gcc', '-mcpu=68040', '-O2', '-ffreestanding', '-nostdlib', '-c', c, '-o', o], check=True)
        subprocess.run(['m68k-elf-ld', '-Ttext=0', '-o', e, o], check=True)
        for opts, want in (((), BASE), (('--fpu',), BASE | {('f_fpu', 'FPU')}),
                           (('--fpu', '--allow', 'f_illegal:ILLEGAL,f_fpu:FPU'), BASE - {('f_illegal', 'ILLEGAL')})):
            rc, got = found(e, *opts)
            if got != want or rc != 1:
                fails.append('chkops.py %s: exit %d, missing %s, extra %s' % (' '.join(opts), rc, sorted(want - got), sorted(got - want)))
    for f in fails: print('test_chkops: ' + f, file=sys.stderr)
    if not fails: print('chkops self test: passed')
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main())
