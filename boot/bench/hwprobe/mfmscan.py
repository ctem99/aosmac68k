#!/usr/bin/env python3
"""Scans floppy track captures for Amiga and IBM MFM sectors (docs/diagnostics.md "Hardware probe").

Usage: python3 -I mfmscan.py [--adf FILE] [--out FILE] FILE...

Input: capture files of HWProbe FLOPPY MOTOR (S:Probe/Track_<cyl>_<head>_<capture>.bin; header layout
in bench/hwprobe/floppy.c) or raw MFM bit streams (any other file; cells most significant bit first,
one bit per 2 us cell at DD).
  - ISM captures: decoded data bytes with the handshake register read before each byte (bit 0 = mark
    byte, SWIM Chip User's Reference p. 25). The bytes are encoded back to MFM (a mark $A1 as $4489,
    a mark $C2 as $5224), so one bit-level search serves all inputs; data bytes $A1 $A1 without the
    mark flag are searched as well ($44A9 $44A9), since the ISM keeps the byte frame it took at its
    first mark and a sync outside that frame reads as data.
  - IWM captures: groups of 8 cells, each starting at a 1 cell; the zero cells between groups are
    dropped by the IWM shift register (User's Reference p. 5). They are put back from the VIA1 T2
    stamp of each byte (783360 Hz) within the MFM run-length limits (1 to 3 zero cells between 1 cells).
Amiga sectors (trackdisk mfm.asm; Amiga Hardware Reference Manual "Disk Subsystem"): sync $4489 $4489,
then odd/even MFM longs: info (format $FF, track, sector, sectors to gap), 16 label bytes, header
checksum (XOR of the 10 info and label longs, data bits only), data checksum (XOR of the 256 data longs),
512 data bytes as 128 odd longs and 128 even longs. IBM sectors: $A1 $A1 $A1 $FE, cylinder, head,
sector, size code, CRC-16 (CCITT, initial value $FFFF over the marks), data field $A1 $A1 $A1 $FB.
--adf FILE: decoded sectors compared with the ADF (offset (track * 11 + sector) * 512).
--out FILE: decoded sectors written: one track (5632 bytes) when all belong to one track, else an ADF
of 901120 bytes; sectors not decoded are zeros.
Exit status: 0 for a completed scan, 1 when the --out file is not written, 2 for an unreadable input file.
"""
import argparse
import struct
import sys

MAGIC = b'SWCP'
HDR_SIZE = 64
M = 0x55555555
SYNC = 0x4489              # $A1 with the clock bit between data bits 4 and 5 missing
SYNC_C2 = 0x5224           # $C2 with a missing clock bit (IBM index mark)
A1_DATA = 0x44A9           # $A1 as a data byte (all clock bits)
SECS = 11
SEC_LONGS = 270            # MFM longs after the sync: info 2, label 8, checksums 4, data 256
TRACKS = 160
VIA_HZ = 783360
KINDS = {1: 'ISM', 2: 'IWM'}
PTABS = {0: 'parameters at entry', 1: 'DD parameters, FCLK/2', 2: 'DD parameters, FCLK',
         3: 'HD parameters, FCLK/2', 255: 'none'}


class Unreadable(Exception):
    pass


def bits_of(data):
    return ''.join(format(b, '08b') for b in data)


def mfm_word(byte, prev_bit, mark=False):
    """MFM word of a data byte: a clock bit is 1 when the data bits on both sides of it are 0."""
    w = 0
    p = prev_bit
    for i in range(7, -1, -1):
        d = (byte >> i) & 1
        c = 1 if (p == 0 and d == 0) else 0
        w = (w << 2) | (c << 1) | d
        p = d
    if mark and byte == 0xA1 and w == A1_DATA:
        w = SYNC
    elif mark and byte == 0xC2 and w == 0x52A4:
        w = SYNC_C2
    return w


