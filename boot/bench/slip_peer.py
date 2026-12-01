#!/usr/bin/env python3
"""slip_peer.py tcp:HOST:PORT --peer IP [--count N] [--wait S]: the far end of a SLIP line (RFC 1055 framing:
END $C0, ESC $DB, ESC_END $DC, ESC_ESC $DD) on a TCP connection, e.g. qemu's modem port: answers ICMP echo
requests addressed to IP (RFC 792) and prints one line per packet; ends after N echo replies (default 3)
plus 2 s, or after --wait seconds. Bytes outside frames (the loader's console text) are dropped. Used by the
test slip (tests/run.py) with net/slip_install.py --test."""
import argparse, select, socket, struct, sys, time

def csum(b):
    if len(b) & 1: b += b'\0'
    s = sum(struct.unpack('>%dH' % (len(b) // 2), b))
    s = (s >> 16) + (s & 0xFFFF); s += s >> 16
    return ~s & 0xFFFF

def slip(b): return b'\xc0' + b.replace(b'\xdb', b'\xdb\xdd').replace(b'\xc0', b'\xdb\xdc') + b'\xc0'

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('port'); ap.add_argument('--peer', required=True)
    ap.add_argument('--count', type=int, default=3); ap.add_argument('--wait', type=float, default=240)
    a = ap.parse_args()
    me = socket.inet_aton(a.peer)
    _, h, p = a.port.split(':')
    s = socket.create_connection((h, int(p)), timeout=5); s.setblocking(False)
    buf, replies, end, done = bytearray(), 0, time.time() + a.wait, None
    while time.time() < end and (done is None or time.time() < done):
        r, _, _ = select.select([s], [], [], 0.5)
        if not r: continue
        d = s.recv(65536)
        if not d: break
        buf += d
        while b'\xc0' in buf:
            i = buf.index(b'\xc0'); frame = bytes(buf[:i]); del buf[:i + 1]
            pkt = frame.replace(b'\xdb\xdc', b'\xc0').replace(b'\xdb\xdd', b'\xdb')
            if len(pkt) < 20 or pkt[0] >> 4 != 4: continue
            ihl = (pkt[0] & 15) * 4
            if csum(pkt[:ihl]) or pkt[16:20] != me: print('dropped: %d bytes' % len(pkt)); continue
            src, proto, body = pkt[12:16], pkt[9], pkt[ihl:]
            print('packet from %s, protocol %d, %d bytes' % (socket.inet_ntoa(src), proto, len(pkt)), flush=True)
            if proto == 1 and len(body) >= 8 and body[0] == 8 and not csum(body):
                rep = b'\0\0\0\0' + body[4:]
                rep = rep[:2] + struct.pack('>H', csum(rep)) + rep[4:]
                hdr = bytearray(pkt[:ihl]); hdr[8] = 64; hdr[12:16], hdr[16:20] = me, src; hdr[10:12] = b'\0\0'
                hdr[10:12] = struct.pack('>H', csum(bytes(hdr)))
                s.sendall(slip(bytes(hdr) + rep))
                replies += 1
                print('echo reply %d to %s' % (replies, socket.inet_ntoa(src)), flush=True)
                if replies >= a.count: done = time.time() + 2
    print('echo replies %d' % replies)
    return 0 if replies >= a.count else 1

sys.exit(main())
