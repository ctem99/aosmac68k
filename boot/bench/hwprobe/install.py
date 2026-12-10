#!/usr/bin/env python3
"""install.py <hdf>: put the hardware probe on an AmigaOS volume image as C:HWProbe (docs/diagnostics.md "Hardware
probe") and the line "HWProbe VALIDATE PENDING" into S:User-Startup (docs/diagnostics.md "Full check": it runs
the Full Check's AmigaOS part only after the Mac part of the same Mac startup, and does nothing
otherwise; added once). The reports go to S:Probe/, which the program creates when it first writes one.
Usage: python3 -I bench/hwprobe/install.py work/test.hdf   (needs out/hwp/HWProbe: make hwprobe)
XDFTOOL = the amitools xdftool to use."""
import os, platform, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
PROG = os.path.join(HERE, '..', '..', 'out', 'hwp', 'HWProbe')
VENV = '/Volumes/osport/common/venv' + ('-arm64' if platform.machine() == 'arm64' else '')  # this host's amitools
XDF = os.environ.get('XDFTOOL', VENV + '/bin/xdftool')
LINE = 'C:HWProbe VALIDATE PENDING'


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    hdf = sys.argv[1]
    if not os.path.exists(PROG):
        sys.exit('Not installed: %s (out/hwp/HWProbe not built: make hwprobe)' % hdf)
    subprocess.run([XDF, hdf, 'delete', 'c/HWProbe'], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    r = subprocess.run([XDF, hdf, 'write', PROG, 'c/HWProbe'], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if r.returncode:
        sys.exit('Not installed: C:HWProbe on %s (%s)' % (hdf, r.stdout.strip()))
    with tempfile.TemporaryDirectory() as td:
        us = os.path.join(td, 'User-Startup')
        old = ''
        if subprocess.run([XDF, hdf, 'read', 's/User-Startup', us], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode == 0:
            old = open(us, 'rb').read().decode('latin-1')
        if LINE not in old:
            with open(us, 'wb') as f: f.write((old + ('' if not old or old.endswith('\n') else '\n') + LINE + '\n').encode('latin-1'))
            subprocess.run([XDF, hdf, 'delete', 's/User-Startup'], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            r = subprocess.run([XDF, hdf, 'write', us, 's/User-Startup'], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
            if r.returncode:
                sys.exit('Not written: S:User-Startup on %s (%s)' % (hdf, r.stdout.strip()))
    print('Installed: C:HWProbe on %s (%d bytes), S:User-Startup runs "%s"' % (hdf, os.path.getsize(PROG), LINE))


main()