def ism_to_bits(data, aux):
    out = []
    prev = 0
    for b, h in zip(data, aux):
        w = mfm_word(b, prev, bool(h & 1))
        out.append(format(w, '016b'))
        prev = b & 1
    return ''.join(out)


def iwm_to_bits(data, stamps):
    """IWM bytes back to a cell stream. The zero cells before each byte are chosen inside the MFM
    limits (1 to 3 zero cells between 1 cells) from the trailing zeros of the byte before. With T2
    stamps the choice follows the time of the byte: cell time first from the bytes of 8 cells (the
    shortest stamp intervals), then a straight-line fit of time against cell position over the last
    128 bytes predicts the position of the next byte. A stamp is the counter value read after the byte,
    so it is exact to one VIA clock (0.64 cell at 2 us) plus the read latency; the position is right
    while the error stays under half a cell. Without stamps the fewest zeros are taken."""
    n = len(data)
    if n == 0:
        return '', 0.0
    trail = []
    for b in data:
        t = 0
        while t < 8 and not (b >> t) & 1:
            t += 1
        trail.append(t)
    ct = 0.0
    if stamps is not None and n > 32:
        ticks = [0.5]                          # centre of the clock interval of the first stamp
        for k in range(1, n):
            ticks.append(ticks[-1] + ((stamps[k - 1] - stamps[k]) & 0xFF))
        deltas = sorted(ticks[k] - ticks[k - 1] for k in range(1, n))
        lo = deltas[len(deltas) // 20]
        eight = [d for d in deltas if d <= (lo + 0.5) * 8.5 / 8]
        ct = sum(eight) / len(eight) / 8 if eight else 0.0
    pos = [0]
    if ct:
        a = ticks[0]
        win = []
        for k in range(1, n):
            zmin = max(0, 1 - trail[k - 1])
            zmax = max(zmin, 3 - trail[k - 1])
            z = min(max(round((ticks[k] - a) / ct - pos[-1] - 8), zmin), zmax)
            pos.append(pos[-1] + 8 + z)
            win.append((ticks[k], pos[-1]))
            if len(win) > 128:
                del win[0]
            if len(win) >= 16:
                m = len(win)
                mt = sum(x for x, _ in win) / m
                mp = sum(y for _, y in win) / m
                spp = sum((y - mp) ** 2 for _, y in win)
                if spp > 0:
                    ct = sum((x - mt) * (y - mp) for x, y in win) / spp
                    a = mt - ct * mp
    else:
        for k in range(1, n):
            pos.append(pos[-1] + 8 + max(0, 1 - trail[k - 1]))
    out = []
    last = -8
    for k in range(n):
        out.append('0' * (pos[k] - last - 8))
        out.append(format(data[k], '08b'))
        last = pos[k]
    return ''.join(out), ct


def crc16(data, crc=0xFFFF):
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) if crc & 0x8000 else (crc << 1)
            crc &= 0xFFFF
    return crc


class Stream:
    def __init__(self, bits):
        self.bits = bits
        self.n = len(bits)

    def word(self, p):
        if p + 16 > self.n:
            return None
        return int(self.bits[p:p + 16], 2)

    def long(self, p):
        if p + 32 > self.n:
            return None
        return int(self.bits[p:p + 32], 2)

    def byte(self, p):
        w = self.word(p)
        return None if w is None else int(''.join(format(w, '016b')[1::2]), 2)


def find_all(bits, pat):
    out = []
    i = bits.find(pat)
    while i >= 0:
        out.append(i)
        i = bits.find(pat, i + 1)
    return out


