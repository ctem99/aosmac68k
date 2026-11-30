#!/usr/bin/env python3
"""install.py <hdf> [--system]: CD-ROM filesystem on an AmigaOS volume image, mounted as CD0: on
macscsi.device unit 7 (= the first CD-ROM drive on the bus, cart/scsi.c) from DEVS:DOSDrivers, which
the stock Startup-Sequence mounts at every boot (C:Mount DEVS:DOSDrivers/~(#?.info)).

Default: CDVDFS 1.10 (Aminet disk/cdrom/CDVDFS-1.10-AmigaOS.lha; ISO 9660, Rock Ridge, Joliet, Mac HFS;
freely distributable for non-commercial use):
  L:cdrom-handler                  the CDVDFS handler with an entry hunk in front (entryhunk.py:
                                   the archive's first hunk begins with its $VER string, not code)
  DEVS:DOSDrivers/CD0 (+ CD0.info) the archive's CD0 entry (CDVDFS.guide) with Device/Unit for
                                   macscsi.device and the Control options below
Control (CDVDFS devsupp.c Get_Startup): R = Rock Ridge, J = Joliet, ML = lower case for all-upper-case
ISO names, MI = Mac character set to ISO-Latin-1 in HFS names. Media changes: TD_CHANGENUM polled every
3 s (the default); not SI=-1 (TD_ADDCHANGEINT): CDVDFS 1.10 builds its change interrupt with the AROS
compat macros of src/compat.h, which take the is_Data argument from the stack instead of A1, so the
interrupt signals a garbage task pointer.
--system: the CD filesystem of the installed system instead: L:CacheCDFS (OS 3.5/3.9, Elaborate Bytes)
if present, else L:CDFileSystem (Workbench 3.1, ISO 9660 only); the values of the system's own entry
SYS:Storage/DOSDrivers/CD0 (CD0 40.6; Device and Unit come from its icon's tooltypes there) with
FileSystem = that handler, Device = macscsi.device, Unit = 7, Activate = 1. CacheCDFS needs a Control
field (template DC/N/K/A,LC/N/K/A,MD/N/K/A,...; without one it reads through a null BSTR and faults):
"MD=0 LC=1 DC=8" as in the OS 3.5 CD0 entry; and StackSize = 8192: with the 1000 bytes of the 3.1 entry
CacheCDFS 42.19 overflows its stack while mounting a disc (access fault in dos.library seen).
Activate = 1 starts the handler at mount, so a disc in the drive shows up on Workbench at boot. Without
a CD-ROM drive unit 7 opens as an empty drive: CD0: is mounted but holds no volume.
CD0.info = the disk's own DEVS:DOSDrivers/PIPE.info without tooltypes.
Usage: python3 -I install.py work/test.hdf   (CDVDFS_LHA = the Aminet archive)"""
import os, shutil, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
LHA = os.environ.get('CDVDFS_LHA', '/Volumes/osport/resources/os/install/amigaos/aminet/CDVDFS-1.10-AmigaOS.lha')
XDF = os.environ.get('XDFTOOL', '/Volumes/osport/common/venv/bin/xdftool')
ICONTOOL = os.environ.get('ICONTOOL', '/Volumes/osport/common/venv/bin/icontool')

CDVDFS_CD0 = [('FileSystem', 'L:cdrom-handler'), ('Device', 'macscsi.device'), ('Unit', '7'), ('Flags', '0'),
              ('Surfaces', '1'), ('BlocksPerTrack', '1'), ('Reserved', '0'), ('LowCyl', '0'), ('HighCyl', '0'),
              ('Buffers', '5'), ('BufMemType', '0'), ('StackSize', '10000'), ('Priority', '5'), ('GlobVec', '-1'),
              ('DosType', '0x43444653'), ('Control', '"R J ML MI"'), ('Activate', '1')]

