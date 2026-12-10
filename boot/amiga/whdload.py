#!/usr/bin/env python3
"""whdload.py <hdf>: set the WHDLoad options the cartridge needs on an AmigaOS volume image.
  NoMMU      WHDLoad leaves the MMU as it finds it: the cartridge's translation tables carry the
             custom-chip and CIA write trap (cart/chip.c); WHDLoad's own tables map those pages as
             plain memory. Set in S:WHDLoad.prefs (read at every WHDLoad start) and as a tool type.
  NoVBRMove  the installed program runs with VBR 0, on the vector table at address 0, whose access
             fault, trace and Mac interrupt slots the cartridge guards (cart/vbr.c); with WHDLoad's
             own vector table the Mac interrupts went through it to the program's vectors before
             the program had set them. WHDLoad 18.2 does not take this option from S:WHDLoad.prefs
             ("error parsing global configuration file"), so it goes into the tool types.
Tool types: every project icon on the volume whose default tool is WHDLoad gets both options (a
commented-out "(NoMMU)" style entry is left alone and the option added). S:WHDLoad.prefs: a
commented-out ";NoMMU" is switched on in place, a missing one added at the end, a missing file created.
Games started from a Shell need the options on the command line ("WHDLoad Game.slave NoVBRMove").
Icon layout: workbench/workbench.h DiskObject (78 bytes), OldDrawerData (56 bytes) for drawers, the
gadget images, default tool, tool types, tool window, DrawerData2 (revision 1 drawers), then
anything else (NewIcon/GlowIcon data) kept as it is.
Usage: python3 -I whdload.py work/games.hdf"""
import os, platform, struct, subprocess, sys, tempfile

VENV = '/Volumes/osport/common/venv' + ('-arm64' if platform.machine() == 'arm64' else '')  # this host's amitools
XDF = os.environ.get('XDFTOOL', VENV + '/bin/xdftool')
PREFS = 'S/WHDLoad.prefs'
TOOLTYPES = ('NoMMU', 'NoVBRMove')


def xdf(hdf, *cmds):
    """one xdftool run with several commands (separated by '+')"""
    args = []
    for c in cmds:
        if args: args.append('+')
        args += list(c)
    return subprocess.run([XDF, hdf] + args, capture_output=True, text=True)


