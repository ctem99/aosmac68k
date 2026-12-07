#!/usr/bin/env python3
"""shrtest_winuae.py winuae rom gdbrsp shrtest chip dir [key=value ...]: runs bench/shrtest with the
argument SER in WinUAE (Unix build with the GDB server; SDL dummy video and audio, no window) on the
chip set chip (ecs or aga) and compares WinUAE's picture of every phase and the CLXDAT values with
bench/check_shrtest.py's model. winuae: the emulator's binary; rom: a Kickstart 3.1 image; gdbrsp: a
GDB remote protocol client taking "port log 'mon:screenshot file' detach" (the screenshot of the
WinUAE monitor); dir: work directory (a boot volume with C/shrtest and S/Startup-Sequence, the
screenshots, serial.txt); further key=value pairs go to WinUAE's configuration. The serial port is a
TCP listener of WinUAE (unix.serial_port). Picture: super-hires pixels 1:1, one row a line
(gfx_resolution=superhires, gfx_linemode=none); the display window is found by the model's first row.
Prints the mismatch counts; exit status 1 on a mismatch."""
import os, re, shutil, socket, struct, subprocess, sys, time, zlib
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import check_shrtest as C

GDB_PORT, SER_PORT = 23451, 23452


def read_png(path):
    """8-bit RGB, RGBA or palette PNG, not interlaced -> (w, h, rows of (r, g, b))"""
    d = open(path, 'rb').read()
    pos, idat, pal = 8, b'', None
    while pos < len(d):
        n, t = struct.unpack('>I4s', d[pos:pos + 8])
        body = d[pos + 8:pos + 8 + n]
        pos += 12 + n
        if t == b'IHDR':
            w, h, bd, ct, _, _, il = struct.unpack('>IIBBBBB', body)
        elif t == b'PLTE':
            pal = [tuple(body[i:i + 3]) for i in range(0, n, 3)]
        elif t == b'IDAT':
            idat += body
    if bd != 8 or il or ct not in (2, 3, 6):
        raise SystemExit('Not read: %s (PNG depth %d, colour type %d)' % (path, bd, ct))
    bpp = {2: 3, 3: 1, 6: 4}[ct]
    raw, stride = zlib.decompress(idat), w * bpp
    rows, prev, p = [], bytearray(stride), 0
    for _ in range(h):
        f, cur = raw[p], bytearray(raw[p + 1:p + 1 + stride])
        p += 1 + stride
        for i in range(stride):
            a = cur[i - bpp] if i >= bpp else 0
            b, c = prev[i], prev[i - bpp] if i >= bpp else 0
            if f == 1:
                cur[i] = (cur[i] + a) & 255
            elif f == 2:
                cur[i] = (cur[i] + b) & 255
            elif f == 3:
                cur[i] = (cur[i] + (a + b) // 2) & 255
            elif f == 4:
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                cur[i] = (cur[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        prev = cur
        rows.append([pal[v] for v in cur] if ct == 3 else [tuple(cur[i:i + 3]) for i in range(0, stride, bpp)])
    return w, h, rows


def compare(path, ph, aga):
    """(window position or None, window pixels that differ, border pixels beside it that differ)"""
    w, h, rows = read_png(path)
    img, border, _ = C.frame(ph, aga)
    W = len(img[0])
    pos = None
    for Y in range(h - 255):
        r = rows[Y]
        for X in range(16, w - W - 15):
            if r[X] == img[0][0] and r[X:X + W] == img[0]:
                pos = (X, Y)
                break
        if pos:
            break
    if not pos:
        return None, [], []
    X0, Y0 = pos
    bad, bb = [], []
    for y in range(256):
        r = rows[Y0 + y]
        bad += [(x, y, img[y][x], r[X0 + x]) for x in range(W) if r[X0 + x] != img[y][x]]
        bb += [(X - X0, y, border, r[X]) for X in list(range(X0 - 16, X0)) + list(range(X0 + W, X0 + W + 16)) if r[X] != border]
    return pos, bad, bb


def run(exe, rom, gdbrsp, prog, chip, out, more):
    sysdir = os.path.join(out, 'sys')
    shutil.rmtree(sysdir, ignore_errors=True)
    os.makedirs(os.path.join(sysdir, 'S'))
    os.makedirs(os.path.join(sysdir, 'C'))
    shutil.copyfile(prog, os.path.join(sysdir, 'C', 'shrtest'))
    with open(os.path.join(sysdir, 'S', 'Startup-Sequence'), 'w') as f:
        f.write('shrtest SER\n')
    home = os.path.join(out, 'home')
    os.makedirs(home, exist_ok=True)
    env = dict(os.environ, SDL_VIDEODRIVER='dummy', SDL_AUDIODRIVER='dummy', HOME=home)
    cfg = ['use_gui=no', 'kickstart_rom_file=' + rom, 'chipset=' + chip, 'cpu_model=68020', 'chipmem_size=4', 'fastmem_size=2',
           'cachesize=0', 'nr_floppies=0', 'ntsc=false', 'filesystem2=rw,DH0:SYS:%s,0' % sysdir, 'debugging_features=gdbserver',
           'gdb_port=%d' % GDB_PORT, 'cpu_threaded=false', 'unix.serial_port=TCP://127.0.0.1:%d' % SER_PORT,
           'gfx_resolution=superhires', 'gfx_linemode=none', 'gfx_width_windowed=1504', 'gfx_height_windowed=600',
           'gfx_autoresolution=0', 'gfx_overscanmode=overscan', 'collision_level=full'] + more
    cmd = [exe]
    for c in cfg:
        cmd += ['-s', c]
    text, seen = '', 0
    with open(os.path.join(out, 'winuae.log'), 'wb') as log:
        p = subprocess.Popen(cmd, env=env, cwd=out, stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT)
        try:
            s, end = None, time.time() + 30
            while not s and time.time() < end:
                try:
                    s = socket.create_connection(('127.0.0.1', SER_PORT), timeout=2)
                except OSError:
                    time.sleep(0.3)
            if not s:
                raise SystemExit('Not connected: WinUAE serial port (TCP %d)' % SER_PORT)
            s.settimeout(1)
            end = time.time() + 240
            while time.time() < end and p.poll() is None and '[shrtest] done' not in text and 'skipped (no ECS' not in text:
                try:
                    text += s.recv(4096).decode('latin-1')
                except socket.timeout:
                    pass
                for m in re.finditer(r'\[shrtest\] phase (\d) ready', text):
                    ph = int(m.group(1))
                    if ph > seen:
                        seen = ph
                        time.sleep(0.5)
                        png = os.path.join(out, 'phase%d.png' % ph)
                        if os.path.exists(png):
                            os.remove(png)
                        subprocess.run([sys.executable, '-I', gdbrsp, str(GDB_PORT), os.path.join(out, 'gdb.txt'), 'mon:screenshot ' + png, 'detach'],
                                       stdout=subprocess.DEVNULL, timeout=60)
        finally:
            p.terminate()
            try:
                p.wait(10)
            except subprocess.TimeoutExpired:
                p.kill()
    with open(os.path.join(out, 'serial.txt'), 'w') as f:
        f.write(text)
    return text


if __name__ == '__main__':
    exe, rom, gdbrsp, prog, chip, out = sys.argv[1:7]
    aga = chip == 'aga'
    os.makedirs(out, exist_ok=True)
    text = run(exe, rom, gdbrsp, prog, chip, out, sys.argv[7:])
    fail = '[shrtest] start ' + chip not in text
    if fail:
        print('Not started: shrtest on the %s chip set' % chip)
    for ph in C.PHASES[aga]:
        png = os.path.join(out, 'phase%d.png' % ph)
        if not os.path.exists(png):
            print('Not taken: screenshot of phase %d' % ph)
            fail = True
            continue
        pos, bad, bb = compare(png, ph, aga)
        got = [int(v, 16) for v in re.findall(r'phase %d [^\n]*clxdat ([0-9a-f]{4})' % ph, text)]
        want = C.expected_clx(ph, aga)
        if not pos:
            print('%s phase %d: display window not found in the picture' % (chip, ph))
            fail = True
            continue
        print('%s phase %d: window at %d,%d; %d of %d window pixels and %d of %d border pixels beside it differ; CLXDAT %s, model %s' % (
            chip, ph, pos[0], pos[1], len(bad), 256 * len(C.frame(ph, aga)[0][0]), len(bb), 256 * 32,
            ' '.join('%04x' % v for v in got), ' '.join('%04x' % v for v in want)))
        for e in (bad + bb)[:6]:
            print('  x %d y %d model %s WinUAE %s' % e)
        fail = fail or bool(bad) or bool(bb) or got != want
    sys.exit(1 if fail else 0)
