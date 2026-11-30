#!/usr/bin/env python3
"""Build the aos31mac68k BlueSCSI disk image (Apple Partition Map, 512-byte blocks).

Layout (absolute blocks):
  0        DDM (from the donor disk, sbBlkCount updated)
  1..63    partition map: Apple_partition_map, Apple_Driver (donor), Apple_HFS, payload
  64..95   driver partition, copied verbatim from the donor (A/UX 3.1 disk: "Macintosh" Apple_Driver)
  96..     Apple_HFS "aos31mac68k" (hformat'ed, boot blocks = stage1.bin)
  ...      "aos31mac68k payload" (stage2 + cartridge + Kickstart), read by stage 1 with SCSI READ(10);
           its last block is the boot settings block (bootcfg.h; zero = nothing saved), written only
           by "Save" in the Early Startup Control (cart/bootmenu/)

usage: mkimage.py donor.img stage1.bin stage2.bin cart.bin ks.rom alloc_bytes out.hda [amiga_partition.hdf] [--release]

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
argv = [a for a in sys.argv if a != '--release']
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
struct.pack_into('>IIIIII', payload, 8, file_len + 16, cart_off, len(cart), ks_off, len(ks), file_len)


pay_blocks = (file_len + B - 1) // B
pay_part = ((pay_blocks + 1 + 2047) // 2048) * 2048      # + the boot settings block
PAY_START = HFS_START + HFS_BLOCKS
CFG_LBA = PAY_START + pay_part - 1
struct.pack_into('>I', payload, 32, CFG_LBA)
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
struct.pack_into('>IIIH', s1, 0x3F0, PAY_START, pay_blocks, file_len + 16, 0)

# HFS volume
with tempfile.TemporaryDirectory() as td:
    hp = os.path.join(td, 'v.hfs')
    with open(hp, 'wb') as f: f.truncate(HFS_BLOCKS * B)
    subprocess.run(['hformat', '-l', HFS_NAME.decode(), hp], check=True, stdout=subprocess.DEVNULL)
    hfs = bytearray(open(hp, 'rb').read())
assert hfs[0x400:0x402] == b'BD', 'hformat produced no HFS MDB'
hfs[0:1024] = s1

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
with open(out, 'wb') as f:
    f.write(img)
    if amiga:
        with open(amiga, 'rb') as a:
            while True:
                chunk = a.read(1 << 20)
                if not chunk:
                    break
                f.write(chunk)
print('image %s: %d blocks (%.1f MB); HFS %d+%d; payload LBA %d, %d blocks, %d bytes; cart %d bytes at +%#x, ks at +%#x; settings LBA %d%s'
      % (out, total, total * B / 1048576, HFS_START, HFS_BLOCKS, PAY_START, pay_blocks, file_len, len(cart), cart_off, ks_off, CFG_LBA,
         ('; AOS31_FFS partition LBA %d, %d blocks' % (AMI_START, AMI_BLOCKS)) if amiga else ''))