def scan_bits(bits, relaxed):
    """Sync runs, Amiga sectors and IBM fields in a cell stream."""
    s = Stream(bits)
    pats = {SYNC: find_all(bits, format(SYNC, '016b'))}
    if relaxed:
        pats[A1_DATA] = find_all(bits, format(A1_DATA, '016b'))
    sync_at = {}
    for w, ps in pats.items():
        for p in ps:
            sync_at[p] = w
    runs = []
    for p in sorted(sync_at):
        if p - 16 in sync_at:
            continue
        q = p
        while q in sync_at:
            q += 16
        words = [sync_at[x] for x in range(p, q, 16)]
        if all(w == A1_DATA for w in words) and len(words) < 2:
            continue                       # a lone $A1 data byte: no sync
        runs.append((p, q, words))
    res = {'sync': len(pats[SYNC]), 'a1data': 0, 'amiga': [], 'ibm_id': [], 'ibm_data': []}
    for p, q, words in runs:
        res['a1data'] += sum(1 for w in words if w == A1_DATA)
        flagged = SYNC in words
        a = amiga_sector(s, q)
        if a:
            a['bit'] = p
            a['flagged'] = flagged
            res['amiga'].append(a)
            continue
        if len(words) >= 3:
            mark = s.byte(q)
            if mark == 0xFE:
                f = [s.byte(q + 16 * i) for i in range(7)]
                if None not in f:
                    res['ibm_id'].append({'bit': p, 'c': f[1], 'h': f[2], 'r': f[3], 'n': f[4],
                                          'crc': crc16([0xA1] * 3 + f) == 0})
            elif mark == 0xFB:
                res['ibm_data'].append({'bit': p, 'q': q})
    for d in res['ibm_data']:
        ids = [i for i in res['ibm_id'] if i['bit'] < d['bit'] and d['bit'] - i['bit'] < 16 * 80]
        d['ok'] = None
        if ids and ids[-1]['n'] < 8:
            size = 128 << ids[-1]['n']
            f = [s.byte(d['q'] + 16 * i) for i in range(size + 3)]
            if None not in f:
                d['ok'] = crc16([0xA1] * 3 + f) == 0
                d['id'] = ids[-1]
                d['data'] = bytes(f[1:size + 1])
    return res


def amiga_sector(s, q):
    lg = [None] * SEC_LONGS

    def L(i):
        if lg[i] is None:
            lg[i] = s.long(q + 32 * i)
        return lg[i]

    def oe(i, n):
        return ((L(i) & M) << 1) | (L(i + n) & M)

    if q + 32 * 14 > s.n:
        return None
    info = oe(0, 1)
    if info >> 24 != 0xFF:
        return None
    r = {'track': (info >> 16) & 0xFF, 'sector': (info >> 8) & 0xFF, 'togap': info & 0xFF,
         'hdr_ok': False, 'data_ok': None, 'data': None}
    hs = 0
    for i in range(10):
        hs ^= L(i)
    r['hdr_ok'] = (hs & M) == oe(10, 1)
    if not r['hdr_ok'] or q + 32 * SEC_LONGS > s.n:
        return r
    ds = 0
    for i in range(14, SEC_LONGS):
        ds ^= L(i)
    r['data_ok'] = (ds & M) == oe(12, 1)
    r['data'] = b''.join(struct.pack('>I', oe(14 + i, 128)) for i in range(128))
    return r


def read_capture(path, raw):
    if len(raw) < HDR_SIZE:
        raise Unreadable('capture header shorter than 64 bytes')
    (ver, hsz, cyl, head, cap, kind, setup, mode, ptab, axk, n, doff, aoff, ticks) = struct.unpack(
        '>HHBBBBBBBBIIII', raw[4:32])
    if ver != 1 or hsz != HDR_SIZE or doff + n > len(raw) or aoff + n > len(raw) or kind not in KINDS:
        raise Unreadable('capture header damaged')
    return {'cyl': cyl, 'head': head, 'cap': cap, 'kind': kind, 'setup': setup, 'mode': mode, 'ptab': ptab,
            'axk': axk, 'n': n, 'ticks': ticks, 'params': raw[32:48], 'err': raw[48], 'hand': raw[49],
            'chip': raw[50], 'restarts': raw[51], 'data': raw[doff:doff + n], 'aux': raw[aoff:aoff + n]}


