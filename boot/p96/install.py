#!/usr/bin/env python3
"""install.py <hdf> [displayid-hex [depth [width height]]]: put Picasso96 2.0 + Mac.card on an AmigaOS volume image, the way
InstallPicasso96 (Picasso96 2.0) does for one board, and make Workbench use the card's mode.
  Libs/Picasso96/rtg.library, emulation.library, fastlayers.library, Mac.card; Libs/Picasso96API.library
  Devs/Monitors/Mac (+ .info: the installer's tooltypes, BOARDTYPE=Mac)   = the Picasso96 monitor driver
  Classes/DataTypes/picture.datatype (43.41; a V40 one is kept as picture.datatype.old, as the installer does)
  Prefs/Env-Archive/Picasso96/*: the installer's defaults, but DoNotSetMMU = Yes (the cartridge owns the MMU;
      video is under DTT1)
  Prefs/Env-Archive/Sys/screenmode.prefs          = the card's 8-bit mode
No Devs:Picasso96Settings: Mac.card sets BIF_INTERNALMODESONLY and registers its own mode, so rtg.library
neither loads a settings file nor adds the Picasso96Mode edit mode for this board (Picasso96Mode is not
installed for the same reason).
Usage: python3 -I install.py work/test.hdf   (needs ../out/p96/Mac.card: make -C p96; MAC_CARD = another
Mac.card, e.g. ../out/release/p96/Mac.card)
P96_INSTALL = the Picasso96Install drawer of the Picasso96 2.0 archive."""
import os, platform, re, struct, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
P96 = os.environ.get('P96_INSTALL', '/Volumes/osport/resources/soft/amigaos/m68k/Picasso96-2.0/Picasso96Install')
VENV = '/Volumes/osport/common/venv' + ('-arm64' if platform.machine() == 'arm64' else '')  # this host's amitools
XDF = os.environ.get('XDFTOOL', VENV + '/bin/xdftool')

# InstallPicasso96 P_InstallCard (new install): the shipped icon plus these tooltypes; SettingsFile is left
# out since no settings file is used
TOOLTYPES = ['(DisplayChain=Yes)', 'IgnoreMask=Yes', '(SoftSprite=Yes)', '(BigSprite=Yes)', '(BorderBlank=Yes)',
             'BoardType=Mac']
# InstallPicasso96 P_Environment
ENV = [('AmigaVideo', '15kHz'), ('BlackSwitching', 'No'), ('DirectColorMask', 'No'), ('DoNotSetMMU', 'Yes'),
       ('ShowModes', 'Essential'), ('PlanarOnlyDIPFDBUF', 'No'), ('PlanesToFast', 'No'), ('EnableBootVGA', 'No'),
       ('DisableAmigaBlitter', 'No')]

