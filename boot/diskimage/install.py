#!/usr/bin/env python3
"""install.py <hdf>: diskimage.device 52.35 (Fredrik Wikstrom, Aminet disk/misc/diskimage.m68k-aos.tar.bz2;
68020+, OS 3.0+) on an AmigaOS volume image, so that .adf/.hdf/.iso files on any mounted
volume can be used as drives:
  DEVS:diskimage.device, DEVS:DiskImage/<plugins>   the device and its format plugins (ADF, HDF and ISO
                                                    need none; DMS, NRG, CUE, ... use them)
  LIBS:z.library, LIBS:bzip2.library                compressed images (.adz, .gz, .bz2)
  C:MountDiskImage, C:MountHDF                      insert/eject an image; mount a single-partition .hdf
  DEVS:DOSDrivers/IDF0 (+ .info)                    unit 0: floppy-sized images (.adf), FFS
  DEVS:DOSDrivers/ICD0 (+ .info)                    unit 4: CD images (.iso), the filesystem of
                                                    cdfs/install.py (L:MacFileSystem; if that is
                                                    missing, L:cdrom-handler, L:CacheCDFS or
                                                    L:CDFileSystem)
Not installed: DiskImageGUI (needs ReAction/ClassAct, screennotify.library, titlebar.image), the
ENVARC:DiskImage unit prefs and the DMG plugin's expat.library.
The archive's IDF0/ICD0 entries take Device and Unit from their icons' tooltypes; here they are lines of
the entries, and the icons are the disk's own DEVS:DOSDrivers/PIPE.info without tooltypes. Both entries
are mounted at boot (Activate = 1) and stay empty until an image is inserted:
  MountDiskImage DRIVE IDF0: Work:Games/disk.adf
  MountDiskImage UNIT 4 Work:CDs/disc.iso      (DRIVE ICD0: answers "device not found": MountDiskImage
                                                asks the handler for ACTION_GET_DISK_FSSM / its FSSM)
  MountHDF UNIT 8 HDF Work:Images/partition.hdf
  MountDiskImage DRIVE IDF0: EJECT
Usage: python3 -I install.py work/test.hdf   (DISKIMAGE_TBZ = the Aminet archive)"""
import os, platform, shutil, subprocess, sys, tarfile, tempfile

TBZ = os.environ.get('DISKIMAGE_TBZ', '/Volumes/osport/resources/soft/amigaos/m68k/aminet/diskimage.m68k-aos.tar.bz2')
VENV = '/Volumes/osport/common/venv' + ('-arm64' if platform.machine() == 'arm64' else '')  # this host's amitools
XDF = os.environ.get('XDFTOOL', VENV + '/bin/xdftool')
ICONTOOL = os.environ.get('ICONTOOL', VENV + '/bin/icontool')

IDF0 = [('Device', 'diskimage.device'), ('Unit', '0'), ('Flags', '0'), ('Surfaces', '2'), ('BlocksPerTrack', '11'),
        ('Reserved', '2'), ('Mask', '0x7ffffffc'), ('MaxTransfer', '0x00200000'), ('Interleave', '0'),
        ('LowCyl', '0'), ('HighCyl', '79'), ('Buffers', '5'), ('BufMemType', '1'), ('StackSize', '4096'),
        ('Priority', '5'), ('GlobVec', '-1'), ('DosType', '0x444F5300'), ('Activate', '1')]

def icd0(fs):
    if fs == 'cdrom-handler':
        return [('Handler', 'L:cdrom-handler'), ('StackSize', '10000'), ('Priority', '5'), ('GlobVec', '-1'),
                ('Activate', '1'), ('Startup', '"DEVICE=diskimage.device UNIT=4 T F ML R MI"')]
    base = [('FileSystem', 'L:' + fs), ('Device', 'diskimage.device'), ('Unit', '4'), ('Flags', '0'),
            ('Surfaces', '1'), ('BlocksPerTrack', '1'), ('Reserved', '0'), ('LowCyl', '0'), ('HighCyl', '0'),
            ('Buffers', '5'), ('BufMemType', '0'), ('GlobVec', '-1'), ('Activate', '1')]
    if fs == 'MacFileSystem':
        return base + [('StackSize', '8192'), ('Priority', '5'), ('DosType', '0x4D414300'), ('Control', '"LOWER"')]
    if fs == 'CacheCDFS':
        return base + [('StackSize', '8192'), ('Priority', '10'), ('DosType', '0x43443031'), ('Control', '"MD=0 LC=1 DC=8"')]
    return base + [('StackSize', '4096'), ('Priority', '10'), ('DosType', '0x43443031')]

def entry_text(pairs):
    w = max(len(k) for k, _ in pairs)
    return ''.join('%s = %s\n' % (k.ljust(w), v) for k, v in pairs).encode()

def main():
    hdf = sys.argv[1]
    t = tempfile.mkdtemp(prefix='diinst')
    def x(*a, ok=False):
        r = subprocess.run([XDF, hdf] + list(a), capture_output=True, text=True)
        if r.returncode and not ok: sys.exit('xdftool %s: %s%s' % (' '.join(a), r.stdout, r.stderr))
        return r.returncode == 0
    def put(src, dst):
        x('delete', dst, ok=True); x('write', src, dst); print('  %s' % dst)
    def tmp(name, data):
        p = os.path.join(t, name); open(p, 'wb').write(data); return p
    d = os.path.join(t, 'x'); os.mkdir(d)
    with tarfile.open(TBZ) as tf:
        tf.extractall(d, filter='data')
    s = os.path.join(d, 'diskimage_device')
    icon = os.path.join(t, 'icon.info')
    if not x('read', 'DEVS/DOSDrivers/PIPE.info', icon, ok=True):
        sys.exit('no DEVS/DOSDrivers/PIPE.info on %s (icon template)' % hdf)
    subprocess.run([ICONTOOL, '--delete', 'ACTIVATE', icon], check=True, capture_output=True)
    put(os.path.join(s, 'Devs/diskimage.device'), 'DEVS/diskimage.device')
    x('makedir', 'DEVS/DiskImage', ok=True)
    for f in sorted(os.listdir(os.path.join(s, 'Devs/DiskImage'))):
        put(os.path.join(s, 'Devs/DiskImage', f), 'DEVS/DiskImage/' + f)
    for f in ('z.library', 'bzip2.library'):
        put(os.path.join(s, 'Libs', f), 'LIBS/' + f)
    for f in ('MountDiskImage', 'MountHDF'):
        put(os.path.join(s, 'C', f), 'C/' + f)
    put(tmp('IDF0', entry_text(IDF0)), 'DEVS/DOSDrivers/IDF0')
    put(icon, 'DEVS/DOSDrivers/IDF0.info')
    fs = next((f for f in ('MacFileSystem', 'cdrom-handler', 'CacheCDFS', 'CDFileSystem') if x('list', 'L/' + f, ok=True)), None)
    if fs:
        put(tmp('ICD0', entry_text(icd0(fs))), 'DEVS/DOSDrivers/ICD0')
        put(icon, 'DEVS/DOSDrivers/ICD0.info')
    else:
        print('  no CD filesystem in L: (cdfs/install.py), ICD0 not installed')
    shutil.rmtree(t)

main()
