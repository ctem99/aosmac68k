#!/usr/bin/env python3
"""sertest_host.py: host side of bench/sertest, the serial.device test program (cart/devices/serial.c).
usage: sertest_host.py PORT [--baud N] [--telnet] [--scenario main|midi|consoleoff] [--log FILE] [--wait S]
PORT is tcp:HOST:PORT (qemu: -chardev socket,...,server=on,wait=off -serial chardev:ID; add --telnet
for a telnet=on chardev) or a serial device such as /dev/cu.usbserial-X (raw 8N1 at --baud, default
9600; the baud changes are followed, the 7-wire part uses CRTSCTS). Waits up to --wait seconds for
READY (start sertest on the Mac meanwhile), then runs the checks of a scenario:
  main        echo, transfers with CRC-32 both ways, baud changes, xON/xOFF and 7-wire input flow
              control, xOFF from the host, CMD_STOP/START, AbortIO, CMD_FLUSH, exclusive and shared
              opens, CMD_CLEAR, SDCMD_QUERY, breaks sent, receive buffer overflow, unit 1 (expected
              to be in use by the debug console), CMD_RESET
  midi        with a MIDI Clock for the modem port: 31250 (and 30600) accepted, 30000 refused, transfers
              both ways and MIDI messages echoed at 31250
  consoleoff  unit 1 with the debug console off (HWINFO[48] = 1), default baud from HWINFO[48]
              (--expect-baud), a received break (--telnet: qemu turns telnet IAC BREAK into a break)
One PASS/FAIL line per check; exit status 1 if any failed. Status checks ignore the CD bit ($20),
which follows the cable on real hardware."""
import argparse, os, random, select, socket, sys, termios, time, zlib

ap = argparse.ArgumentParser()
ap.add_argument('port'); ap.add_argument('--baud', type=int, default=9600); ap.add_argument('--telnet', action='store_true')
ap.add_argument('--scenario', default='main'); ap.add_argument('--log'); ap.add_argument('--wait', type=float, default=300)
ap.add_argument('--expect-baud', type=int, default=9600); ap.add_argument('--stop', action='store_true')
A = ap.parse_args()
LOG = open(A.log, 'wb') if A.log else None
fails = []

def note(tag, b):
    if LOG: LOG.write(b'%8.3f %s %r\n' % (time.time() - T0, tag.encode(), bytes(b))); LOG.flush()