def plural(n, one, many):
    return '%d %s' % (n, one if n == 1 else many)


def ms(ticks):
    return ticks * 1000 // VIA_HZ


def scan_file(path, out, decoded):
    """Scans one file: report lines into out, good sectors into decoded[(track, sector)]."""
    try:
        with open(path, 'rb') as f:
            raw = f.read()
    except OSError as e:
        raise Unreadable(e.strerror or str(e))
    out.append(path)
    if raw[:4] == MAGIC:
        c = read_capture(path, raw)
        kind = KINDS[c['kind']]
        if c['kind'] == 1:
            marks = sum(1 for h in c['aux'] if h & 1)
            a1 = sum(1 for b, h in zip(c['data'], c['aux']) if h & 1 and b == 0xA1)
            out.append('  Capture: ISM, cylinder %d, head %d, capture %d, setup $%02X, %s, %d bytes in %d ms, '
                       'mark bytes %d, $A1 mark bytes %d, error register $%02X' % (
                           c['cyl'], c['head'], c['cap'], c['setup'], PTABS.get(c['ptab'], 'table %d' % c['ptab']),
                           c['n'], ms(c['ticks']), marks, a1, c['err']))
            runs = [i for i in range(c['n']) if c['aux'][i] & 1 and (i == 0 or not c['aux'][i - 1] & 1)]
            if runs:
                gaps = [runs[i] - runs[i - 1] for i in range(1, len(runs))]
                out.append('  Mark sequences at bytes: %s%s' % (
                    ' '.join(str(x) for x in runs[:24]), ' ...' if len(runs) > 24 else ''))
                if gaps:
                    common = max(set(gaps), key=gaps.count)
                    out.append('  Spacing of mark sequences: %d bytes in %d of %d' % (common, gaps.count(common), len(gaps)))
            bits = ism_to_bits(c['data'], c['aux'])
            relaxed = True
        else:
            bits, ct = iwm_to_bits(c['data'], c['aux'] if c['axk'] == 2 else None)
            rate = c['n'] * VIA_HZ // c['ticks'] if c['ticks'] else 0
            out.append('  Capture: IWM, cylinder %d, head %d, capture %d, mode $%02X, %d bytes in %d ms '
                       '(%d per second), cell time from the stamps %s' % (
                           c['cyl'], c['head'], c['cap'], c['setup'], c['n'], ms(c['ticks']), rate,
                           '%.2f us' % (ct * 1e6 / VIA_HZ) if ct else 'not measured'))
            relaxed = False
    else:
        bits = bits_of(raw)
        out.append('  Raw MFM bit stream: %d bits' % len(bits))
        relaxed = False
    r = scan_bits(bits, relaxed)
    if relaxed:
        out.append('  Sync words: %d $4489 (mark flag), %d $A1 data bytes in sync runs' % (r['sync'], r['a1data']))
    else:
        out.append('  Sync words: %d $4489' % r['sync'])
    am = r['amiga']
    hdr_ok = [a for a in am if a['hdr_ok']]
    data_ok = [a for a in am if a['data_ok']]
    seen = {}
    for a in data_ok:
        seen.setdefault((a['track'], a['sector']), []).append(a)
    dup = sum(len(v) - 1 for v in seen.values())
    if am:
        out.append('  Amiga sectors: headers %d, header checksum correct %d, data checksum correct %d, '
                   'decoded %d, duplicates %d' % (len(am), len(hdr_ok), len(data_ok), len(seen), dup))
        tracks = sorted({a['track'] for a in hdr_ok})
        for t in tracks:
            secs = sorted(s for (tt, s) in seen if tt == t)
            out.append('  Track %d: %s of %d decoded (%s)' % (
                t, plural(len(secs), 'sector', 'sectors'), SECS, ' '.join(str(x) for x in secs) or 'none'))
        for a in am:
            if not a['hdr_ok']:
                out.append('  Header checksum incorrect: track %d sector %d at bit %d' % (a['track'], a['sector'], a['bit']))
            elif a['data_ok'] is False:
                out.append('  Data checksum incorrect: track %d sector %d at bit %d' % (a['track'], a['sector'], a['bit']))
            elif a['data_ok'] is None:
                out.append('  Data not read: track %d sector %d at bit %d (end of capture)' % (a['track'], a['sector'], a['bit']))
        for (t, s), v in seen.items():
            if any(x['data'] != v[0]['data'] for x in v[1:]):
                out.append('  Duplicates with different data: track %d sector %d' % (t, s))
            decoded.setdefault((t, s), v[0]['data'])
    else:
        out.append('  Amiga sectors: none')
    if r['ibm_id']:
        ok = sum(1 for i in r['ibm_id'] if i['crc'])
        dok = sum(1 for d in r['ibm_data'] if d['ok'])
        out.append('  IBM sectors: IDs %d, ID CRC correct %d, data fields %d, data CRC correct %d' % (
            len(r['ibm_id']), ok, len(r['ibm_data']), dok))
        ids = sorted({(i['c'], i['h'], i['r']) for i in r['ibm_id'] if i['crc']})
        if ids:
            out.append('  IBM IDs (cylinder, head, sector): %s' % ' '.join('%d/%d/%d' % x for x in ids))
    else:
        out.append('  IBM sectors: none')
    return len(seen)


