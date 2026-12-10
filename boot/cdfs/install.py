#!/usr/bin/env python3
"""install.py <hdf> [--write] [--handler <file>] [--amicdrom]: the filesystem for CD-ROMs and Mac volumes
on an AmigaOS volume image. Mount entries in DEVS:DOSDrivers, which the stock Startup-Sequence mounts at
every boot (C:Mount DEVS:DOSDrivers/~(#?.info)); Activate = 1 starts each handler at mount, so a volume
shows up on Workbench at boot. Icons: the disk's own DEVS:DOSDrivers/PIPE.info without tooltypes.

macscsi.device units (cart/scsi.c): 7 = the first CD-ROM drive, 8..15 = Mac partition units (the k-th HFS
or HFS+ volume found at boot: partitions of the partition maps in SCSI ID order, then bare volumes); a unit
without a drive or volume opens as an empty drive, so its entry stays empty and silent.

Handler: L:MacFileSystem (macfs/, built by "make macfs"; --handler names another build's file): ISO 9660
with Rock Ridge and Joliet, HFS and HFS+. Options in the Control field (macfs/macfs.h):
  CD0:        unit 7, "LOWER" (plain ISO 9660 names in lower case; ISO 9660 before HFS on a hybrid disc)
  MAC0..MAC3: units 8..11, "HFSFIRST"; with --write "HFSFIRST WRITE": HFS volumes take writes
Without --write every volume is read only.

--amicdrom: AmiCDROM 1.15 instead (Frank Munkert, Aminet disk/cdrom/AmiCDROM-1.15.lha) as L:cdrom-handler,
for comparison: CD0 "T F ML R MI", MAC0..MAC3 "T F MI HF" (ISO 9660, Rock Ridge, HFS; read only).
Usage: python3 -I install.py work/test.hdf"""
import os, platform, shutil, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
AMINET = '/Volumes/osport/resources/soft/amigaos/m68k/aminet/'
AMICDROM_LHA = os.environ.get('AMICDROM_LHA', AMINET + 'AmiCDROM-1.15.lha')
VENV = '/Volumes/osport/common/venv' + ('-arm64' if platform.machine() == 'arm64' else '')  # this host's amitools
XDF = os.environ.get('XDFTOOL', VENV + '/bin/xdftool')
ICONTOOL = os.environ.get('ICONTOOL', VENV + '/bin/icontool')
HANDLER = os.path.join(os.path.dirname(HERE), 'out', 'macfs', 'MacFileSystem')

def amicdrom(unit, opts):
    return [('Handler', 'L:cdrom-handler'), ('StackSize', '10000'), ('Priority', '5'), ('GlobVec', '-1'),
            ('Activate', '1'), ('Startup', '"DEVICE=macscsi.device UNIT=%d %s"' % (unit, opts))]

def macfs(unit, control):
    """Mount entry of a filesystem on a device (dos/filehandler.h DosEnvec); the geometry fields are not used"""
    return [('FileSystem', 'L:MacFileSystem'), ('Device', 'macscsi.device'), ('Unit', str(unit)), ('Flags', '0'),
            ('Surfaces', '1'), ('BlocksPerTrack', '1'), ('Reserved', '0'), ('LowCyl', '0'), ('HighCyl', '0'),
            ('Buffers', '5'), ('BufMemType', '0'), ('StackSize', '8192'), ('Priority', '5'), ('GlobVec', '-1'),
            ('DosType', '0x4D414300'), ('Control', '"%s"' % control), ('Activate', '1')]

def entry_text(pairs):
    w = max(len(k) for k, _ in pairs)
    return ''.join('%s = %s\n' % (k.ljust(w), v) for k, v in pairs).encode()

def main():
    argv = sys.argv[1:]
    if not argv or argv[0].startswith('-'): sys.exit(__doc__)
    hdf = argv[0]
    handler = argv[argv.index('--handler') + 1] if '--handler' in argv else HANDLER
    write, old = '--write' in argv, '--amicdrom' in argv
    t = tempfile.mkdtemp(prefix='cdfsinst')
    def x(*a, ok=False):
        r = subprocess.run([XDF, hdf] + list(a), capture_output=True, text=True)
        if r.returncode and not ok: sys.exit('Not completed: xdftool %s (%s%s)' % (' '.join(a), r.stdout, r.stderr))
        return r.returncode == 0
    def put(src, dst):
        x('delete', dst, ok=True); x('write', src, dst); print('  %s' % dst)
    def tmp(name, data):
        p = os.path.join(t, name); open(p, 'wb').write(data); return p
    icon = os.path.join(t, 'icon.info')
    if not x('read', 'DEVS/DOSDrivers/PIPE.info', icon, ok=True):
        sys.exit('Not found: DEVS/DOSDrivers/PIPE.info on %s (icon template)' % hdf)
    subprocess.run([ICONTOOL, '--delete', 'ACTIVATE', icon], check=True, capture_output=True)
    if old:
        d = tempfile.mkdtemp(dir=t)
        subprocess.run(['lha', '-xqw=' + d, AMICDROM_LHA], check=True)
        print('AmiCDROM 1.15:')
        put(os.path.join(d, 'AmiCDROM/l/cdrom-handler'), 'L/cdrom-handler')
        entries = [('CD0', amicdrom(7, 'T F ML R MI'))] + [('MAC%d' % k, amicdrom(8 + k, 'T F MI HF')) for k in range(4)]
    else:
        if not os.path.exists(handler): sys.exit('Not found: %s (make macfs)' % handler)
        print('MacFileSystem%s:' % (', HFS volumes writable' if write else ''))
        put(handler, 'L/MacFileSystem')
        mac = 'HFSFIRST WRITE' if write else 'HFSFIRST'
        entries = [('CD0', macfs(7, 'LOWER'))] + [('MAC%d' % k, macfs(8 + k, mac)) for k in range(4)]
    for name, pairs in entries:
        put(tmp(name, entry_text(pairs)), 'DEVS/DOSDrivers/' + name)
        put(icon, 'DEVS/DOSDrivers/%s.info' % name)
    shutil.rmtree(t)

main()
