#!/usr/bin/env python3
"""Build the aosmac68k BlueSCSI disk image (Apple Partition Map, 512-byte blocks).

Layout (absolute blocks):
  0        DDM (from the donor disk, sbBlkCount updated)
  1..63    partition map: Apple_partition_map, Apple_Driver (donor), Apple_HFS, payload
  64..95   driver partition "Macintosh" (Apple_Driver): macdrv/macdrv.S, or the driver of a donor disk
  96..     Apple_HFS "aosmac68k" (hformat'ed, boot blocks = stage1.bin; the invisible file "Loader" is a
           copy of stage 2 alone, read by stage 1 through the boot drive's driver when the SCSI Manager
           read of the payload fails)
  ...      "aosmac68k payload" (stage2 + cartridge + Kickstart), read by stage 1 with SCSI READ(10);
           then the Early Startup Control module (--menu); its last eleven blocks are 8 profile blocks
           (zero = empty; written by the Early Startup Control's Profiles page), the module table,
           the report table and the boot settings block (bootcfg.h; zero = nothing saved), written
           only by "Save" in the Early Startup Control (cart/bootmenu/)

usage: mkimage.py driver stage1.bin stage2.bin cart.bin ks.rom alloc_bytes out.hda [amiga_partition.hdf] [--release]
                  [--menu bootmenu.mod] [--hwtest hwtest.img]

driver: the driver binary (out/macdrv.bin); or a disk image with a driver descriptor map whose driver
partition starts at block 64 (a donor disk, e.g. the A/UX 3.1 disk), copied with its map entry.
Python: build_image() and the helpers below take the same inputs (mkcd.py uses them).

--hwtest: the hardware test program (hwtest/, image made by hwtest/mkimg.py) after the menu module in
the AOS31_Payload partition; stage 2 reads it from there when D or F is held at the Mac startup or the
report table asks for the Full Check (stage 1 does not load it). The partition also holds the scratch
area of the write tests after it (report.h RPT_SCRATCH_BLOCKS).

--menu: the Early Startup Control module (cart/bootmenu/bm_calls.h), an AmigaDOS load file. It goes
into the payload partition after the part stage 1 loads; the module table block (BMOD_TABLE = 2 blocks
before the settings block) records its blocks for the cartridge's stub. Without it the table block is
zero and the menu does not open.

--release (make RELEASE=1): partition and HFS volume names without working names ("AmigaOS", "AmigaOS
Boot"); the partition types stay, macscsi.device and stage 1 look for them.

With amiga_partition.hdf the image also gets an "AOS31_FFS" partition holding that AmigaDOS
partition image byte for byte (start aligned to 2048 blocks); macscsi.device mounts it as DH0, like an
A/UX disk that carries both the Mac boot pieces and its own partitions.
Partition entry layout: Inside Macintosh: Devices, "Partition Map Entry" (pmSig 'PM', pmMapBlkCnt 4,
pmPyPartStart 8, pmPartBlkCnt 12, pmPartName 16, pmParType 48, pmLgDataStart 80, pmDataCnt 84,
pmPartStatus 88). DDM: sbSig 'ER', sbBlkSize 2, sbBlkCount 4.
"""
import os, struct, subprocess, sys, tempfile

B = 512
HFS_START, HFS_BLOCKS = 96, 8192          # 4 MB HFS partition
DRV_START, DRV_BLOCKS = 64, 32            # driver partition
PROFILE_ROOM = 0x18000      # after the payload: buffers of the Mac profile (s2prof.c), part of stage 1's allocation
RESERVED = 11               # 8 profiles, module table, report table, boot settings
SCRATCH_BLOCKS = 1024       # report.h RPT_SCRATCH_BLOCKS: the write tests' scratch area


def rd(p):
    with open(p, 'rb') as f: return f.read()


