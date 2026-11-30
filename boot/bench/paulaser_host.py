#!/usr/bin/env python3
"""paulaser_host.py: host side of bench/paulaser, the test of Paula's serial port on the SCC
(cart/devices/serial.c). usage: paulaser_host.py tcp:HOST:PORT [--wait S] [--log FILE]
Connects to the modem port (qemu: -chardev socket,...,server=on,wait=off -serial chardev:ID), waits up
to --wait seconds for "P1" and answers each step of the program (see bench/paulaser.c): 16 bytes,
1024 bytes with their CRC-32 and the echo, a MIDI stream of 300 bytes and its echo, 100 bytes for the
overrun step. Bytes are paced at the program's bit rate (10 bits a byte): qemu's ESCC takes a byte as
soon as the guest has read the one before, whatever the rate. One PASS/FAIL line per check; exit
status 1 if any failed."""
import argparse, select, socket, sys, time, zlib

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

def line(timeout):
    end = time.time() + timeout
    while b'\n' not in buf and time.time() < end: fill(min(0.2, max(0, end - time.time())))
    if b'\n' not in buf: return None
    i = buf.index(b'\n'); l = bytes(buf[:i]); del buf[:i + 1]
    return l.replace(b'\r', b'').decode('latin-1')

def send(b, baud):
    note('>', b)
    step = max(1, baud // 200)
    free = time.time()
    for i in range(0, len(b), step):
        time.sleep(max(0.0, free - time.time()))
        free = max(free, time.time()) + len(b[i:i + step]) * 10.0 / baud
        sock.sendall(b[i:i + step])

def check(name, ok, detail=''):
    print(('PASS ' if ok else 'FAIL ') + name + (': ' + detail if detail else ''), flush=True)
    if not ok: fails.append(name)

def expect(tag, timeout=60):
    """the next line that starts with tag (bytes before it, such as stage 2 text, are skipped)"""
    end = time.time() + timeout
    while time.time() < end:
        l = line(max(0.1, end - time.time()))
        if l is None: break
        if tag in l: return l[l.index(tag):]
    return None

def lcg(n, s):
    out = bytearray()
    for _ in range(n):
        s = (s * 1103515245 + 12345) & 0xFFFFFFFF; out.append((s >> 16) & 0xFF)
    return bytes(out)

l = expect('P1', A.wait)
check('P1 (SERDAT with SERDATR TBE polled)', l == 'P1', repr(l))
time.sleep(0.2)
send(b'0123456789ABCDEF', 9600)
l = expect('P2', 60)
check('P2 (TBE interrupt)', l == 'P2', repr(l))
data = lcg(1024, 11)
send(data, 9600)
l = expect('P3', 60)
check('P3: CRC-32 of 1024 bytes received through the RBF interrupt', l == 'P3 %08x' % zlib.crc32(data), '%r, want %08x' % (l, zlib.crc32(data)))
got = read(1024, 60)
check('1024 bytes echoed through the TBE interrupt', got == data, '%d bytes' % len(got))
l = expect('P4', 60)
check('P4 at SERPER 112', l == 'P4', repr(l))
notes = bytearray()
while len(notes) < 300:
    notes += bytes([0x90, 0x3C, 0x64, 0x40, 0x50, 0xF8, 0x43, 0x30, 0x80, 0x3C, 0x00, 0xFE, 0xF0, 0x7E, 0x7F, 0x06, 0x01, 0xF7])
notes = bytes(notes[:300])
time.sleep(0.2)
send(notes, 31250)
got = read(300, 60)
check('MIDI stream of 300 bytes echoed at SERPER 112', got == notes, '%d bytes' % len(got))
l = expect('P5', 60)
check('P5', l == 'P5', repr(l))
send(bytes(range(100)), 9600)
l = expect('P6', 60)
f = l.split() if l else []
check('P6: 64-character queue, the rest lost with OVRUN', len(f) == 3 and 60 <= int(f[1]) < 100 and f[2] == '1', repr(l))
l = expect('PDONE', 60)
check('PDONE', l == 'PDONE', repr(l))
print('%d failed: %s' % (len(fails), ', '.join(fails)) if fails else 'all passed', flush=True)
sys.exit(1 if fails else 0)
