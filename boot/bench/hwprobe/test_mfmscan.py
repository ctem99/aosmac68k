#!/usr/bin/env python3
"""Self test of mfmscan.py on synthetic Amiga tracks (docs/diagnostics.md "Hardware probe").

Usage: python3 -I test_mfmscan.py
An invented ADF (boot block "DOS" type 0, every other sector a pseudo-random pattern) is encoded track
by track as AmigaDOS writes it; the encoder is the algorithm of mfm_encode_track in
boot/cart/floppy/mfm.c on branch worktree-agent-a0df93d06cc493408 (gap of 266 words of encoded zeros at
the index, then 11 sectors of 544 words). From these tracks, in a temporary directory:
  - raw MFM bit streams of two revolutions and 600 words, starting at an arbitrary word and bit;
  - simulated ISM captures: the ISM starts after 64 minimum cells (32 pairs) followed by a mark
    (SWIM Chip User's Reference p. 19, MAME swim1.cpp CSM_COUNT_MIN), so only the track gap
    synchronises it; from that mark on it keeps the byte frame, returns one data byte per MFM word
    and flags every $4489 in that frame as a mark byte (handshake bit 0, User's Reference p. 25;
    MAME swim1.cpp); 450 ms of reading, as HWProbe captures;
  - simulated IWM captures: 2 us windows, a byte after 8 cells that start at a 1 cell, zero cells
    between bytes dropped (User's Reference p. 5), each byte stamped with VIA1 T2 (783360 Hz,
    counting down, low byte) at the completion of the byte, without read latency;
  - the same ISM capture with every mark flag cleared (syncs read as $A1 data bytes);
  - a damaged track: one data bit flipped in sector 3 and one label bit in sector 7.
Checks: all 11 sectors decoded with correct checksums and data identical to the ADF; the damaged track
reports the two checksum failures; --out writes the track; unreadable input gives exit status 2.
Exit status 0 when every check passes, 1 otherwise.
"""
import os
import random
import re
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SCAN = os.path.join(HERE, 'mfmscan.py')
M = 0x55555555
SECS = 11
TRACK_WORDS = 6250
SEC_WORDS = 544
GAP_WORDS = TRACK_WORDS - SECS * SEC_WORDS
ADF_SIZE = 160 * SECS * 512
VIA_HZ = 783360
CAP_WORDS = TRACK_WORDS * 450 // 200          # 450 ms of reading at 300 rpm


def make_adf():
    rng = random.Random(1987)
    adf = bytearray(ADF_SIZE)
    adf[0:4] = b'DOS\x00'
    for sec in range(2, 160 * SECS, 2):
        adf[sec * 512:(sec + 1) * 512] = bytes(rng.randrange(256) for _ in range(512))
    return bytes(adf)