def drv_checksum(data):
    """the ROM's driver checksum (SCSIBoot.a DoCksum): add each byte, rotate the word left by 1; 0 -> $FFFF"""
    s = 0
    for b in data:
        s = (s + b) & 0xFFFF
        s = ((s << 1) | (s >> 15)) & 0xFFFF
    return s or 0xFFFF


def pm_entry(start, count, name, typ, status, nparts, data=None):
    """partition map entry (Inside Macintosh: Devices, "Partition Map Entry")"""
    e = bytearray(B)
    e[0:2] = b'PM'
    struct.pack_into('>III', e, 4, nparts, start, count)
    e[16:16 + len(name)] = name
    e[48:48 + len(typ)] = typ
    struct.pack_into('>III', e, 80, 0, data if data is not None else count, status)
    return e


def driver_entry(drv, nparts, start=DRV_START, count=DRV_BLOCKS):
    """map entry of the driver partition "Macintosh" (Apple_Driver, the old-style driver the ROM enters with the
    SCSI ID): boot code at logical block 0, pmBootSize = the driver's length, pmBootCksum, processor 68000.
    Status $7F: valid, allocated, in use, boot code valid, readable, writable, position independent."""
    e = pm_entry(start, count, b'Macintosh', b'Apple_Driver', 0x7F, nparts)
    struct.pack_into('>IIIIIII', e, 92, 0, len(drv), 0, 0, 0, 0, drv_checksum(drv))
    e[120:125] = b'68000'
    return e


def ddm(total, blk_size=512, dd_block=DRV_START, dd_size=0):
    """driver descriptor map: sbSig 'ER', sbBlkSize, sbBlkCount, sbDevType 1, sbDevId 1, sbData 0,
    sbDrvrCount 1, then ddBlock, ddSize, ddType 1 (Mac OS) (SCSI.a sbSig..ddType)"""
    d = bytearray(B)
    struct.pack_into('>2sHIHHIH', d, 0, b'ER', blk_size, total, 1, 1, 0, 1)
    struct.pack_into('>IHH', d, 18, dd_block, dd_size, 1)
    return d


