#!/usr/bin/env python3
"""models.py: the boot image on every 68k Mac ROM and emulator combination that starts.

usage: python3 -I tests/models.py [--emu qemu,mame] [--only NAME,..] [-j N] [--no-profile]
                                  [--sys DISK] [--hdf HDF] [--db] [--list] [--no-build] [--report]
  --emu       emulators to run (default: all that are installed)
  --only      run names (see --list) or substrings of them
  -j N        emulator runs at the same time (default 3; every window visible)
  --no-profile  boot image without the report table's "every startup" flag (no Mac profile)
  --sys DISK  Mac OS startup disk at the next SCSI ID: shows that the Mac starts from it after the
              loader hands control back to the ROM (env SYS_DISK)
  --hdf HDF   AmigaOS volume image (Workbench 3.1 + Picasso96 2.0) for machines that reach Kickstart
              (env TEST_HDF); copied, never modified
  --db        the Mac profiles written into analysis/machines-db/<model>_<emulator>.txt, marked as
              emulated data
Output: out/models/<run>/ (marks.txt, shots, Mac profile.txt, result.json), out/models/summary.md (the
table), out/models/sheet.png (one screen per run, labelled with the run name).

How far a run gets comes from the status long the loader keeps in ApplScratch ($A78, ToolUtils.a; read
through the qemu monitor or MAME's Lua console): 'S1' + error from the boot blocks (stage1.S), 'S2' + a
status code from the machine gate and stage 2 (gate.c, stage2.c), and from the serial console (qemu:
Kickstart's first lines and "SetSwitch on" of the Workbench). Screens are taken at each status change
and at the end. Before the boot blocks run, the screen says how far the ROM got.
Stdlib only (runs under python3 -I)."""
import argparse, json, os, re, shutil, struct, subprocess, sys, threading, time, zlib

HERE = os.path.dirname(os.path.abspath(__file__))
BOOT = os.path.dirname(HERE)
ROOT = os.path.dirname(BOOT)
sys.path.insert(0, HERE)
sys.path.insert(0, BOOT)
import qemu as Q
import reports as R

OUT = os.path.join(BOOT, 'out', 'models')
IMG = os.path.join(BOOT, 'out', 'HD00_512.hda')
DB = os.path.join(ROOT, 'analysis', 'machines-db')
ROMDIR = os.environ.get('MAC_ROMS', '/Volumes/osport/resources/dumps/oldworldmac')
MAME = os.environ.get('MAME') or shutil.which('mame') or 'mame'
MAME_ROMPATH = os.environ.get('MAME_ROMPATH', '/Volumes/osport/temp/machines-work/mame/roms_nm')
LUA = os.path.join(HERE, 'models_mame.lua')

# MAME 0.289 sets of 68k Macs (src/mame/apple/), RAM chosen per set: 8 MB where offered (Mac OS 7.5.3 on
# the next disk), 32 MB on the Quadra 800 family (the loader needs 16 MB), the default elsewhere
MAME_SETS = [
    ('mac128k', ''), ('mac512k', ''), ('mac512ke', ''), ('macplus', ''), ('macse', ''), ('macsefd', ''),
    ('macclasc', ''), ('macprtb', '8M'), ('macpb100', '8M'), ('macii', '8M'), ('maciihmu', '8M'),
    ('mac2fdhd', '8M'), ('maciix', '8M'), ('maciicx', '8M'), ('macse30', '8M'), ('maciici', '8M'),
    ('maciifx', '8M'), ('maclc', '10M'), ('maciisi', '8M'), ('macclas2', '8M'), ('maclc2', '8M'),
    ('macqd700', ''), ('macqd900', '8M'), ('macqd950', '8M'), ('maciivx', '8M'), ('maciivi', '8M'),
    ('macpb140', '8M'), ('macpb145', '8M'), ('macpb145b', '8M'), ('macpb170', '8M'), ('macpb160', '8M'),
    ('macpb165', '8M'), ('macpb165c', '8M'), ('macpb180', '8M'), ('macpb180c', '8M'), ('macpd210', '8M'),
    ('macpd230', '8M'), ('macpd250', '8M'), ('macpd270c', '8M'), ('macpd280', '8M'), ('macpd280c', '8M'),
    ('maclc3', '8M'), ('maclc3p', '8M'), ('maccclas', '8M'), ('maclc520', '8M'), ('maclc550', '8M'),
    ('mactv', '8M'), ('macqd605', '8M'), ('maclc475', '8M'), ('maclc575', '8M'), ('macqd630', '8M'),
    ('maclc580', '8M'), ('macqd800', '32M'), ('macqd610', '32M'), ('macqd650', '32M'), ('macct610', '32M'),
    ('macct650', '32M'),
]

