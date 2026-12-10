#!/usr/bin/env python3
"""reports.py: reads the machine reports (docs/diagnostics.md "Machine reports") from a boot disk image or a
BlueSCSI image file on the host, without mounting it: the report table (report.h) in the block before
the boot settings block of the AOS31_Payload partition, then the reserved files at the blocks it names.

usage: python3 -I reports.py <image> [--list] [--show NAME] [--crash] [--dump NAME] [--extract DIR] [--summary] [--probe DIR]
  --list         the reserved files (default when nothing else is asked)
  --summary      the item lines (PASS / FAIL / CHECK, measured value, expected range) of Full check.txt
                 (Mac part, AmigaOS part) and Hardware test.txt, with their counts
  --show NAME    the text of a report file (CR line ends as LF, padding removed)
  --crash        the crash report entries, oldest first, with their dump records decoded
  --dump NAME    the records of a .bin file
  --extract DIR  every file into DIR (text with LF line ends, .bin as stored)
  --probe DIR    the files of S:Probe (HWProbe's reports) on the image's AmigaOS partition (AOS31_FFS of a
                 single image) or on an AmigaOS volume image (.hdf) into DIR, through xdftool (env XDFTOOL);
                 needs no report table
Exit status: 0, or 2 when the image has no report table (--probe: no S:Probe).
"""
import os, platform, re, shutil, struct, subprocess, sys, tempfile

B = 512
KINDS = {1: 'Mac profile (level 1)', 2: 'Mac profile dump (level 1)', 3: 'crash report (level 2)',
         4: 'crash dump (level 2)', 5: 'diagnostics (level 2)', 6: 'diagnostics dump (level 2)',
         7: 'snapshot (level 3)', 8: 'full check (Mac part, AmigaOS part)', 9: 'hardware test'}
STATUS = ('PASS  ', 'FAIL  ', 'CHECK ')
VENV = '/Volumes/osport/common/venv' + ('-arm64' if platform.machine() == 'arm64' else '')  # this host's amitools
XDF = os.environ.get('XDFTOOL', VENV + '/bin/xdftool')


def table(img):
    """(entries, flags) from the report table; entries: dicts name, lba, blocks, slots, kind"""
    with open(img, 'rb') as f:
        for blk in range(1, 64):
            f.seek(blk * B); e = f.read(B)
            if e[:2] != b'PM': break
            if e[48:80].split(b'\0')[0] == b'AOS31_Payload':
                st, cnt = struct.unpack('>II', e[8:16])
                f.seek((st + cnt - 2) * B); t = f.read(B)
                w = struct.unpack('>128I', t)
                if w[0] != 0x52505454 or w[127] != (~sum(w[:127])) & 0xFFFFFFFF:
                    return None, 0
                ents = []
                for i in range(min(w[2], 9)):
                    r = t[32 + 48 * i:80 + 48 * i]
                    lba, blocks, slots, kind = struct.unpack('>4I', r[:16])
                    ents.append(dict(name=r[16:48].split(b'\0')[0].decode('mac_roman'), lba=lba, blocks=blocks, slots=slots, kind=kind))
                return ents, w[3]
    return None, 0


def read(img, ent):
    with open(img, 'rb') as f:
        f.seek(ent['lba'] * B)
        return f.read(ent['blocks'] * B)


def text(data):
    """Mac text -> lines (LF), trailing padding removed"""
    return '\n'.join(l.rstrip() for l in data.decode('mac_roman').replace('\r', '\n').split('\n')).rstrip() + '\n'


def slots(data, n):
    size = len(data) // n
    return [data[k * size:(k + 1) * size] for k in range(n)]


def records(data, start):
    """binary records: tag (4), length (4), data padded to a long; 'END ' ends"""
    p, out = start, []
    while p + 8 <= len(data):
        tag, n = data[p:p + 4], struct.unpack('>I', data[p + 4:p + 8])[0]
        if tag == b'END ' or n > len(data) - p - 8 or not tag.strip(b'\0'): break
        out.append((tag.decode('latin-1'), data[p + 8:p + 8 + n]))
        p += 8 + ((n + 3) & ~3)
    return out