def load_driver(path):
    """(driver partition contents, its map entry, its DDM template) from the driver binary or a donor disk"""
    data = rd(path)
    if data[:2] == b'ER':
        head = data[:HFS_START * B]
        drv_entry = None
        for i in range(1, 64):
            e = head[i * B:(i + 1) * B]
            if e[0:2] != b'PM': break
            typ = e[48:80].split(b'\0')[0]
            if typ.startswith(b'Apple_Driver') and struct.unpack('>I', e[8:12])[0] == DRV_START:
                drv_entry = bytearray(e)
        assert drv_entry is not None, 'donor driver partition entry at block 64 not found'
        return bytes(head[DRV_START * B:HFS_START * B]), drv_entry, bytearray(head[0:B])
    assert len(data) <= DRV_BLOCKS * B, 'driver larger than its partition'
    part = data + bytes(DRV_BLOCKS * B - len(data))
    return part, driver_entry(data, 0), ddm(0, dd_size=(len(data) + B - 1) // B)


def text_file(size, slots, top):
    """Mac text of size bytes: slots equal parts, each spaces after top (first part; a list: one per
    part), ended with CR"""
    part = size // slots
    out = bytearray()
    for k in range(slots):
        t = top[k] if isinstance(top, list) else (top if k == 0 else '')
        t = t.replace('\n', '\r').encode('ascii')
        out += t + b' ' * (part - 1 - len(t)) + b'\r'
    return bytes(out)


REPORTS = [  # (kind, name, bytes, slots, text head or None for a binary file)
    (1, 'Mac profile.txt', 65536, 1, 'Mac profile (level 1: Mac ROM, before AmigaOS starts)\n\n'
        'Not collected: Mac profile (P not held at the Mac startup)\n'),
    (2, 'Mac profile.bin', 32768, 1, None),
    (3, 'Crash report.txt', 8 * 8192, 8, ''),
    (4, 'Crash report.bin', 8 * 8192, 8, None),
    (5, 'Diagnostics.txt', 32768, 1, 'Diagnostics (level 2: Kickstart extension, before DOS)\n\n'
        'Not run: diagnostics (Early Startup Control, Hardware Diagnostic...)\n'),
    (6, 'Diagnostics.bin', 65536, 1, None),
    (7, 'Snapshot.txt', 524288, 1, 'Snapshot (level 3: HWProbe under AmigaOS)\n\nNot taken: snapshot (HWProbe SNAPSHOT)\n'),
    (8, 'Full check.txt', 65536, 2, ['Full check, Mac part (before AmigaOS starts)\n\n'
        'Not run: Mac part (F not held at the Mac startup)\n',
        'Full check, AmigaOS part (HWProbe VALIDATE)\n\nNot run: AmigaOS part (HWProbe VALIDATE)\n']),
    (9, 'Hardware test.txt', 65536, 1, 'Hardware test (Mac hardware, without AmigaOS)\n\n'
        'Not run: hardware test (D not held at the Mac startup)\n'),
]


def hfs_extent(vol, name):
    """(first allocation block, count) of the data fork of a root file whose data fork is one extent.
    HFS layout: Inside Macintosh: Files, "Data Organization on Volumes": master directory block at
    byte 1024 (drAlBlkSiz +20, drAlBlSt +28, drCTExtRec +150); catalog B-tree nodes of 512 bytes
    (node descriptor: ndFLink +0, ndType +8 (-1 leaf), ndNRecs +10; record offsets at the node end);
    header record at node 0 + 14 (bthFNode +10 = first leaf); leaf key: ckrKeyLen +0, ckrParID +2,
    ckrCName +6; file record: cdrType 2, filLgLen +26, filExtRec +74."""
    m = vol[1024:1024 + 512]
    absz, alst = struct.unpack('>I', m[20:24])[0], struct.unpack('>H', m[28:30])[0]
    ext = [struct.unpack('>HH', m[150 + 4 * i:154 + 4 * i]) for i in range(3)]
    def node(n):
        off = n * 512
        for st, cnt in ext:
            if off < cnt * absz:
                p = (alst * 512) + st * absz + off
                return vol[p:p + 512]
            off -= cnt * absz
        raise SystemExit('catalog node %d outside the catalog extents' % n)
    n = struct.unpack('>I', node(0)[14 + 10:14 + 14])[0]
    want = name.encode('mac_roman')
    while n:
        nd = node(n)
        if struct.unpack('b', nd[8:9])[0] == -1:
            for i in range(struct.unpack('>H', nd[10:12])[0]):
                r = struct.unpack('>H', nd[510 - 2 * i:512 - 2 * i])[0]
                kl = nd[r]
                cn = nd[r + 7:r + 7 + nd[r + 6]]
                d = r + 1 + kl
                d += d & 1
                if struct.unpack('>I', nd[r + 2:r + 6])[0] == 2 and cn == want and nd[d] == 2:
                    lg = struct.unpack('>I', nd[d + 26:d + 30])[0]
                    st, cnt = struct.unpack('>HH', nd[d + 74:d + 78])
                    if cnt * absz < lg: raise SystemExit('%s: more than one extent' % name)
                    return alst + st * (absz // 512), lg // 512
        n = struct.unpack('>I', nd[0:4])[0]
    raise SystemExit('%s: not found in the catalog' % name)


def hfs_volume(s1, name, profile_always=False, hfs_blocks=HFS_BLOCKS, hfs_start=HFS_START, loader=None):
    """(HFS volume with the reserved report files and the boot blocks s1, report table block) (report.h,
    docs/diagnostics.md "Machine reports"). hfsutils keeps its mount state in $HOME/.hcwd: HOME is the temporary
    directory, so parallel builds do not share it. Report file blocks are absolute: hfs_start + block.
    loader: stage 2 alone (whole blocks), stored as the invisible file "Loader" (stage1.S fallback; its
    extent: hfs_extent(hfs, 'Loader'))."""
    with tempfile.TemporaryDirectory() as td:
        hp = os.path.join(td, 'v.hfs')
        with open(hp, 'wb') as f: f.truncate(hfs_blocks * B)
        env = dict(os.environ, HOME=td)
        def hfsu(*a): subprocess.run(list(a), check=True, stdout=subprocess.DEVNULL, env=env)
        hfsu('hformat', '-l', name.decode(), hp)
        hfsu('hmount', hp)
        for kind, fname, size, slots, top in REPORTS:
            lp = os.path.join(td, 'f%d' % kind)
            with open(lp, 'wb') as f: f.write(text_file(size, slots, top) if top is not None else bytes(size))
            hfsu('hcopy', '-r', lp, ':' + fname)
            if top is not None: hfsu('hattrib', '-t', 'TEXT', '-c', 'ttxt', ':' + fname)
        if loader is not None:
            lp = os.path.join(td, 'loader')
            with open(lp, 'wb') as f: f.write(loader)
            hfsu('hcopy', '-r', lp, ':Loader')
            hfsu('hattrib', '+i', ':Loader')
        hfsu('humount')
        hfs = bytearray(rd(hp))
    assert hfs[0x400:0x402] == b'BD', 'hformat produced no HFS MDB'
    hfs[0:1024] = s1
    rpt = bytearray(B)
    struct.pack_into('>8I', rpt, 0, 0x52505454, 1, len(REPORTS), 1 if profile_always else 0, hfs_start, hfs_blocks, 0, 0)
    for i, (kind, fname, size, slots, top) in enumerate(REPORTS):
        st, cnt = hfs_extent(hfs, fname)
        assert cnt * B == size, '%s: %d blocks' % (fname, cnt)
        struct.pack_into('>4I', rpt, 32 + 48 * i, hfs_start + st, cnt, slots, kind)
        rpt[32 + 48 * i + 16:32 + 48 * i + 16 + len(fname)] = fname.encode('ascii')
    struct.pack_into('>I', rpt, 508, ~sum(struct.unpack('>127I', rpt[:508])) & 0xFFFFFFFF)
    return hfs, rpt


def hw_room(hw):
    """bytes stage 2 needs for the hardware test image hw (hwtest/mkimg.py: 32-byte header 'MHWT', version,
    code bytes, bss bytes, relocation count, entry offset; code; relocation offsets): stage 2 loads it,
    relocates it and clears its bss in place, so header + code + the larger of relocations and bss, in
    whole 4 KB; 0 without it"""
    if not hw: return 0
    assert hw[:4] == b'MHWT', 'hwtest image magic'
    _, _, code, bss, nrel, _ = struct.unpack('>6I', hw[:24])
    assert len(hw) == 32 + code + 4 * nrel, 'hwtest image size'
    return (32 + code + max(4 * nrel, bss) + 4095) & ~4095


def payload(s2, cart, ks, alloc, hw=b''):
    """stage 2, then the cartridge and Kickstart after stage 2's bss (so stage 2's variables never overlap
    them); the header fields of stage2.S filled (cfg_lba and the hardware test's block later). Stage 1's
    allocation (header +8) holds the payload, the Mac profile's buffers after it and the room of the
    hardware test image hw after those. Returns (bytearray, cart_off, ks_off)."""
    assert s2[4:8] == b'AOSB', 'stage2 header magic'
    # 512K, or 1M: a ROM with an extension image (the AROS ROM: aros-rom.bin, then aros-ext.bin, which stage 2 maps at
    # $E00000; mkimage.py --ext)
    assert len(ks) in (0x80000, 0x100000), 'Kickstart must be 512K (with an extension image 1M)'
    def pad4(b): return b + b'\0' * (-len(b) % 4)
    cart_off = (alloc + 15) & ~15
    assert len(s2) <= cart_off
    p = bytearray(cart_off)
    p[:len(s2)] = s2
    p += pad4(cart)
    ks_off = len(p)
    p += ks
    hw_off = ((len(p) + 15) & ~15) + PROFILE_ROOM
    room = hw_room(hw)
    struct.pack_into('>IIIIII', p, 8, hw_off + room + 16, cart_off, len(cart), ks_off, len(ks), len(p))
    s2_len, alloc2 = stage2_alone(s2, cart_off)
    struct.pack_into('>II', p, 36, s2_len, alloc2)
    # +44 hardware test: first block (absolute LBA, payload_part), image bytes, load offset, room
    struct.pack_into('>IIII', p, 44, 0, len(hw), hw_off if hw else 0, room)
    return p, cart_off, ks_off


def stage2_alone(s2, cart_off):
    """(bytes of the stage 2 copy on the HFS volume, whole blocks; stage 1's allocation when only it is
    read: its bss and the Mac profile's buffers) (stage1.S fallback)"""
    return (len(s2) + B - 1) // B * B, cart_off + 16 + PROFILE_ROOM


def loader_file(s2):
    """the contents of the file "Loader": stage 2 alone, whole blocks"""
    return bytes(s2) + bytes(-len(s2) % B)


def payload_part(pay, menu, pay_start, align=2048, end_align=None, hw=b''):
    """payload partition contents from pay_start: payload, menu module, hardware test image hw and the
    scratch area of the write tests (with hw), module table, report table and settings block in its last
    three blocks; its size a multiple of align blocks, or (end_align) its end on a multiple of end_align
    blocks. Returns (bytearray of the partition, dict of block numbers)."""
    file_len = len(pay)
    pay_blocks = (file_len + B - 1) // B
    menu_len = len(menu or b'')
    menu = (menu or b'') + b'\0' * (-menu_len % B)
    mod_blocks = len(menu) // B
    hw_blocks = (len(hw) + B - 1) // B
    scratch = SCRATCH_BLOCKS if hw else 0
    need = pay_blocks + mod_blocks + hw_blocks + scratch + RESERVED
    if end_align:
        part_blocks = (pay_start + need + end_align - 1) // end_align * end_align - pay_start
    else:
        part_blocks = ((need + align - 1) // align) * align
    cfg = pay_start + part_blocks - 1
    lay = dict(start=pay_start, blocks=part_blocks, pay_blocks=pay_blocks, file_len=file_len, cfg=cfg,
               rpt=cfg - 1, modt=cfg - 2, mod=pay_start + pay_blocks, mod_blocks=mod_blocks,
               hw=pay_start + pay_blocks + mod_blocks if hw else 0, hw_len=len(hw),
               scratch=pay_start + pay_blocks + mod_blocks + hw_blocks if hw else 0, scratch_blocks=scratch,
               alloc=struct.unpack_from('>I', pay, 8)[0])
    modt = bytearray(B)
    if menu:
        assert menu[:4] == struct.pack('>I', 0x3F3), 'menu module: not an AmigaDOS load file'
        struct.pack_into('>6I', modt, 0, 0x424D4F44, 1, lay['mod'], mod_blocks, menu_len,
                         ~sum(struct.unpack('>%dI' % (len(menu) // 4), menu)) & 0xFFFFFFFF)
        struct.pack_into('>I', modt, 508, ~sum(struct.unpack('>127I', modt[:508])) & 0xFFFFFFFF)
    p = bytearray(pay)
    struct.pack_into('>I', p, 32, cfg)
    struct.pack_into('>I', p, 44, lay['hw'])
    part = bytearray(part_blocks * B)
    part[:file_len] = p
    part[pay_blocks * B:pay_blocks * B + len(menu)] = menu
    if hw: part[(lay['hw'] - pay_start) * B:(lay['hw'] - pay_start) * B + len(hw)] = hw
    part[(lay['modt'] - pay_start) * B:(lay['modt'] - pay_start + 1) * B] = modt
    return part, lay


def stage1_params(s1, lba, blocks, alloc_bytes, s2_off=0, s2_len=0, alloc2=0):
    """stage1.S parameters from $3E4: p_s2off (byte offset of the file "Loader" in the HFS volume),
    p_s2len, p_alloc2, p_lba, p_blocks, p_alloc, p_unit (512-byte blocks)"""
    s1 = bytearray(s1)
    assert len(s1) == 1024 and s1[0:2] == b'LK', 'stage1 must be 1024 bytes of boot blocks'
    struct.pack_into('>IIIIIIH', s1, 0x3E4, s2_off, s2_len, alloc2, lba, blocks, alloc_bytes, 0)
    return s1


def boot_volume(s1, s2, cart_off, lay, name, profile_always=False, hfs_blocks=HFS_BLOCKS, hfs_start=HFS_START):
    """(HFS volume with the report files and "Loader", its boot blocks stage 1 with every parameter; report
    table block): the payload at lay['start'] (payload_part's layout)"""
    s2_len, alloc2 = stage2_alone(s2, cart_off)
    a1 = stage1_alloc(lay['file_len'], lay.get('alloc', 0))
    hfs, rpt = hfs_volume(stage1_params(s1, lay['start'], lay['pay_blocks'], a1),
                          name, profile_always, hfs_blocks, hfs_start, loader_file(s2))
    st, cnt = hfs_extent(hfs, 'Loader')
    assert cnt * B == s2_len and hfs[st * B:st * B + len(s2)] == bytes(s2), 'Loader: not one extent'
    hfs[0:1024] = stage1_params(s1, lay['start'], lay['pay_blocks'], a1, st * B, s2_len, alloc2)
    if lay.get('scratch'):                  # report table words 6, 7: the write tests' scratch area (report.h)
        struct.pack_into('>II', rpt, 24, lay['scratch'], lay['scratch_blocks'])
        struct.pack_into('>I', rpt, 508, ~sum(struct.unpack('>127I', rpt[:508])) & 0xFFFFFFFF)
    return hfs, rpt


def stage1_alloc(file_len, alloc=0):
    """stage 1's allocation: the payload, or stage 2's whole allocation alloc (header +8: the Mac profile's
    buffers and the hardware test's room after the payload) when larger, rounded up to 4096 bytes (a drive
    with 2048- or 4096-byte blocks reads whole blocks), and 16 bytes for the alignment"""
    return (max(file_len, alloc) + 4095) // 4096 * 4096 + 16


def build_image(driver, s1, s2, cart, ks, alloc, out=None, amiga=None, release=False, menu=None,
                profile_always=False, amiga_name=b'WB31', hw=b''):
    """the boot disk (README.md): returns (image bytes without the Amiga partition, layout dict); written to
    out (followed by the Amiga partition image file amiga) when out is given"""
    hfs_name, pay_name = (b'AmigaOS', b'AmigaOS Boot') if release else (b'aosmac68k', b'aosmac68k payload')
    drv_part, drv_entry, ddm_blk = load_driver(driver)
    pay, cart_off, ks_off = payload(bytearray(s2), cart, ks, alloc, hw)
    pay_start = HFS_START + HFS_BLOCKS
    part, lay = payload_part(pay, menu, pay_start, hw=hw)
    total = pay_start + lay['blocks']
    ami_start = ami_blocks = 0
    if amiga:
        asz = os.path.getsize(amiga)
        assert asz % B == 0, 'Amiga partition image must be whole 512-byte blocks'
        with open(amiga, 'rb') as f:
            assert f.read(3) == b'DOS', 'Amiga partition image must start with an AmigaDOS boot block'
        ami_start = (total + 2047) // 2048 * 2048
        ami_blocks = asz // B
        total = ami_start + ami_blocks
    hfs, rpt = boot_volume(s1, s2, cart_off, lay, hfs_name, profile_always)
    n = 5 if amiga else 4
    m = bytearray(63 * B)
    m[0:B] = pm_entry(1, 63, b'Apple', b'Apple_partition_map', 0x37, n)
    struct.pack_into('>I', drv_entry, 4, n)
    m[B:2 * B] = drv_entry
    m[2 * B:3 * B] = pm_entry(HFS_START, HFS_BLOCKS, hfs_name, b'Apple_HFS', 0xB7, n)
    m[3 * B:4 * B] = pm_entry(pay_start, lay['blocks'], pay_name, b'AOS31_Payload', 0x33, n)
    if amiga:
        m[4 * B:5 * B] = pm_entry(ami_start, ami_blocks, amiga_name, b'AOS31_FFS', 0x33, n)
    struct.pack_into('>I', ddm_blk, 4, total)
    img = bytearray((ami_start if amiga else total) * B)
    img[0:B] = ddm_blk
    img[B:64 * B] = m
    img[DRV_START * B:HFS_START * B] = drv_part
    img[HFS_START * B:pay_start * B] = hfs
    img[pay_start * B:pay_start * B + len(part)] = part
    img[lay['rpt'] * B:(lay['rpt'] + 1) * B] = rpt
    lay.update(total=total, cart_off=cart_off, ks_off=ks_off, cart_len=len(cart), ami_start=ami_start,
               ami_blocks=ami_blocks, driver_len=len(drv_part))
    if out:
        with open(out, 'wb') as f:
            f.write(img)
            if amiga:
                with open(amiga, 'rb') as a:
                    while True:
                        chunk = a.read(1 << 20)
                        if not chunk: break
                        f.write(chunk)
    return img, lay


def main(argv):
    release = '--release' in argv
    argv = list(argv)
    menu = None
    if '--menu' in argv:
        i = argv.index('--menu')
        menu = rd(argv[i + 1])
        del argv[i:i + 2]
    hw = b''
    ext = b''
    if '--ext' in argv:
        i = argv.index('--ext')
        ext = rd(argv[i + 1])
        assert len(ext) == 0x80000, 'extension image must be 512K'
        del argv[i:i + 2]
    if '--hwtest' in argv:
        i = argv.index('--hwtest')
        hw = rd(argv[i + 1])
        del argv[i:i + 2]
    profile_always = '--profile-always' in argv
    argv = [a for a in argv if a not in ('--release', '--profile-always')]
    driver, s1p, s2p, cartp, ksp, alloc_s, out = argv[1:8]
    amiga = argv[8] if len(argv) > 8 and argv[8] else None
    img, lay = build_image(driver, rd(s1p), rd(s2p), rd(cartp), rd(ksp) + ext, int(alloc_s, 0), out, amiga, release,
                           menu, profile_always, hw=hw)
    print('image %s: %d blocks (%.1f MB); HFS %d+%d; payload LBA %d, %d blocks, %d bytes; cart %d bytes at +%#x, ks at +%#x; menu module LBA %d, %d blocks; hwtest LBA %d, %d bytes; scratch LBA %d; report table LBA %d; settings LBA %d%s'
          % (out, lay['total'], lay['total'] * B / 1048576, HFS_START, HFS_BLOCKS, lay['start'], lay['pay_blocks'], lay['file_len'],
             lay['cart_len'], lay['cart_off'], lay['ks_off'], lay['mod'], lay['mod_blocks'], lay['hw'], lay['hw_len'], lay['scratch'], lay['rpt'], lay['cfg'],
             ('; AOS31_FFS partition LBA %d, %d blocks' % (lay['ami_start'], lay['ami_blocks'])) if amiga else ''))


if __name__ == '__main__':
    main(sys.argv)