def parse_icon(d):
    """(fields, end of the parsed part) or None; fields: offsets of default tool / tool types"""
    if len(d) < 78 or d[:2] != b'\xe3\x10': return None
    p = 78
    dtool, ttypes, drawer, toolwin = (struct.unpack_from('>I', d, o)[0] for o in (50, 54, 66, 70))
    if drawer: p += 56
    def image_end(q):
        w, h, depth = struct.unpack_from('>hhh', d, q + 4)
        return q + 20 + (((w + 15) // 16) * 2 * h * depth if struct.unpack_from('>I', d, q + 10)[0] else 0)
    render, select = struct.unpack_from('>II', d, 22)
    if render: p = image_end(p)
    if select: p = image_end(p)
    def string(q):
        n = struct.unpack_from('>I', d, q)[0]
        if q + 4 + n > len(d): raise ValueError('string past the end of the icon')
        return d[q + 4:q + 4 + n].split(b'\0')[0].decode('latin-1'), q + 4 + n
    tool = ''
    if dtool: tool, p = string(p)
    types, tstart = [], p
    if ttypes:
        n = struct.unpack_from('>I', d, p)[0] // 4 - 1
        p += 4
        for _ in range(n):
            s, p = string(p)
            types.append(s)
    return {'tool': tool, 'types': types, 'tstart': tstart, 'tend': p, 'had_types': bool(ttypes)}


def with_types(d, info, types):
    blob = struct.pack('>I', 4 * (len(types) + 1))
    for s in types:
        b = s.encode('latin-1') + b'\0'
        blob += struct.pack('>I', len(b)) + b
    out = bytearray(d[:info['tstart']]) + blob + d[info['tend']:]
    if not info['had_types']: struct.pack_into('>I', out, 54, 1)   # do_ToolTypes: present
    return bytes(out)


def walk(hdf):
    """every file path of the volume (xdftool list all: the volume line, then two spaces of indent
    per level)"""
    r = xdf(hdf, ('list', '', 'all'))
    stack, files = [], []
    for line in r.stdout.split('\n'):
        if not line.strip(): continue
        ind = (len(line) - len(line.lstrip(' '))) // 2
        name = line.strip().split('  ')[0].strip()
        kind = line[len(line) - len(line.lstrip(' ')) + len(name):].split()
        if kind and kind[0] == 'VOLUME': continue
        ind -= 1                                    # entries of the root are indented once
        del stack[ind:]
        path = '/'.join(stack + [name])
        if kind and kind[0] == 'DIR': stack.append(name)
        else: files.append(path)
    return files


def icons(hdf, t):
    paths = [p for p in walk(hdf) if p.lower().endswith('.info')]
    done = 0
    for i in range(0, len(paths), 40):
        part = paths[i:i + 40]
        xdf(hdf, *[('read', p, os.path.join(t, 'i%d' % (i + k))) for k, p in enumerate(part)])
        writes = []
        for k, p in enumerate(part):
            f = os.path.join(t, 'i%d' % (i + k))
            if not os.path.exists(f): continue
            d = open(f, 'rb').read()
            try:
                info = parse_icon(d)
            except (struct.error, ValueError):
                print('  %s: not read (icon layout outside workbench/workbench.h DiskObject)' % p)
                continue
            if not info or os.path.basename(info['tool'].replace(':', '/')).lower() != 'whdload': continue
            have = [s.split('=')[0].strip().lower() for s in info['types']]
            add = [o for o in TOOLTYPES if o.lower() not in have]
            if not add:
                print('  %s: set' % p)
                continue
            open(f, 'wb').write(with_types(d, info, add + info['types']))
            writes.append((p, f, add))
        if writes:
            r = xdf(hdf, *[c for p, f, a in writes for c in (('delete', p), ('write', f, p))])
            if r.returncode:
                sys.exit('Not written: tool types (xdftool: %s%s)' % (r.stdout, r.stderr))
            for p, f, a in writes:
                print('  %s: %s added' % (p, ', '.join(a)))
                done += 1
    return done


def prefs(hdf, t):
    local = os.path.join(t, 'WHDLoad.prefs')
    r = xdf(hdf, ('read', PREFS, local))
    lines = open(local, 'rb').read().decode('latin-1').split('\n') if r.returncode == 0 and os.path.exists(local) else None
    if lines is None:
        lines = ['; global configuration file for WHDLoad, searched as "S:whdload.prefs"', '']
        print('%s: not on the volume, created' % PREFS)
    if lines and lines[-1] == '': lines.pop()
    lines = [l for l in lines if l.strip().split(';')[0].strip().lower() != 'novbrmove']   # rejected there
    opt, state = 'NoMMU', None
    for i, l in enumerate(lines):
        word = l.strip().split(';')[0].split()
        if word and word[0].lower() == opt.lower():
            state = 'set'; break
        bare = l.strip().lstrip(';').split()
        if l.strip().startswith(';') and bare and bare[0].lower() == opt.lower():
            lines[i] = l.replace(';', '', 1); state = 'switched on'; break
    if state is None:
        lines.append(opt); state = 'added'
    open(local, 'wb').write(('\n'.join(lines) + '\n').encode('latin-1'))
    xdf(hdf, ('delete', PREFS))
    r = xdf(hdf, ('write', local, PREFS))
    if r.returncode: sys.exit('Not written: %s (xdftool: %s%s)' % (PREFS, r.stdout, r.stderr))
    print('%s: %s %s' % (PREFS, opt, state))


def main():
    if len(sys.argv) != 2: sys.exit(__doc__.split('\n')[-1])
    t = tempfile.mkdtemp(prefix='whdprefs')
    prefs(sys.argv[1], t)
    n = icons(sys.argv[1], t)
    print('WHDLoad icons changed: %d' % n)


main()
