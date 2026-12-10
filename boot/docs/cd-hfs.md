# CD-ROM, CD32 programs, Mac HFS volumes

CD-ROM units of macscsi.device and the CD filesystems, cd.device for CD32 programs, Mac HFS partitions as
read-only volumes. Index: ../README.md.

## CD-ROM

macscsi.device serves CD-ROM drives (peripheral device type 5) and mounts only the AOS31_FFS partitions
of a CD with an Apple partition map (the install CD, install.md "Install CD"); a CD filesystem mounts other
discs.

- Units: 0-6 = SCSI IDs; unit 7 = the first CD-ROM drive on the bus (lowest ID). Without a CD-ROM
  drive unit 7 opens as an empty drive, so a mounted CD0: stays empty and silent.
- Removable media: 2048-byte logical blocks from READ CAPACITY; medium state from TEST UNIT READY and
  the sense data; TD_CHANGENUM, TD_CHANGESTATE, TD_PROTSTATUS (CD-ROM: write protected), TD_EJECT
  (io_Length 1 = eject, 0 = load), TD_ADDCHANGEINT/TD_REMCHANGEINT (medium checked every 2 s while a
  change interrupt is registered), HD_SCSICMD with SCSIF_AUTOSENSE for audio/TOC commands. Blocks past
  the end of a disc read as zeros (CD filesystems read ahead in 32 KB chunks).
- Filesystem: `python3 -I cdfs/install.py <hdf>` puts the filesystem handler ("Filesystem handler" below)
  on a Workbench volume image as L:MacFileSystem with DEVS:DOSDrivers/CD0 (macscsi.device unit 7,
  Control = "LOWER", Activate = 1), mounted at every boot by the stock Startup-Sequence: ISO 9660 discs
  with Rock Ridge or Joliet names, HFS and HFS+ discs.
- `--amicdrom`: CD0 and MAC0-MAC3 with AmiCDROM 1.15 (Aminet disk/cdrom; ISO 9660, Rock Ridge, HFS) as
  L:cdrom-handler instead, for comparison.
- BlueSCSI v2: an image named "CD3 <name>.iso" (or .bin/.cue) on the SD card is a CD-ROM drive at ID 3;
  a folder CD3 with several images switches to the next image on eject.
- qemu: `-device scsi-cd,scsi-id=3,drive=cd0 -drive if=none,id=cd0,file=<iso>,media=cdrom,readonly=on`;
  monitor `eject -f cd0`, `change cd0 <iso> raw`.

## CD32 programs

`make cd32` builds out/cd32/cd.device, out/cd32/freeanim.library and out/cdtest; `python3 -I cd32/install.py <hdf>`
(after cdfs/install.py) puts them on a Workbench volume image as DEVS:cd.device, LIBS:freeanim.library and
C:cdtest and reports LIBS:lowlevel.library and LIBS:nonvolatile.library (both on the Workbench 3.1 disks).
A CD32 disc in the first CD-ROM drive then runs from CD0:: its S:Startup-Sequence executed from a Shell, or
its program started directly with the assigns that script makes. The CD32 boot itself (the disc started at
power-on, the CD32 boot animation) is not covered.