def icon_with_tooltypes(src, tts):
    """workbench/workbench.h DiskObject (78 bytes; WBTOOL, no DrawerData), the gadget images, the default
    tool string, then the tooltype array (u32 (n+1)*4, per string u32 length with NUL + bytes): the array
    is replaced (created if missing), whatever follows it is kept."""
    d = bytes(open(src, 'rb').read())
    assert d[:2] == b'\xe3\x10' and struct.unpack_from('>I', d, 66)[0] == 0
    def image_end(p):
        w, h, depth = struct.unpack_from('>hhh', d, p + 4)
        return p + 20 + (((w + 15) // 16) * 2 * h * depth if struct.unpack_from('>I', d, p + 10)[0] else 0)
    p = 78
    render, select = struct.unpack_from('>II', d, 22)
    if render: p = image_end(p)
    if select: p = image_end(p)
    if struct.unpack_from('>I', d, 50)[0]:
        p += 4 + struct.unpack_from('>I', d, p)[0]
    q = p
    if struct.unpack_from('>I', d, 54)[0]:
        n = struct.unpack_from('>I', d, q)[0] // 4 - 1
        q += 4
        for _ in range(n): q += 4 + struct.unpack_from('>I', d, q)[0]
    out = bytearray(d[:p])
    struct.pack_into('>I', out, 54, 1)
    out += struct.pack('>I', (len(tts) + 1) * 4)
    for t in tts:
        b = t.encode() + b'\0'
        out += struct.pack('>I', len(b)) + b
    return bytes(out + d[q:])

def screenmode_prefs(mode_id, w, h, depth):
    """prefs/screenmode.h: FORM PREF, PRHD (6 bytes), SCRM (ULONG reserved[4], DisplayID, UWORD width, height, depth, control)."""
    prhd = b'PRHD' + struct.pack('>I', 6) + bytes(6)
    scrm = b'SCRM' + struct.pack('>I', 28) + struct.pack('>4I I 4H', 0, 0, 0, 0, mode_id, w, h, depth, 0)
    body = b'PREF' + prhd + scrm
    return b'FORM' + struct.pack('>I', len(body)) + body

def lib_version(data):
    """major version from the $VER string (0 if there is none)"""
    m = re.search(rb'\$VER: \S+ (\d+)\.', data)
    return int(m.group(1)) if m else 0

def main():
    hdf = sys.argv[1]
    mode_id = int(sys.argv[2], 16) if len(sys.argv) > 2 else 0x50001000
    depth = int(sys.argv[3]) if len(sys.argv) > 3 else 8
    width = int(sys.argv[4]) if len(sys.argv) > 4 else 640
    height = int(sys.argv[5]) if len(sys.argv) > 5 else 480
    t = tempfile.mkdtemp(prefix='p96inst')
    def tmp(name, data):
        p = os.path.join(t, name); open(p, 'wb').write(data); return p
    def x(*a, ok=False):
        r = subprocess.run([XDF, hdf] + list(a), capture_output=True, text=True)
        if r.returncode and not ok: sys.exit('xdftool %s: %s%s' % (' '.join(a), r.stdout, r.stderr))
        return r.returncode == 0
    files = [
        (os.path.join(P96, 'Libs/Picasso96/rtg.library'), 'Libs/Picasso96/rtg.library'),
        (os.path.join(P96, 'Libs/Picasso96/emulation.library'), 'Libs/Picasso96/emulation.library'),
        (os.path.join(P96, 'Libs/Picasso96/fastlayers.library'), 'Libs/Picasso96/fastlayers.library'),
        (os.environ.get('MAC_CARD') or os.path.join(HERE, '../out/p96/Mac.card'), 'Libs/Picasso96/Mac.card'),
        (os.path.join(P96, 'Libs/Picasso96API.library'), 'Libs/Picasso96API.library'),
        (os.path.join(P96, 'Devs/Monitors/Picasso96'), 'Devs/Monitors/Mac'),
        (tmp('Mac.info', icon_with_tooltypes(os.path.join(P96, 'Devs/Monitors/Picasso96.info'), TOOLTYPES)), 'Devs/Monitors/Mac.info'),
        (os.path.join(P96, 'Classes/DataTypes/picture.datatype'), 'Classes/DataTypes/picture.datatype'),
    ] + [(tmp(n, v.encode()), 'Prefs/Env-Archive/Picasso96/' + n) for n, v in ENV] + [
        (tmp('screenmode.prefs', screenmode_prefs(mode_id, width, height, depth)), 'Prefs/Env-Archive/Sys/screenmode.prefs'),
    ]
    for d in ('Libs/Picasso96', 'Prefs/Env-Archive/Picasso96'):
        x('makedir', d, ok=True)
    # P_InstallPDT: an older (< V43) picture.datatype is kept as picture.datatype.old
    pdt = 'Classes/DataTypes/picture.datatype'
    old = os.path.join(t, 'pdt.old')
    if x('read', pdt, old, ok=True) and lib_version(open(old, 'rb').read()) < 43 and not x('list', pdt + '.old', ok=True):
        x('write', old, pdt + '.old')
        print('  %s.old' % pdt)
    for src, dst in files:
        x('delete', dst, ok=True)
        x('write', src, dst)
        print('  %s' % dst)

main()
