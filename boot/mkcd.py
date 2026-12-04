#!/usr/bin/env python3
"""mkcd.py: the install CD (route B of analysis/roadmap_1.0.md, section 4): a CD image with an Apple partition map
that a 68040 Mac boots like a Mac OS CD, and one read-only AmigaOS partition per system, each sized to its files.

The Mac ROM loads the driver (macdrv/macdrv.S) and the boot blocks of the HFS partition (stage 1), stage 1 the
payload (stage 2, the Kickstart extension, Kickstart); macscsi.device mounts the AmigaOS partitions and DH0:,
the install system, boots. Its Workbench starts the installer (amiga/installer.c), which partitions a disk the
same way (the Mac part from the file "Mac Boot", then one partition per system) and copies the systems.

Layout (byte offsets; the CD has 2048-byte blocks, a drive may also be set to 512-byte blocks):
  0        driver descriptor map: sbBlkSize 512, sbBlkCount, one driver at block 64 (ddSize in 512-byte blocks)
  512      partition map of 512-byte blocks, entries 1-3: Apple_partition_map, Apple_Driver (block 64),
           Apple_HFS; read by the ROM on a drive set to 512-byte blocks
  2048     partition map of 2048-byte blocks, entry k at byte 2048 k (k = 1..15): Apple_partition_map,
           Apple_Driver (block 64), Apple_HFS, AOS31_Payload, AOS31_FFS for the install system and each system;
           read by the ROM on a drive with 2048-byte blocks, by macscsi.device and by the installer (as on
           Mac OS CDs, whose maps come in both block sizes)
  32768    the driver at 512-byte block 64
  131072   the driver at 2048-byte block 64. The ROM reads ddSize blocks of sbBlkSize bytes from block ddBlock
           in the drive's own blocks and ignores the rest of a larger block (OS/SCSIMgr/SCSIBoot.a SRead:
           SCSIComplete's phase error; OS/SCSIMgr4pt3/BootItt.c ScRead: data run error), so each drive finds
           a copy at block 64 of its block size
  163840   Apple_HFS boot volume (4 MB; boot blocks = stage 1; the report files of mkimage.py)
  ...      AOS31_Payload (stage 2, cartridge, Kickstart, Early Startup Control module, tables), then the
           AmigaOS partitions, each starting on a whole MB with a size in whole MB (cylinders of 2048 blocks;
           FFS of Kickstart 3.1 takes at most 65535 cylinders)

Systems (SYSTEMS): Workbench 3.1 installed from the six ADFs (tools/wb31_hdf_install.py), ClassicWB ADVSP and
ClassicWB OS 3.9 from volume images of those systems; each gets Picasso96 2.0 with this build's Mac.card
(p96/install.py) and the Shell tools ShutDown and Floppy (amiga/install.py); Workbench 3.1 also the CD
filesystems (cdfs/install.py) and diskimage.device (diskimage/install.py). The install system is the
Workbench 3.1 system plus the drawer Install: Install (the installer, also in WBStartup), Mac Boot, Systems.
Partition images are copied file by file (amitools Repacker: names, protection bits, comments and dates kept)
into volumes of their used size plus 1 % and 256 blocks.

Usage (amitools: the venv python; a release build first: make RELEASE=1 all p96 shutdown floppy installer):
  python -I mkcd.py --out out/release/Install.iso (--adfs DIR | --wb31 HDF) [--advsp HDF] [--os39 HDF]
                    [--build out/release] [--systems wb31,advsp,os39] [--wb31-pre GZ] [--work DIR] [--keep]
                    [--autorun ARGS]
Python: build_cd(out, build, ks, systems, work, adfs=..., images={...}) returns the layout (mkcd.Layout)."""
import argparse, os, shutil, struct, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mkimage as MK

B = 512
CDB = 2048
XDF = os.environ.get('XDFTOOL', os.path.join(os.path.dirname(sys.executable), 'xdftool'))
PY = [sys.executable, '-I']
DRV_BLOCK = 64                 # ddBlock: 512-byte block 64 and 2048-byte block 64 hold the driver
HFS_AT = 80                    # 2048-byte block of the HFS boot volume
MAP_MAX = 15                   # entries of the 2048-byte map (blocks 1-15, below the driver at byte 32768)
ALIGN = 2048                   # AmigaDOS partitions: start and size in whole MB (cart/scsi.c mount_part1)

