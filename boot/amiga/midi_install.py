#!/usr/bin/env python3
"""midi_install.py <hdf> [--camd LHA]: CAMD MIDI support on an AmigaOS volume image (xdftool).
  LIBS:camd.library      camd.library 40.5 (Aminet mus/midi/camd40, camd40/camd.library), unchanged
  DEVS:Midi/macmidi      the CAMD driver for MIDI interfaces on the Mac serial ports (../out/macmidi:
                         make macmidi; amiga/macmidi.c)
camd.library loads every driver in DEVS:Midi when it is first opened. Programs then link to the
clusters macmidi.out.<n> and macmidi.in.<n> (ports: amiga/macmidi.c). The interface needs a MIDI Clock
for its serial port (Early Startup Control ▸ Serial Options).
Usage: python3 -I amiga/midi_install.py work/test.hdf   (CAMD_LHA = the Aminet archive)"""
import argparse, os, platform, shutil, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
AMINET = '/Volumes/osport/resources/soft/amigaos/m68k/aminet/'
VENV = '/Volumes/osport/common/venv' + ('-arm64' if platform.machine() == 'arm64' else '')  # this host's amitools
XDF = os.environ.get('XDFTOOL', VENV + '/bin/xdftool')
LHA = os.environ.get('LHA', 'lha')

def xdf(hdf, *a, check=True):
    r = subprocess.run([XDF, hdf] + list(a), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if check and r.returncode: sys.exit('Not done: xdftool %s (%s)' % (' '.join(a), r.stdout.strip()))
    return r

def main():
    ap = argparse.ArgumentParser(description='Installs camd.library and the macmidi CAMD driver on a volume image.')
    ap.add_argument('hdf')
    ap.add_argument('--camd', default=os.environ.get('CAMD_LHA', AMINET + 'camd40.lha'))
    a = ap.parse_args()
    drv = os.path.join(HERE, '..', 'out', 'macmidi')
    if not os.path.exists(drv): sys.exit('Not found: %s (make macmidi)' % drv)
    if not os.path.exists(a.camd): sys.exit('Not found: %s (Aminet mus/midi/camd40.lha)' % a.camd)
    t = tempfile.mkdtemp(prefix='camd')
    try:
        r = subprocess.run([LHA, 'xqw=' + t, os.path.abspath(a.camd)], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        lib = os.path.join(t, 'camd40', 'camd.library')
        if r.returncode or not os.path.exists(lib): sys.exit('Not extracted: camd40/camd.library from %s (%s)' % (a.camd, r.stdout.strip()))
        xdf(a.hdf, 'write', lib, 'Libs/camd.library')
        xdf(a.hdf, 'makedir', 'Devs/Midi', check=False)
        xdf(a.hdf, 'write', drv, 'Devs/Midi/macmidi')
    finally:
        shutil.rmtree(t, ignore_errors=True)
    print('camd.library and Devs/Midi/macmidi written to %s' % a.hdf)

main()