- cd.device: the commands of devices/cd.h (CD32 cd.device V40) on macscsi.device unit 7, carried out by a
  device task. CD_READ at any byte offset (whole sectors straight into the buffer, the rest through a
  16-sector read-ahead); CD_READXL (each CDXL node filled in turn, its IntCode called with a1 = IntData and
  a2 = the node, paced at the CD_CONFIG XL speed, 75 or 150 sectors per second); CD_INFO; CD_CONFIG;
  CD_TOCLSN and CD_TOCMSF (READ TOC); CD_PLAYTRACK, CD_PLAYMSF and CD_PLAYLSN (PLAY AUDIO(12) to the drive's
  analogue output); CD_PAUSE; CD_QCODELSN and CD_QCODEMSF (READ SUB-CHANNEL); CD_CHANGENUM and
  CD_CHANGESTATE (macscsi.device's); CD_GETGEOMETRY; CD_GETNUMTRACKS. A drive that refuses PLAY AUDIO gets a
  timed play: the request completes after the tracks' length, and CD_QCODE reports the position from the
  elapsed time, without sound. CD_ATTENUATE, CD_SEARCH, CD_MOTOR, CD_SEEK and CD_EJECT are accepted
  without effect; CD_ADDCHANGEINT and CD_ADDFRAMEINT are held until removed and never called.
  `make -C cd32 CDDEBUG=1 O=../out/cd32dbg`: every command (CD_READ: the first 16) on the serial console.
- freeanim.library 40.1: the CD32 library a program opens to release the boot animation's memory; no
  functions.
- bench/cdtest: CD_INFO, the TOC, CD_READ of the primary volume descriptor and of 100 bytes at an odd
  offset, CD_READXL over three nodes, CD_PLAYTRACK with CD_QCODELSN, CD_PAUSE and AbortIO, on the console.
- qemu's scsi-cd serves one data track (an ISO image): CD audio tracks are on a BlueSCSI "CD3 <name>.cue"
  image or a real disc only.
- Akiko trace (test builds): `make AKIKO=1 O=out/akiko1` (no Akiko: the ID reads 0) or
  `make AKIKO=2 O=out/akiko2` (ID $C0CACAFE, the chunky-to-planar register at $B80038, NVRAM I2C lines
  reading high, CD registers without interrupts) make the page $B80000 invalid: every access by a program
  is logged ("[akiko] read/write", then counts per register) and carried out once on the page made valid,
  traced (cart/akiko.c).
- Discs that take over the machine: a program that clears ExecBase and reads the disc through Akiko's CD
  controller itself (command and status rings, DMA buffers and interrupt flags at $B80004-$B80024) gets no
  answer, because no CD controller is behind $B80000. Last Ninja 3 (System 3, 1994) is one: its NINJA3,
  started by the disc's S:Startup-Sequence, writes $0 to address 4, sets SR to $2700, reads the pad through
  CIA-A PRA bit 7 and POTGO, then opens "cd0:" and loads NINJA.A with its own CD driver, repeating each
  call until it succeeds, so the screen stays black. Traced with `make AKIKO=2`:
  writes to $B80010, $B80014, $B8001D, $B8001F, $B80024, $B80008 and $B80020, reads of the ring indices
  $B80019, $B8001A and $B8001F. Its NVRAM routine uses $B80030. Such discs need
  Akiko's CD controller on macscsi.device, a part of the CD32 Kickstart profile (../../LATER.md
  "Kickstart profiles"). The WHDLoad install LastNinja3CD32 runs the same game files (its Disk.1 and
  Disk.2 are the disc's NINJA.A and NINJA.B, byte for byte).
- Not covered: Akiko in normal builds; the CD32 controller's serial protocol (programs that clock the pad
  through CIA-A PRA bit 7 and POTGO, WHDLoad CD32 installs among them); CD audio as digital samples.

## Mac volumes

macscsi.device scans the partition maps at boot: every Apple_HFS or Apple_HFSX partition with an HFS master
directory block or an HFS+ volume header, and every disk that is one bare volume, becomes a Mac partition
unit 8..15 (SCSI ID order, the boot disk first; listed on the serial console). A Mac partition unit is a
view of its disk whose block 1 is a one-entry partition map for that volume, so a handler that looks for
the first Apple_HFS entry finds each volume; it takes writes inside that volume only. cdfs/install.py
mounts units 8..11 as MAC0:..MAC3: with the filesystem handler (Control = "HFSFIRST"); units without a
volume stay empty. HFS volumes are read, and written when the mount entry has the WRITE option
(`cdfs/install.py <hdf> --write`); HFS+ volumes are read. HFS and HFS+ CD-ROMs mount on CD0:.

## Filesystem handler

