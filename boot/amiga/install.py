#!/usr/bin/env python3
"""install.py <hdf>: put ShutDown and Floppy on an AmigaOS Workbench volume image.
  C/ShutDown                the Shell command (../out/ShutDown: make shutdown)
  Shut Down, Shut Down.info  the same program as a Workbench tool in the volume's root drawer; the
                             icon is the volume's System/NoFastMem.info (Workbench 3.1, a tool icon)
                             without default tool and tool types, unplaced (NO_ICON_POSITION)
  C/Floppy                  disk images into the floppy drives DF0:-DF3: (../out/Floppy: make floppy;
                             left out when not built)
  Tools/Floppy, Tools/Floppy.info  Floppy as a Workbench tool with the same icon: icons selected with it
                             go into DF0:, DF1:, ...; started alone it opens a file requester for DF0:
Usage: python3 -I install.py work/test.hdf"""
import os, platform, struct, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
VENV = '/Volumes/osport/common/venv' + ('-arm64' if platform.machine() == 'arm64' else '')  # this host's amitools
XDF = os.environ.get('XDFTOOL', VENV + '/bin/xdftool')
TEMPLATE = 'System/NoFastMem.info'

def tool_icon(d):
    """workbench/workbench.h DiskObject (78 bytes, no DrawerData for a tool), then the gadget images;
    the default tool and tool type data that follow are dropped."""
    assert d[:2] == b'\xe3\x10' and struct.unpack_from('>I', d, 66)[0] == 0
    def image_end(p):
        w, h, depth = struct.unpack_from('>hhh', d, p + 4)
        return p + 20 + (((w + 15) // 16) * 2 * h * depth if struct.unpack_from('>I', d, p + 10)[0] else 0)
    p = 78
    render, select = struct.unpack_from('>II', d, 22)
    if render: p = image_end(p)
    if select: p = image_end(p)
    out = bytearray(d[:p])
    out[48] = 3                                          # do_Type WBTOOL
    struct.pack_into('>II', out, 50, 0, 0)               # do_DefaultTool, do_ToolTypes
    struct.pack_into('>ii', out, 58, -0x80000000, -0x80000000)   # do_CurrentX/Y: NO_ICON_POSITION
    struct.pack_into('>I', out, 74, 8192)                # do_StackSize
    return bytes(out)

def main():
    hdf = sys.argv[1]
    prog = os.path.join(HERE, '../out/ShutDown')
    floppy = os.path.join(HERE, '../out/Floppy')
    t = tempfile.mkdtemp(prefix='sdinst')
    def x(*a, ok=False):
        r = subprocess.run([XDF, hdf] + list(a), capture_output=True, text=True)
        if r.returncode and not ok: sys.exit('Not written: %s (xdftool: %s%s)' % (a[-1], r.stdout, r.stderr))
        return r.returncode == 0
    tpl = os.path.join(t, 'template.info')
    x('read', TEMPLATE, tpl)
    icon = os.path.join(t, 'icon.info')
    open(icon, 'wb').write(tool_icon(open(tpl, 'rb').read()))
    files = [(prog, 'C/ShutDown'), (prog, 'Shut Down'), (icon, 'Shut Down.info')]
    if os.path.exists(floppy):
        files += [(floppy, 'C/Floppy'), (floppy, 'Tools/Floppy'), (icon, 'Tools/Floppy.info')]
    for src, dst in files:
        x('delete', dst, ok=True)
        x('write', src, dst)
        print('  %s' % dst)

main()
