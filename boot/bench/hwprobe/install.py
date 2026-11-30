#!/usr/bin/env python3
"""install.py <hdf>: put the hardware probe on an AmigaOS volume image as C:HWProbe (README.md "Hardware
probe"). Only the program is written: no script, no icon, no text file. The reports go to S:Probe/,
which the program creates when it first writes one.
Usage: python3 -I bench/hwprobe/install.py work/test.hdf   (needs out/hwp/HWProbe: make hwprobe)
XDFTOOL = the amitools xdftool to use."""
import os, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
PROG = os.path.join(HERE, '..', '..', 'out', 'hwp', 'HWProbe')
XDF = os.environ.get('XDFTOOL', '/Volumes/osport/common/venv/bin/xdftool')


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
    print('Installed: C:HWProbe on %s (%d bytes)' % (hdf, os.path.getsize(PROG)))


main()