L:MacFileSystem (macfs/, `make macfs`: out/macfs/MacFileSystem, 136 KB, loaded from the disk: nothing of it
is in the cartridge) is one AmigaDOS handler for CD-ROMs and Mac volumes on macscsi.device units (and on any
device with CMD_READ and TD_GETGEOMETRY: diskimage.device's ICD0:). It is built on ported code:

| Volume | Code | Access |
|---|---|---|
| HFS | libhfs of hfsutils 3.2.6 (Robert Leslie), macfs/libhfs/, with the fixes below | read, write (option) |
| HFS+, HFSX, HFS wrapper | the NetBSD HFS+ library (sys/fs/hfs/libhfs.c, Yevgeny Binder, Dieter Baron) as hfsfuse carries it, macfs/hfsplus/ | read |
| ISO 9660 | macfs/be_iso.c after FreeBSD stand/libsa/cd9660.c: Rock Ridge (NM with continuation areas, PX, TF, CL, RE, SL), the Amiga entry AS, Joliet | read |

macfs/vfs.c is the volume layer over the three (volume search, AmigaDOS paths, known objects, metadata
files), macfs/handler.c the packet side, macfs/libc.c the C library subset the ported code needs.

- Mount entry: FileSystem = L:MacFileSystem, Device, Unit, GlobVec = -1, Control = options:

  | Option | Effect |
  |---|---|
  | WRITE | HFS volumes take writes (a write-protected medium stays read only) |
  | HFSFIRST | HFS and HFS+ are looked for before ISO 9660 (the Mac side of a hybrid disc) |
  | LOWER | plain ISO 9660 names without a lower-case letter are shown in lower case |
  | NORR, NOJOLIET | Rock Ridge names, Joliet names not used |
  | PART=n | the n-th Apple_HFS partition of a disk opened by SCSI ID (units 0-6); 1 = the first |

- Volume search: the Apple partition map (512-byte or 2048-byte entries) or a bare volume for HFS and HFS+,
  the volume descriptors from sector 16 for ISO 9660. Names of an ISO 9660 disc: Rock Ridge when the root
  directory has NM entries; the ISO 9660 names as written when it has Amiga AS entries (Amiga mastering
  programs keep mixed-case names there); else Joliet; else ISO 9660 (without ";1").
- Names are shown in ISO Latin-1: Mac Roman (HFS), decomposed UTF-16 (HFS+), UCS-2 (Joliet), UTF-8 or ISO
  Latin-1 (Rock Ridge). A character without an ISO Latin-1 code gets a look-alike or "_", "/" and ":" in a
  name become "_"; such an object is found by its shown name. Names on an HFS volume: up to 31 characters,
  every one with a Mac Roman code (else "invalid component name").
- Mac attributes: the resource fork of a file "name" is the file "name.rsrc", not listed, found when no
  object of that name exists; on a writable HFS volume it is written the same way, and deleting it empties
  it. Type and creator are the comment "TTTT/CCCC" of a file without a comment of its own (none for
  "????/????"); a comment of that form set on a file (Filenote) sets type and creator, so Copy ... CLONE
  carries them between two such volumes. A resource fork is copied by its own name.
- AmigaDOS attributes: protection bits and comments are kept in UAE metadata files, one "_UAEFSDB.___" per
  directory in the form WinUAE writes on a volume without file streams (fsdb.cpp): 600-byte records of
  valid (1 byte), protection bits (4 bytes, big-endian), AmigaDOS name (257), name in the directory (257),
  comment (81). A record exists only for an object whose bits are not 0, whose comment is not empty or
  whose two names differ; the file is not listed and goes with the last record. Dates are the volume's own
  modification dates (1 s), as WinUAE takes them from the host. A written file loses its archive bit. A
  metadata file on a read-only volume (a WinUAE directory on a CD or an HFS+ volume) is read as well;
  an Amiga CD's Rock Ridge AS entries give protection bits and comments.
- Packets: locks, Examine, ExNext and ExAll (from a snapshot of the directory, so deleting while listing
  loses no entry), files (read, write, seek, SetFileSize, the lock and handle conversions, ChangeMode),
  delete, rename (across directories, case changes), CreateDir, SetProtect, SetComment, SetDate, Info,
  Relabel, Flush, Inhibit, notification (StartNotify on a file or a directory), ACTION_GET_DISK_FSSM.
  Links and record locks are not served.
- Medium changes: the volume leaves the DOS list with its medium; while locks refer to it, its entry stays
  and its locks are valid again when the same volume (name and creation date) returns. A symbolic link of a
  Rock Ridge disc is an empty file with its target in the comment.
- Writing HFS: changes are flushed within a second of a write and by Flush, Inhibit and ShutDown; a
  flushed volume is marked unmounted (drAtrb bit 8), so a medium taken away between two writes is clean.
  The last allocation block of a volume is not used (below).
- libhfs fixes (found by the random operation test and macOS fsck_hfs): a record that became the first of
  a B*-tree while splitting the first node got its new node's index record in front of record 0 (keys out
  of order, the new node's records unreachable: btree.c insertx); freed nodes and the nodes of a grown tree
  file are erased ("Unused node is not erased"); filStBlk and filRStBlk stay 0 ("Reserved fields in the
  catalog record have incorrect data"); the last allocation block is not given out, because fsck_hfs
  rejects an extent that ends at the volume's last block (dfalib/SVerify2.c ChkExtRec, "Invalid extent
  entry"); a rename reserves its catalog node first and puts the old record back when the new one is not
  inserted.
- Not covered: writing HFS+; files compressed by the Mac file system (decmpfs: an empty data fork); a
  journal with pending changes is not replayed (console line); ISO 9660 files of several extents (the
  first extent), High Sierra, UDF, sessions after the first; raw 2352-byte CD images.
- Tests: macfs/host/fstool (`make macfs-host`: out/macfs/host-<arch>/fstool, one per host architecture) runs the volume layer and the back ends
  on a disk image of the host: `fstool <image> [-o <options>] tree|cat|check|script|stress`. bench/fstest
  does the same through dos.library on the Amiga side: STRESS (random create, write, append, SetFileSize,
  rename, delete, CreateDir, SetProtection, SetComment, SetFileDate against a model in memory, every object
  verified at the end, a manifest written), TREE (every object with CRC-32, size, protection bits, date and
  comment), READ (timing), WAIT, NOTIFY. Suite tests cdfs and macvol ("Test suite").
- Write test: a round is a new HFS volume (hformat), some thousand random operations on it, then on the
  host fsck_hfs (the volume attached with hdiutil, not mounted), a listing by hfsutils, the manifest
  against the volume as machfs reads it (a Python HFS reader independent of libhfs: content, dates, and
  the metadata files' protection bits and comments) and against fstool. Rounds run with fstool on the
  host: 120 (3000 to 5000 operations each on volumes of 3, 4, 10 and 40 MB; the small ones run full some
  hundred times a round), every one clean. Rounds run in qemu with bench/fstest: 4 of 3000 operations on
  10 MB, 2 more of 3000 after the last change, and 5 of 4000 operations on 4 MB (500 to 660 writes into a
  full volume each), every one clean and with the same file and byte counts as the host's round of the
  same seed; the suite's macvol adds 600.
- Read test: images made by hdiutil (ISO 9660 with Joliet; HFS+ with a partition map, bare and journaled,
  HFSX; an HFS+ and ISO 9660 hybrid) and by xorriso (ISO 9660 level 1, Rock Ridge, Rock Ridge with
  Joliet, Joliet, a symbolic link) from one tree, every name, size and CRC-32 equal to the tree's, the
  resource fork included on HFS+; 26 disc images of the resource folders (AmigaOS 3.2 to 4.1, AROS, CD32
  titles, Mac OS 7.6 to 8.6 HFS discs and hybrids) read in full without an error.
- Speed against AmiCDROM 1.15 in qemu (-kernel bench, the same images, bench/fstest; two runs each):

  | Read | AmiCDROM 1.15 | Handler |
  |---|---|---|
  | ISO 9660 with Rock Ridge, a 24 MB file | 14.1 s, 12.3 s (1.7 to 2.0 MB/s) | 10.0 s, 9.4 s (2.4 to 2.6 MB/s) |
  | ISO 9660 with Rock Ridge, 323 files of 31.6 MB (TREE) | 42.8 s, 38.8 s | 16.9 s, 16.1 s |
  | HFS, a 24 MB file | 14.9 s, 13.5 s | 9.0 s, 8.7 s (2.7 MB/s) |
  | HFS, 323 files of 31.6 MB (TREE) | 48.1 s, 44.3 s | 16.5 s, 15.7 s |

  Writing HFS in qemu: 3000 random operations (5.6 MB of files left, about 30 MB written) in 220 to 290 s.
