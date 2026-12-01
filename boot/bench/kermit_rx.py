#!/usr/bin/env python3
"""kermit_rx.py tcp:HOST:PORT OUT [--wait S]: receives one file with the Kermit protocol (Frank da Cruz,
"Kermit Protocol Manual", 6th edition: packet layout, Send-Init parameters, block check type 1,
control prefixing) on a TCP connection, e.g. qemu's modem port, and writes it to OUT. Used by the test
xfer (tests/run.py) for the Amiga-to-host direction. Accepts S, F, A, D, Z, B packets; answers the
Send-Init with: packet length 94, timeout 10 s, no padding, CR, control prefix '#', no 8th-bit
prefixing (the line is 8 bits wide), block check type 1, no repeat counts."""
import argparse, select, socket, sys, time

def tochar(x): return chr(x + 32)
def unchar(c): return ord(c) - 32
def check1(s):
    t = sum(ord(c) for c in s)
    return tochar((t + ((t & 192) >> 6)) & 63)

def packet(seq, typ, data=''):
    body = tochar(len(data) + 3) + tochar(seq) + typ + data
    return ('\x01' + body + check1(body) + '\r').encode('latin-1')

def decode(d, qctl='#'):
    out, i = bytearray(), 0
    while i < len(d):
        c = ord(d[i])
        if d[i] == qctl and i + 1 < len(d):
            i += 1
            c = ord(d[i])
            a7 = c & 0x7F
            if 0o77 < a7 < 0o140 or a7 == 0o77: c ^= 64
        out.append(c)
        i += 1
    return bytes(out)

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('port'); ap.add_argument('out'); ap.add_argument('--wait', type=float, default=120)
    a = ap.parse_args()
    _, h, p = a.port.split(':')
    s = socket.create_connection((h, int(p)), timeout=5)
    s.setblocking(False)
    buf, data, name, end = bytearray(), bytearray(), None, time.time() + a.wait
    while time.time() < end:
        r, _, _ = select.select([s], [], [], 0.5)
        if r:
            d = s.recv(65536)
            if not d: break
            buf += d
        while b'\x01' in buf:
            i = buf.index(b'\x01')
            if len(buf) < i + 2: break
            n = buf[i + 1] - 32
            if len(buf) < i + 2 + n: break
            pk = buf[i + 1:i + 2 + n].decode('latin-1'); del buf[:i + 2 + n]
            seq, typ, body, chk = unchar(pk[1]), pk[2], pk[3:-1], pk[-1]
            if check1(pk[:-1]) != chk:
                s.sendall(packet(seq, 'N')); continue
            if typ == 'S':
                s.sendall(packet(seq, 'Y', tochar(94) + tochar(10) + tochar(0) + '@' + tochar(13) + '#' + 'N' + '1' + ' '))
            elif typ == 'F':
                name = decode(body).decode('latin-1'); s.sendall(packet(seq, 'Y'))
            elif typ == 'D':
                data += decode(body); s.sendall(packet(seq, 'Y'))
            elif typ == 'B':
                s.sendall(packet(seq, 'Y'))
                open(a.out, 'wb').write(bytes(data))
                print('received %s, %d bytes' % (name, len(data)))
                time.sleep(0.5)
                return 0
            else:                                   # A attributes, Z end of file
                s.sendall(packet(seq, 'Y'))
    print('Not received: no complete transfer')
    return 1

sys.exit(main())
