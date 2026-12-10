# Tests

The test suite, the project's qemu build, the layout test, the model test bed, the build checks and the
bench command. Index: ../README.md.

## Test suite

    make test TEST_HDF=<hdf>              # = python3 -I tests/run.py --hdf <hdf>
    python3 -I tests/run.py --list        # tests and their boot path
    python3 -I tests/run.py --hdf <hdf> --mem 8 --only wb_rom   # every qemu run with that many MB of RAM (default 64)

<hdf>: a Workbench 3.1 volume image with Picasso96 2.0 (copied for each test, never modified).

### Test volume

Built in a scratch folder <d> (DESIGN.md D6; xdftool and python from /Volumes/osport/common/venv/bin, venv-arm64/bin on arm64 hosts):

    mkdir -p <d>/adfs   # amiga-wb31_{install,workbench,extras,storage,locale,fonts}.adf: links to the [!] ADFs of
                        # resources/os/install/amigaos/Workbench3.1, Workbench v3.1 rev 40.42 (1994)(Commodore)(M10)
    gunzip -c analysis/evidence/wb31_hdf_install/WB31-CLEAN.pre-install.hdf.gz > <d>/pre.hdf   # main checkout only
    xdftool <d>/wb31.hdf create size=350Mi + format WB31 ffs
    python -I tools/wb31_hdf_prep.py <d>/pre.hdf <d>/wb31.hdf
    python -I tools/wb31_hdf_install.py install <d>/adfs <d>/wb31.hdf <d>/manifest.json <d>/install.txt
    cp <d>/wb31.hdf <d>/wb31_p96.hdf && python3 -I boot/p96/install.py <d>/wb31_p96.hdf   # after make p96

Check: `wb31_hdf_install.py verify` gives 572 files, 92 directories, 3335024 bytes. A worktree also needs
boot/cart/ks.rom copied from the main checkout (not in git).

### Pinned versions

tests/run.py checks these at every start, before the build: one line each ("pin ok" or "pin BAD" with the
difference), also first in out/tests/summary.txt and in out/tests/pins.txt. A difference stops the run
(exit 2); --unpinned runs anyway, and --update-refs never stores references from such a run. The pins
are in tests/pins.py; a pin is changed there in the same commit as the references it moves.