def encode_track(data, track):
    """mfm_encode_track (mfm.c): odd/even longs with MFM clock bits, words of 16 cells."""
    out = []
    prev = [0]

    def raw(w):
        out.append(w)
        prev[0] = w & 1

    def dlong(x):
        x &= M
        v = (x | (~((x << 1) | (x >> 1) | (prev[0] << 31)) & 0xAAAAAAAA)) & 0xFFFFFFFF
        out.extend((v >> 16, v & 0xFFFF))
        prev[0] = v & 1

    for _ in range(GAP_WORDS // 2):
        dlong(0)
    for s in range(SECS):
        longs = struct.unpack('>128I', data[s * 512:(s + 1) * 512])
        info = 0xFF000000 | (track << 16) | (s << 8) | (SECS - s)
        dlong(0)
        raw(0x4489)
        raw(0x4489)
        dlong(info >> 1)
        dlong(info)
        hs = ((info >> 1) ^ info) & M
        for _ in range(8):
            dlong(0)
        dlong(hs >> 1)
        dlong(hs)
        ds = 0
        for v in longs:
            ds ^= (v >> 1) ^ v
        ds &= M
        dlong(ds >> 1)
        dlong(ds)
        for v in longs:
            dlong(v >> 1)
        for v in longs:
            dlong(v)
    assert len(out) == TRACK_WORDS
    return out


def words_from(trk, w0, n):
    return [trk[(w0 + i) % TRACK_WORDS] for i in range(n)]


def bits_to_bytes(bits):
    bits += '0' * (-len(bits) % 8)
    return bytes(int(bits[i:i + 8], 2) for i in range(0, len(bits), 8))


def data_byte(w):
    return int(format(w, '016b')[1::2], 2)


def capture_file(cyl, head, cap, kind, setup, data, aux, ticks):
    n = len(data)
    h = bytearray(64)
    h[0:4] = b'SWCP'
    struct.pack_into('>HHBBBBBBBBIIII', h, 4, 1, 64, cyl, head, cap, kind, setup, 0x8E if kind == 1 else 0,
                     1 if kind == 1 else 255, kind, n, 64, 64 + n, ticks)
    h[50] = 1
    return bytes(h) + bytes(data) + bytes(aux)


def ism_capture(trk, w0):
    data, aux = [], []
    run, synced = 0, False
    for w in words_from(trk, w0, CAP_WORDS):
        if not synced:
            if w == 0xAAAA:
                run += 8
                continue
            if w == 0x2AAA:
                run = 7
                continue
            if w == 0x4489 and run >= 64:
                synced = True
            else:
                run = 0
                continue
        data.append(data_byte(w))
        aux.append(0x80 | (1 if w == 0x4489 else 0))
    return data, aux


def iwm_capture(trk, w0, rng):
    cells = ''.join(format(w, '016b') for w in words_from(trk, w0, CAP_WORDS))
    phase = rng.random()
    data, stamps = [], []
    i = 0
    while True:
        while i < len(cells) and cells[i] == '0':
            i += 1
        if i + 8 > len(cells):
            break
        data.append(int(cells[i:i + 8], 2))
        i += 8
        tick = i * 2e-6 * VIA_HZ + phase
        stamps.append((0xFFFF - int(tick)) & 0xFF)
    return data, stamps


def run(args):
    r = subprocess.run([sys.executable, '-I', SCAN] + args, capture_output=True, text=True)
    return r.returncode, r.stdout + r.stderr


def counts(out):
    m = re.search(r'Amiga sectors: headers (\d+), header checksum correct (\d+), data checksum correct (\d+), '
                  r'decoded (\d+), duplicates (\d+)', out)
    return tuple(int(x) for x in m.groups()) if m else None


fails = []
results = []


def check(name, cond, out=''):
    print('%s: %s' % (name, 'passed' if cond else 'failed'))
    results.append(name)
    if not cond:
        fails.append(name)
        if out:
            print(out)


def good_track(name, path, adf_path, track):
    rc, out = run([path, '--adf', adf_path])
    c = counts(out)
    # the last sector of a capture can end before its data block: header counted, data not read
    ok = (rc == 0 and c is not None and c[3] == SECS and c[1] == c[0] and c[0] - 1 <= c[2] <= c[0]
          and c[4] == c[2] - SECS and 'incorrect' not in out and 'ADF comparison: 11 identical, 0 different' in out
          and ('Track %d: 11 sectors of 11 decoded' % track) in out)
    check(name, ok, out)
    return out


def main():
    rng = random.Random(42)
    adf = make_adf()
    with tempfile.TemporaryDirectory() as d:
        adf_path = os.path.join(d, 'test.adf')
        with open(adf_path, 'wb') as f:
            f.write(adf)
        cases = [(0, 0, 4100), (18, 1, 37), (79, 1, 6249)]       # cylinder, head, first word of the capture
        for cyl, head, w0 in cases:
            track = cyl * 2 + head
            trk = encode_track(adf[track * SECS * 512:(track + 1) * SECS * 512], track)
            bits = '101'[:rng.randrange(4)] + ''.join(format(w, '016b') for w in words_from(trk, w0, 2 * TRACK_WORDS + 600))
            p = os.path.join(d, 'raw_%d.mfm' % track)
            with open(p, 'wb') as f:
                f.write(bits_to_bytes(bits))
            good_track('Raw bit stream, track %d' % track, p, adf_path, track)

            data, aux = ism_capture(trk, w0)
            p = os.path.join(d, 'Track_%d_%d_1.bin' % (cyl, head))
            with open(p, 'wb') as f:
                f.write(capture_file(cyl, head, 1, 1, 0x28, data, aux, VIA_HZ * 450 // 1000))
            out = good_track('ISM capture, track %d' % track, p, adf_path, track)
            check('ISM capture, track %d: mark spacing 544 bytes' % track, 'Spacing of mark sequences: 544 bytes' in out, out)
            if track == 37:                    # syncs read as data bytes (no mark flag): found as $A1 $A1
                p = os.path.join(d, 'noflags.bin')
                with open(p, 'wb') as f:
                    f.write(capture_file(cyl, head, 1, 1, 0x28, data, [h & 0xFE for h in aux], VIA_HZ * 450 // 1000))
                out = good_track('ISM capture without mark flags, track %d' % track, p, adf_path, track)
                check('ISM capture without mark flags: syncs as data bytes', re.search(r'Sync words: 0 \$4489 \(mark flag\), [1-9]', out) is not None, out)

            data, stamps = iwm_capture(trk, w0, rng)
            p = os.path.join(d, 'Track_%d_%d_7.bin' % (cyl, head))
            with open(p, 'wb') as f:
                f.write(capture_file(cyl, head, 7, 2, 0x1F, data, stamps, VIA_HZ * 450 // 1000))
            good_track('IWM capture, track %d' % track, p, adf_path, track)

        track = 37
        trk = encode_track(adf[track * SECS * 512:(track + 1) * SECS * 512], track)
        bad = list(trk)
        bad[GAP_WORDS + 3 * SEC_WORDS + 100] ^= 0x0001          # data bit in the data block of sector 3
        bad[GAP_WORDS + 7 * SEC_WORDS + 10] ^= 0x0004           # data bit in the label of sector 7
        p = os.path.join(d, 'damaged.mfm')
        with open(p, 'wb') as f:
            f.write(bits_to_bytes(''.join(format(w, '016b') for w in words_from(bad, 0, 2 * TRACK_WORDS))))
        rc, out = run([p, '--adf', adf_path])
        c = counts(out)
        check('Damaged track, raw bit stream', rc == 0 and c == (22, 20, 18, 9, 9)
              and 'Header checksum incorrect: track 37 sector 7' in out
              and 'Data checksum incorrect: track 37 sector 3' in out
              and 'ADF comparison: 9 identical, 0 different' in out, out)
        data, aux = ism_capture(bad, 0)
        p = os.path.join(d, 'damaged.bin')
        with open(p, 'wb') as f:
            f.write(capture_file(18, 1, 1, 1, 0x28, data, aux, VIA_HZ * 450 // 1000))
        rc, out = run([p])
        c = counts(out)
        check('Damaged track, ISM capture', rc == 0 and c is not None and c[3] == 9
              and 'Header checksum incorrect: track 37 sector 7' in out
              and 'Data checksum incorrect: track 37 sector 3' in out, out)

        ism = os.path.join(d, 'Track_18_1_1.bin')
        o1 = os.path.join(d, 'track.bin')
        rc, out = run([ism, '--out', o1])
        with open(o1, 'rb') as f:
            got = f.read()
        check('Decoded track written (--out)', rc == 0 and got == adf[37 * SECS * 512:38 * SECS * 512], out)
        o2 = os.path.join(d, 'image.adf')
        rc, out = run([os.path.join(d, 'Track_0_0_1.bin'), ism, '--out', o2])
        with open(o2, 'rb') as f:
            got = f.read()
        check('Decoded tracks written as ADF (--out)', rc == 0 and len(got) == ADF_SIZE
              and got[:SECS * 512] == adf[:SECS * 512]
              and got[37 * SECS * 512:38 * SECS * 512] == adf[37 * SECS * 512:38 * SECS * 512]
              and got[SECS * 512:37 * SECS * 512] == bytes(36 * SECS * 512), out)

        rc, out = run([os.path.join(d, 'absent.bin')])
        check('Absent file: exit status 2', rc == 2 and out.startswith('Not read: '), out)
        p = os.path.join(d, 'short.bin')
        with open(p, 'wb') as f:
            f.write(b'SWCP' + bytes(20))
        rc, out = run([p])
        check('Damaged capture header: exit status 2', rc == 2 and 'Not read: ' in out, out)
        p = os.path.join(d, 'blank.mfm')
        with open(p, 'wb') as f:
            f.write(bytes([0xAA]) * 25000)
        rc, out = run([p])
        check('Unformatted track: no sectors, exit status 0', rc == 0 and 'Amiga sectors: none' in out, out)
    print('Checks: %d, failed %d' % (len(results), len(fails)))
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main())
