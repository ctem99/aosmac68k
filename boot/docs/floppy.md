# Floppy drives

trackdisk.device on ADF images in RAM, the drive lines and disk DMA for trackloaders, the Floppy command,
disks at startup, limits. Index: ../README.md.

## Floppy drives

There is no floppy hardware; DF0:-DF3: are disk images of 880 KB (ADF, 901120 bytes) in RAM
(cart/floppy/).

- trackdisk.device (cart/floppy/trackdisk.c) replaces Kickstart's: the same commands, errors and public
  unit structure (CMD_READ/WRITE, TD_FORMAT, TD_RAWREAD/TD_RAWWRITE with MFM, TD_MOTOR, TD_SEEK,
  TD_CHANGENUM, TD_CHANGESTATE, TD_PROTSTATUS, TD_GETDRIVETYPE, TD_GETNUMTRACKS, TD_GETGEOMETRY,
  TD_REMOVE, TD_ADDCHANGEINT/TD_REMCHANGEINT, TD_EJECT, the ETD_ forms, TD_READ64, TD_WRITE64, TD_SEEK64,
  TD_FORMAT64 and their NSCMD_TD_ forms, and NSCMD_DEVICEQUERY). Sector I/O is a copy from or to the image. A disk change (insert, eject, write
  protection) counts the change counter and runs the change interrupts at once.
- Kickstart's disk.resource stays. It reads the drive IDs from the emulated lines, strap mounts DFn:
  for each drive, and trackdisk.device allocates a unit with AllocUnit as Kickstart's does.
- Drives: DF0: and DF1: unless Floppy Options says otherwise (HWINFO[17] bits 20-22: 1-4 drives;
  0 = 2; settings block version 3 [14] bits 4-6).
- Programs that drive the hardware themselves (trackloaders) find the lines and Paula's disk DMA
  (cart/floppy/drive.c). CIA-B PRB /MTR, /SELn, /SIDE, DIR and /STEP move the heads; CIA-A PRA /RDY
  (with the drive ID), /TK0, /WPRO and /CHNG answer, also at the PRA address mirrors. CIA-B FLG is the
  index pulse, once a revolution (200 ms). DSKLEN (two writes), DSKPT, DSKSYNC, ADKCON WORDSYNC, DSKBYTR,
  DSKBLK and DSKSYN work on AmigaDOS MFM tracks generated from the image: sync $4489, headers and
  sums as trackdisk writes them, 6250 words a track. A DMA write is decoded back into the image
  (every sector with correct sums). DMA runs at about 60 times a real drive's speed (2048 words per
  VIA tick), because loaders time out on CPU loops tuned for a 7 MHz 68000. The rotation position
  moves on in real time between transfers, so a read without WORDSYNC starts wherever the disk is.

### Disks at run time

`Floppy` (amiga/floppy.c; C:Floppy and the Workbench tool Tools/Floppy by amiga/install.py):

    Floppy                         lists the drives and their disks
    Floppy DF0: Work:game.adf      inserts a copy of the file (PROTECT: write protected)
    Floppy DF0: EJECT              ejects the disk
    Floppy DF0: SAVE [file]        writes the disk to its file (or to the file named)
    Floppy DF0: PROTECT|UNPROTECT  sets the write protection of the disk in the drive
    Floppy ... BOOT                restarts the machine afterwards (ColdReboot); the disks stay

A disk that was written to goes back to its file before it leaves the drive (EJECT or another
image), unless NOSAVE; the drive's filesystem is flushed first. From Workbench, icons selected
together with the tool go into DF0:, DF1:, ...; started alone, the tool opens a file requester for
DF0:.

### Disks at startup

Before DOS runs there is no filesystem, so an image reaches the drives in one of these ways:

- A SCSI disk of exactly 1760 blocks of 512 bytes is an ADF image: on a BlueSCSI the ADF file itself
  under an image name of the SCSI ID (a fixed drive HDn or a removable drive REn; the BlueSCSI Toolbox
  can switch the images of removable drives between starts). macscsi.device does not mount such
  disks. At a Mac startup the RomTag "trackdisk images" (priority 5, after macscsi.device and before
  strap mounts DFn:) reads them into the drives from DF0: on, in SCSI ID order.
- Early Startup Control ▸ Hardware Options ▸ Floppy Options...: Drives (1-4, used at the next start;
  saved with Save) and per drive DF0:-DF3: the disk in it, No Disk, the image of a SCSI disk of 1760
  blocks, or Image File..., which opens the file picker "Floppy Disk Images". The picker lists files
  named .adf or of 901120 bytes (name, size, the volume and drawer) on the boot partition (the first
  macscsi.device partition, DH0:, OFS or FFS) and on the Mac's HFS boot partition (the first Apple_HFS
  partition of the boot disk; ADFs can be copied there from Mac OS). Search: Whole Disk, or Folder (a
  path from the root such as Floppies or Floppies/Games, default Floppies; ghosted with Whole Disk)
  with or without Subdirectories. A search ends after 10 seconds, 50000 block reads or 500 files and
  the page says so ("choose a Folder"). The search choice stays across ColdReboot and Save writes it
  into the settings block (bootcfg.h). The cartridge reads the partitions itself (cart/floppy/
  adffile.c: AmigaDOS root block, hash tables and drawers; HFS master directory block and catalog leaf
  nodes; an HFS file in at most 3 extents). The picker (FilePick in cart/bootmenu/bootmenu.c) takes a
  title, a default folder and a file test, so that other file lists can use it. Write Protected. A disk
  from a file that was written to goes back into its file in place (the same blocks): on HFS whenever
  it leaves the drive, on FFS while DOS does not run (Floppy Options, the next start after a
  ColdReboot); afterwards C:Floppy writes it back through DOS (its name is the DOS path, for
  example DH0:Floppies/game.adf). OFS files are read only. fdf_blocks() gives a file's block list in file
  order for block I/O on files in place.
- The disks in the drives stay across a ColdReboot (Floppy ... BOOT, Early Startup Control Boot,
  Ctrl-Amiga-Amiga): a record in the handoff page ($F7F400, zeroed by the loader at every Mac
  startup) keeps each drive's image buffer, which the next start leaves out of exec's memory. Images
  are allocated in the Mac's fast RAM for this; an image whose buffer was not kept comes back from its
  SCSI disk, one read from a file is lost.

Strap boots DF0: before the hard disk (boot priority 5 against 0), as on an Amiga: a disk with a
valid boot block boots (games), a data disk falls through to DH0:. Considered and not used: a
reserved area on the boot disk (each disk change would write the boot disk).

### Limits

- Only what an ADF holds: tracks a program writes in another format (copy protection, custom save
  disks) keep only their valid AmigaDOS sectors; long tracks, weak bits and exact timing of the index
  against the data are not there. 3.5" DD only (no HD images, no 5.25" drives).
- DSKBYTR is set once a VIA tick (255 us): loaders that read the disk byte by byte through DSKBYTR
  instead of DMA do not work.
- The Mac's own floppy drive is not used. Whether its SWIM can read Amiga disks is open: the ISM
  reads IBM MFM sectors (PC disks), and it flags the $A1 mark an Amiga sync carries, but an Amiga
  sector has a shorter preamble than the ISM's start condition (diagnostics.md "Machine reports", floppy research,
  and HWProbe FLOPPY captures). If it reads them, a driver could fill the images here from real disks.