# sets whose ROM, with blank PRAM, searches the SCSI bus from ID 6 down (models.py runs: the boot image at
# ID 6 is tried before the Mac OS disk at ID 0); the other ROMs start with the internal disk, ID 0
NO_SCSI = {'mac128k', 'mac512k', 'mac512ke'}      # no SCSI port: the boot image cannot be attached
SCAN_DOWN = {'mac128k', 'mac512k', 'mac512ke', 'macplus', 'macse', 'macsefd', 'macclasc', 'macprtb', 'macpb100',
             'macqd630', 'maclc580'}

S2 = {1: 'stage 2: machine identified', 2: 'stage 2: supported model', 3: 'stage 2: restart in 32-bit mode',
      4: 'stage 2: message "not supported yet"', 5: 'stage 2: message "Kickstart not read"',
      6: 'returned to the ROM', 7: 'returned to the ROM (Mac profile written)',
      8: 'returned to the ROM (loader precondition)', 9: 'takeover'}
LADDER = ['not started', 'ROM', 'stage 1', 'stage 2', 'message', 'returned', 'takeover', 'Kickstart', 'Workbench']


def lock_print(*a):
    with PRINT: print(*a, flush=True)


PRINT = threading.Lock()


# ---- images: PNG (stdlib zlib), screen classes, the contact sheet
def png_read(path):
    d = open(path, 'rb').read()
    assert d[:8] == b'\x89PNG\r\n\x1a\n', path
    p, idat, w = 8, b'', 0
    while p < len(d):
        n, t = struct.unpack('>I4s', d[p:p + 8])
        c = d[p + 8:p + 8 + n]
        if t == b'IHDR': w, h, bd, ct = struct.unpack('>IIBB', c[:10])
        elif t == b'IDAT': idat += c
        p += 12 + n
    assert bd == 8 and ct in (2, 6), '%s: PNG type %d/%d' % (path, bd, ct)
    bpp = 3 if ct == 2 else 4
    raw, stride, out, prev = zlib.decompress(idat), w * bpp, bytearray(), bytearray(w * bpp)
    for y in range(h):
        f, line = raw[y * (stride + 1)], bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for i in range(stride):
            a = line[i - bpp] if i >= bpp else 0
            b, c = prev[i], prev[i - bpp] if i >= bpp else 0
            if f == 1: line[i] = (line[i] + a) & 255
            elif f == 2: line[i] = (line[i] + b) & 255
            elif f == 3: line[i] = (line[i] + (a + b) // 2) & 255
            elif f == 4:
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                line[i] = (line[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        prev = line
        out += line if bpp == 3 else bytes(v for k, v in enumerate(line) if k % 4 != 3)
    return w, h, bytes(out)


def png_write(path, img):
    w, h, px = img
    raw = b''.join(b'\0' + px[y * w * 3:(y + 1) * w * 3] for y in range(h))
    def chunk(t, c): return struct.pack('>I', len(c)) + t + c + struct.pack('>I', zlib.crc32(t + c) & 0xFFFFFFFF)
    with open(path, 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) +
                chunk(b'IDAT', zlib.compress(raw, 6)) + chunk(b'IEND', b''))


def screen_class(img):
    """'no picture' (one colour), else 'picture'"""
    w, h, px = img
    return 'no picture' if Q.colours(img) <= 1 else 'picture'


def font():
    """topaz 8 from out/gatefont.h (fontgen.py): {char: 8 row bytes}"""
    try: t = open(os.path.join(BOOT, 'out', 'gatefont.h')).read()
    except OSError: return {}
    rows = re.findall(r'\{ ((?:0x[0-9A-F]{2}, ){7}0x[0-9A-F]{2}) \}', t)
    return {chr(0x20 + i): [int(v, 16) for v in r.split(', ')] for i, r in enumerate(rows)}


def sheet(path, items, cw=256, ch=192, cols=6):
    """contact sheet: each (label, image) scaled into a cw x ch cell, the label above it"""
    fnt = font()
    rows = (len(items) + cols - 1) // cols
    W, H = cols * (cw + 8) + 8, rows * (ch + 24) + 8
    px = bytearray(b'\xff' * W * H * 3)
    for k, (label, img) in enumerate(items):
        x0, y0 = 8 + (k % cols) * (cw + 8), 8 + (k // cols) * (ch + 24) + 12
        for x in range(cw):
            for y in (y0 - 1, y0 + ch):
                o = (y * W + x0 + x) * 3; px[o:o + 3] = b'\xa0\xa0\xa0'
        if img:
            w, h, p = img
            s = max(w / cw, h / ch)
            # each cell pixel: the mean of 2 x 2 source samples, so a one-pixel dither pattern stays grey
            hs = max(1, int(s / 2))
            for y in range(min(ch, int(h / s))):
                sy = int(y * s)
                sy2 = min(h - 1, sy + hs)
                for x in range(min(cw, int(w / s))):
                    sx = int(x * s)
                    sx2 = min(w - 1, sx + hs)
                    o = ((y0 + y) * W + x0 + x) * 3
                    for c in range(3):
                        px[o + c] = (p[(sy * w + sx) * 3 + c] + p[(sy * w + sx2) * 3 + c] +
                                     p[(sy2 * w + sx) * 3 + c] + p[(sy2 * w + sx2) * 3 + c]) // 4
        for n, c in enumerate(label[:cw // 8]):
            for y, bits in enumerate(fnt.get(c, [0] * 8)):
                for x in range(8):
                    if bits & (0x80 >> x):
                        o = ((y0 - 11 + y) * W + x0 + n * 8 + x) * 3
                        px[o:o + 3] = b'\0\0\0'
    png_write(path, (W, H, bytes(px)))


# ---- the boot image of a run
def boot_copy(dst, profile):
    """copy of the boot image; profile: the report table's "every startup" flag set (report.h)"""
    if os.path.exists(dst): os.remove(dst)
    if subprocess.run(['cp', '-c', IMG, dst], stderr=subprocess.DEVNULL).returncode: shutil.copyfile(IMG, dst)
    if not profile: return
    st, cnt = Q_part(dst, b'AOS31_Payload')
    with open(dst, 'r+b') as f:
        f.seek((st + cnt - 2) * 512)
        w = list(struct.unpack('>128I', f.read(512)))
        assert w[0] == 0x52505454, 'no report table'
        w[3] |= 1
        w[127] = ~sum(w[:127]) & 0xFFFFFFFF
        f.seek((st + cnt - 2) * 512)
        f.write(struct.pack('>128I', *w))


def Q_part(img, ptype):
    with open(img, 'rb') as f:
        for blk in range(1, 64):
            f.seek(blk * 512); e = f.read(512)
            if e[:2] != b'PM': break
            if e[48:80].split(b'\0')[0] == ptype: return struct.unpack('>II', e[8:16])
    raise SystemExit('Not found: %s partition in %s' % (ptype.decode(), img))


def scsi_args(i, path, snapshot):
    return ['-device', 'scsi-hd,scsi-id=%d,drive=hd%d' % (i, i), '-drive',
            'if=none,id=hd%d,file=%s,format=raw%s' % (i, path, ',snapshot=on' if snapshot else '')]


def disk_copy(src, dst):
    if os.path.exists(dst): os.remove(dst)
    if subprocess.run(['cp', '-c', src, dst], stderr=subprocess.DEVNULL).returncode: shutil.copyfile(src, dst)


# ---- result of a run
def decode(marks):
    """marks: [(t, a78, a7c, a80)] -> (how far, details)"""
    far, det, mach, cpu, romver, last, back = 'ROM', [], None, None, None, None, False
    for t, a, b, c in marks:
        if a >> 16 == 0x5331:
            if LADDER.index(far) < 2: far = 'stage 1'
            if a & 0xFF and a != last: det.append('stage 1 error %d at %.1f s' % (a & 0xFF, t))
        elif a >> 16 == 0x5332 and (a & 0xFF) in S2:
            s = a & 0xFF
            if mach is None or s == 1:
                mach = None if b == 0xFFFFFFFF else b
                cpu, romver = c >> 24, c & 0xFFFF
            step = {1: 'stage 2', 2: 'stage 2', 3: 'stage 2', 4: 'message', 5: 'message', 6: 'returned',
                    7: 'returned', 8: 'returned', 9: 'takeover'}[s]
            if LADDER.index(step) > LADDER.index(far): far = step
            if a != last: det.append('%s at %.1f s' % (S2[s], t))
            back = s in (6, 7, 8)
        elif back:
            det.append('ApplScratch rewritten at %.1f s: the next startup disk runs' % t)
            back = False
        last = a
    return far, det, mach, cpu, romver


def finish(run, d, far, det, extra):
    marks = []
    if os.path.exists(os.path.join(d, 'marks.txt')):
        for l in open(os.path.join(d, 'marks.txt')):
            p = l.split()
            if len(p) == 4: marks.append((float(p[0]), int(p[1], 16), int(p[2], 16), int(p[3], 16)))
    f2, det2, mach, cpu, romver = decode(marks) if marks else (far, [], None, None, None)
    far = max(far, f2, key=LADDER.index)
    det = det2 + det
    prof = ''
    img = os.path.join(d, 'boot.hda')
    if os.path.exists(img):
        ents, _ = R.table(img)
        ent = next((e for e in ents or [] if e['kind'] == 1), None)
        if ent:
            t = R.text(R.read(img, ent))
            if not t.startswith('Mac profile (level 1: Mac ROM, before AmigaOS starts)\n\nNot collected'):
                prof = os.path.join(d, 'Mac profile.txt')
                open(prof, 'w').write(t)
        os.remove(img)
    shots = sorted(f for f in os.listdir(d) if f.startswith('shot') and f.endswith('.png'))
    key = next((s for s in shots if '_msg' in s), shots[-1] if shots else '')
    if shots and far in ('ROM', 'stage 1'):
        try:
            if screen_class(png_read(os.path.join(d, shots[-1]))) == 'no picture':
                det.append('last screen: one colour (no picture)')
        except Exception: pass
    res = dict(run=run['name'], emulator=run['emu'], model=run['model'], rom=run['rom'], far=far, details=det,
               gestalt=mach, cpuflag=cpu, romver=romver, profile=prof, shot=os.path.join(d, key) if key else '',
               shots=[os.path.join(d, s) for s in shots], **extra)
    json.dump(res, open(os.path.join(d, 'result.json'), 'w'), indent=1)
    return res


# ---- qemu q800
def rom_files():
    out = []
    for sub in sorted(os.listdir(ROMDIR)):
        p = os.path.join(ROMDIR, sub)
        if not os.path.isdir(p) or sub.startswith('4MB'): continue
        for f in sorted(os.listdir(p)):
            if f.lower().endswith('.rom'): out.append(os.path.join(p, f))
    return out


def rom_id(path):
    m = re.search(r' - ([0-9A-F]{8}) - (.*)\.rom$', os.path.basename(path), re.I)
    return (m.group(1), m.group(2)) if m else (os.path.basename(path), os.path.basename(path))


def run_qemu(run, args):
    d = run['dir']
    boot = os.path.join(d, 'boot.hda')
    boot_copy(boot, args.profile)
    disks = scsi_args(0, boot, False)
    if args.sys: disks += scsi_args(1, args.sys, True)
    if args.hdf: disks += scsi_args(2, args.hdf, True)        # snapshot=on: the image is never written
    Q.MAC_ROM = run['path']
    far, det, extra = 'not started', [], {}
    try:
        q = Q.Qemu(run['name'], d, disks, mem=64)
    except Exception as e:
        try: why = open(os.path.join(d, 'qemu.txt'), 'rb').read().decode('latin-1').strip().split('\n')[-1][-160:]
        except OSError: why = ''
        det.append('qemu ended: %s' % (why or e))
        return finish(run, d, far, det, extra)
    marks, last, n, t_end, t_shot = [], None, 0, 25.0, 8.0
    try:
        far = 'ROM'
        while q.alive():
            t = time.time() - q.t0
            try: r = q.mon.cmd('xp /3wx 0xa78')
            except Exception: break
            m = re.findall(r'0x([0-9a-f]{8})', r)
            if len(m) == 3 and m != last:
                last = m
                marks.append('%.2f %s' % (t, ' '.join(m)))
                a = int(m[0], 16)
                if a >> 16 in (0x5331, 0x5332): t_end = max(t_end, t + 30)
                if a == 0x53320009: t_end = max(t_end, t + (100 if args.hdf else 45))
                if a in (0x53320004, 0x53320005, 0x53320008):
                    time.sleep(1.5); q.screendump(os.path.join(d, 'shot%02d_msg.ppm' % n)); n += 1
                    t_end = max(t_end, time.time() - q.t0 + 45)
            log = q.log()
            if 'SetSwitch on' in log:
                time.sleep(10); break
            if t > t_end or t > 180: break
            if t >= t_shot:
                q.screendump(os.path.join(d, 'shot%02d.ppm' % n)); n += 1; t_shot += 15
            time.sleep(0.5)
        if q.alive(): q.screendump(os.path.join(d, 'shot%02d_end.ppm' % n))
        log = q.log()
        if 'SetSwitch on' in log: far = 'Workbench'
        elif '[vecs] cartridge early hook' in log: far = 'Kickstart'
        if not q.alive():
            det.append('qemu ended: ' + open(os.path.join(d, 'qemu.txt'), 'rb').read().decode('latin-1').strip()[-200:])
            if far == 'ROM' and not marks: far = 'not started'
    finally:
        q.stop()
    open(os.path.join(d, 'marks.txt'), 'w').write(''.join(l + '\n' for l in marks))
    for f in os.listdir(d):
        if f.endswith('.ppm'):
            p = os.path.join(d, f)
            try: png_write(p[:-4] + '.png', Q.read_ppm(p))
            except Exception: pass
            os.remove(p)
    if far in ('Kickstart', 'Workbench'):
        extra['serial'] = os.path.join(d, 'B.log')
    return finish(run, d, far, det, extra)


# ---- MAME
def slots(s):
    """(SCSI bus slot prefix or None, set of the serial port slots) of a set, from -listslots"""
    out = subprocess.run([MAME, '-listslots', s], capture_output=True, text=True).stdout
    bus, ser = None, set()
    for l in out.splitlines():
        m = re.match(r'\s+(?:\S+\s+)?(\S*scsi):[0-7]\s', l)
        if m and not bus: bus = m.group(1)
        m = re.match(r'(?:\S+)?\s+(modem|printer)\s', l)
        if m: ser.add(m.group(1))
    return bus, ser


FAMILY = {'macqd800', 'macqd610', 'macqd650', 'macct610', 'macct650'}


def run_mame(run, args):
    d = run['dir']
    boot = os.path.join(d, 'boot.hda')
    boot_copy(boot, args.profile)
    cmd = [MAME, run['set'], '-rompath', MAME_ROMPATH, '-cfg_directory', os.path.join(d, 'cfg'),
           '-nvram_directory', os.path.join(d, 'nvram'), '-snapshot_directory', d, '-snapname', 'shot%i',
           *(['-video', 'none'] if os.environ.get('MAME_VIDEO', 'none') == 'none' else ['-window', '-nomaximize']),
           '-skip_gameinfo', '-nothrottle', '-sound', 'none',
           '-seconds_to_run', str(run['secs']), '-autoboot_script', LUA]
    if run['ram']: cmd += ['-ramsize', run['ram']]
    bus, ser = slots(run['set'])
    if ser == {'modem', 'printer'}:
        # both SCC ports to files (null modem, 9600 8N1): stage 2 writes on both, the Kickstart extension on B
        for f in ('A.log', 'B.log'): open(os.path.join(d, f), 'w').close()
        cmd += ['-modem', 'null_modem', '-printer', 'null_modem', '-bitb1', os.path.join(d, 'A.log'),
                '-bitb2', os.path.join(d, 'B.log')]
    if args.hdf and run['set'] in FAMILY and bus:
        disk_copy(args.hdf, os.path.join(d, 'wb.hd'))
    if run['set'] in NO_SCSI or not bus:
        pass
    elif args.sys:
        # the boot image where the ROM looks first, the Mac OS disk where it looks later: with blank PRAM
        # the 68000 Macs search from SCSI ID 6 down, the others start with the internal disk, ID 0
        disk_copy(args.sys, os.path.join(d, 'sys.hd'))
        first, later = (6, 0) if run['set'] in SCAN_DOWN else (0, 5)
        disks = [(first, boot), (later, os.path.join(d, 'sys.hd'))]
    else:
        disks = [(0, boot)]
    if bus and run['set'] not in NO_SCSI:
        if os.path.exists(os.path.join(d, 'wb.hd')): disks.append((1, os.path.join(d, 'wb.hd')))
        disks.sort()
        # media names follow the SCSI IDs: -hard1 is the disk with the lowest ID
        for i, p in disks: cmd += ['-%s:%d' % (bus, i), 'harddisk']
        for k, (i, p) in enumerate(disks): cmd += ['-hard%d' % (k + 1), p]
    open(os.path.join(d, 'cmdline.txt'), 'w').write(' '.join(cmd) + '\n')
    env = dict(os.environ, MODELS_OUT=d)
    with open(os.path.join(d, 'mame.txt'), 'wb') as log:
        r = subprocess.run(cmd, stdout=log, stderr=subprocess.STDOUT, env=env, timeout=900)
    det, far = ['no SCSI port: the disk is not attached'] if run['set'] in NO_SCSI else [], 'ROM'
    txt = open(os.path.join(d, 'mame.txt'), 'rb').read().decode('latin-1')
    if 'NO GOOD DUMP KNOWN' in txt:
        det.append('MAME: ' + ', '.join(re.findall(r'^(\S+) NOT FOUND \(NO GOOD DUMP KNOWN\)', txt, re.M)) + ' not dumped')
    if r.returncode or 'Fatal error' in txt:
        far = 'not started'
        det.append('MAME: ' + ' '.join(txt.strip().split('\n')[-2:])[-200:])
    for f in ('sys.hd', 'wb.hd'):
        if os.path.exists(os.path.join(d, f)): os.remove(os.path.join(d, f))
    blog = ''
    if os.path.exists(os.path.join(d, 'B.log')):
        blog = open(os.path.join(d, 'B.log'), 'rb').read().decode('latin-1').replace('\r', '')
    if 'SetSwitch on' in blog: far = 'Workbench'
    elif '[vecs] cartridge early hook' in blog:
        far = 'Kickstart'
        m = re.search(r'\[vecs\] first VIA1 tick via vector offset (\w+)( \(not level 6[^)]*\))?', blog)
        if m and m.group(2): det.append('VIA1 tick at vector offset $%s: no A/UX interrupt mapping' % m.group(1))
    # shots.txt (models_mame.lua): number, emulated time, status; MAME numbers the files shot0000.png ..
    msg, tagged = set(), False
    if os.path.exists(os.path.join(d, 'shots.txt')):
        for l in open(os.path.join(d, 'shots.txt')):
            p = l.split()
            if len(p) == 3 and p[2] in ('53320004', '53320005', '53320008'): msg.add(int(p[0]))
    for f in sorted(os.listdir(d)):
        m = re.match(r'shot(\d+)\.png$', f)
        if m:
            k = int(m.group(1))
            tag = '_msg' if k in msg and not tagged else ''
            tagged = tagged or bool(tag)
            os.rename(os.path.join(d, f), os.path.join(d, 'shot%02d%s.png' % (k, tag)))
    return finish(run, d, far, det, {})


def plan(args):
    runs = []
    if 'qemu' in args.emu:
        for p in rom_files():
            ck, name = rom_id(p)
            runs.append(dict(name='qemu-%s' % ck, emu='qemu q800', model=name, rom=ck, path=p, fn=run_qemu))
    if 'mame' in args.emu:
        for s, ram in MAME_SETS:
            # the Quadra 800 family runs to Kickstart; the 68000 Macs start Mac OS from the next disk slowly
            secs = 150 if s in FAMILY or s in SCAN_DOWN else 90
            runs.append(dict(name='mame-%s' % s, emu='MAME %s' % s, model=s, rom='', set=s, ram=ram, secs=secs,
                             fn=run_mame))
    if args.only:
        keys = args.only.split(',')
        runs = [r for r in runs if any(k == r['name'] or k in r['name'] for k in keys)]
    return runs


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--emu', default='qemu,mame')
    ap.add_argument('--only', default='')
    ap.add_argument('-j', type=int, default=3)
    ap.add_argument('--no-profile', dest='profile', action='store_false')
    ap.add_argument('--sys', default=os.environ.get('SYS_DISK', ''))
    ap.add_argument('--hdf', default=os.environ.get('TEST_HDF', ''))
    ap.add_argument('--db', action='store_true')
    ap.add_argument('--list', action='store_true')
    ap.add_argument('--no-build', dest='build', action='store_false')
    ap.add_argument('--report', action='store_true')
    args = ap.parse_args()
    args.emu = args.emu.split(',')
    runs = plan(args)
    if args.list:
        for r in runs: print(r['name'], '-', r['emu'], r['model'])
        return 0
    if args.build:
        r = subprocess.run(['make', '-s', '-C', BOOT], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        if r.returncode: raise SystemExit('Not built: boot image (make: %s)' % r.stdout.strip()[-400:])
    if args.report:
        return report(args, runs, [])
    if not os.path.exists(IMG): raise SystemExit('Not found: %s (make)' % IMG)
    os.makedirs(OUT, exist_ok=True)
    results, todo, lk = [], list(runs), threading.Lock()

    def worker():
        while True:
            with lk:
                if not todo: return
                run = todo.pop(0)
            run['dir'] = os.path.join(OUT, run['name'])
            shutil.rmtree(run['dir'], ignore_errors=True)
            os.makedirs(run['dir'])
            t0 = time.time()
            try: res = run['fn'](run, args)
            except Exception as e:
                res = finish(run, run['dir'], 'not started', ['Not completed: run (%s)' % e], {})
            lock_print('%-22s %-10s %5.0f s  %s' % (run['name'], res['far'], time.time() - t0, '; '.join(res['details'])[:150]))
            with lk: results.append(res)

    th = [threading.Thread(target=worker) for _ in range(max(1, args.j))]
    for t in th: t.start()
    for t in th: t.join()
    return report(args, runs, results)


def report(args, runs, results):
    """out/models/summary.md and sheet.png from these results and the stored ones of other runs"""
    order = {r['name']: i for i, r in enumerate(runs)}
    results.sort(key=lambda r: order.get(r['run'], 0))
    # previous results of runs not repeated now stay in the summary
    names = {r['run'] for r in results}
    for f in sorted(os.listdir(OUT)):
        p = os.path.join(OUT, f, 'result.json')
        if f not in names and os.path.exists(p): results.append(json.load(open(p)))
    allruns = {r['name']: i for i, r in enumerate(plan(argparse.Namespace(emu=['qemu', 'mame'], only='')))}
    results.sort(key=lambda r: allruns.get(r['run'], 999))
    with open(os.path.join(OUT, 'summary.md'), 'w') as f:
        f.write('| Run | Emulator | Model or ROM | ROM | How far | Gestalt | Details | Screen |\n|---|---|---|---|---|---|---|---|\n')
        for r in results:
            f.write('| %s | %s | %s | %s | %s | %s | %s | %s |\n' % (
                r['run'], r['emulator'], r['model'], r['rom'] or '', r['far'],
                '' if r.get('gestalt') is None else r['gestalt'], '; '.join(r['details']).replace('|', '/'),
                os.path.relpath(r['shot'], BOOT) if r['shot'] else ''))
    items = []
    for r in results:
        img = None
        if r['shot'] and os.path.exists(r['shot']):
            try: img = png_read(r['shot'])
            except Exception: img = None
        items.append(('%s: %s' % (r['run'][5:] if r['run'].startswith('mame-') else r['run'], r['far']), img))
    sheet(os.path.join(OUT, 'sheet.png'), items)
    if args.db:
        # analysis/machines-db/<model>_<emulator>.txt: MAME's name of the set, or the machine the profile
        # names and the ROM for qemu; the files of an earlier --db are replaced
        os.makedirs(DB, exist_ok=True)
        for f in os.listdir(DB):
            if re.search(r'_(mame|qemu-[0-9A-F]{8})\.txt$', f): os.remove(os.path.join(DB, f))
        sets = [r['model'] for r in results if r['emulator'].startswith('MAME')]
        out = subprocess.run([MAME, '-listfull'] + sets, capture_output=True, text=True).stdout if sets else ''
        full = dict(re.findall(r'^(\S+)\s+"(.*)"$', out, re.M))
        for r in results:
            if not r.get('profile') or not os.path.exists(r['profile']): continue
            text = open(r['profile']).read()
            if r['emulator'].startswith('MAME'):
                name, emu = full.get(r['model'], r['model']), 'mame'
            else:
                m = re.search(r'^Machine: (.*?)( \(Gestalt|$)', text, re.M)
                name, emu = (m.group(1) if m else r['model']), 'qemu-' + r['rom']
            slug = re.sub(r'[^a-z0-9]+', '-', name.lower()).strip('-')
            with open(os.path.join(DB, '%s_%s.txt' % (slug, emu)), 'w') as o:
                o.write('Emulated data: %s%s, not a real machine. Collected by boot/tests/models.py (Mac profile of\n'
                        'the loader, boot/docs/diagnostics.md "Machine reports"); the emulator\'s model can differ from the machine.\n\n'
                        % (r['emulator'], ', ROM ' + r['rom'] if r['rom'] else ''))
                o.write(text)
    print('summary: %s' % os.path.join(OUT, 'summary.md'))
    return 0


if __name__ == '__main__':
    sys.exit(main())
