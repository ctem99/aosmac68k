#!/usr/bin/env python3
"""install.py <hdf> [--cdvdfs | --system]: CD-ROM and Mac HFS filesystems on an AmigaOS volume image.
Mount entries in DEVS:DOSDrivers, which the stock Startup-Sequence mounts at every boot
(C:Mount DEVS:DOSDrivers/~(#?.info)); Activate = 1 starts each handler at mount, so a volume shows up
on Workbench at boot. Icons: the disk's own DEVS:DOSDrivers/PIPE.info without tooltypes.

macscsi.device units (cart/scsi.c): 7 = the first CD-ROM drive, 8..15 = Mac partition units (the
k-th HFS volume found at boot: Apple_HFS partitions of the partition maps in SCSI ID order, then bare
HFS disks); a unit without a drive or volume opens as an empty drive, so its entry stays empty and
silent.

Handler: AmiCDROM 1.15 (Frank Munkert, Aminet disk/cdrom/AmiCDROM-1.15.lha; ISO 9660, Rock Ridge, Mac
HFS; freely distributable for non-commercial use) as L:cdrom-handler, unchanged. Startup options
(AmiCDROM.guide, "THE 'STARTUP' FIELD"): T = trackdisk calls (CMD_READ, TD_CHANGENUM) instead of
SCSI-direct, F = buffers in fast memory, ML = lower case for all-upper-case ISO names, R = Rock Ridge
names, MI = Mac character set to ISO-Latin-1 in HFS names, HF = HFS before ISO 9660.
  CD0:        unit 7, "T F ML R MI"
  MAC0..MAC3: units 8..11, "T F MI HF" (read only; HFS, not HFS+)
No free read/write HFS filesystem for AmigaOS 3.x is on Aminet (xfs 2.17 reads Mac disks only,
CrossMAC and MaxDOS are commercial), so Mac volumes are read only.

--cdvdfs: CD0 with CDVDFS 1.10 instead (Aminet disk/cdrom/CDVDFS-1.10-AmigaOS.lha, a fork of AmiCDROM)
for Joliet names; L:CDVDFS-handler with an entry hunk in front (entryhunk.py: the archive's first hunk
begins with its $VER string). Control "R J ML". Not the default: on HFS discs (and Mac partition
units) its HFS code hangs or crashes the system (seen with Dir/List in qemu), and its media change
interrupt (SI=-1) takes is_Data from the stack (src/compat.h AROS macros), so it polls (3 s).
--system: CD0 with the CD filesystem of the installed system: L:CacheCDFS (OS 3.5/3.9, Elaborate
Bytes) if present, else L:CDFileSystem (Workbench 3.1, ISO 9660 only); the values of the system's
SYS:Storage/DOSDrivers/CD0 (CD0 40.6; Device and Unit come from its icon's tooltypes there) with
FileSystem = that handler, Device = macscsi.device, Unit = 7, Activate = 1. CacheCDFS also needs a
Control field (template DC/N/K/A,LC/N/K/A,MD/N/K/A,...; without one it reads through a null BSTR and
faults): "MD=0 LC=1 DC=8" as in the OS 3.5 CD0 entry; and StackSize = 8192: with the 1000 bytes of the
3.1 entry CacheCDFS 42.19 overflows its stack while mounting a disc (access fault in dos.library seen).
Usage: python3 -I install.py work/test.hdf   (AMICDROM_LHA, CDVDFS_LHA = the Aminet archives)"""
import os, shutil, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
AMINET = '/Volumes/osport/resources/os/install/amigaos/aminet/'
AMICDROM_LHA = os.environ.get('AMICDROM_LHA', AMINET + 'AmiCDROM-1.15.lha')
CDVDFS_LHA = os.environ.get('CDVDFS_LHA', AMINET + 'CDVDFS-1.10-AmigaOS.lha')
XDF = os.environ.get('XDFTOOL', '/Volumes/osport/common/venv/bin/xdftool')
ICONTOOL = os.environ.get('ICONTOOL', '/Volumes/osport/common/venv/bin/icontool')