class Port:
    def __init__(self, spec, baud, telnet):
        self.telnet, self.buf, self.flow, self.ready = telnet, bytearray(), bytearray(), False
        self.sock = self.fd = None
        self.baud, self.free = baud, 0.0
        if spec.startswith('tcp:'):
            _, h, p = spec.split(':')
            for _ in range(600):
                try:
                    self.sock = socket.create_connection((h, int(p)), timeout=2); break
                except OSError:
                    time.sleep(0.1)
            if not self.sock: sys.exit('no connection to ' + spec)
            self.sock.setblocking(False)
        else:
            self.fd = os.open(spec, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
            self.speed(baud)
    def speed(self, baud, rtscts=False):
        self.baud = baud
        if self.fd is None: return
        a = termios.tcgetattr(self.fd)
        a[0] = 0; a[1] = 0; a[3] = 0
        a[2] = termios.CS8 | termios.CREAD | termios.CLOCAL | (termios.CRTSCTS if rtscts else 0)
        a[4] = a[5] = getattr(termios, 'B%d' % baud)
        termios.tcsetattr(self.fd, termios.TCSADRAIN, a)
    def send(self, b, raw=False):
        if self.telnet and not raw: b = b.replace(b'\xff', b'\xff\xff')
        note('>', b)
        # TCP (qemu): qemu's ESCC takes a byte as soon as the guest has read the one before
        # (hw/char/escc.c escc_can_receive), whatever the baud rate. Pieces of 50 ms of line time
        # (10 bits a byte) keep the bytes at the rate of a serial line, as the UART does on a cable.
        step = max(1, self.baud // 200) if self.sock else len(b) or 1
        for i in range(0, len(b), step):
            if self.sock:
                time.sleep(max(0.0, self.free - time.time()))
                self.free = max(self.free, time.time()) + len(b[i:i + step]) * 10.0 / self.baud
            self._write(b[i:i + step])
    def _write(self, b):
        while b:
            try:
                n = self.sock.send(b) if self.sock else os.write(self.fd, b)
            except (BlockingIOError, InterruptedError):
                n = 0
            b = b[n:]
            if b: select.select([], [self.sock or self.fd], [], 0.05)
    def fill(self, t):
        r, _, _ = select.select([self.sock or self.fd], [], [], t)
        if not r: return
        d = self.sock.recv(65536) if self.sock else os.read(self.fd, 65536)
        if self.sock and not d: sys.exit('connection closed')
        note('<', d)
        if self.telnet and not self.ready:          # qemu's option negotiation at connect
            out, i = bytearray(), 0
            while i < len(d):
                if d[i] == 0xFF and i + 1 < len(d) and d[i + 1] in (0xFB, 0xFC, 0xFD, 0xFE): i += 3
                elif d[i] == 0xFF and i + 1 < len(d): i += 2
                else: out.append(d[i]); i += 1
            d = bytes(out)
        self.buf += d
    def read(self, n, timeout):
        end = time.time() + timeout
        while len(self.buf) < n and time.time() < end: self.fill(min(0.2, max(0, end - time.time())))
        d = bytes(self.buf[:n]); del self.buf[:n]
        return d
    def line(self, timeout):
        end = time.time() + timeout
        while b'\n' not in self.buf and time.time() < end: self.fill(min(0.2, max(0, end - time.time())))
        if b'\n' not in self.buf: return None
        i = self.buf.index(b'\n'); l = bytes(self.buf[:i]); del self.buf[:i + 1]
        self.flow += bytes(c for c in l if c in (0x11, 0x13))
        return bytes(c for c in l if c not in (0x11, 0x13, 0, 13)).decode('latin-1')

def check(name, ok, detail=''):
    print(('PASS ' if ok else 'FAIL ') + name + (': ' + detail if detail else ''), flush=True)
    if not ok:
        fails.append(name)
        if A.stop: sys.exit('stopped at the first failure')

def cmd(l, timeout=15, data=b''):
    P.send(l.encode() + b'\r' + data)
    r = P.line(timeout)
    return r if r is not None else '<timeout>'

def lcg(n, s):
    out = bytearray()
    for _ in range(n):
        s = (s * 1103515245 + 12345) & 0xFFFFFFFF; out.append((s >> 16) & 0xFF)
    return bytes(out)

def st(r, k=2):                                       # status word of a reply, CD bit ignored
    try: return int(r.split()[k], 16) & ~0x20
    except (IndexError, ValueError): return -1

def par(baud, xdis, wire):
    P.send(b'PAR %d %d %d\r' % (baud, xdis, wire))
    ok = P.line(15)
    if P.fd is not None: time.sleep(0.05)
    P.speed(baud, rtscts=bool(wire))
    r = P.line(15)
    check('SETPARAMS %d xdis %d 7wire %d' % (baud, xdis, wire), ok == 'OK' and r == 'PAR %d 0 %02x' % (baud, 0x20 | (0x80 if xdis else 0) | (4 if wire else 0)), '%s / %s' % (ok, r))

T0 = time.time()
P = Port(A.port, A.baud, A.telnet)
end = time.time() + A.wait
while True:
    l = P.line(max(0.1, end - time.time()))
    if l is None: sys.exit('FAIL no READY')
    if l.strip() == 'READY': break
P.ready = True
print('READY after %.1f s' % (time.time() - T0), flush=True)
check('PING', cmd('PING') == 'PONG')

if A.scenario == 'main':
    P.send(b'ECHO 5\rhello')
    check('ECHO text', P.read(5, 10) == b'hello')
    par(9600, 1, 0)
    rnd = random.Random(1)
    data = bytes(rnd.randrange(256) for _ in range(4096))
    r = cmd('RECV 4096', 60, data)
    check('host->Mac 4096 bytes CRC-32', r.startswith('SUM 4096 %08x ' % zlib.crc32(data)) and r.endswith(' 0'), r)
    P.send(b'SEND 4096 7\r')
    got = P.read(4096, 60); r = P.line(15); exp = lcg(4096, 7)
    check('Mac->host 4096 bytes CRC-32', got == exp and r == 'SENT %08x 0' % zlib.crc32(exp), '%d bytes, crc %08x, %s' % (len(got), zlib.crc32(got), r))
    blk = bytes(rnd.randrange(256) for _ in range(1000))
    P.send(b'ECHO 1000\r' + blk)
    check('ECHO 1000 binary bytes (both directions at once)', P.read(1000, 30) == blk)
    for b in (110, 300, 1200, 2400, 4800, 14400, 19200, 28800, 38400, 57600):
        par(b, 1, 0)
        check('PING at %d' % b, cmd('PING') == 'PONG')
    data = bytes(rnd.randrange(256) for _ in range(2048))
    r = cmd('RECV 2048', 60, data)
    check('host->Mac 2048 bytes at 57600', r.startswith('SUM 2048 %08x' % zlib.crc32(data)) and r.endswith(' 0'), r)
    par(9600, 1, 0)
    for b in (115200, 31250, 100, 0):
        r = cmd('BAUDX %d' % b)
        check('SETPARAMS %d refused (SerErr_BaudMismatch)' % b, r == 'BAUDX 2', r)
    check('PING after refused rates', cmd('PING') == 'PONG')
    r = cmd('QUERY')
    check('QUERY: empty, CTS/DSR/RTS/DTR asserted', r.startswith('Q 0 ') and st(r) == 0, r)
    # xON/xOFF input flow control
    par(9600, 0, 0)
    P.flow.clear()
    r = cmd('HOLD 4 900', 30, b'x' * 900); f = r.split()
    check('xON/xOFF: 900 bytes held, receive xOFFed (status bit 12)', f[:2] == ['HELD', '900'] and st(r) == 0x1000, r)
    q = cmd('QUERY')
    check('xON/xOFF: read empties the buffer, xOFF state gone', len(f) == 5 and f[3] == '0' and q.startswith('Q 0 ') and st(q) == 0, '%s / %s' % (r, q))
    check('xON/xOFF: xOFF sent at 3/4 full, xON at 1/2', bytes(P.flow) == b'\x13\x11', repr(bytes(P.flow)))
    # xOFF from the host holds our output
    P.send(b'\x13')
    P.send(b'SEND 64 3\r')
    early = P.read(1, 1.5)
    P.send(b'\x11')
    got = early + P.read(64 - len(early), 15); r = P.line(15)
    check('xOFF from the host holds output, xON resumes', early == b'' and got == lcg(64, 3) and r == 'SENT %08x 0' % zlib.crc32(lcg(64, 3)), '%r %s' % (early, r))
    P.flow.clear()
    r = cmd('STOP', 15)
    pre = r
    if r == 'stopped-text': r = P.line(15)
    check('CMD_STOP holds a write, CMD_START sends it', pre == 'stopped-text' and r == 'STOP 0 0', '%s / %s' % (pre, r))
    check('CMD_STOP sends xOFF, CMD_START xON', bytes(P.flow) == b'\x13\x11', repr(bytes(P.flow)))
    # 7-wire
    par(9600, 1, 1)
    P.flow.clear()
    r = cmd('HOLD 4 900', 30, b'z' * 900); f = r.split()
    check('7-wire: 900 bytes held, HSKo (RTS/DTR) dropped', f[:2] == ['HELD', '900'] and st(r) == 0xC0, r)
    q = cmd('QUERY')
    check('7-wire: read empties the buffer, HSKo up again, no xON/xOFF sent', len(f) == 5 and f[3] == '0' and q.startswith('Q 0 ') and st(q) == 0 and not P.flow, '%s / %s' % (r, q))
    P.send(b'SEND 256 5\r'); got = P.read(256, 20); r = P.line(15)
    check('7-wire: output while HSKi (CTS) asserted', got == lcg(256, 5) and r.startswith('SENT '), r)
    par(9600, 1, 0)
    r = cmd('ABORT'); check('AbortIO of a pending read', r == 'ABORT -2 0', r)
    r = cmd('FLUSH'); check('CMD_FLUSH: queued read aborted, current read stays', r == 'FLUSH 0 1 -2 -2', r)
    r = cmd('EXCL'); check('second open: exclusive refused (DevBusy), shared granted', r == 'EXCL 1 0', r)
    r = cmd('CLEAR', 15, b'abcdef'); check('CMD_CLEAR discards 6 buffered bytes', r == 'CLEAR 6 0', r)
    check('PING after CLEAR', cmd('PING') == 'PONG')
    r = cmd('BRK', 15); check('SDCMD_BREAK, status "break sent"', r.startswith('BRK 0 ') and st(r) == 0x200, r)
    P.send(b'QBRK\r'); r1 = P.line(15); r = P.line(15)
    check('SDCMD_BREAK with SERF_QUEUEDBRK after a write', r1 == 'before-break' and r.startswith('QBRK 0 ') and st(r) == 0x200, '%s / %s' % (r1, r))
    r = cmd('QUERY'); check('QUERY cleared "break sent"', r.startswith('Q 0 ') and st(r) == 0, r)
    r = cmd('RBUF 64'); check('SETPARAMS io_RBufLen 64', r == 'RBUF 0 64', r)
    r = cmd('RBUF 32'); check('SETPARAMS io_RBufLen 32 refused (InvParam)', r == 'RBUF 5 64', r)
    r = cmd('OVF', 20, b'y' * 200); check('receive buffer overflow: read ends with SerErr_BufOverflow', r == 'OVF 12 63', r)
    check('PING after overflow', cmd('PING') == 'PONG')
    r = cmd('RBUF 1024'); check('SETPARAMS io_RBufLen 1024', r == 'RBUF 0 1024', r)
    r = cmd('UNIT1 x'); check('unit 1 refused while the debug console uses the printer port', r == 'U1 1 -9', r)
    r = cmd('RESET'); check('CMD_RESET: defaults back', r == 'RESET 0 %d 1024 20' % A.expect_baud, r)
    P.speed(A.expect_baud)
    check('PING after RESET', cmd('PING') == 'PONG')
elif A.scenario == 'midi':
    # a MIDI Clock set for the modem port (HWINFO[48] bits 16-17): 31250 baud with the clock from the
    # TRxC pin. qemu has no clock there and ignores the clock source, so this is the data path at the
    # nominal rate; the clock itself needs a MIDI interface on a real Mac
    r = cmd('BAUDX 31250'); check('SETPARAMS 31250 accepted (MIDI mode)', r == 'BAUDX 0', r)
    r = cmd('BAUDX 30600'); check('SETPARAMS 30600 accepted (31250 within 2.5 %)', r == 'BAUDX 0', r)
    r = cmd('BAUDX 30000'); check('SETPARAMS 30000 refused (SerErr_BaudMismatch)', r == 'BAUDX 2', r)
    par(31250, 1, 0)
    check('PING at 31250', cmd('PING') == 'PONG')
    rnd = random.Random(3)
    data = bytes(rnd.randrange(256) for _ in range(2048))
    r = cmd('RECV 2048', 60, data)
    check('host->Mac 2048 bytes at 31250', r.startswith('SUM 2048 %08x' % zlib.crc32(data)) and r.endswith(' 0'), r)
    P.send(b'SEND 2048 9\r')
    got = P.read(2048, 60); r = P.line(15); exp = lcg(2048, 9)
    check('Mac->host 2048 bytes at 31250', got == exp and r == 'SENT %08x 0' % zlib.crc32(exp), '%d bytes, %s' % (len(got), r))
    notes = bytes([0x90, 0x3C, 0x64, 0x3E, 0x64, 0x80, 0x3C, 0x00, 0xF8, 0xFE, 0xF0, 0x7E, 0x7F, 0x06, 0x01, 0xF7])
    P.send(b'ECHO %d\r' % len(notes) + notes)
    check('MIDI messages echoed (running status, real time, SysEx)', P.read(len(notes), 10) == notes)
    par(9600, 1, 0)
    check('PING back at 9600', cmd('PING') == 'PONG')
elif A.scenario == 'consoleoff':
    r = cmd('RESET'); check('default baud from HWINFO[48]', r == 'RESET 0 %d 1024 20' % A.expect_baud, r)
    r = cmd('UNIT1 hello-from-unit-1'); check('unit 1 (printer port) open and write with the console off', r == 'U1 0 0', r)
    if A.telnet:
        P.send(b'RBRK\r'); g = P.line(15)
        time.sleep(0.2); P.send(b'ab'); time.sleep(0.3); P.send(b'\xff\xf3', raw=True)
        r = P.line(15)
        check('received break ends the read with SerErr_DetectedBreak', g == 'GO' and r == 'RBRK 15 2', '%s / %s' % (g, r))
    check('PING', cmd('PING') == 'PONG')
r = cmd('QUIT'); check('QUIT', r == 'BYE', r)
print('%d failed: %s' % (len(fails), ', '.join(fails)) if fails else 'all passed', flush=True)
sys.exit(1 if fails else 0)
