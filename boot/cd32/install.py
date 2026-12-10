#!/usr/bin/env python3
"""install.py <hdf>: put the CD32 parts on an AmigaOS volume image, for CD32 programs run from a disc in
the first CD-ROM drive (macscsi.device unit 7, mounted as CD0: by cdfs/install.py):
  DEVS:cd.device             out/cd32/cd.device (CD32 cd.device commands on macscsi.device)
  LIBS:freeanim.library      out/cd32/freeanim.library (the CD32 library with no functions)
  C:cdtest                   out/cdtest (cd.device check on the serial console)
LIBS:lowlevel.library and LIBS:nonvolatile.library come with Workbench 3.1; their presence is reported.
Usage: python3 -I cd32/install.py work/wb.hdf"""
import os, platform, subprocess, sys

VENV = '/Volumes/osport/common/venv' + ('-arm64' if platform.machine() == 'arm64' else '')  # this host's amitools
XDF = os.environ.get('XDFTOOL', VENV + '/bin/xdftool')
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'out')
FILES = (('cd32/cd.device', 'DEVS/cd.device'), ('cd32/freeanim.library', 'LIBS/freeanim.library'), ('cdtest', 'C/cdtest'))


def main():
    if len(sys.argv) != 2: sys.exit(__doc__.split('\n')[-1])
    hdf = sys.argv[1]
    for src, dst in FILES:
        p = os.path.join(OUT, src)
        if not os.path.exists(p): sys.exit('Not installed: %s (not built: make cd32)' % dst)
        subprocess.run([XDF, hdf, 'delete', dst], capture_output=True)
        r = subprocess.run([XDF, hdf, 'write', p, dst], capture_output=True, text=True)
        if r.returncode: sys.exit('Not written: %s (xdftool: %s%s)' % (dst, r.stdout, r.stderr))
        print('%s: %d bytes' % (dst, os.path.getsize(p)))
    r = subprocess.run([XDF, hdf, 'list', 'LIBS'], capture_output=True, text=True)
    if r.returncode: sys.exit('Not read: LIBS (xdftool: %s%s)' % (r.stdout, r.stderr))
    have = r.stdout.lower()
    for lib in ('lowlevel.library', 'nonvolatile.library'):
        print('LIBS/%s: %s' % (lib, 'present' if lib in have else 'missing (from the Workbench 3.1 disks)'))


main()
