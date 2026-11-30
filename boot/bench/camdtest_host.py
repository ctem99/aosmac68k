#!/usr/bin/env python3
"""camdtest_host.py: host side of bench/camdtest (the CAMD driver amiga/macmidi.c). usage:
camdtest_host.py tcp:HOST:PORT [--wait S] [--log FILE]. Connects to the modem port (qemu: -chardev
socket,...,server=on,wait=off -serial chardev:ID), skips what stage 2 and the cartridge send before
the first MIDI status byte, then checks the bytes camdtest sends through the driver and answers:
  1. plain: $90 $3C $64, $80 $3C $00, $F0 $7E $7F $06 $01 $F7; answer $90 $45 $60
  2. MIDI Timepiece: $F5 p $FE for p = 0-7 (smart routing mode), then $F5 1 $90 $3C $64,
     $F5 2 $90 $3E $64, $F5 1 $90 $3C $00 (status again after the port change); answer
     $F5 1 $90 $40 $7F, $F5 3 $80 $40 $00, $F8
Bytes are paced at 31250 baud. One PASS/FAIL line per check; exit status 1 if any failed."""
import argparse, select, socket, sys, time

ap = argparse.ArgumentParser()
ap.add_argument('port'); ap.add_argument('--wait', type=float, default=300); ap.add_argument('--log')
A = ap.parse_args()
LOG = open(A.log, 'wb') if A.log else None
T0 = time.time()
fails = []
_, h, p = A.port.split(':')
sock = None
for _ in range(600):
    try:
        sock = socket.create_connection((h, int(p)), timeout=2); break
    except OSError:
        time.sleep(0.1)
if not sock: sys.exit('no connection to ' + A.port)
sock.setblocking(False)
buf = bytearray()

def note(tag, b):
    if LOG: LOG.write(b'%8.3f %s %r\n' % (time.time() - T0, tag.encode(), bytes(b))); LOG.flush()

def fill(t):
    r, _, _ = select.select([sock], [], [], t)
    if not r: return
    d = sock.recv(65536)
    if not d: sys.exit('connection closed')
    note('<', d)
    buf.extend(d)

def read(n, timeout):
    end = time.time() + timeout
    while len(buf) < n and time.time() < end: fill(min(0.2, max(0, end - time.time())))
    d = bytes(buf[:n]); del buf[:n]
    return d

def send(b):
    note('>', b)
    for i in range(len(b)):
        sock.sendall(b[i:i + 1]); time.sleep(10.0 / 31250)

def check(name, ok, detail=''):
    print(('PASS ' if ok else 'FAIL ') + name + (': ' + detail if detail else ''), flush=True)
    if not ok: fails.append(name)

def hx(b): return ' '.join('%02x' % c for c in b)

end = time.time() + A.wait                    # skip the text before the first MIDI byte ($90)
while time.time() < end:
    if 0x90 in buf: del buf[:buf.index(0x90)]; break
    fill(0.5)
want = bytes([0x90, 0x3C, 0x64, 0x80, 0x3C, 0x00, 0xF0, 0x7E, 0x7F, 0x06, 0x01, 0xF7])
got = read(len(want), 30)
check('plain: note on, note off, SysEx', got == want, hx(got))
time.sleep(0.3)
send(bytes([0x90, 0x45, 0x60]))
scan = bytes(sum(([0xF5, p, 0xFE] for p in range(8)), []))
got = read(len(scan), 60)
check('MIDI Timepiece: smart routing mode at the first open', got == scan, hx(got))
want = bytes([0xF5, 1, 0x90, 0x3C, 0x64, 0xF5, 2, 0x90, 0x3E, 0x64, 0xF5, 1, 0x90, 0x3C, 0x00])
got = read(len(want), 30)
check('MIDI Timepiece: port select, running status resent after a change', got == want, hx(got))
time.sleep(0.3)
send(bytes([0xF5, 1, 0x90, 0x40, 0x7F, 0xF5, 3, 0x80, 0x40, 0x00, 0xF8]))
time.sleep(5)
extra = read(64, 1)
check('nothing else sent', not extra, hx(extra))
print('%d failed: %s' % (len(fails), ', '.join(fails)) if fails else 'all passed', flush=True)
sys.exit(1 if fails else 0)