def entry_text(pairs):
    w = max(len(k) for k, _ in pairs)
    return ''.join('%s = %s\n' % (k.ljust(w), v) for k, v in pairs).encode()

def strip_comments(text):
    """Mount entry without /* */ comments: the keyword = value lines"""
    out, i = [], 0
    while True:
        j = text.find('/*', i)
        if j < 0: out.append(text[i:]); break
        out.append(text[i:j]); k = text.find('*/', j + 2); i = len(text) if k < 0 else k + 2
    pairs = []
    for line in ''.join(out).splitlines():
        if '=' in line:
            k, v = line.split('=', 1)
            if k.strip(): pairs.append((k.strip(), v.strip()))
    return pairs

def main():
    hdf = sys.argv[1]
    system = '--system' in sys.argv[2:]
    t = tempfile.mkdtemp(prefix='cdfsinst')
    def x(*a, ok=False):
        r = subprocess.run([XDF, hdf] + list(a), capture_output=True, text=True)
        if r.returncode and not ok: sys.exit('xdftool %s: %s%s' % (' '.join(a), r.stdout, r.stderr))
        return r.returncode == 0
    def put(src, dst):
        x('delete', dst, ok=True); x('write', src, dst); print('  %s' % dst)
    def tmp(name, data):
        p = os.path.join(t, name); open(p, 'wb').write(data); return p
    icon_src = os.path.join(t, 'icon.info')
    if not x('read', 'DEVS/DOSDrivers/PIPE.info', icon_src, ok=True):
        sys.exit('no DEVS/DOSDrivers/PIPE.info on %s (icon template)' % hdf)
    subprocess.run([ICONTOOL, '--delete', 'ACTIVATE', icon_src], check=True, capture_output=True)
    if system:
        fs = next((f for f in ('L/CacheCDFS', 'L/CDFileSystem') if x('list', f, ok=True)), None)
        src = os.path.join(t, 'CD0.sys')
        if not fs or not x('read', 'Storage/DOSDrivers/CD0', src, ok=True):
            sys.exit('no L:CacheCDFS or L:CDFileSystem with Storage/DOSDrivers/CD0 on %s' % hdf)
        pairs = [(k, v) for k, v in strip_comments(open(src, 'rb').read().decode('latin-1'))
                 if k.lower() not in ('device', 'unit', 'activate', 'mount')]
        pairs = [(k, 'L:' + fs[2:] if k.lower() == 'filesystem' else v) for k, v in pairs]
        if fs == 'L/CacheCDFS':
            pairs = [(k, '8192' if k.lower() == 'stacksize' else v) for k, v in pairs]
            if not any(k.lower() == 'control' for k, _ in pairs):
                pairs.append(('Control', '"MD=0 LC=1 DC=8"'))
        pairs += [('Device', 'macscsi.device'), ('Unit', '7'), ('Activate', '1')]
        print('system CD filesystem %s:' % fs)
    else:
        d = os.path.join(t, 'x'); os.mkdir(d)
        subprocess.run(['lha', '-xqw=' + d, LHA], check=True)
        h = os.path.join(d, 'CDVDFS/l/cdrom-handler')
        raw = open(h, 'rb').read()
        if raw[0x28:0x3B] != b'\0$VER: CDVDFS 1.10 ' or raw[0x4A:0x4E] != bytes.fromhex('2f380004'):
            sys.exit('%s: not the CDVDFS 1.10 handler entryhunk.py is made for' % h)
        subprocess.run([sys.executable, '-I', os.path.join(HERE, 'entryhunk.py'), h, h + '.entry', '22'], check=True)
        put(h + '.entry', 'L/cdrom-handler')
        pairs = CDVDFS_CD0
        print('CDVDFS 1.10:')
    put(tmp('CD0', entry_text(pairs)), 'DEVS/DOSDrivers/CD0')
    put(icon_src, 'DEVS/DOSDrivers/CD0.info')
    shutil.rmtree(t)

main()
