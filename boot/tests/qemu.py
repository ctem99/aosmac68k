"""qemu helpers for the test suite (boot/tests/run.py): start qemu-system-m68k -M q800 with a visible
window (-display cocoa), the two SCC channels in log files, a monitor socket kept busy with 'info status'
every 0.3 s (the cocoa window only runs the guest at full speed while it gets events), screendumps
(PPM, parsed here), mouse/key input through the monitor, serial log waiting/parsing and stopping.
Stdlib only (runs under python3 -I)."""
import os, platform, re, shutil, socket, subprocess, tempfile, threading, time

# the project's qemu (tests/build_qemu.sh: qemu 11.1.2 with the patches of tests/), one build per host
# architecture, when it is built; the QEMU environment variable overrides it
AOS_QEMU = '/Volumes/osport/common/qemu-aos%s/bin/qemu-system-m68k' % ('-arm64' if platform.machine() == 'arm64' else '')
QEMU = os.environ.get('QEMU') or (AOS_QEMU if os.path.exists(AOS_QEMU) else 'qemu-system-m68k')
MAC_ROM = os.environ.get('MAC_ROM', '/Volumes/osport/resources/dumps/oldworldmac/ROMDump/1MB ROMs/'
                         '1993-02 - F1ACAD13 - Quadra, Centris 610,650,800.ROM')
PING = 0.3
# the Mac's RAM in MB for every run (tests/run.py --mem); qemu's q800 starts the Mac ROM with 2^n MB
MEM = int(os.environ.get('TEST_MEM', '64'))
# runs in the background without a window unless QEMU_DISPLAY=cocoa (screendumps go through the monitor)
DISPLAY = os.environ.get('QEMU_DISPLAY', 'none')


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
    def __init__(self, name, out, args, mem=None, bios=True, extra_serial=None, audio_wav=None, console='B'):
        """console: the SCC channel of the debug console, B with the Mac ROM (both channels set up by
        stage 2), A on the -kernel bench (cart/vecs.c putc_)"""
        self.name, self.out, self.console = name, out, console
        os.makedirs(out, exist_ok=True)
        self.alog, self.blog = os.path.join(out, 'A.log'), os.path.join(out, 'B.log')
        for f in (self.alog, self.blog):
            if os.path.exists(f): os.remove(f)
        self.sockdir = tempfile.mkdtemp(prefix='aosq', dir='/tmp' if os.path.isdir('/tmp') else None)
        sock = os.path.join(self.sockdir, 'm')
        cmd = [QEMU, '-M', 'q800', '-m', str(mem or MEM), '-display', DISPLAY, '-name', name]
        if bios: cmd += ['-bios', MAC_ROM]
        # sound to a WAV file, or none: qemu's default would play it on the host
        audio = ('wav,id=snd0,path=' + audio_wav) if audio_wav else 'none,id=snd0'
        cmd += ['-audiodev', audio, '-machine', 'q800,audiodev=snd0']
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
        try: self.p.wait(15)
        except subprocess.TimeoutExpired:
            self.p.kill(); self.p.wait()
        if getattr(self, 'mon', None): self.mon.close()
        self.stderr.close()
        shutil.rmtree(self.sockdir, ignore_errors=True)

    # ---- logs
    def log(self, ch=None):
        ch = ch or self.console
        try:
            with open(self.alog if ch == 'A' else self.blog, 'rb') as f:
                return f.read().decode('latin-1').replace('\r', '')
        except FileNotFoundError:
            return ''

    def wait_log(self, pattern, timeout, ch=None, start=0):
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

    def pointer(self, path):
        """screen position of the mouse pointer (find_red on a screendump) or None"""
        return find_red(self.screendump(path))

    def move_to(self, x, y, path, tries=25, tol=3):
        """closed-loop pointer move: relative mouse_move steps (ADB mouse, Intuition acceleration
        unknown) until the pointer is within tol pixels of (x, y); returns the final position"""
        p = self.pointer(path)
        for _ in range(tries):
            if p is None: return None
            dx, dy = x - p[0], y - p[1]
            if abs(dx) <= tol and abs(dy) <= tol: return p
            sx = max(-40, min(40, int(dx * 0.6) or (1 if dx > 0 else -1 if dx < 0 else 0)))
            sy = max(-40, min(40, int(dy * 0.6) or (1 if dy > 0 else -1 if dy < 0 else 0)))
            self.mouse_move(sx if abs(dx) > tol else 0, sy if abs(dy) > tol else 0)
            time.sleep(0.25)
            p = self.pointer(path)
        return p

    def click(self, x, y, path):
        p = self.move_to(x, y, path)
        if p is None or abs(p[0] - x) > 4 or abs(p[1] - y) > 4: return False
        self.mouse_button(1); time.sleep(0.25); self.mouse_button(0); time.sleep(0.5)
        return True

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


def find_red(img, x0=0, y0=0, x1=None, y1=None):
    """top-left corner of the bounding box of the red pixels (Intuition pointer colour 17) or None"""
    w, h, px = img
    x1, y1 = x1 or w, y1 or h
    xs, ys = [], []
    for y in range(y0, y1):
        row = y * w * 3
        for x in range(x0, x1):
            i = row + x * 3
            if px[i] > 170 and px[i + 1] < 110 and px[i + 2] < 110:
                xs.append(x); ys.append(y)
    return (min(xs), min(ys)) if xs else None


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