# key, partition name (map), title (installer), volume name
SYSTEMS = {
    'wb31': ('Workbench 3.1', 'Workbench 3.1', 'Workbench'),
    'advsp': ('ClassicWB ADVSP', 'ClassicWB ADVSP', 'System'),
    'os39': ('ClassicWB OS 3.9', 'ClassicWB OS 3.9', 'System'),
}
INSTALL = ('Install', 'Install')   # partition name, volume name
PRE = os.path.join(HERE, '..', 'analysis', 'evidence', 'wb31_hdf_install', 'WB31-CLEAN.pre-install.hdf.gz')


def sh(cmd, env=None):
    r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                       env=dict(os.environ, **(env or {})))
    if r.returncode:
        raise SystemExit('Not completed: %s (exit %d: %s)' % (' '.join(cmd[:4]), r.returncode, r.stdout.strip()[-800:]))
    return r.stdout


def clone(src, dst):
    if os.path.exists(dst): os.remove(dst)
    if subprocess.run(['cp', '-c', src, dst], stderr=subprocess.DEVNULL).returncode:
        shutil.copyfile(src, dst)


def xdf(img, *args):
    return sh([XDF, img] + list(args))


def repack(src, dst, name=None):
    """dst = the volume of src copied file by file into a volume of the used size plus 1 % and 256 blocks,
    in whole MB (2048 blocks: cylinders of 2048 blocks for macscsi.device, at most 65535 of them for FFS);
    name relabels it. Returns the blocks of dst and the blocks in use."""
    from amitools.fs.Repacker import Repacker
    r = Repacker(src)
    if not r.create_in(): raise SystemExit('Not read: %s (no AmigaDOS volume)' % src)
    used = r.in_volume.get_used_blocks()
    n = (used + used // 100 + 256 + ALIGN - 1) // ALIGN * ALIGN
    blk = r.create_out_blkdev(dst, options={'size': n * B})
    r.create_out_volume()
    r.repack()
    if name is not None:
        from amitools.fs.FSString import FSString
        r.out_volume.relabel(FSString(name))
    r.out_volume.close(); r.out_blkdev.close()
    r.in_volume.close(); r.in_blkdev.close()
    size = os.path.getsize(dst)
    assert size % (ALIGN * B) == 0, 'repacked volume not whole MB'
    return size // B, used


def add_tools(img, build, wb31):
    """Picasso96 2.0 with this build's Mac.card, ShutDown and Floppy; Workbench 3.1 also the CD filesystems and
    diskimage.device (as the test images have them)"""
    sh(PY + [os.path.join(HERE, 'p96', 'install.py'), img], env={'MAC_CARD': os.path.join(build, 'p96', 'Mac.card')})
    sh(PY + [os.path.join(HERE, 'amiga', 'install.py'), img])
    if wb31:
        sh(PY + [os.path.join(HERE, 'cdfs', 'install.py'), img, '--handler', os.path.join(build, 'macfs', 'MacFileSystem')])
        sh(PY + [os.path.join(HERE, 'diskimage', 'install.py'), img])


def wb31_from_image(src, work, build):
    """Workbench 3.1 from an installed volume image (test images) instead of the ADFs, with the tools"""
    img = os.path.join(work, 'wb31.hdf')
    clone(src, img)
    add_tools(img, build, False)
    return img


def make_wb31(adfs, work, build, pre):
    """Workbench 3.1 installed from the six ADFs onto a 64 MB volume, with the tools: tools/wb31_hdf_prep.py puts
    the Trashcan and the Installer's Storage.info from the pre-install image pre (.gz) on the formatted volume,
    tools/wb31_hdf_install.py follows the hard disk path of Install3.1 (analysis/wb31_hdf_install.md)"""
    img = os.path.join(work, 'wb31.hdf')
    if os.path.exists(img): os.remove(img)
    xdf(img, 'create', 'size=64Mi', '+', 'format', SYSTEMS['wb31'][2], 'ffs')
    prep = os.path.join(work, 'wb31_pre.hdf')
    import gzip
    with gzip.open(pre, 'rb') as s, open(prep, 'wb') as d: shutil.copyfileobj(s, d, 1 << 22)
    sh(PY + [os.path.join(HERE, '..', 'tools', 'wb31_hdf_prep.py'), prep, img])
    os.remove(prep)
    sh(PY + [os.path.join(HERE, '..', 'tools', 'wb31_hdf_install.py'), 'install', adfs, img,
             os.path.join(work, 'wb31_manifest.json'), os.path.join(work, 'wb31_install.txt')])
    add_tools(img, build, True)
    return img


def tool_icon(img, tooltypes=()):
    """a Workbench tool icon (amiga/install.py tool_icon on the volume's System/NoFastMem.info) with the tool
    types given (workbench/workbench.h DiskObject: do_ToolTypes +54; the array after the gadget images: its
    size in bytes ((n + 1) * 4), then each string as its length with the NUL and its bytes)"""
    sys.path.insert(0, os.path.join(HERE, 'amiga'))
    t = tempfile.mkdtemp(prefix='cdicon')
    p = os.path.join(t, 'tpl.info')
    xdf(img, 'read', 'System/NoFastMem.info', p)
    d = open(p, 'rb').read()
    shutil.rmtree(t)
    assert d[:2] == b'\xe3\x10' and struct.unpack_from('>I', d, 66)[0] == 0
    def image_end(q):
        w, h, depth = struct.unpack_from('>hhh', d, q + 4)
        return q + 20 + (((w + 15) // 16) * 2 * h * depth if struct.unpack_from('>I', d, q + 10)[0] else 0)
    q = 78
    render, select = struct.unpack_from('>II', d, 22)
    if render: q = image_end(q)
    if select: q = image_end(q)
    out = bytearray(d[:q])
    out[48] = 3                                          # do_Type WBTOOL
    struct.pack_into('>II', out, 50, 0, 0)               # no default tool, no tool types
    struct.pack_into('>ii', out, 58, -0x80000000, -0x80000000)
    struct.pack_into('>I', out, 74, 16384)               # do_StackSize
    if tooltypes:
        struct.pack_into('>I', out, 54, 1)
        out += struct.pack('>I', (len(tooltypes) + 1) * 4)
        for t in tooltypes:
            b = t.encode('latin-1') + b'\0'
            out += struct.pack('>I', len(b)) + b
    return bytes(out)


def make_install(wb31_img, work, installer, macboot, systems_txt, autorun=None):
    """the install system: a copy of the Workbench 3.1 system with the drawer Install and the installer in
    WBStartup; autorun (test images): S:User-Startup runs "Install <autorun>" with its output and return
    code on SER: instead"""
    img = os.path.join(work, 'install.hdf')
    clone(wb31_img, img)
    xdf(img, 'relabel', INSTALL[1])
    t = tempfile.mkdtemp(prefix='cdinst')
    icon = os.path.join(t, 'Install.info')
    open(icon, 'wb').write(tool_icon(img))
    wbicon = os.path.join(t, 'WBStartup.info')
    open(wbicon, 'wb').write(tool_icon(img, ['DONOTWAIT']))   # Workbench does not wait for it to return
    mb = os.path.join(t, 'Mac Boot'); open(mb, 'wb').write(macboot)
    st = os.path.join(t, 'Systems'); open(st, 'w', encoding='latin-1').write(systems_txt)
    xdf(img, 'makedir', 'Install')
    files = [(mb, 'Install/Mac Boot'), (st, 'Install/Systems')]
    if installer:
        files += [(installer, 'Install/Install'), (icon, 'Install/Install.info')]
        if autorun is None:
            files += [(installer, 'WBStartup/Install'), (wbicon, 'WBStartup/Install.info')]
        else:
            us = os.path.join(t, 'User-Startup')
            open(us, 'w').write('SYS:Install/Install %s >SER:\nEcho "Install return code $RC" >SER:\n' % autorun)
            files += [(us, 'S/User-Startup')]
    for src, dst in files:
        xdf(img, 'write', src, dst)
    shutil.rmtree(t)
    return img


class Layout(dict):
    pass


def scan_own(out, layout, work):
    """trace scan (tests/scan.py) of the CD's own parts: the maps, the driver, the HFS boot volume, the payload,
    the install system and Workbench 3.1, which end where the first carried system (ClassicWB) begins; the
    carried file trees hold third-party text the word list also matches. Returns scan.py's exit status."""
    own_end = layout['total']
    for pname, st, blocks in layout['parts']:
        if pname not in (INSTALL[0], SYSTEMS['wb31'][0]):
            own_end = min(own_end, st)
    part = os.path.join(work, 'own.img')
    with open(out, 'rb') as s, open(part, 'wb') as d:
        left = own_end * B
        while left:
            b = s.read(min(left, 1 << 22))
            if not b: break
            d.write(b); left -= len(b)
    r = subprocess.run([sys.executable, '-I', os.path.join(HERE, 'tests', 'scan.py'), part])
    os.remove(part)
    return r.returncode


def build_cd(out, build, ks, systems, work, adfs=None, images=None, installer=None, pre=None, autorun=None):
    """the CD image at out. build: a release build directory (macdrv.bin, stage1.bin, stage2.bin, cart.bin,
    bootmenu.mod, alloc.txt, p96/Mac.card, hwtest/hwtest.img when built); ks: the Kickstart ROM file; systems: keys of SYSTEMS in partition
    order; images: {key: volume image} for the systems not built from ADFs; adfs: the ADF drawer for wb31 (and
    the install system); installer: the installer program or None. Returns the layout."""
    images = images or {}
    os.makedirs(work, exist_ok=True)
    rd = MK.rd
    drv = rd(os.path.join(build, 'macdrv.bin'))
    s1, s2, cart = rd(os.path.join(build, 'stage1.bin')), rd(os.path.join(build, 'stage2.bin')), rd(os.path.join(build, 'cart.bin'))
    menu = rd(os.path.join(build, 'bootmenu.mod'))
    hwp = os.path.join(build, 'hwtest', 'hwtest.img')
    hw = rd(hwp) if os.path.exists(hwp) else b''
    alloc = int(open(os.path.join(build, 'alloc.txt')).read().strip(), 0)
    ksd = rd(ks)
    assert len(drv) <= CDB, 'driver larger than one 2048-byte block'

    # the Mac part of an installed disk: the boot image of mkimage.py without an Amiga partition
    macboot, _ = MK.build_image(os.path.join(build, 'macdrv.bin'), s1, s2, cart, ksd, alloc, release=True, menu=menu, hw=hw)

    # systems, full size first, then repacked
    wb31 = wb31_from_image(images['wb31'], work, build) if images.get('wb31') else make_wb31(adfs, work, build, pre or PRE)
    full = {}
    for k in systems:
        if k == 'wb31':
            full[k] = wb31
        else:
            src = images[k]
            dst = os.path.join(work, k + '.hdf')
            clone(src, dst)
            add_tools(dst, build, False)
            full[k] = dst
    parts, sizes = [], {}
    for k in systems:
        dst = os.path.join(work, k + '.min.hdf')
        blocks, used = repack(full[k], dst, SYSTEMS[k][2])
        parts.append((k, SYSTEMS[k][0], dst, blocks))
        sizes[k] = used

    # partition starts (512-byte blocks, multiples of 4)
    hfs_start = HFS_AT * 4
    pay_start = hfs_start + MK.HFS_BLOCKS
    pay, cart_off, ks_off = MK.payload(bytearray(s2), cart, ksd, alloc, hw)
    part, lay = MK.payload_part(pay, menu, pay_start, end_align=ALIGN, hw=hw)
    inst_start = pay_start + lay['blocks']
    # the install system needs the system starts (Systems file) before it is repacked; its size is that of the
    # Workbench 3.1 system plus the drawer Install: it is built, repacked, and the others follow it
    def systems_file(first):
        lines, at = [], first
        for k, pname, path, blocks in parts:
            used_kb = sizes[k] // 2
            lines.append('%d %d %d %s\t%s\n' % (at, blocks, used_kb, SYSTEMS[k][2], SYSTEMS[k][1]))
            at += blocks
        return ''.join(lines)
    # two passes: the install system's size depends on its files, the Systems file on its size (fixed width
    # numbers would also do; the second pass only changes digits inside the drawer)
    inst_blocks = 0
    for _ in range(3):
        txt = systems_file(inst_start + inst_blocks)
        inst_full = make_install(wb31, work, installer, macboot, txt, autorun)
        nb, _ = repack(inst_full, os.path.join(work, 'install.min.hdf'), INSTALL[1])
        if nb == inst_blocks: break
        inst_blocks = nb
    else:
        raise SystemExit('Not completed: install system size (no fixed point)')
    allparts = [('install', INSTALL[0], os.path.join(work, 'install.min.hdf'), inst_blocks)] + parts
    starts, at = [], inst_start
    for k, pname, path, blocks in allparts:
        starts.append(at); at += blocks
    total = at
    assert total % 4 == 0

    hfs, rpt = MK.boot_volume(s1, s2, cart_off, lay, b'AmigaOS', hfs_start=hfs_start)

    # partition maps
    n2 = 4 + len(allparts)
    assert n2 <= MAP_MAX, 'more partitions than the map of 2048-byte blocks holds'
    ddm = MK.ddm(total, 512, DRV_BLOCK, (len(drv) + B - 1) // B)
    m512 = [MK.pm_entry(1, 3, b'Apple', b'Apple_partition_map', 0x37, 3),
            MK.driver_entry(drv, 3, DRV_BLOCK, 4),
            MK.pm_entry(hfs_start, MK.HFS_BLOCKS, b'AmigaOS', b'Apple_HFS', 0xB7, 3)]
    m2048 = [MK.pm_entry(1, MAP_MAX, b'Apple', b'Apple_partition_map', 0x37, n2),
             MK.driver_entry(drv, n2, DRV_BLOCK, 1),
             MK.pm_entry(HFS_AT, MK.HFS_BLOCKS // 4, b'AmigaOS', b'Apple_HFS', 0xB7, n2),
             MK.pm_entry(pay_start // 4, lay['blocks'] // 4, b'AmigaOS Boot', b'AOS31_Payload', 0x33, n2)]
    for (k, pname, path, blocks), st in zip(allparts, starts):
        m2048.append(MK.pm_entry(st // 4, blocks // 4, pname.encode('latin-1'), b'AOS31_FFS', 0x33, n2))

    with open(out, 'wb') as f:
        f.truncate(total * B)
        def put(off, data):
            f.seek(off); f.write(data)
        put(0, ddm)
        for i, e in enumerate(m512): put((i + 1) * B, e)
        for i, e in enumerate(m2048): put((i + 1) * CDB, e)
        put(DRV_BLOCK * B, drv)
        put(DRV_BLOCK * CDB, drv)
        put(hfs_start * B, hfs)
        put(pay_start * B, part)
        put(lay['rpt'] * B, rpt)
        for (k, pname, path, blocks), st in zip(allparts, starts):
            with open(path, 'rb') as src:
                f.seek(st * B)
                shutil.copyfileobj(src, f, 1 << 22)
    L = Layout(total=total, bytes=total * B, hfs=hfs_start, payload=pay_start, payload_blocks=lay['blocks'],
               cfg=lay['cfg'], parts=[(pname, st, blocks) for (k, pname, path, blocks), st in zip(allparts, starts)],
               macboot=len(macboot))
    return L


def main():
    ap = argparse.ArgumentParser(description='Builds the install CD image.')
    ap.add_argument('--out', required=True)
    ap.add_argument('--build', default=os.path.join(HERE, 'out', 'release'))
    ap.add_argument('--ks', default=os.path.join(HERE, 'cart', 'ks.rom'))
    ap.add_argument('--adfs', help='drawer of the Workbench 3.1 ADFs (amiga-wb31_<disk>.adf)')
    ap.add_argument('--wb31', help='an installed Workbench 3.1 volume image instead of the ADFs (test images)')
    ap.add_argument('--advsp', help='ClassicWB ADVSP volume image')
    ap.add_argument('--os39', help='ClassicWB OS 3.9 volume image')
    ap.add_argument('--systems', default='wb31,advsp,os39')
    ap.add_argument('--wb31-pre', default=PRE, help='pre-install image of tools/wb31_hdf_prep.py (.gz)')
    ap.add_argument('--installer', default=None, help='installer program (default: BUILD/Install when built)')
    ap.add_argument('--autorun', default=None, help='test images: arguments of Install, run from S:User-Startup')
    ap.add_argument('--work', default=None)
    ap.add_argument('--keep', action='store_true', help='keep the work drawer')
    ap.add_argument('--scan', action='store_true', help='trace scan of the CD up to the first carried system')
    a = ap.parse_args()
    systems = [s for s in a.systems.split(',') if s]
    for s in systems:
        if s not in SYSTEMS: raise SystemExit('Not known: system %s (%s)' % (s, ', '.join(SYSTEMS)))
    images = {k: getattr(a, k) for k in ('advsp', 'os39') if k in systems}
    for k, v in images.items():
        if not v: raise SystemExit('Not given: --%s (volume image of %s)' % (k, SYSTEMS[k][1]))
    if a.wb31: images['wb31'] = a.wb31
    elif not a.adfs: raise SystemExit('Not given: --adfs (the Workbench 3.1 ADFs) or --wb31')
    inst = a.installer or os.path.join(a.build, 'Install')
    if not os.path.exists(inst): inst = None
    work = a.work or tempfile.mkdtemp(prefix='mkcd')
    rc = 0
    try:
        L = build_cd(a.out, a.build, a.ks, systems, work, adfs=a.adfs, images=images, installer=inst, pre=a.wb31_pre, autorun=a.autorun)
        if a.scan: rc = scan_own(a.out, L, work)
    finally:
        if not a.keep and not a.work: shutil.rmtree(work, ignore_errors=True)
    print('CD image %s: %d bytes (%.1f MB, %.1f MiB)%s' % (a.out, L['bytes'], L['bytes'] / 1e6, L['bytes'] / 1048576,
          '' if inst else '; no installer'))
    print('  HFS boot volume at block %d, payload at %d (%d blocks)' % (L['hfs'], L['payload'], L['payload_blocks']))
    for pname, st, blocks in L['parts']:
        print('  %-18s block %8d  %8d blocks  %7.1f MB' % (pname, st, blocks, blocks * B / 1e6))
    sys.exit(1 if rc else 0)


if __name__ == '__main__':
    main()