def crash_entries(img, ents):
    tx = next((e for e in ents if e['kind'] == 3), None)
    bn = next((e for e in ents if e['kind'] == 4), None)
    if not tx: return []
    out = []
    tslots = slots(read(img, tx), tx['slots'])
    bslots = slots(read(img, bn), bn['slots']) if bn else [b''] * len(tslots)
    for k, s in enumerate(tslots):
        if not s.startswith(b'Crash report '): continue
        try: num = int(s[13:19])
        except ValueError: continue
        out.append((num, k, text(s), bslots[k]))
    return sorted(out)


REG = ['D0', 'D1', 'D2', 'D3', 'D4', 'D5', 'D6', 'D7', 'A0', 'A1', 'A2', 'A3', 'A4', 'A5', 'A6', 'A7']


def show_dump(tag, d):
    if tag == 'REGS' and len(d) >= 64:
        r = struct.unpack('>16I', d[:64])
        return 'registers: ' + ' '.join('%s=%08X' % (REG[i], r[i]) for i in range(16))
    if tag == 'HEAD' and len(d) >= 32:
        w = struct.unpack('>8I', d[:32])
        return 'head: entry %d, event %d, vector/alert %08X, pc %08X, sr %04X, boot %d, frames %d, task %08X' % w
    return '%s: %d bytes' % (tag, len(d))


def summary(img, ents):
    """the item lines of the Full Check parts and the hardware test, as a table; returns the FAIL count"""
    fails = 0
    for kind in (8, 9):
        e = next((e for e in ents if e['kind'] == kind), None)
        if not e:
            print('Not found: %s (an image older than the Full Check)' % KINDS[kind]); continue
        for s in slots(read(img, e), e['slots']):
            lines = text(s).split('\n')
            title = lines[0] if lines else ''
            items = [l for l in lines if l.startswith(STATUS)]
            print('== %s ==' % title)
            if not items:
                print('\n'.join(l for l in lines[1:4] if l.strip()) or 'Not run'); print(); continue
            print('%-6s %-38s  %-24s  %s' % ('Status', 'Item', 'Measured', 'Expected'))
            for l in items:
                f = re.split(r' {2,}', l[6:].strip(), maxsplit=2) + ['', '']
                print('%-6s %-38s  %-24s  %s' % (l[:6].strip(), f[0], f[1], f[2]))
            n = {k: sum(1 for l in items if l.startswith(k)) for k in STATUS}
            fails += n['FAIL  ']
            print('%d passed, %d failed, %d to check\n' % (n['PASS  '], n['FAIL  '], n['CHECK ']))
    return fails


def ffs_part(img):
    """(start block, block count) of the AOS31_FFS partition of an Apple Partition Map, or None"""
    with open(img, 'rb') as f:
        for blk in range(1, 64):
            f.seek(blk * B); e = f.read(B)
            if e[:2] != b'PM': break
            if e[48:80].split(b'\0')[0] == b'AOS31_FFS':
                return struct.unpack('>II', e[8:16])
    return None