| Item | Pinned | Checked |
|---|---|---|
| qemu | 11.1.2 with the 9 patches of tests/build_qemu.sh | the binary tests/qemu.py runs is /Volumes/osport/common/qemu-aos/bin/qemu-system-m68k on x86_64 hosts, qemu-aos-arm64/bin/qemu-system-m68k on arm64 hosts (QEMU set to another: BAD); its version line; BUILD.txt beside it names the script's tarball sha256, its patch list in order with the sha256 of each patch file of this checkout, and the binary's sha256 |
| gcc | m68k-elf-gcc 16.2.0 | `m68k-elf-gcc --version` |
| Kickstart | boot/cart/ks.rom: 40.63 (ROM header), CRC32 FC24AE0D | sha256 and the ROM checksum (sum with carry $FFFFFFFF) |
| Mac ROM | F1ACAD13, the 1 MB ROM tests/qemu.py starts (MAC_ROM) | stored checksum, the sum of the words from offset 4 |
| 68040.library | 68040 37.30 (18.1.93), from the Workbench 3.1 install | sha256 of LIBS:68040.library on the volume |
| Picasso96 | 2.0: rtg.library 40.3945, emulation.library 40.389, fastlayers.library 40.48, Picasso96API.library 2.300 | sha256 of each on the volume (the files of the archive's Picasso96Install/Libs) |
| WHDLoad | 20.1 (13.10.2026): C/WHDLoad of /Volumes/osport/resources/soft/amigaos/m68k/WHDLoad/WHDLoad_20.1_usr.lha | sha256 of C:WHDLoad when the volume has one (the test volume above has none; the WHDLoad loop's volumes have it) |

tests/ref/speed.txt begins with "# commit:" (the commit it was taken on, "with uncommitted changes" when
tracked files differed) and "# qemu:" (version, patch count, build id: the first 12 hex digits of a
sha256 over the version, the tarball's sha256 and each patch's name and sha256). The values that depend on
the host's architecture (tests/run.py SPEED_HOST_ITEMS: SCSI read 512 bytes, 12653-13441 commands per second on
arm64 against 15388-15956 on x86_64 with the same qemu build) are kept apart in tests/ref/speed-<arch>.txt (arch: Python's
platform.machine(), x86_64 or arm64), with the same lines and "# host:"; speed.txt holds all others. The
speed test compares speed.txt and this host's file, each only against a reference of the same qemu build;
another build is "Not comparable" until --update-refs, which rewrites speed.txt and this host's file only:
after a qemu build change the other host's file stays "Not comparable" until that host runs --update-refs.
A missing file for this host fails "Not compared: no reference tests/ref/speed-<arch>.txt".
A qemu patch changed in place (patched into the build tree by hand) fails the BUILD.txt check: rebuild
with `sh tests/build_qemu.sh`.
tests/run.py builds everything (make all p96 macfs macfs-host audtest sertest paulaser camdtest macmidi joytest reboot hwprobe crashtest fdhw fdtest floppy sprtest shrtest paulatest traptest cputest shutdown installer wintest vbrtest chkautoinc-test; the release test also
make RELEASE=1), runs the tests in qemu without a window (QEMU_DISPLAY=cocoa: with one) and with the sound to a WAV file or to none (3 at a time, -j), compares each with its
expected result, prints a summary table (also out/tests/summary.txt) and exits 1 on a failure (START
results included, see below).
Per test: out/tests/<test>/ with A.log, B.log, cmdline.txt, qemu.txt and screenshots.

| Test | Path | Expected |
|---|---|---|
| wb_rom | Mac ROM, single image | "SetSwitch on", no [alert]/[exc], screen = tests/ref/wb_rom.ppm.gz (1 % of the pixels, title bar masked), S:Boot.log starts with the cartridge's first line and holds every console line |
| wb_bench | -kernel out/vecs.elf | "SetSwitch on", no [alert]/[exc], screen = tests/ref/wb_bench.ppm.gz |
| menu | Mac ROM | mouse button held: Early Startup Control; Hardware Options..., Picasso96 Disabled, Display Updates Every Second Frame (two clicks on the cycle gadget), Memory Options..., 16 MB, Use, Use, Boot (pointer placed by screendumps); after the ColdReboot the settings line says Mac.card off, a 16 MB fast RAM limit and display every second frame, fast RAM total 16 MB, no SetSwitch |
| sound | -kernel | bench/audtest: 998.6 Hz for 1.00 s on qemu's WAV output (-audiodev wav), pitch within 2 %, duration within 15 % |
| serial | Mac ROM | bench/sertest (task priority 5) + bench/sertest_host.py (modem port on TCP, bytes to the Mac paced at the baud rate), scenario main: every check PASS; a quarter of the characters or more taken by the receive interrupt (the rest by the VIA tick), fewer interrupts than twice the characters |
| joystick | -kernel | bench/joytest; Command-Control-J; keypad 8/5/4/6 and Space: ReadJoyPort(1) up, down, left, right, red |
| multiview | Mac ROM | MultiView with an IFF ILBM (generated) from S:User-Startup: its green and blue bars on the screen, no [alert]/[exc] |
| reboot | Mac ROM | bench/reboot: ColdReboot, boot #02, "[reboot] later boot", Workbench; Kickstart's Line-A sites (analysis/gap-plan.md G5b, cart/vecs.c ks_aline) made at both starts, the same number, and their words put back by the early hook at the second ("Line-A words put back": 00 at the first) |
| sprites | -kernel | bench/sprtest: all 8 sprites with DMA (reuse in one list) and in manual mode (copper and CPU writes), an attached pair, BPLCON2 priorities in single and dual playfield (PF2H scroll), AGA BPLCON4 colour banks and 32-pixel sprites; every display pixel of each phase and the CLXDAT values equal bench/check_sprtest.py's model; the status overlay (Command-Control-O, diagnostics.md "Status overlay") on in phases 3 and 4: its line in the bottom 10 rows read back cell by cell against Kickstart's topaz 8 (fontgen.py glyphs; the labels, 40-50 renders a second, a render time from 1 to 19999 us), the pixels above it as the model; off again in phase 4: every pixel as the model |
| shres | -kernel | bench/shrtest on the ECS chip set (qemu `-append chipset=ecs`, see "Bench") and on the AGA chip set, super-hires: known colour registers in a 512-pixel window shown 1:1 (ECS Denise: one register for two pixels, upper and lower bits of the guns); sprites 0-3 with 70 ns pixels, an attached pair, BPLCON2 priorities, sprites across the window's edges, sprites 4-7 (ECS Denise: not shown, playfield cleared); the border (ECS Denise: lower bits of COLOR00); a 1264-pixel window shown 2:1 with the registers in graphics.library's super-hires encoding; DBLPF, 3 planes and hires with 5 planes (no bitplane DMA), 1 plane; AGA also 8 planes with 64-bit fetches, BPLAM, 256 colours and 35 ns sprites. Every pixel of the Mac screen of each phase and the CLXDAT values equal bench/check_shrtest.py's model. The model equals WinUAE's ECS Denise and Lisa (mainline of 2026-11-29) in every pixel of the display window, the border beside it and CLXDAT: bench/shrtest_winuae.py runs `shrtest SER` there |
| release | Mac ROM, single image | make RELEASE=1 with the trace scan clean (binaries and image), Workbench screen = tests/ref/release.ppm.gz, no serial output |
| hwprobe | Mac ROM | bench/hwprobe SYSTEM, CART, TEST, SCSI, DAFB, DISPLAY50 SECS=2, PDMA SIZE=256 WRITE, PDMA UNIT=3 SIZE=1024 (an ISO 9660 CD-ROM made by hdiutil at ID 3), EASC, COHERENCY, FPU and NMI SECS=6 (the monitor's `nmi` 2.5 s into window 1) from S:User-Startup: the twelve reports in S:Probe, all 10 blitter patterns pass; DAFB.txt: ROM checksum $F1ACAD13, video base at the frame buffer, a consistent vertical field, the cursor line interrupt (bit 2) cleared through +$10C every 16.6 ms (±300 us), no block write, colour registers read back, the VRAM timings, the CLUT read twice equal and written back without NOP with 0 bytes different, mask and lines put back, no access fault; Display50.txt: VHLINE 1240-1290 planned, the registers back at once and equal to those found; PDMA.txt: five kinds (blind read long and word moves, polled read, blind write long and word moves) without errors, no byte different in the reads and read-backs, READ(10) and WRITE(10) past the end with status 2, sense key 5, ASC $21, TEST UNIT READY good and a compared read after each; PDMA_CD.txt: the same reads of 2048-byte blocks and the READ past the end; EASC.txt: version $B0, nine refill rates 15000-40000 bytes a second with the median within 12 % of 22257, the six pan read-backs equal, A's write pointer still in the three record steps, everything put back as found; NMI.txt: window 1 entries equal to the extension's count, its burst held 60 ms-20 s, window 2 none, vector offset $07C, slot 31 put back; Coherency.txt: CACR $80008000 as found, in chip and fast memory every case as written (qemu has no cache model: C1 1, 1, 2, 2, 2; C2 $22222222, $33333333, $33333333; the C3 loop's new instruction in 999 of 999 passes at +0 and +4, CACR 0 and $80000000); FPU.txt: 68040.library 37.x, FSAVE null after FRESTORE of a null frame and idle after an FMOVE, the twelve instructions equal or within 4 ulp with no F-line exception with the library, none trapped with the skipping handler ("0 of 12; ... lists 8"), its check with the F-line word $F800 trapped (format 0, vector offset $02C, the word's own PC) with the FPU registers kept, slot 11 put back; serial.device answers afterwards, no [alert]/[exc] |
| pdmafault | Mac ROM, CD | qemu's 53C96 with a 2 ms stall after every 5000 bytes of pseudo-DMA data (tests/qemu-esp-pdma-stall.patch, `-global sysbus-esp.pdma-stall=5000`), a move the FIFO cannot serve a bus error: the boot and `HWProbe PDMA SIZE=256 WRITE` and `PDMA UNIT=3 SIZE=1024` (the hwprobe test's CD-ROM) from S:User-Startup; both reports as in the hwprobe test (no error, no byte different), each with bus errors resumed by the fix-up table (cart.S fix_tab) above 0; no drive turned to polled transfers ("polled from now on"), no [alert]/[exc] |
| profile | Mac ROM | P held during the stage 2 countdown: Mac profile.txt with every section (ROM checksum matching), Mac profile.bin records, the HFS volume readable by hfsutils, the takeover after it |
| crash | Mac ROM | bench/crashtest: six crash report entries, written at once (illegal instruction), at once (the A-line word $A123, no Line-A site: cart/cart.S aline_hook passes it on to exc_hook, "[exc] vector 0A" and exec's handler as before), at once (an access fault at $DFF1FE that the extension takes doing nothing through its fault loop test cell, diag.h D_LOOP_TEST, until the fault-loop guard of cart/chip.c acc_fault_c gives it up: "Fault loop: the same access fault 16 times in a row"), at once (the canary at the bottom of the interrupt stack written over through diag.h D_ISTACK, found by the VIA1 tick, cart/vbr.c istack_check: "Interrupt stack overflow", the canary's bytes in the Stack part, " isover 01" in the heartbeat), after 10 s with the SCSI bus held (zero divide) and at the next start (dead-end Alert(), whose SERPER write set up Paula's serial port on the SCC: the reset leaves no SCC interrupt on) |
| diag | Mac ROM | Early Startup Control, Hardware Diagnostic...: the page, Diagnostics.txt with every section and no RAM test error, Diagnostics.bin records |
| snapshot | Mac ROM | HWProbe SOFTWARE, REPORTS, SNAPSHOT and PROFILE (P held): S:Probe/Software.txt and Snapshot.txt, the level 1 copies, Snapshot.txt on the HFS partition |
| floppy | Mac ROM | an ADF on SCSI ID 4 boots: its boot block loads bench/fdhw (drive lines, index, WORDSYNC DMA reads, DMA write, read back through trackdisk.device; then TD_EJECT and ColdReboot); Workbench runs C:Floppy and bench/fdtest (trackdisk.device commands on DF0:, DOS on DF1:), the disk written back to its ADF file on the volume, Floppy ... BOOT: the kept image boots after the ColdReboot; every check ok, no [alert]/[exc] |
| fdmenu | Mac ROM | Early Startup Control, Hardware Options, Floppy Options...: 4 Drives; DF0: Image File...: the picker finds 2 files in Folder Floppies (DH0: hw.adf, bench/fdhw mode 3; the HFS boot partition's Floppies:blank.adf, made with hfsutils), 3 with Subdirectories (Floppies/Games/sub.adf), 4 with Whole Disk (far.adf); hw.adf chosen; DF1: Image File... searches the Whole Disk again and takes blank.adf; Save (the search choice in the settings block, checked afterwards); after Boot: 4 drives, DF0: boots and runs the hardware test, restarts with the modified disk, which goes back into hw.adf in place (checked in the file afterwards) and boots again; Workbench |
| ghost | Mac ROM | a boot image with faked capabilities (no serial port, no video chip, no sound chip; S2FLAGS=-DCAPS_FAKE=...): Serial Options... ghosted (its click opens nothing), Hardware Options shows Picasso96 Enabled ghosted and Automatic (Disabled) chosen, the Paula levels but Disabled ghosted, the click on Enabled refused; Use, Boot: Mac.card off after the ColdReboot |
| auto | Mac ROM | a settings block written as if saved on another machine (all manual, Picasso96 Enabled, 512 MB fast RAM limit, 1024x768 Display Mode, Paula Maximum): stage 2 takes memory and display mode back to Automatic (mask $0A; with $3000, MIDI Clock and Paula Serial, and $4000, Display Updates, which a version 4 block does not hold); the menu shows Automatic (AGA), (Enabled), (Mac Default), (Maximum); Joystick Layer Enabled, Use, Optimal Settings, Boot: after the ColdReboot the layer is off, fast RAM all and every frame drawn; then a version 6 block with Display Updates Every Second Frame ([14] bit 16): mask $0A, the cartridge draws every second frame, Workbench |
| profiles | Mac ROM | Joystick Options Layer Enabled, Use; Hardware Options Display Updates Every Second Frame, Use; Profiles...: Save As "game" and "gamex", Delete profile 2, Rename profile 1 to "games"; Optimal Settings, Boot: layer off, every frame drawn; a new qemu run on the same disk with key 1 held through the countdown: profile 1 in effect without the menu, layer on, every second frame drawn |
| paula | Mac ROM | one boot per Paula level (settings block written by the test): bench/paulatest with the WAV capture; Disabled silent on the left, Minimum/Standard/Maximum at 554.2 Hz (2 %) with the high-frequency ratio falling from level to level; each level's CPU cost from the cartridge log |
| fpu | Mac ROM | stage 2: FRESTORE of a null frame, then FSAVE: a null frame ("[s2] FPU reset state: FSAVE frame 00000000"), as on a 68040 |
| traps | Mac ROM | bench/traptest: VBR 0, then "move.w $DFF006,$3FC.w" (a custom-page read, trapped on VBR 0, and a write into page 0, trapped again): the IPL after it is the one before it (0); then BPLCON0 with LACE: VPOSR LOF takes both values; a trapped custom-register write at IPL 7 writes at most 60 bytes below sp (its format 7 frame); CIA-B timer B one-shot: TB seen in ICR, gone at the next read; a level 6 handler written at $78, CIA-B TB with its interrupt on: entered once at IPL 6 (SR $2600), autovector frame with vector offset $78 and the SR of IPL 0; CIA-B TB polled at IPL 6 in ICR and at IPL 7 in INTREQR: seen (vecs.c cia_live); at IPL 7 a CIA-B TB one-shot from $6000 polled after 52 ms without a CIA read: found below $3000 before its underflow (vecs.c cia_count, CIA_STEP); the fault contract's cases (chip.c acc_fault_c, analysis/gap-plan.md P1a), each by its bytes: MOVE16 into the custom page (COLOR24-31) and page 0 (vectors 252-255), TAS on each, a long written at $DFEFFE (its second half in the custom page), TAS on the custom page on VBR 0, MOVEM.W of CIA-B ICR on VBR 0 at IPL 6 (TB seen, gone at the next read); the M bit (analysis/gap-plan.md G3a): the extension's check at the start right (diag.h D_MBIT_SELF 1), and in user mode on a chip RAM page through the collector (cart/chip.c chip_mod_pages, D_FN_MOD_PAGES): M clear after a read 16 of 16 times, set after a read then a write 16 of 16; Line-A sites (analysis/gap-plan.md G5a; docs/cartridge.md "Line-A sites"): eight writes of the program made sites through diag.h D_FN_ALINE, each right by the cells it wrote in user mode (BLTAFWM word with N and Z of the CCR, BLTCPT long, INTENA off by d16(An) and on by abs.l through custom_write, BLTBPT immediate long, BLTALWM from an address register, BLTAFWM and BLTBPT from a d16(As) source with N of the CCR, G5b), the first into RAM and in supervisor mode, D_ALINE_N grown by at least the first six's nine writes (Kickstart's sites run in interrupts meanwhile), on VBR 0 (slot $28 guarded) the first again and another A-line word passed on to the handler at $28, the sites put back; at task level SERPER written, then 50 frames counted (no SCC interrupt storm with the console on channel B); Workbench, no [alert]/[exc] |
| cpu | -kernel | bench/cputest from S:User-Startup: MOVE from SR in user mode, 68000 RTE after a format error (entered through vector 14: qemu's RTE takes any format), vectors written at VBR (TRAP #15, level 4), an A-line word that is no Line-A site reaches the handler written at $28(VBR) with the frame's PC at the word (cart/cart.S aline_hook passes it on), every check ok, no [alert]/[exc] |
| cpumenu | Mac ROM | Early Startup Control, CPU Options...: 68000 (CPU Caches and 68000 Compatibility follow on Automatic), Use, Boot: the settings line, AttnFlags $8000 set by the cartridge, and "cputest INFO REBOOT" on Workbench reports AttnFlags with no CPU or FPU bit and CacheControl with no cache on, then ColdReboot once the mouse button (pressed by the test at that line) is held, at most 10 s later (a press that came after the reboot had begun was seen by neither boot); with the button held the menu opens again: CPU Automatic (68040), Use, Boot: the CPU equipped with Copyback, AttnFlags of a 68040 and both caches on |
| midi | Mac ROM | stage 2 measures no TRxC clock on qemu's SCC; Serial Options shows MIDI Clock Automatic (None) and Paula Serial Automatic (Modem Port); MIDI Clock 1 MHz, Save, Boot; after the ColdReboot serial.device has the clock for both ports and sertest_host.py scenario midi passes (31250 accepted, 30000 refused, 2048 bytes each way and MIDI messages at 31250: qemu ignores the clock source, so the data path at the nominal rate); the saved block is version 5 and the next Mac startup hands the setting over |
| paulaser | Mac ROM | bench/paulaser (Paula's serial registers on the modem port) against bench/paulaser_host.py, with a version 5 settings block that sets MIDI Clock 1 MHz: polled SERDAT/SERDATR at 9600, 1024 bytes in through the RBF interrupt (CRC-32) and echoed through the TBE interrupt, ADKCON UARTBRK on WR5, SERPER 112 in MIDI mode with a MIDI stream echoed, 100 bytes into the 64-character queue (the rest lost, OVRUN) |
| camd | Mac ROM | amiga/midi_install.py (camd.library 40.5, DEVS:Midi/macmidi), MIDI Clock 1 MHz in a version 5 settings block; bench/camdtest against bench/camdtest_host.py: plain interface (note on, note off and SysEx out, a note on in), MIDI Timepiece (smart routing mode at the first open; $F5 port selection with the status byte again after a change; input from ports 1 and 3 into separate links, a timing clock included) |
| print | Mac ROM | amiga/printer_prefs.py (ImagewriterII, serial port, unit 0); `Copy S:print.txt PRT:` with ANSI sequences: the host receives the driver's initialisation (ESC c ESC l0 ESC A), underline (ESC X / ESC Y), bold (ESC ! / ESC ") and the text |
| xfer | Mac ROM | C-Kermit 5A on the Amiga: 6 KB to the host (bench/kermit_rx.py; the host's C-Kermit 9.0.302 refuses received files on macOS) and 6 KB from the host's C-Kermit over a raw TCP socket; both files equal |
| slip | Mac ROM | net/slip_install.py --test (AmiTCP/IP 3.0b2, rhslip.device, unit 0 at 38400): ping -c 3 to the far end played by bench/slip_peer.py; 3 of 3 answered in SYS:slip-ping.txt |
| cdinstall | Mac ROM, CD | the install CD (mkcd.py: the test volume as Workbench 3.1 and install system) at SCSI ID 3 with an empty 512 MB disk at ID 0: Install DISK=0 SYSTEMS=1 from S:User-Startup returns 0 (on SER:); the disk alone then boots Workbench (SetSwitch on, DH0 on unit 0), no [alert]/[exc] |
| cdgui | Mac ROM, CD | the same CD with the installer from WBStartup: its window = tests/ref/cdgui.ppm.gz; Install..., Install in the requester; the last requester = tests/ref/cdgui_done.ppm.gz; the disk alone boots Workbench |
| cdfs | -kernel, CD | CD0: on the filesystem handler: an ISO 9660 disc with Joliet names made by hdiutil (a tree with long and accented names, a directory nine levels deep, files around the sector size) read in full by bench/fstest TREE, names and CRC-32 equal to the host's tree; a second disc and an HFS disc (hfsutils) after medium changes through the monitor; a Mac volume read and a write to it refused (error 214) without the WRITE option |
| macvol | -kernel | an HFS+ volume made by hdiutil (Apple partition map) read with names, CRC-32 and the resource fork equal to the host's tree; an HFS volume (hfsutils) with the WRITE option: StartNotify on a file and on its directory (bench/fstest NOTIFY), Copy SYS:C ALL CLONE to it and back equal in content, dates and protection bits, Protect, Filenote (a comment; "TEXT/ttxt" sets type and creator, seen by hfsutils), Rename, a resource fork written as "Sort.rsrc", Relabel, then 600 random operations (bench/fstest STRESS) without a mismatch; on the host fsck_hfs finds the volume clean (a host whose fsck_hfs dies by a signal on a one-file control volume made by hfsutils too, as macOS 27.0.1's does on every HFS volume with a file: not used, and the result says so) and macfs/host/fstool reads the manifest's objects back equal |
| windows | -kernel | bench/wintest: a 5-line hires bar whose DIWHIGH window ends at line $23, then a lores view in a second window (lines $2A-$121): the view fills the screen (green at the centre and the sides); past line 255: WAIT $FF07 then WAIT $FE,$DF (passed at once) and colour 1 blue, WAIT $FF,$DF then WAIT $10,$07 (line $110) and colour 1 magenta, both at the bottom of the screen; then a frame whose window stop lies below its start (DIWSTRT $2C81, DIWSTOP $2C21, DIWHIGH $0100: stop $021, start $081), open to the line's end: yellow at the centre and at x 600; then a wrapped window closed between $A1 and $C0 (DIWSTRT $2CC1, DIWSTOP $2CA1, DIWHIGH $0100) with sprite DMA on, sprite 0 at H $B0 in the closed part and sprite 1 at H $E0 in the open part (16 pixels of colour 17, red, lines $40-$4F): colour 0 at sprite 0's place and in the closed part, red at sprite 1's, yellow beside it (sprites clipped to the window, cart/sprite.c spr_pixels); then two copper gradients on colours 0 and 1 of a one-plane lores view (lines $2C-$12B, left half colour 1, right half colour 0; analysis/gap-plan.md G6, cart/vecs.c xm_build): 192 colours, every row of the Mac screen at x 160 and 480 in its line's exact colours (the frame CLUT), and 512 colours, more than the CLUT holds, every row in its line's colours through the RGB332 CLUT; each marker line is written before its list is set, so that the renderer's "[vecs] frame" line does not fall into it; no [alert]/[exc] |
| vbr0 | -kernel | bench/vbrtest installed as C:WHDLoad: after a write into page 0 above the vectors, its MOVEC to VBR is rerouted (control register $FFF), MOVEC 0 to VBR then VBR read back gives 0 with the CPU on the cartridge's table, a TRAP #0 with its handler at $80 and the supervisor stack at $600 is taken, an A-line word reaches the handler written at $28 (passed on by cart/cart.S aline_hook), VBR set back; Workbench, no [alert]/[exc] |
| speed | -kernel | qemu -icount shift=5,sleep=off (SPEED_ICOUNT; empty: the host clock): `HWProbe SPEED WRITE FORCE UNIT=2 ICON=52,72` from S:User-Startup; all 15 write forms right; each value of S:Probe/Speed.txt (docs/diagnostics.md "Speed set") within 15 % (SPEED_MARGIN) of tests/ref/speed.txt, SPEED_HOST_ITEMS of this host's tests/ref/speed-<arch>.txt: a cost above, a rate below fails; a reference of another qemu build is not compared ("Pinned versions"); out/tests/speed/compare.txt holds both columns and both commits; out/tests/speed/sites.txt the site list of the writes trapped since the start (tests/sites.py) |
| fullcheck | Mac ROM | Early Startup Control ▸ Full Check..., Restart: the Mac restarts, stage 2 runs the Mac part, AmigaOS starts and S:User-Startup's `HWProbe VALIDATE PENDING` the AmigaOS part; both parts' items in Full check.txt (reports.py --summary, 14 Mac and 38 AmigaOS items with their expected status), the one-shot flag cleared |
| validate | Mac ROM | F held: the Mac part; `HWProbe VALIDATE PENDING KEYS=20 WRITE POWEROFF` with F11 and Shift sent: F11, key-up loss and the scratch write test pass, left-only 440 Hz and right-only 880 Hz on qemu's WAV output (±10 %), qemu ends (soft power off) |
| hwtest | Mac ROM | D held: the hardware test; Hardware test.txt with 33 items passing ("FPU functions (FPSP)" among them: the F-line vector in the ROM), the tones per channel on the WAV output, a key restarts the Mac (a second stage 2 start) |
| aros | Mac ROM | the public build's ROM: `make O=out/aros KSROM=rom/aros/aros-rom.bin` (the build without cart/ks.rom: the AROS ROM of rom/aros/, its extension image at $E00000; out/aros/rom.sel names both), the test volume at SCSI ID 1: AROS runs its Startup-Sequence; each system requester (DF0 from AddBuffers, IPrefs's screen resets: 3 or 4; centred, its active title bar found in a screendump) answered with Left Amiga (F11) + B held 100 ms, the negative gadget; AROS's Workbook with no window, screen = tests/ref/aros.ppm.gz (1 %, 28 rows of title bar masked: memory figures), no [alert]/[exc]; the detail gives the requesters and the VERTB drops (analysis/aros-rom.md) |

qemu: the project's build, `sh tests/build_qemu.sh`: qemu 11.1.2 with the patches of tests/ (list in the
script's header) in /Volumes/osport/common/qemu-aos/bin/qemu-system-m68k, on arm64 hosts in
qemu-aos-arm64/bin (one build per host architecture). tests/qemu.py runs it when it exists; the QEMU environment variable overrides it. tests/qemu-m68k-fsave.patch (test fpu): stock qemu writes an idle FSAVE frame in the
FPU reset state; exec then stores the FPU registers at every task switch of every task, and the ROM
FastFileSystem's 512-byte coroutine stacks overflow: access faults at $FAEA60, $FAEA12 or $FAAB14 in
the task "DH0" (8 of 18 boots with file activity; 0 of 36 with the patch).
tests/qemu-m68k-movec-68040.patch: WHDLoad's CPU probe. tests/qemu-macfb-dafb-base.patch: the DAFB video
base registers move the displayed picture (Mac.card SetPanning, bench/p96swap). tests/qemu-darwin-poll.patch (optional, macOS
hosts): the main loop waits in whole milliseconds there, so the VIA1 tick reaches the guest at about
22 % of its 3916.8 Hz; with the patch 97 %. tests/qemu-scsi-daynaport.patch: device scsi-daynaport
(net/). tests/qemu-bluescsi-toolbox.patch: the BlueSCSI Toolbox commands (bench/hwprobe SCSI).
tests/qemu-esp-pdma-stall.patch (test pdmafault): `-global sysbus-esp.pdma-stall=N` makes the 53C96 stop filling or
emptying its FIFO for 2 ms (pdma-stall-us) after every N bytes of pseudo-DMA data, and a pseudo-DMA access the FIFO
cannot serve ends in a bus error that moves nothing (MEMTX_DECODE_ERROR: SSW ATC = 0), as the Quadra's port does
after its timeout; off (0) the device is stock qemu's. It also builds the SSW of a bus error from 0: stock qemu ORs
its bits into the previous access fault's SSW, so a bus error after an ATC fault read as an ATC fault.
tests/qemu-m68k-tlb-modified.patch (test traps): a read through a page whose descriptor has M clear enters the page
into qemu's TLB without write permission, so the first write after it walks the tables again and sets M, as the
68040 does (stock qemu set no M there: issue 3486; the extension's check at the start logged "after a write:
clear", traptest 0 of 16).

The qemu helpers (start with -display cocoa, monitor kept busy with 'info status' every 0.3 s,
screendump and PPM comparison, pointer placement, key and mouse input, log waiting, stop) are in
tests/qemu.py. A failed test runs once more (--retries); the failed run's
files stay in out/tests/<test>.run1/. A Mac ROM test that still fails with no stage 2 line ("[s2]")
in any of its serial logs (A.log and B.log, its runs' subfolders included; a test that stops before
qemu writes one is a FAIL) is reported as START: the Mac ROM did not start the boot image (happy Mac, or a
qemu "DOUBLE MMU FAULT" in the Mac ROM). The summary counts these apart from the failures, and the
exit status counts both (the release test prints nothing on the serial port and stays FAIL). Every qemu
start begins in 24-bit mode (PRAM $8A is 0), so the gate restarts the Mac once into 32-bit addressing,
through ReStart ($0A) at interrupt level 7; through ROMBase+$90 at level 0, 13 of 560 starts stop at the
happy Mac (analysis/machines.md section 8).
--update-refs stores new reference screens and the speed values (with the commit and qemu build: speed.txt,
and this host's speed-<arch>.txt with the host-dependent values), only from a run with every pin matching.

Layout test: `make layouttest TEST_HDF=<hdf>` (= python3 -I tests/layout.py) runs tests of the suite (--only,
serial by default) on cartridges with perturbed memory layouts: base, N bytes of code in cart/vecs.c, and an
N-byte array at the end of the cartridge's .bss, N = 16, 32, 64, 4096 (--pads). Each layout is built and
tested in its own copy of boot/ (out/layout/<layout>/); out/layout/summary.txt holds the result and the
addresses of cart_data, vbr_tab, istack and cart_bss_end per layout. A result that differs between layouts
points at a memory fault (a variable on a write-protected page, a stack running into its neighbour, a read
of memory never written) rather than at timing.

Model test bed: `python3 -I tests/models.py [--sys <Mac OS disk>] [--hdf <hdf>] [--db]` boots the image on every
68k Mac ROM in qemu's q800 machine and on every 68k Mac set of MAME 0.289 (tests/models_mame.lua reads
the status long and takes the screens), three at a time in visible windows, with the report table's
flag set (Mac profile at every start). It records how far each run gets (ROM, stage 1, stage 2,
message, returned to the ROM, takeover, Kickstart, Workbench), a screen per status change, the Mac
profile, and whether the Mac OS disk at the next SCSI ID starts after the return. Output:
out/models/summary.md, out/models/sheet.png and out/models/<run>/; --db writes the Mac profiles to
analysis/machines-db/ as emulated data. MAME ROM sets: MAME_ROMPATH (the non-merged sets of the Mac
drivers, device ROMs included).

Build checks: net/chkops.py checks every compiled binary (cartridge, stage 2, Mac.card, macfs, the net and
bench programs), in the functions of its symbol table only, for the m68k-elf-gcc 16.2 -O2 auto-increment
miscompile (net/chkautoinc.py) and for MOVE16, TAS, CAS, CAS2, ILLEGAL and gcc's TRAP #7; the cartridge
also for FPU instructions (--fpu). A test program's deliberate instruction is accepted in its function only
(--allow: crashtest child_illegal ILLEGAL, the hardware test t_cpu CAS). Switch tables (after gcc's dispatch
"jmp (2,pc,Xn.w)") are not read as code: a table ends at the nearest address a branch or one of its entries
reaches, and the code after it is decoded from there. Self tests: `make chkautoinc-test` (part of the
suite's build): a table word $2060 ("movea.l -(a0),a0") is not reported, the same pattern in real code is;
net/test_chkops.py: one function per rule is reported, a RomTag word $4AFC in data is not. The cartridge
build prints its room (cart/link.ld cart_room): the bytes the end of the crash record can still move before
the pages at $BFF000 and vbr_tab reach $F4DC00. The rest of vbr_tab's last page up to $F4DC00 (3 KB) holds .hibss
(cart/vecs.h HIBSS): zeroed buffers outside the image, which take none of the room.

## Bench

The same image on qemu with the real ROM:

    qemu-system-m68k -M q800 -m 32 -bios "<Quadra 800 ROM F1ACAD13>" \
      -device scsi-hd,scsi-id=0,drive=hd0 -drive if=none,id=hd0,file=out/HD00_512.hda,format=raw,snapshot=on \
      -serial file:A.log -serial file:B.log -display cocoa

Runs are in runs/ (drive.py layout).

On the -kernel bench (`-kernel out/vecs.elf`, no Mac ROM, no boot settings) the chip set presented is the
build's; `-append chipset=ocs`, `chipset=ecs` or `chipset=aga` presents that one (cart/vecs.c bootinfo), as
the Early Startup Control's Chip Set entry does on a Mac.