def amicdrom(unit, opts):
    return [('Handler', 'L:cdrom-handler'), ('StackSize', '10000'), ('Priority', '5'), ('GlobVec', '-1'),
            ('Activate', '1'), ('Startup', '"DEVICE=macscsi.device UNIT=%d %s"' % (unit, opts))]

CDVDFS_CD0 = [('FileSystem', 'L:CDVDFS-handler'), ('Device', 'macscsi.device'), ('Unit', '7'), ('Flags', '0'),
              ('Surfaces', '1'), ('BlocksPerTrack', '1'), ('Reserved', '0'), ('LowCyl', '0'), ('HighCyl', '0'),
              ('Buffers', '5'), ('BufMemType', '0'), ('StackSize', '10000'), ('Priority', '5'), ('GlobVec', '-1'),
              ('DosType', '0x43444653'), ('Control', '"R J ML"'), ('Activate', '1')]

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
    mode = 'cdvdfs' if '--cdvdfs' in sys.argv[2:] else 'system' if '--system' in sys.argv[2:] else 'amicdrom'
    t = tempfile.mkdtemp(prefix='cdfsinst')
    def x(*a, ok=False):
        r = subprocess.run([XDF, hdf] + list(a), capture_output=True, text=True)
        if r.returncode and not ok: sys.exit('xdftool %s: %s%s' % (' '.join(a), r.stdout, r.stderr))
        return r.returncode == 0
    def put(src, dst):
        x('delete', dst, ok=True); x('write', src, dst); print('  %s' % dst)
    def tmp(name, data):
        p = os.path.join(t, name); open(p, 'wb').write(data); return p
    def unpack(lha):
        d = tempfile.mkdtemp(dir=t)
        subprocess.run(['lha', '-xqw=' + d, lha], check=True)
        return d
    icon = os.path.join(t, 'icon.info')
    if not x('read', 'DEVS/DOSDrivers/PIPE.info', icon, ok=True):
        sys.exit('no DEVS/DOSDrivers/PIPE.info on %s (icon template)' % hdf)
    subprocess.run([ICONTOOL, '--delete', 'ACTIVATE', icon], check=True, capture_output=True)
    print('AmiCDROM 1.15:')
    put(os.path.join(unpack(AMICDROM_LHA), 'AmiCDROM/l/cdrom-handler'), 'L/cdrom-handler')
    if mode == 'system':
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
        print('CD0: system CD filesystem %s' % fs)
    elif mode == 'cdvdfs':
        h = os.path.join(unpack(CDVDFS_LHA), 'CDVDFS/l/cdrom-handler')
        raw = open(h, 'rb').read()
        if raw[0x28:0x3B] != b'\0$VER: CDVDFS 1.10 ' or raw[0x4A:0x4E] != bytes.fromhex('2f380004'):
            sys.exit('%s: not the CDVDFS 1.10 handler entryhunk.py is made for' % h)
        subprocess.run([sys.executable, '-I', os.path.join(HERE, 'entryhunk.py'), h, h + '.entry', '22'], check=True)
        put(h + '.entry', 'L/CDVDFS-handler')
        pairs = CDVDFS_CD0
        print('CD0: CDVDFS 1.10')
    else:
        pairs = amicdrom(7, 'T F ML R MI')
    put(tmp('CD0', entry_text(pairs)), 'DEVS/DOSDrivers/CD0')
    put(icon, 'DEVS/DOSDrivers/CD0.info')
    for k in range(4):
        put(tmp('MAC%d' % k, entry_text(amicdrom(8 + k, 'T F MI HF'))), 'DEVS/DOSDrivers/MAC%d' % k)
        put(icon, 'DEVS/DOSDrivers/MAC%d.info' % k)
    shutil.rmtree(t)

main()
