#!/usr/bin/env python3
"""Build the aos31mac68k BlueSCSI disk image (Apple Partition Map, 512-byte blocks).

Layout (absolute blocks):
  0        DDM (from the donor disk, sbBlkCount updated)
  1..63    partition map: Apple_partition_map, Apple_Driver (donor), Apple_HFS, payload
  64..95   driver partition, copied verbatim from the donor (A/UX 3.1 disk: "Macintosh" Apple_Driver)
  96..     Apple_HFS "aos31mac68k" (hformat'ed, boot blocks = stage1.bin)
  ...      "aos31mac68k payload" (stage2 + cartridge + Kickstart), read by stage 1 with SCSI READ(10);
           then the Early Startup Control module (--menu); its last eleven blocks are 8 profile blocks
           (zero = empty; written by the Early Startup Control's Profiles page), the module table,
           the report table and the boot settings block (bootcfg.h; zero = nothing saved), written
           only by "Save" in the Early Startup Control (cart/bootmenu/)

usage: mkimage.py donor.img stage1.bin stage2.bin cart.bin ks.rom alloc_bytes out.hda [amiga_partition.hdf] [--release]
                  [--menu bootmenu.mod] [--hwtest hwtest.img]

--menu: the Early Startup Control module (cart/bootmenu/bm_calls.h), an AmigaDOS load file. It goes
into the payload partition after the part stage 1 loads; the module table block (BMOD_TABLE = 2 blocks
before the settings block) records its blocks for the cartridge's stub. Without it the table block is
zero and the menu does not open.

--hwtest: the hardware test program (hwtest/, image made by hwtest/mkimg.py) after the menu module in
the AOS31_Payload partition; stage 2 reads it from there when D or F is held at the Mac startup (stage 1
does not load it). The partition also holds the scratch area of the write tests (report.h).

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
release = '--release' in sys.argv
argv = list(sys.argv)
menu = None
if '--menu' in argv:
    i = argv.index('--menu')
    menu = open(argv[i + 1], 'rb').read()
    del argv[i:i + 2]
hwtest_img = None
if '--hwtest' in argv:
    k = argv.index('--hwtest')
    hwtest_img = argv[k + 1]
    del argv[k:k + 2]
argv = [a for a in argv if a not in ('--release', '--profile-always')]
donor, s1p, s2p, cartp, ksp, alloc_s, out = argv[1:8]
amiga = argv[8] if len(argv) > 8 and argv[8] else None
HFS_NAME, PAY_NAME = (b'AmigaOS', b'AmigaOS Boot') if release else (b'aos31mac68k', b'aos31mac68k payload')
alloc = int(alloc_s, 0)

def rd(p): return open(p, 'rb').read()
dn = open(donor, 'rb')
head = bytearray(dn.read(HFS_START * B))
dn.close()
assert head[0:2] == b'ER', 'donor has no DDM'
s1, s2, cart, ks = bytearray(rd(s1p)), bytearray(rd(s2p)), rd(cartp), rd(ksp)
assert len(s1) == 1024 and s1[0:2] == b'LK', 'stage1 must be 1024 bytes of boot blocks'
assert len(ks) == 0x80000, 'Kickstart must be 512K'
assert s2[4:8] == b'AOSB', 'stage2 header magic'

def pad4(b): return b + b'\0' * (-len(b) % 4)
# The buffer starts with stage 2; its bss runs from the end of its file part to _alloc_end (alloc).
# Cartridge and Kickstart go after the bss, so stage 2's variables never overlap them.
cart_off = (alloc + 15) & ~15
assert len(s2) <= cart_off
payload = bytearray(cart_off)
payload[:len(s2)] = s2
payload += pad4(cart)
ks_off = len(payload)
payload += ks
file_len = len(payload)
PROFILE_ROOM = 0x18000      # after the payload: buffers of the Mac profile (s2prof.c), part of stage 1's allocation
# hardware test image (hwtest/mkimg.py): 32-byte header 'MHWT', version, code bytes, bss bytes, relocation
# count, entry offset; code; relocation offsets. Stage 2 loads it at hw_off of the buffer, relocates it and
# clears its bss there: hw_room = header + code + the larger of relocations and bss, aligned
hw = rd(hwtest_img) if hwtest_img else b''
if hw:
    assert hw[:4] == b'MHWT', 'hwtest image magic'
    _, _, hw_code, hw_bss, hw_nrel, _ = struct.unpack('>6I', hw[:24])
    assert len(hw) == 32 + hw_code + 4 * hw_nrel, 'hwtest image size'
    hw_room = (32 + hw_code + max(4 * hw_nrel, hw_bss) + 4095) & ~4095
else:
    hw_room = 0
hw_off = ((file_len + 15) & ~15) + PROFILE_ROOM
alloc_all = hw_off + hw_room + 16
struct.pack_into('>IIIIII', payload, 8, alloc_all, cart_off, len(cart), ks_off, len(ks), file_len)


pay_blocks = (file_len + B - 1) // B
menu_len = len(menu or b'')
menu = (menu or b'') + b'\0' * (-menu_len % B)
mod_blocks = len(menu) // B
hw_blocks = (len(hw) + B - 1) // B
SCRATCH_BLOCKS = 1024                                     # report.h RPT_SCRATCH_BLOCKS
RESERVED = 11               # 8 profiles, module table, report table, boot settings
pay_part = ((pay_blocks + mod_blocks + hw_blocks + SCRATCH_BLOCKS + RESERVED + 2047) // 2048) * 2048
PAY_START = HFS_START + HFS_BLOCKS
CFG_LBA = PAY_START + pay_part - 1
RPT_LBA = CFG_LBA - 1
MOD_TABLE_LBA = CFG_LBA - 2
MOD_LBA = PAY_START + pay_blocks
HW_LBA = MOD_LBA + mod_blocks
SCRATCH_LBA = HW_LBA + hw_blocks
modt = bytearray(B)
if menu:
    assert menu[:4] == struct.pack('>I', 0x3F3), 'menu module: not an AmigaDOS load file'
    struct.pack_into('>6I', modt, 0, 0x424D4F44, 1, MOD_LBA, mod_blocks, menu_len,
                     ~sum(struct.unpack('>%dI' % (len(menu) // 4), menu)) & 0xFFFFFFFF)
    struct.pack_into('>I', modt, 508, ~sum(struct.unpack('>127I', modt[:508])) & 0xFFFFFFFF)
struct.pack_into('>I', payload, 32, CFG_LBA)
# stage 2 header +36: hardware test: first block (absolute LBA), image bytes, load offset, room
struct.pack_into('>IIII', payload, 36, HW_LBA if hw else 0, len(hw), hw_off if hw else 0, hw_room)
total = PAY_START + pay_part
AMI_START = AMI_BLOCKS = 0
if amiga:
    asz = os.path.getsize(amiga)
    assert asz % B == 0, 'Amiga partition image must be whole 512-byte blocks'
    with open(amiga, 'rb') as f:
        assert f.read(3) == b'DOS', 'Amiga partition image must start with an AmigaDOS boot block'
    AMI_START = (total + 2047) // 2048 * 2048
    AMI_BLOCKS = asz // B
    total = AMI_START + AMI_BLOCKS

# stage 1 parameters
struct.pack_into('>IIIH', s1, 0x3F0, PAY_START, pay_blocks, alloc_all + 16, 0)

# HFS volume with the reserved report files (report.h, README.md "Machine reports"). hfsutils keeps
# its mount state in $HOME/.hcwd: HOME is the temporary directory, so parallel builds do not share it.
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

with tempfile.TemporaryDirectory() as td:
    hp = os.path.join(td, 'v.hfs')
    with open(hp, 'wb') as f: f.truncate(HFS_BLOCKS * B)
    env = dict(os.environ, HOME=td)
    def hfsu(*a): subprocess.run(list(a), check=True, stdout=subprocess.DEVNULL, env=env)
    hfsu('hformat', '-l', HFS_NAME.decode(), hp)
    hfsu('hmount', hp)
    for kind, name, size, slots, top in REPORTS:
        lp = os.path.join(td, 'f%d' % kind)
        with open(lp, 'wb') as f: f.write(text_file(size, slots, top) if top is not None else bytes(size))
        hfsu('hcopy', '-r', lp, ':' + name)
        if top is not None: hfsu('hattrib', '-t', 'TEXT', '-c', 'ttxt', ':' + name)
    hfsu('humount')
    hfs = bytearray(open(hp, 'rb').read())
assert hfs[0x400:0x402] == b'BD', 'hformat produced no HFS MDB'
hfs[0:1024] = s1
rpt = bytearray(B)
struct.pack_into('>8I', rpt, 0, 0x52505454, 1, len(REPORTS), 1 if '--profile-always' in sys.argv else 0, HFS_START, HFS_BLOCKS,
                 SCRATCH_LBA, SCRATCH_BLOCKS)
for i, (kind, name, size, slots, top) in enumerate(REPORTS):
    st, cnt = hfs_extent(hfs, name)
    assert cnt * B == size, '%s: %d blocks' % (name, cnt)
    struct.pack_into('>4I', rpt, 32 + 48 * i, HFS_START + st, cnt, slots, kind)
    rpt[32 + 48 * i + 16:32 + 48 * i + 16 + len(name)] = name.encode('ascii')
struct.pack_into('>I', rpt, 508, ~sum(struct.unpack('>127I', rpt[:508])) & 0xFFFFFFFF)

# partition map
ddm = head[0:B]
drv_entry = None
for i in range(1, 64):
    e = head[i * B:(i + 1) * B]
    if e[0:2] != b'PM': break
    typ = e[48:80].split(b'\0')[0]
    if typ.startswith(b'Apple_Driver') and struct.unpack('>I', e[8:12])[0] == 64:
        drv_entry = bytearray(e)
assert drv_entry is not None, 'donor driver partition entry at block 64 not found'

def entry(start, count, name, typ, status, nparts, data=None):
    e = bytearray(B)
    e[0:2] = b'PM'
    struct.pack_into('>III', e, 4, nparts, start, count)
    e[16:16 + len(name)] = name
    e[48:48 + len(typ)] = typ
    struct.pack_into('>III', e, 80, 0, data if data is not None else count, status)
    return e

N = 5 if amiga else 4
m = bytearray(63 * B)
m[0:B] = entry(1, 63, b'Apple', b'Apple_partition_map', 0x37, N)
struct.pack_into('>I', drv_entry, 4, N)
m[B:2 * B] = drv_entry
m[2 * B:3 * B] = entry(HFS_START, HFS_BLOCKS, HFS_NAME, b'Apple_HFS', 0xB7, N)
m[3 * B:4 * B] = entry(PAY_START, pay_part, PAY_NAME, b'AOS31_Payload', 0x33, N)
if amiga:
    m[4 * B:5 * B] = entry(AMI_START, AMI_BLOCKS, b'WB31', b'AOS31_FFS', 0x33, N)
struct.pack_into('>I', ddm, 4, total)

img = bytearray((AMI_START if amiga else total) * B)
img[0:B] = ddm
img[B:64 * B] = m
img[64 * B:HFS_START * B] = head[64 * B:HFS_START * B]
img[HFS_START * B:PAY_START * B] = hfs
img[PAY_START * B:PAY_START * B + file_len] = payload
if hw: img[HW_LBA * B:HW_LBA * B + len(hw)] = hw
img[RPT_LBA * B:(RPT_LBA + 1) * B] = rpt
img[MOD_LBA * B:MOD_LBA * B + len(menu)] = menu
img[MOD_TABLE_LBA * B:(MOD_TABLE_LBA + 1) * B] = modt
with open(out, 'wb') as f:
    f.write(img)
    if amiga:
        with open(amiga, 'rb') as a:
            while True:
                chunk = a.read(1 << 20)
                if not chunk:
                    break
                f.write(chunk)
print('image %s: %d blocks (%.1f MB); HFS %d+%d; payload LBA %d, %d blocks, %d bytes; cart %d bytes at +%#x, ks at +%#x; menu module LBA %d, %d blocks; hwtest LBA %d, %d bytes, room %d; scratch LBA %d; report table LBA %d; settings LBA %d%s'
      % (out, total, total * B / 1048576, HFS_START, HFS_BLOCKS, PAY_START, pay_blocks, file_len, len(cart), cart_off, ks_off, MOD_LBA, mod_blocks, HW_LBA, len(hw), hw_room, SCRATCH_LBA, RPT_LBA, CFG_LBA,
         ('; AOS31_FFS partition LBA %d, %d blocks' % (AMI_START, AMI_BLOCKS)) if amiga else ''))
