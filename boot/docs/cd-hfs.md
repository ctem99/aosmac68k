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
- Filesystem: `python3 -I cdfs/install.py <hdf>` puts AmiCDROM 1.15 (Aminet disk/cdrom; ISO 9660, Rock
  Ridge, Mac HFS) on a Workbench volume image as L:cdrom-handler with DEVS:DOSDrivers/CD0 (macscsi.device
  unit 7, Activate = 1), mounted at every boot by the stock Startup-Sequence. Joliet discs show their
  ISO 9660 names.
- `--cdvdfs`: CD0 with CDVDFS 1.10 (Joliet names) instead; its HFS code hangs or crashes on HFS discs,
  and its handler needs an entry hunk in front (cdfs/entryhunk.py: the archive's first hunk begins with
  its version string, which DOS would run as code).
- `--system`: CD0 with the CD filesystem that comes with the system: Workbench 3.1 has
  L:CDFileSystem 40.11 (ISO 9660, 8.3 names); OS 3.5/3.9 use CacheCDFS 42.x (L:CacheCDFS on ClassicWB
  3.9). Mapping: the values of SYS:Storage/DOSDrivers/CD0 with Device = macscsi.device, Unit = 7,
  Activate = 1; for CacheCDFS also Control = "MD=0 LC=1 DC=8" (required) and StackSize = 8192.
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
- Not covered: Akiko in normal builds; the CD32 controller's serial protocol (programs that clock the pad
  through CIA-A PRA bit 7 and POTGO, WHDLoad CD32 installs among them); CD audio as digital samples.

## Mac HFS volumes

macscsi.device scans the partition maps at boot: every Apple_HFS partition with an HFS master directory
block, and every disk that is one bare HFS volume, becomes a Mac partition unit 8..15 (SCSI ID order,
the boot disk first; listed on the serial console). A Mac partition unit is a read-only view of its
disk whose block 1 is a one-entry partition map for that volume, so a handler that looks for the first
Apple_HFS entry finds each volume. cdfs/install.py mounts units 8..11 as MAC0:..MAC3: with AmiCDROM
("T F MI HF": Mac names converted to ISO-Latin-1); units without a volume stay empty. HFS+ is not
readable. Read only: no free read/write HFS filesystem for AmigaOS 3.x exists on Aminet (xfs 2.17 reads
Mac disks only; CrossMAC and MaxDOS are commercial). HFS CD-ROMs mount on CD0: (a bare HFS disc gets the
same one-entry map at block 1).
