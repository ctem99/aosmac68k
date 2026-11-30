#!/usr/bin/env python3
"""scan.py FILE...: trace scan of release binaries and disk images (raw bytes: every partition, free
blocks included). Searches, case-insensitively, for each entry of scan_words.txt; a hit inside an
occurrence of an entry of scan_allow.txt (required names, third-party text) is allowed. Prints each
hit with file, offset, 512-byte block and context; exit status 1 on any hit, 2 on a missing file.
List files: one entry per line, used as written (no comment lines)."""
import mmap, os, re, sys

HERE = os.path.dirname(os.path.abspath(__file__))
MAXSHOW = 20


def entries(name):
    with open(os.path.join(HERE, name), encoding='utf-8') as f:
        return [l.rstrip('\n').encode('latin-1') for l in f if l.strip()]


def context(buf, a, b):
    s = buf[max(0, a - 40):b + 40]
    return ''.join(chr(c) if 32 <= c < 127 else '.' for c in s)


CHUNK = 1 << 20


def matches(buf, rx):
    """case-insensitive matches over buf in 1 MB chunks (overlapping by 256 bytes); all-zero chunks
    (empty disk space) are skipped"""
    zero = bytes(CHUNK + 256)
    for base in range(0, len(buf), CHUNK):
        c = buf[base:base + CHUNK + 256]
        if c == zero[:len(c)]: continue
        lc = c.lower()
        for m in rx.finditer(lc):
            if m.start() < CHUNK: yield base + m.start(), base + m.end(), c[m.start():m.end()]


def scan(path, words, allow):
    rx = re.compile(b'|'.join(re.escape(w.lower()) for w in words))
    arx = re.compile(b'|'.join(re.escape(w) for w in allow), re.I) if allow else None
    hits = 0
    with open(path, 'rb') as f:
        size = os.fstat(f.fileno()).st_size
        if not size: return 0
        buf = mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ)
        for a, b, word in matches(buf, rx):
            if arx:
                lo = max(0, a - 256)
                if any(x.start() <= a and x.end() >= b for x in arx.finditer(buf, lo, b + 256)):
                    continue
            hits += 1
            if hits <= MAXSHOW:
                print('HIT %s +0x%x (block %d) %r: %s' % (path, a, a // 512, word.decode('latin-1'),
                                                        context(buf, a, b)))
        buf.close()
    if hits > MAXSHOW: print('HIT %s: %d more' % (path, hits - MAXSHOW))
    return hits


def main():
    files = sys.argv[1:]
    if not files:
        print(__doc__); return 2
    words, allow = entries('scan_words.txt'), entries('scan_allow.txt')
    total, missing = 0, 0
    for p in files:
        if not os.path.exists(p):
            print('Not scanned: %s (no such file)' % p); missing += 1; continue
        n = scan(p, words, allow)
        print('%-60s %s' % (p, 'clean' if not n else '%d hit(s)' % n))
        total += n
    if total: return 1
    return 2 if missing else 0


if __name__ == '__main__':
    sys.exit(main())