def probe(img, dst):
    """S:Probe of the AmigaOS volume (the image itself when it starts with a DOS boot block) into dst"""
    with open(img, 'rb') as f: head = f.read(4)
    with tempfile.TemporaryDirectory() as td:
        vol = img
        if head[:3] != b'DOS':
            part = ffs_part(img)
            if not part:
                print('Not read: S:Probe (%s has no AOS31_FFS partition and is no AmigaOS volume)' % img); return 2
            vol = os.path.join(td, 'part.hdf')
            with open(img, 'rb') as f, open(vol, 'wb') as o:
                f.seek(part[0] * B); left = part[1] * B
                while left:
                    b = f.read(min(left, 1 << 22))
                    if not b: break
                    o.write(b); left -= len(b)
        got = os.path.join(td, 'Probe')
        r = subprocess.run([XDF, '-r', vol, 'read', 's/Probe', got], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        if r.returncode or not os.path.isdir(got):
            print('Not read: S:Probe on %s (%s)' % (img, r.stdout.strip()[-200:] or 'no such drawer')); return 2
        os.makedirs(dst, exist_ok=True)
        names = sorted(os.listdir(got))
        for n in names:
            shutil.move(os.path.join(got, n), os.path.join(dst, n))
    print('Extracted: %d files of S:Probe to %s' % (len(names), dst))
    for n in names:
        print('  %-24s %8d bytes' % (n, os.path.getsize(os.path.join(dst, n))))
    return 0


def main():
    a = sys.argv[1:]
    if not a or a[0].startswith('-'):
        print(__doc__.strip()); return 2
    img, opts = a[0], a[1:]
    if '--probe' in opts:
        r = probe(img, opts[opts.index('--probe') + 1])
        if r or opts == ['--probe', opts[-1]]: return r
    ents, flags = table(img)
    if ents is None:
        print('Not read: report table (%s has no AOS31_Payload partition with a valid table)' % img); return 2
    did = False
    if '--show' in opts:
        name = opts[opts.index('--show') + 1]
        e = next((e for e in ents if e['name'] == name), None)
        if not e: print('Not found: %s' % name); return 2
        d = read(img, e)
        if e['slots'] > 1:
            for s in slots(d, e['slots']):
                if s.strip(b' \r'): sys.stdout.write(text(s) + '\n')
        else:
            sys.stdout.write(text(d))
        did = True
    if '--crash' in opts:
        es = crash_entries(img, ents)
        print('Crash report entries: %d' % len(es))
        for num, k, t, b in es:
            print('---- entry %d (slot %d)' % (num, k))
            sys.stdout.write(t)
            if b[:4] == b'CRSD':
                for tag, d in records(b, 16): print(show_dump(tag, d))
        did = True
    if '--dump' in opts:
        name = opts[opts.index('--dump') + 1]
        e = next((e for e in ents if e['name'] == name), None)
        if not e: print('Not found: %s' % name); return 2
        d = read(img, e)
        for s in slots(d, e['slots']):
            if s[:4] in (b'MPRF', b'CRSD', b'DIAG'):
                print('%s version %d, %d bytes' % (s[:4].decode(), struct.unpack('>I', s[4:8])[0], struct.unpack('>I', s[8:12])[0]))
                recs = records(s, 16)
                k = 0
                while k < len(recs):
                    j = k
                    while j < len(recs) and recs[j][0] == recs[k][0] and recs[k][0] not in ('REGS', 'HEAD'): j += 1
                    if j - k > 1: print('  %s: %d records, %d bytes' % (recs[k][0], j - k, sum(len(r[1]) for r in recs[k:j]))); k = j
                    else: print('  ' + show_dump(*recs[k])); k += 1
        did = True
    if '--summary' in opts:
        summary(img, ents)
        did = True
    if '--extract' in opts:
        dst = opts[opts.index('--extract') + 1]
        os.makedirs(dst, exist_ok=True)
        for e in ents:
            d = read(img, e)
            p = os.path.join(dst, e['name'])
            if e['name'].endswith('.txt'):
                if e['slots'] > 1: d = b''.join(s for s in slots(d, e['slots']) if s.strip(b' \r'))
                with open(p, 'w') as f: f.write(text(d))
            else:
                with open(p, 'wb') as f: f.write(d)
        print('Extracted: %d files to %s' % (len(ents), dst))
        did = True
    if not did or '--list' in opts:
        print('Report table: %d files, flags %08X (Mac profile %s)' % (len(ents), flags, 'at every startup' if flags & 1 else 'with P held'))
        for e in ents:
            print('  %-20s block %7d, %5d blocks, %d slot%s, %s' % (e['name'], e['lba'], e['blocks'], e['slots'], '' if e['slots'] == 1 else 's', KINDS.get(e['kind'], '?')))
    return 0


if __name__ == '__main__':
    sys.exit(main())
