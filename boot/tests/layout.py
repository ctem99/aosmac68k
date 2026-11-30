#!/usr/bin/env python3
"""layout.py: runs tests of the suite on cartridges whose memory layout is perturbed, so that a result that
depends on where code and data land (a variable sharing a write-protected page, a stack overflowing into its
neighbour, an uninitialised read) shows as a difference between layouts.

usage: python3 -I tests/layout.py --hdf WB.hdf [--only serial] [--pads 0,16,32,64,4096] [-j N] [--retries N]
  --hdf      Workbench 3.1 volume image with Picasso96 2.0 (env TEST_HDF); copied, never modified
  --only     tests of tests/run.py run on every layout (default: serial)
  --pads     pad sizes in bytes (even)
  -j N       layouts tested at the same time (default 3)
  --retries  runs of a failed test repeated (tests/run.py --retries, default 1: the Mac ROM boot on qemu
             stops at the happy Mac now and then); the first run's failure stays in the detail column
Layouts: "base" (no pad); "text N": N bytes of NOP instructions in the code of cart/vecs.c (all code linked
after it, the read-only data, .data and .bss move by N); "bss N": an N-byte array at the end of the
cartridge's .bss (cart/bootlog.c, the last object of the link). Each layout is a copy of boot/ (without out/)
in out/layout/<layout>/, built and tested there by its own tests/run.py; the addresses of cart_data,
vbr_tab, istack and cart_bss_end per layout and the results are in out/layout/summary.txt. Exit status 1
when a test fails on any layout."""
import argparse, os, re, shutil, subprocess, sys, threading, time

HERE = os.path.dirname(os.path.abspath(__file__))
BOOT = os.path.dirname(HERE)
LOUT = os.path.join(BOOT, 'out', 'layout')
SYMS = ('cart_data', 'vbr_tab', 'istack', 'cart_bss_end')


def layouts(pads):
    out = [('base', None, 0)]
    for kind in ('text', 'bss'):
        out += [('%s%d' % (kind, p), kind, p) for p in pads if p]
    return out


def make_tree(name, kind, pad):
    dst = os.path.join(LOUT, name, 'boot')
    if os.path.isdir(os.path.dirname(dst)): shutil.rmtree(os.path.dirname(dst))
    shutil.copytree(BOOT, dst, ignore=lambda d, names: ['out'] if os.path.abspath(d) == BOOT else [])
    if kind == 'text':
        with open(os.path.join(dst, 'cart', 'vecs.c'), 'a') as f:
            f.write('\n__asm__(".text\\n\\t.globl layout_pad\\nlayout_pad:\\n\\t.fill %d,2,0x4e71\\n");\n' % (pad // 2))
    elif kind == 'bss':
        with open(os.path.join(dst, 'cart', 'bootlog.c'), 'a') as f:
            f.write('\nunsigned char layout_pad[%d] __attribute__((used));\n' % pad)
    return dst


def symbols(boot):
    r = subprocess.run(['m68k-elf-nm', os.path.join(boot, 'out', 'cart.elf')], capture_output=True, text=True)
    s = {}
    for l in r.stdout.splitlines():
        f = l.split()
        if len(f) == 3 and f[2] in SYMS + ('layout_pad',): s[f[2]] = f[0]
    return s


def main():
    ap = argparse.ArgumentParser(description='Runs tests of the suite on perturbed cartridge layouts.')
    ap.add_argument('--hdf', default=os.environ.get('TEST_HDF'))
    ap.add_argument('--only', default='serial')
    ap.add_argument('--pads', default='0,16,32,64,4096')
    ap.add_argument('-j', type=int, default=3)
    ap.add_argument('--retries', type=int, default=1)
    args = ap.parse_args()
    if not args.hdf or not os.path.exists(args.hdf):
        print('Not started: no Workbench volume image (--hdf or TEST_HDF)'); return 2
    pads = [int(p) for p in args.pads.split(',') if p.strip()]
    if any(p % 2 for p in pads):
        print('Not started: odd pad size in %s (code pads are whole instructions)' % args.pads); return 2
    os.makedirs(LOUT, exist_ok=True)
    results, lock = {}, threading.Lock()
    sem = threading.Semaphore(max(1, args.j))

    def run(name, kind, pad):
        with sem:
            t0 = time.time()
            boot = make_tree(name, kind, pad)
            r = subprocess.run([sys.executable, '-I', os.path.join(boot, 'tests', 'run.py'), '--hdf', args.hdf,
                                '--only', args.only, '-j', '1', '--retries', str(args.retries)],
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
            rows = [l for l in r.stdout.splitlines() if re.match(r'\S+\s+(rom|bench)\s+(PASS|FAIL)\s', l)]
            if r.returncode == 0 and rows: res = 'PASS'
            else: res = 'FAIL'
            detail = '; '.join(' '.join(l.split()[0:1] + l.split()[2:3] + l.split()[4:]) for l in rows) or r.stdout.strip()[-300:]
            sym = symbols(boot)
            with lock:
                results[name] = (res, time.time() - t0, sym, detail)
                print('%-9s %s  %s' % (name, res, detail), flush=True)

    todo = layouts(pads)
    th = [threading.Thread(target=run, args=t) for t in todo]
    for t in th:
        t.start()
        time.sleep(3)                          # staggered builds and qemu starts
    for t in th: t.join()
    lines = ['%-9s %-6s %5s  %s  %s' % ('layout', 'result', 'time', '  '.join('%-12s' % s for s in SYMS), 'detail')]
    for name, _, _ in todo:
        res, sec, sym, det = results[name]
        lines.append('%-9s %-6s %4.0fs  %s  %s' % (name, res, sec, '  '.join('%-12s' % sym.get(s, '-') for s in SYMS), det))
    nfail = sum(1 for v in results.values() if v[0] != 'PASS')
    lines.append('%d of %d layouts passed' % (len(todo) - nfail, len(todo)))
    print('\n' + '\n'.join(lines))
    with open(os.path.join(LOUT, 'summary.txt'), 'w') as f: f.write('\n'.join(lines) + '\n')
    return 1 if nfail else 0


if __name__ == '__main__':
    sys.exit(main())