def main(argv):
    ap = argparse.ArgumentParser(prog='mfmscan.py', description='Scans floppy track captures for Amiga and IBM MFM sectors.')
    ap.add_argument('files', nargs='+', metavar='FILE', help='capture file or raw MFM bit stream')
    ap.add_argument('--adf', metavar='FILE', help='compares decoded sectors with this ADF')
    ap.add_argument('--out', metavar='FILE', help='writes the decoded sectors (one track, or an ADF)')
    a = ap.parse_args(argv)
    status = 0
    adf = None
    if a.adf:
        try:
            with open(a.adf, 'rb') as f:
                adf = f.read()
        except OSError as e:
            print('Not read: %s (%s)' % (a.adf, e.strerror or e))
            return 2
    decoded = {}
    out = []
    for p in a.files:
        try:
            scan_file(p, out, decoded)
        except Unreadable as e:
            out.append('Not read: %s (%s)' % (p, e))
            status = 2
    for line in out:
        print(line)
    tracks = sorted({t for t, _ in decoded})
    if len(a.files) > 1:
        print('Total: %s, Amiga sectors decoded %d, %s' % (plural(len(a.files), 'file', 'files'), len(decoded),
                                                          plural(len(tracks), 'track', 'tracks')))
    if adf is not None:
        same = diff = outside = 0
        for (t, s), d in sorted(decoded.items()):
            off = (t * SECS + s) * 512
            if t >= TRACKS or s >= SECS or off + 512 > len(adf):
                outside += 1
            elif adf[off:off + 512] == d:
                same += 1
            else:
                diff += 1
                print('ADF differs: track %d sector %d' % (t, s))
        print('ADF comparison: %d identical, %d different, %d outside the ADF' % (same, diff, outside))
    if a.out:
        one = len(tracks) == 1
        img = bytearray(SECS * 512 if one else TRACKS * SECS * 512)
        for (t, s), d in decoded.items():
            off = (s if one else t * SECS + s) * 512
            if s < SECS and off + 512 <= len(img):
                img[off:off + 512] = d
        try:
            with open(a.out, 'wb') as f:
                f.write(img)
            print('Written: %s (%d bytes, %s)' % (a.out, len(img), 'track %d' % tracks[0] if one else 'ADF'))
        except OSError as e:
            print('Not written: %s (%s)' % (a.out, e.strerror or e))
            status = max(status, 1)
    return status


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
