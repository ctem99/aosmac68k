#!/usr/bin/env python3
"""whdload.py <hdf>: set the WHDLoad options the cartridge needs in S:WHDLoad.prefs of an AmigaOS volume
image (WHDLoad reads that file at every start; CLI arguments and tool types still override it).
  NoMMU      WHDLoad leaves the MMU as it finds it: the cartridge's translation tables carry the
             custom-chip and CIA write trap (cart/chip.c); WHDLoad's own tables would map those
             pages as plain memory.
  NoVBRMove  the installed program runs with VBR 0, on the vector table at address 0, whose
             access fault, trace and Mac interrupt slots the cartridge guards (cart/vbr.c); with a
             vector table of WHDLoad's own, the Mac interrupts went through it to the program's
             vectors before the program had set them.
A commented-out option (";NoMMU") is switched on in place; a missing one is added at the end; a
missing file is created. Other lines stay as they are.
Usage: python3 -I whdload.py work/games.hdf"""
import os, subprocess, sys, tempfile

XDF = os.environ.get('XDFTOOL', '/Volumes/osport/common/venv/bin/xdftool')
PREFS = 'S/WHDLoad.prefs'
OPTIONS = ('NoMMU', 'NoVBRMove')


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__.split('\n')[-1])
    hdf = sys.argv[1]
    t = tempfile.mkdtemp(prefix='whdprefs')
    local = os.path.join(t, 'WHDLoad.prefs')
    r = subprocess.run([XDF, hdf, 'read', PREFS, local], capture_output=True, text=True)
    lines = open(local, 'rb').read().decode('latin-1').split('\n') if r.returncode == 0 and os.path.exists(local) else None
    if lines is None:
        lines = ['; global configuration file for WHDLoad, searched as "S:whdload.prefs"', '']
        print('%s: not on the volume, created' % PREFS)
    if lines and lines[-1] == '':
        lines.pop()
    for opt in OPTIONS:
        state = None
        for i, l in enumerate(lines):
            word = l.strip().split(';')[0].split()
            if word and word[0].lower() == opt.lower():
                state = 'set'
                break
            bare = l.strip().lstrip(';').split()
            if l.strip().startswith(';') and bare and bare[0].lower() == opt.lower():
                lines[i] = l.replace(';', '', 1)
                state = 'switched on'
                break
        if state is None:
            lines.append(opt)
            state = 'added'
        print('  %s: %s' % (opt, state))
    open(local, 'wb').write(('\n'.join(lines) + '\n').encode('latin-1'))
    subprocess.run([XDF, hdf, 'delete', PREFS], capture_output=True)
    r = subprocess.run([XDF, hdf, 'write', local, PREFS], capture_output=True, text=True)
    if r.returncode:
        sys.exit('Not written: %s (xdftool: %s%s)' % (PREFS, r.stdout, r.stderr))
    print('%s written' % PREFS)


main()
