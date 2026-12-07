# Devices: keyboard and mouse, SCSI transfers, disk image files

ADB keyboard and mouse mapping, block transfers of macscsi.device, diskimage.device. CD-ROM and Mac HFS
units of macscsi.device: cd-hfs.md. Index: ../README.md.

## Keyboard and mouse (ADB)

Command = Right Amiga, Option = Alt, F11 = Left Amiga (ADB keyboards send one code for both
Command keys), Help = Help, Del (forward delete) = Del, F1-F10 and the keypad as on an Amiga.
Control-click = right mouse button; a second mouse button (two-button ADB mice, qemu) is the right
button too. `make KEYLOG=1 O=out/keylog` builds a test cartridge that logs every key and
mouse-button change on the console (cart/adb.c).

## SCSI block transfers (macscsi.device)

macscsi.device moves block data by blind transfer (cart/scsi.c esp_blind: the 53C96's pseudo-DMA port
at $50F10100, a wait for the target at every 512-byte boundary, as macdrv's SCSIRBlind/SCSIWBlind). The
port is read and written a long at a time when the buffer is long-aligned, as the Quadra 800 ROM's SCSI
Manager does (ROM $408D1FB6 "move.l (a1),(a2)+", $408D20CA "move.l (a2)+,(a1)"), a word at a time otherwise.
Odd lengths, phase changes, non-block devices and every other phase stay polled; a block command that
fails blind is sent again polled and the drive stays polled; HD_SCSICMD is sent once either way (blind
only for READ/WRITE (6), (10), (12) to a block device with scsi_Length equal to the blocks named).
Measured in qemu at 64 MB (polled, then blind): HWProbe SCSI READ(10) at 512 bytes 120-141 to 200-211 KB/s,
8 KB 232-268 to 1580 KB/s, 64 KB 255-291 to 2467-2659 KB/s, CMD_READ 64 KB 256-278 to 2479-2868 KB/s; the
cdinstall test (tests.md "Test suite"; Workbench 3.1 from the CD, 512 MB disk) 111 s to 58-61 s from qemu start to the return
code, boot to the CD's DH0 9 s in both. Long moves against word moves, HWProbe SPEED SCSI: under qemu -icount
CMD_READ 64 KB 33672 to 60478 KB/s, CMD_WRITE 36817 to 66214 KB/s, 512-byte reads 11885 to 12778 per second; on the
host clock (a loaded host, runs alternated) CMD_READ 630-756 to 1091-1339 KB/s, CMD_WRITE 660-951 to 1087-1172 KB/s.

## 512-byte blocks on drives with larger blocks

The AmigaDOS partitions of the install CD have 512-byte blocks; the CD-ROM drive has 2048-byte blocks.
macscsi.device (cart/scsi.c rw512) serves such requests through two read windows of up to 64 KB each
(8 KB in all when 128 KB is not free). A part of a logical block that no window holds fills the window
used longest ago from that logical block on, in one READ(10). The fill is what the request needs, at
least one logical block, where no window ends there, and at least twice the last fill of the window that
ends there, up to 64 KB.
Whole logical blocks that no window holds go straight into the caller's buffer. A write to the unit, an
HD_SCSICMD and a change of the unit's change count drop the unit's windows.

Requests of the cdinstall test (tests.md "Test suite"; boot from the CD and Install DISK=0 SYSTEMS=1),
counted at the device: 2652 reads, 2022 of one 512-byte block, 193 of 72 blocks (the data blocks one
FastFileSystem file header lists), the rest between 2 and 70 blocks; 1976 start inside a 2048-byte
block. Commands to the CD-ROM drive (qemu trace scsi_req_parsed), before and after the windows: READ(10)
3493 to 797, of them one 2048-byte block 3066 to 411; bytes read 17031168 to 14651392. In qemu the
emulated drive has no seek and almost no command time: the copy (modem port "Copying Workbench 3.1" to
"Installed") takes 5.6-6.1 s before (five runs) and 5.1-6.1 s after (four runs).

## Disk image files

`python3 -I diskimage/install.py <hdf>` (after cdfs/install.py) installs diskimage.device 52.35 (Aminet
disk/misc/diskimage.m68k-aos.tar.bz2): DEVS:diskimage.device and plugins, LIBS:z.library and
bzip2.library, C:MountDiskImage and C:MountHDF, and two entries mounted at boot, empty until an image is
inserted: IDF0: (unit 0, floppy-sized FFS images) and ICD0: (unit 4, CD images with the filesystem handler).

    MountDiskImage DRIVE IDF0: Work:disk.adf
    MountHDF UNIT 8 HDF Work:partition.hdf      (mounts IHD8:, geometry from the file size)
    MountDiskImage UNIT 4 Work:disc.iso
