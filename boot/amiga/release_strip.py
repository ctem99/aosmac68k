#!/usr/bin/env python3
"""release_strip.py <hdf>: remove the comment lines the install scripts write into AmigaDOS scripts and
configuration files on a volume image (xdftool), for a release image without working names:
  AmiTCP/bin/startnet, AmiTCP/db/netdb-myhost, AmiTCP/db/static-net   every line starting with ";"
                                                                    (net/install.py STARTNET and its db files)
  AmiTCP/db/interfaces             the "#" line above the "dayna" entry (net/install.py)
  S/User-Startup                   the ";BEGIN"/";END" marker lines of the network block (net/install.py
                                   MARK_B, MARK_E); the block itself stays
The commands are left as they are. A file missing on the volume is skipped. After this, net/install.py no
longer finds its block in S:User-Startup, so it is to be run on the volume before this script, not after.
Usage: python3 -I amiga/release_strip.py work/test.hdf"""
import os, platform, subprocess, sys, tempfile

VENV = '/Volumes/osport/common/venv' + ('-arm64' if platform.machine() == 'arm64' else '')  # this host's amitools
XDF = os.environ.get('XDFTOOL', VENV + '/bin/xdftool')
MARKS = (';BEGIN aosmac68k-net', ';END aosmac68k-net')


def all_comments(lines):
    return [l for l in lines if not l.lstrip().startswith(';')]


def interfaces(lines):
    out = []
    for i, l in enumerate(lines):
        nxt = lines[i + 1] if i + 1 < len(lines) else ''
        if l.startswith('#') and nxt.startswith('dayna '): continue
        out.append(l)
    return out


def user_startup(lines):
    return [l for l in lines if not l.startswith(MARKS)]


FILES = (('AmiTCP/bin/startnet', all_comments), ('AmiTCP/db/netdb-myhost', all_comments),
         ('AmiTCP/db/static-net', all_comments), ('AmiTCP/db/interfaces', interfaces),
         ('S/User-Startup', user_startup))


def main():
    if len(sys.argv) != 2: sys.exit(__doc__.split('\n')[-1])
    hdf = sys.argv[1]
    with tempfile.TemporaryDirectory() as t:
        for path, rule in FILES:
            local = os.path.join(t, os.path.basename(path))
            r = subprocess.run([XDF, hdf, 'read', path, local], capture_output=True, text=True)
            if r.returncode or not os.path.exists(local):
                print('  %s: not on the volume' % path); continue
            text = open(local, 'rb').read().decode('latin-1')
            lines = text.split('\n')
            new = rule(lines)
            if new == lines:
                print('  %s: unchanged' % path); continue
            open(local, 'wb').write('\n'.join(new).encode('latin-1'))
            subprocess.run([XDF, hdf, 'delete', path], capture_output=True)
            r = subprocess.run([XDF, hdf, 'write', local, path], capture_output=True, text=True)
            if r.returncode: sys.exit('Not written: %s (xdftool: %s%s)' % (path, r.stdout, r.stderr))
            print('  %s: %d lines removed' % (path, len(lines) - len(new)))


main()
