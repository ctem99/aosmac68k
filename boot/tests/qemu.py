"""qemu helpers for the test suite (boot/tests/run.py): start qemu-system-m68k -M q800 with a visible
window (-display cocoa), the two SCC channels in log files, a monitor socket kept busy with 'info status'
every 0.3 s (the cocoa window only runs the guest at full speed while it gets events), screendumps
(PPM, parsed here), mouse/key input through the monitor, serial log waiting/parsing and stopping.
Stdlib only (runs under python3 -I)."""
import os, re, shutil, socket, subprocess, tempfile, threading, time

QEMU = os.environ.get('QEMU', 'qemu-system-m68k')
MAC_ROM = os.environ.get('MAC_ROM', '/Volumes/osport/resources/dumps/oldworldmac/1MB ROMs/'
                         '1993-02 - F1ACAD13 - Quadra, Centris 610,650,800.ROM')
PING = 0.3


class Monitor:
    """HMP over a unix socket; one command at a time (lock), reply = text up to the next prompt."""
    def __init__(self, path, timeout=20):
        end = time.time() + timeout
        while True:
            try:
                self.s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
                self.s.connect(path)
                break
            except OSError:
                self.s.close()
                if time.time() > end: raise
                time.sleep(0.1)
        self.s.settimeout(10)
        self.lock = threading.Lock()
        self._read()

    def _read(self):
        buf = b''
        while not buf.endswith(b'(qemu) '):
            d = self.s.recv(65536)
            if not d: raise EOFError('monitor closed')
            buf += d
        return buf[:-7].decode('latin-1')

    def cmd(self, c):
        with self.lock:
            self.s.sendall(c.encode() + b'\n')
            out = self._read()
        # the reply starts with the echoed command (with terminal escapes)
        return out.split('\n', 1)[1] if '\n' in out else ''

    def close(self):
        try: self.s.close()
        except OSError: pass


class Qemu:
    """One qemu run. args: machine-specific arguments (disks, -kernel, ...). out: directory for
    A.log, B.log, cmdline.txt, screenshots. Use as a context manager: the process is always stopped."""
    def __init__(self, name, out, args, mem=64, bios=True, extra_serial=None, audio_wav=None):
        self.name, self.out = name, out
        os.makedirs(out, exist_ok=True)
        self.alog, self.blog = os.path.join(out, 'A.log'), os.path.join(out, 'B.log')
        for f in (self.alog, self.blog):
            if os.path.exists(f): os.remove(f)
        self.sockdir = tempfile.mkdtemp(prefix='aosq', dir='/tmp' if os.path.isdir('/tmp') else None)
        sock = os.path.join(self.sockdir, 'm')
        cmd = [QEMU, '-M', 'q800', '-m', str(mem), '-display', 'cocoa', '-name', name]
        if bios: cmd += ['-bios', MAC_ROM]
        if audio_wav:
            cmd += ['-audiodev', 'wav,id=snd0,path=' + audio_wav, '-machine', 'q800,audiodev=snd0']
        cmd += (extra_serial or ['-serial', 'file:' + self.alog]) + ['-serial', 'file:' + self.blog]
        cmd += ['-monitor', 'unix:%s,server,nowait' % sock] + list(args)
        self.cmdline = cmd
        with open(os.path.join(out, 'cmdline.txt'), 'w') as f: f.write(' '.join(cmd) + '\n')
        self.stderr = open(os.path.join(out, 'qemu.txt'), 'wb')
        self.p = subprocess.Popen(cmd, stdin=subprocess.DEVNULL, stdout=self.stderr, stderr=subprocess.STDOUT)
        self.t0 = time.time()
        try:
            self.mon = Monitor(sock)
        except Exception:
            self.stop(); raise
        self._run = True
        self.pinger = threading.Thread(target=self._ping, daemon=True)
        self.pinger.start()

    def _ping(self):
        while self._run:
            try: self.mon.cmd('info status')
            except Exception: return
            time.sleep(PING)

    def __enter__(self): return self
    def __exit__(self, *a): self.stop()

    def alive(self): return self.p.poll() is None

    def stop(self):
        self._run = False
        if getattr(self, 'mon', None):
            try:
                with self.mon.lock: self.mon.s.sendall(b'quit\n')
            except Exception: pass
            self.mon.close()
        try: self.p.wait(5)
        except subprocess.TimeoutExpired:
            self.p.kill(); self.p.wait()
        self.stderr.close()
        shutil.rmtree(self.sockdir, ignore_errors=True)

    # ---- logs
    def log(self, ch='B'):
        try:
            with open(self.alog if ch == 'A' else self.blog, 'rb') as f:
                return f.read().decode('latin-1').replace('\r', '')
        except FileNotFoundError:
            return ''

    def wait_log(self, pattern, timeout, ch='B', start=0):
        """wait until regex pattern matches the log (from offset start); returns the match or None"""
        rx = re.compile(pattern)
        end = time.time() + timeout
        while True:
            m = rx.search(self.log(ch), start)
            if m or time.time() > end or not self.alive(): return m
            time.sleep(0.3)

    # ---- input
    def sendkey(self, k, hold_ms=None):
        self.mon.cmd('sendkey %s%s' % (k, '' if hold_ms is None else ' %d' % hold_ms))

    def mouse_move(self, dx, dy): self.mon.cmd('mouse_move %d %d' % (dx, dy))
    def mouse_button(self, state): self.mon.cmd('mouse_button %d' % state)

    # ---- screen
    def screendump(self, path):
        if os.path.exists(path): os.remove(path)
        self.mon.cmd('screendump ' + path)
        for _ in range(50):
            if os.path.exists(path) and os.path.getsize(path) > 15: break
            time.sleep(0.1)
        time.sleep(0.2)
        return read_ppm(path)


def read_ppm(path):
    """P6 PPM -> (w, h, bytes rgb)"""
    d = open(path, 'rb').read()
    tok, pos = [], 0
    while len(tok) < 4:
        while d[pos:pos + 1].isspace(): pos += 1
        if d[pos:pos + 1] == b'#':
            pos = d.index(b'\n', pos); continue
        st = pos
        while not d[pos:pos + 1].isspace(): pos += 1
        tok.append(d[st:pos])
    assert tok[0] == b'P6' and tok[3] == b'255', path
    w, h = int(tok[1]), int(tok[2])
    return w, h, d[pos + 1:pos + 1 + w * h * 3]


def write_ppm(path, img):
    w, h, px = img
    with open(path, 'wb') as f: f.write(b'P6\n%d %d\n255\n' % (w, h) + px)


def compare(a, b, tol=24):
    """fraction of pixels that differ by more than tol in any channel (1.0 if the sizes differ)"""
    if a[:2] != b[:2]: return 1.0
    pa, pb = a[2], b[2]
    n = len(pa) // 3
    bad = 0
    for i in range(0, len(pa), 3):
        if abs(pa[i] - pb[i]) > tol or abs(pa[i + 1] - pb[i + 1]) > tol or abs(pa[i + 2] - pb[i + 2]) > tol:
            bad += 1
    return bad / n


def colours(img):
    """number of distinct colours (a blank or one-colour screen has 1)"""
    return len(set(img[2][i:i + 3] for i in range(0, len(img[2]), 3 * 7)))
