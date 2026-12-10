#!/usr/bin/env python3
"""run.py: build everything and run the standard checks in qemu (visible windows), each against its
expected result; summary table; exit status 1 on any failure (START results included).

usage: python3 -I tests/run.py --hdf WB.hdf [-j N] [--only a,b] [--no-build] [--keep] [--update-refs] [--unpinned]
  --hdf          Workbench 3.1 volume image with Picasso96 2.0 (env TEST_HDF); copied, never modified
  -j N           qemu runs at the same time (default 3)
  --only         comma-separated test names (see --list)
  --update-refs  store this run's screenshots as the references (tests/ref/*.ppm.gz) and the speed values
                 with this checkout's commit and qemu build (tests/ref/speed.txt; the host-dependent ones,
                 SPEED_HOST_ITEMS, in this host's tests/ref/speed-<arch>.txt only); only with every pin matching
  --unpinned     run although a pinned version differs (the start check of tests/pins.py: qemu build and
                 patches, gcc, Kickstart and Mac ROM checksums, 68040.library, Picasso96, WHDLoad); without
                 it such a run stops before the build (exit 2)
  --retries N    runs of a failed test repeated (default 1); the detail column names the run and
                 the first failure. A failed rom test whose serial logs (A.log, B.log) have no stage 2 line is
                 reported as START (the Mac ROM did not start the boot image; release builds print nothing and
                 stay FAIL), counted apart from the failures and in the exit status
Output: out/tests/<test>/ (A.log, B.log, screenshots, cmdline.txt, qemu.txt), out/tests/summary.txt (the
pinned items first, also in out/tests/pins.txt).

Tests (rom = real Quadra 800 ROM with the boot image; bench = -kernel out/vecs.elf):
  wb_rom     rom, single image: Workbench with Mac.card (SetSwitch on), no Alert or exception, screen
             against tests/ref/wb_rom.ppm.gz, S:Boot.log on the boot partition with the console text
  wb_bench   bench: Workbench with Mac.card, no Alert or exception, screen against tests/ref/wb_bench
  menu       rom: Early Startup Control opened with the mouse button held (the menu module read from
             the boot disk first; the capability table as stage 2 and the cartridge filled it); Hardware Options, Picasso96 Disabled,
             Display Updates Every Second Frame, Memory Options (16 MB, Use), Use, Boot; after the ColdReboot the settings
             line says Mac.card off, a 16 MB fast RAM limit and display every second frame, the fast RAM total is 16 MB,
             and no SetSwitch follows; then a boot disk without
             the module (module table cleared) with the button held: the log line, DH0 boots
  sound      bench: bench/audtest plays a 998.6 Hz tone for 1.00 s; qemu's WAV output checked for
             pitch (2 %) and duration (15 %)
  serial     rom: bench/sertest with bench/sertest_host.py over the modem port (TCP), scenario main;
             a quarter of the characters or more taken by serial.device's receive interrupt, fewer
             interrupts than twice the characters
  joystick   bench: bench/joytest; Command-Control-J, then keypad 8/5/4/6 and Space: ReadJoyPort(1)
             shows up, down, left, right and red in turn
  multiview  rom: MultiView with an IFF ILBM picture from S:User-Startup: window with its colours on
             the screen, no Alert or exception
  reboot     rom: bench/reboot calls ColdReboot from S:User-Startup; the second boot reaches Workbench;
             no menu module is loaded on either start
  sprites    bench: bench/sprtest draws all 8 sprites (DMA and manual mode, attached pairs,
             priorities, dual playfield, AGA colour banks); every display pixel of each phase and the
             CLXDAT values checked against bench/check_sprtest.py; the status overlay (Command-Control-O)
             on in phases 3 and 4: its line in the bottom 10 rows read back with Kickstart's topaz 8
             (labels, values in range), the pixels above as the model; off again in phase 4: every pixel
  shres      bench: bench/shrtest on the ECS chip set (qemu -append chipset=ecs) and on the AGA chip
             set: super-hires colour registers, sprites, border, plane limits, AGA 8 planes and 35 ns
             sprites; every pixel of the Mac screen of each phase and the CLXDAT values checked against
             bench/check_shrtest.py
  release    rom: make RELEASE=1 (binaries and the single image pass the trace scan, tests/scan.py), the
             image boots to Workbench (screen against tests/ref/release) with no serial output
  hwprobe    rom: bench/hwprobe SYSTEM, CART, TEST, SCSI, DAFB and DISPLAY50 reports in S:Probe
  profile    rom: P held during the stage 2 countdown: Mac profile.txt/.bin on the HFS partition
  crash      rom: bench/crashtest: four crash report entries (two at once, one an access fault loop given
             up; one after 10 s; one at the next start)
  diag       rom: Early Startup Control, Hardware Diagnostic...: Diagnostics.txt/.bin on the HFS partition
  snapshot   rom: HWProbe SOFTWARE, REPORTS, SNAPSHOT, PROFILE: S:Probe and Snapshot.txt on the HFS partition
  floppy     rom: boot block of an ADF on SCSI ID 4 runs bench/fdhw (drive lines, disk DMA reads and
             writes); then C:Floppy, bench/fdtest (trackdisk.device commands, DOS on DF1:), the disk
             written back to its file, Floppy ... BOOT: the kept image boots after the ColdReboot
  cdfs       bench: CD0: on the filesystem handler (macfs/): an ISO 9660 disc with Joliet names made by
             hdiutil read in full (bench/fstest TREE, checksums against the host's tree), a second disc and
             an HFS disc after medium changes, a Mac volume read and its write refused without WRITE
  macvol     bench: an HFS+ volume made by hdiutil read with its resource fork; an HFS volume with the WRITE
             option: Copy ALL CLONE both ways, Protect, Filenote, Rename, 600 random operations
             (bench/fstest STRESS); fsck_hfs, hfsutils and macfs/host/fstool on the image afterwards
  ghost      rom: faked capabilities (no serial port, no video chip; make S2FLAGS=-DCAPS_FAKE=...):
             Serial Options... ghosted, Picasso96 Enabled ghosted and its click refused, Disabled applied
  fullcheck  rom: Early Startup Control, Full Check..., Restart: the Mac restarts, the Mac part runs before
             AmigaOS, HWProbe VALIDATE PENDING the AmigaOS part; both in Full check.txt (reports.py --summary)
  validate   rom: F held: Mac part; VALIDATE PENDING WRITE POWEROFF with F11 and Shift sent: key items pass,
             tones left 440 Hz and right 880 Hz on qemu's WAV output, qemu ends (soft power off)
  hwtest     rom: D held: the hardware test without AmigaOS (hwtest/), Hardware test.txt, tones per channel,
             a key restarts the Mac
  auto       rom: a settings block from another machine (memory and display mode do not fit: Automatic),
             the resolved Automatic entries, a manual choice undone by Optimal Settings; a version 6 block
             with Display Updates Every Second Frame
  profiles   rom: Profiles page (Save As, Delete, Rename), Optimal Settings; a Mac restart with key 1
             held: profile 1 without the menu (its joystick layer and Display Updates)
  paula      rom: Paula Disabled, Minimum, Standard, Maximum (one boot each): bench/paulatest's segment A
             in qemu's WAV output (silent; 554.2 Hz; the filters' effect) and each level's CPU cost
  midi       rom: Serial Options: MIDI Clock and Paula Serial Automatic (None, Modem Port); MIDI Clock
             1 MHz saved; after the ColdReboot bench/sertest_host.py scenario midi (31250 baud through
             the TRxC clock setting; qemu ignores the clock: the data path at the nominal rate); the
             version 5 settings block handed over at the next Mac startup
  paulaser   rom: bench/paulaser drives Paula's serial registers on the modem port (polled, TBE and RBF
             interrupts, UARTBRK, SERPER 112 as 31250 with a MIDI Clock, the 64-character queue and
             OVRUN) against bench/paulaser_host.py
  camd       rom: camd.library 40.5 and the macmidi CAMD driver (amiga/midi_install.py); bench/camdtest
             against bench/camdtest_host.py: plain interface and MIDI Timepiece ($F5 addressing)
  print      rom: printer.device with Workbench 3.1's ImagewriterII driver on the modem port: the driver's
             codes (initialisation, underline, bold) and the text at the host
  xfer       rom: null-modem file transfer with Kermit both ways (C-Kermit 5A on the Amiga, the host's
             C-Kermit), the files compared
  slip       rom: AmiTCP/IP with SLIP on the modem port (net/slip_install.py --test): ping to the far end,
             played by bench/slip_peer.py
  cdinstall  rom: the install CD (mkcd.py: the test volume as Workbench 3.1 and install system) at SCSI ID 3
             with an empty disk at ID 0: Install DISK=0 SYSTEMS=1 from S:User-Startup returns 0; the disk
             alone then boots Workbench (SetSwitch on, DH0 on unit 0)
  cdgui      rom: the same CD without the S:User-Startup line: the installer window from WBStartup (screen
             against tests/ref/cdgui), Install... and Install clicked, the last requester (tests/ref/
             cdgui_done); the disk alone then boots Workbench
  fdmenu     rom: Early Startup Control, Floppy Options: 4 Drives, file picker (Folder, Subdirectories,
             Whole Disk; saved), DF0: an ADF of DH0:Floppies (boots, written back in place across a
             restart), DF1: an ADF of the HFS boot partition's Floppies
  fpu        rom: stage 2's FSAVE check: in the FPU reset state FSAVE writes a null frame, as on a
             68040 (qemu with tests/qemu-m68k-fsave.patch)
  traps      rom: bench/traptest: on VBR 0 an instruction that traps twice in the write trap leaves
             the IPL it had before (0); with BPLCON0 LACE, VPOSR LOF alternates; a trapped write
             puts no more than its 60-byte frame below sp; an ICR read clears CIA-B TB; a level 6
             handler written at $78 runs at IPL 6; CIA-B TB polled at IPL 6 (ICR) and 7
             (INTREQR) underflows; a one-shot polled after a 52 ms gap is
             seen in its window; MOVE16 and TAS into the custom page and page 0, a long
             across the custom page's start, TAS there on VBR 0 and MOVEM.W of ICR write
             and read the bytes expected; after a
             SERPER write the program goes on (no SCC interrupt storm)
  windows    bench: bench/wintest: a DIWHIGH bar, then a view in a second window: the view fills the screen;
             copper WAITs past line 255 (VP at or below the line passed at once); a window whose stop
             lies below its start (DIWHIGH clears stop H8) open to the line's end; a sprite in such a
             window's closed part hidden, one in its open part shown; copper gradients of
             192 colours shown exact (frame CLUT), of 512 through RGB332
  vbr0       bench: bench/vbrtest as C:WHDLoad: MOVEC VBR rerouted, VBR 0 virtual, a trap on a page-0 stack
  cpumenu    rom: Early Startup Control, CPU Options: 68000 (AttnFlags 0, caches off, after the reboot;
             cputest INFO), then 68040 (Equipped) again (68040 AttnFlags, both caches on)
  cpu        bench: bench/cputest from S:User-Startup: MOVE from SR in user mode, 68000 RTE after a
             format error, vectors written at VBR, a program's own level-4 autovector
  speed      bench with qemu -icount: HWProbe SPEED (tick, trapped writes, blitter, exceptions, flushes,
             VIA, renderer per mode, Mac.card, macscsi.device, Paula mixer per level, Workbench drag and
             drawer, trapped writes per second, write forms (FORCE; all right), reads on VBR 0); every value within 15 % of tests/ref/speed.txt,
             the host-dependent ones of tests/ref/speed-<arch>.txt (--update-refs stores this run's);
             out/tests/speed/sites.txt: the trapped writes' sites (tests/sites.py)
  aros       rom: the public build's ROM, built without cart/ks.rom (make O=out/aros KSROM=rom/aros/aros-rom.bin):
             AROS boots the test volume; its system requesters answered with Left Amiga (F11) + B; AROS's
             Workbook against tests/ref/aros (title bar masked), no Alert or exception
"""
import argparse, random, re, unicodedata, zlib, gzip, os, platform, shutil, socket, struct, subprocess, sys, threading, time

HERE = os.path.dirname(os.path.abspath(__file__))
BOOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import qemu as Q
import pins as PIN
import sites as SITES

OUT = os.path.join(BOOT, 'out')
TOUT = os.path.join(OUT, 'tests')
REF = os.path.join(HERE, 'ref')
CFG_VERSION = int(re.search(r'#define CFG_VERSION (\d+)', open(os.path.join(BOOT, 'bootcfg.h')).read()).group(1))
VENV = '/Volumes/osport/common/venv' + ('-arm64' if platform.machine() == 'arm64' else '')  # this host's amitools
XDF = os.environ.get('XDFTOOL', VENV + '/bin/xdftool')
PY = [sys.executable, '-I']
BAD = r'\[alert\]|\[exc\]|\[istack\]'      # [istack]: cart/vbr.c istack_check (an overflow, an ISTACKM slot in use)


class Fail(Exception):
    pass


def check(cond, what):
    if not cond: raise Fail(what)


def sh(cmd, **kw):
    r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, **kw)
    if r.returncode: raise Fail('Not completed: %s (exit %d: %s)' % (' '.join(cmd[:3]), r.returncode, r.stdout.strip()[-300:]))
    return r.stdout


# ---- disks
def clone(src, dst):
    if os.path.exists(dst): os.remove(dst)
    if subprocess.run(['cp', '-c', src, dst], stderr=subprocess.DEVNULL).returncode:
        shutil.copyfile(src, dst)


def prep_hdf(args, d, files=(), user_startup=None, card=None):
    """copy of the test volume with this build's Mac.card (or card), extra files and S:User-Startup"""
    hdf = os.path.join(d, 'wb.hdf')
    clone(args.hdf, hdf)
    env = dict(os.environ, MAC_CARD=card) if card else None
    sh(PY + [os.path.join(BOOT, 'p96', 'install.py'), hdf], env=env)
    for local, path in files:
        sh([XDF, hdf, 'write', local, path])
    if user_startup is not None:
        p = os.path.join(d, 'User-Startup')
        with open(p, 'w') as f: f.write(''.join(l + '\n' for l in user_startup))
        sh([XDF, hdf, 'write', p, 's/User-Startup'])
    return hdf


def scsi(i, path, snapshot=True):
    return ['-device', 'scsi-hd,scsi-id=%d,drive=hd%d' % (i, i), '-drive',
            'if=none,id=hd%d,file=%s,format=raw%s' % (i, path, ',snapshot=on' if snapshot else '')]


def rom_args(hdf):
    return scsi(0, os.path.join(OUT, 'HD00_512.hda')) + scsi(1, hdf)


def bench_args(hdf):
    return ['-kernel', os.path.join(OUT, 'vecs.elf'), '-g', '640x480x8'] + rom_args(hdf)


def apm_partition(img, ptype):
    """(start block, block count) of the first partition of that type in an Apple Partition Map"""
    with open(img, 'rb') as f:
        for blk in range(1, 64):
            f.seek(blk * 512); e = f.read(512)
            if e[:2] != b'PM': break
            if e[48:80].split(b'\0')[0] == ptype: return struct.unpack('>II', e[8:16])
    raise Fail('Not found: %s partition in %s' % (ptype.decode(), img))


def read_amiga_file(img, path, dst, d):
    """copy of a file from the AOS31_FFS partition of a single image"""
    start, count = apm_partition(img, b'AOS31_FFS')
    part = os.path.join(d, 'part.hdf')
    with open(img, 'rb') as f, open(part, 'wb') as o:
        f.seek(start * 512); left = count * 512
        while left:
            b = f.read(min(left, 1 << 22))
            if not b: break
            o.write(b); left -= len(b)
    if os.path.exists(dst): os.remove(dst)
    r = subprocess.run([XDF, part, 'read', path, dst], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    os.remove(part)
    return r.returncode == 0 and os.path.exists(dst)


# ---- screens
def masked(img, top=12):
    w, h, px = img
    return (w, h, bytes(w * 3 * top) + px[w * 3 * top:])


def screen_check(args, q, d, name, limit=0.01, top=12):
    img = q.screendump(os.path.join(d, name + '.ppm'))
    ref = os.path.join(REF, name + '.ppm.gz')
    if args.update_refs:
        os.makedirs(REF, exist_ok=True)
        with gzip.open(ref, 'wb') as f: f.write(b'P6\n%d %d\n255\n' % img[:2] + img[2])
        return 'reference stored'
    check(os.path.exists(ref), 'Not compared: screen (no reference %s; --update-refs)' % ref)
    with gzip.open(ref, 'rb') as f: data = f.read()
    tmp = os.path.join(d, name + '.ref.ppm')
    with open(tmp, 'wb') as f: f.write(data)
    diff = Q.compare(masked(img, top), masked(Q.read_ppm(tmp), top))
    check(diff <= limit, 'Not matched: screen (%.2f %% of the pixels differ, limit %.2f %%)' % (100 * diff, 100 * limit))
    return 'screen %.2f %% off' % (100 * diff)


OVL_H = 10        # cart/vecs.c OVL_H: the status overlay's rows at the bottom of the screen
OVL_RX = re.compile(r'Lost ticks +(\d+)  Render +(\d+)/s +(\d+) us  Traps +(\d+)/s  DF([-0-3]) ([- \d]{2})  SCSI ([-0-7])$')


def overlay_text(img):
    """the status overlay's line (cart/vecs.c ovl_draw) read from a screen: cells of 8 x OVL_H pixels from x 8 in the
    bottom OVL_H rows, background the colour at the row's start, each cell's rows 1-8 matched against Kickstart's
    topaz 8 (fontgen.py glyphs) and its rows 0 and 9 blank ('?' for a cell that matches no character); the rest of
    the rows must be background"""
    sys.path.insert(0, BOOT)
    import fontgen
    font = {tuple(g): chr(0x20 + i) for i, g in reversed(list(enumerate(fontgen.glyphs(open(os.path.join(BOOT, 'cart', 'ks.rom'), 'rb').read()))))}
    w, h, px = img
    y0 = h - OVL_H
    pix = lambda x, y: px[3 * (y * w + x):3 * (y * w + x) + 3]
    bg = pix(0, y0)
    cells = []
    for i in range(w // 8 - 1):
        rows = [sum(0x80 >> x for x in range(8) if pix(8 + 8 * i + x, y0 + r) != bg) for r in range(OVL_H)]
        cells.append('?' if rows[0] or rows[9] else font.get(tuple(rows[1:9]), '?'))
    text = ''.join(cells).rstrip(' ')
    stray = [(x, y) for y in range(y0, h) for x in list(range(8)) + list(range(8 + 8 * len(text), w)) if pix(x, y) != bg]
    check(not stray, 'Not background: overlay rows beside the text (first x %d y %d)' % stray[0] if stray else '')
    return text


def no_bad(q, start=0):
    import re
    m = re.search(BAD, q.log()[start:])
    check(not m, 'Alert or exception: ' + (q.log()[start + m.start():].split('\n')[0] if m else ''))


def istack_use(q):
    """the interrupt stack's deepest use in bytes from the last heartbeat (cart/vecs.c heartbeat " is"), or None"""
    import re
    m = re.findall(r'\[hb\] [^\n]* is ([0-9a-fA-F]{4})', q.log())
    return int(m[-1], 16) if m else None


# ---- tests
def t_wb_rom(args, d):
    hdf = prep_hdf(args, d)
    img = os.path.join(d, 'HD0_512-single.hda')
    sh(['make', '-s', '-C', BOOT, 'single', 'AMIGA_PART=' + hdf, 'SINGLE=' + img])
    os.remove(hdf)
    with Q.Qemu('wb_rom', d, scsi(0, img, snapshot=False)) as q:
        check(q.wait_log(r'SetSwitch on', 120), 'Not reached: Workbench (no "SetSwitch on")')
        time.sleep(15)
        no_bad(q)
        note = screen_check(args, q, d, 'wb_rom')
        time.sleep(15)                         # bootlog.c: last write 10 s after the Workbench process
        console = q.log()
    blog = os.path.join(d, 'Boot.log')
    check(read_amiga_file(img, 's/Boot.log', blog, d), 'Not found: S:Boot.log on the boot partition')
    text = open(blog, 'rb').read().decode('latin-1')
    first = '[vecs] cartridge early hook'
    check(text.lstrip('\n').startswith(first), 'Not matched: S:Boot.log start (%r)' % text[:60])
    check('SetSwitch on' in text, 'Not found: "SetSwitch on" in S:Boot.log')
    lines = [l for l in text.split('\n') if l and not l.startswith('[hb]')]
    missing = [l for l in lines if l not in console]
    check(not missing, 'Not in the console log: %d S:Boot.log line(s), first %r' % (len(missing), missing[:1]))
    os.remove(img)
    return note + ', S:Boot.log %d lines' % len(lines)


def t_wb_bench(args, d):
    hdf = prep_hdf(args, d)
    with Q.Qemu('wb_bench', d, bench_args(hdf), bios=False, console='A') as q:
        check(q.wait_log(r'SetSwitch on', 120), 'Not reached: Workbench (no "SetSwitch on")')
        time.sleep(15)
        no_bad(q)
        note = screen_check(args, q, d, 'wb_bench')
        use = istack_use(q)
        return note + (', interrupt stack deepest %d bytes' % use if use is not None else '')


def t_menu(args, d):
    hdf = prep_hdf(args, d)
    shot = os.path.join(d, 'p.ppm')
    with Q.Qemu('menu', d, rom_args(hdf)) as q:
        check(q.wait_log(r'taking over', 60), 'Not reached: stage 2 countdown')
        n = len(q.log())
        q.mouse_button(1)
        check(q.wait_log(r'Early Startup Control', 60), 'Not opened: Early Startup Control')
        check(q.wait_log(r'\[bootmenu\] menu module: \d+ bytes from block \d+\n', 5, start=n), 'Not loaded: menu module')
        # capability table (caps.h): stage 2's part (Quadra 800: machine 35, 68040 with FPU and MMU, EASC,
        # DAFB, SONIC, 2 serial ports) and the cartridge's SCSI part (IDs 0 and 1, disks)
        m = q.wait_log(r'\[bootmenu\] capabilities:([ 0-9A-Fa-f]*)\n', 5, start=n)
        check(m, 'Not handed over: capability table')
        f = m.group(1).lower().split()
        check(len(f) == 16 and f[:4] == ['23', '5', '3', '4'] and f[6] == '800000b0' and f[8] == '1c' and f[10] == '10110'
              and f[11] == '2' and f[13] == '80000003' and f[14] == 'ffffff00', 'Not matched: capability table (%s)' % m.group(1))
        q.mouse_button(0); time.sleep(2)
        check(q.click(465, 118, shot), 'Not clicked: Hardware Options...')
        time.sleep(1)
        check(q.click(388, 140, shot), 'Not clicked: Picasso96 Disabled')
        # Display Updates (a cycle gadget): Automatic (Every Frame) -> Every Frame -> Every Second Frame
        check(q.click(195, 244, shot), 'Not clicked: Display Updates')
        time.sleep(0.5)
        check(q.click(195, 244, shot), 'Not clicked: Display Updates (second time)')
        time.sleep(0.5)
        q.screendump(os.path.join(d, 'hardware.ppm'))
        # Memory Options (64 MB: Automatic, Maximum 57.75 MB, tiers 16 MB and 8 MB); Picasso96 Disabled and
        # Display Updates are kept
        check(q.click(275, 128, shot), 'Not clicked: Memory Options...')
        time.sleep(1)
        check(q.click(459, 136, shot), 'Not clicked: Memory 16 MB')
        check(q.click(111, 355, shot), 'Not clicked: Use (Memory Options)')
        time.sleep(1)
        check(q.click(111, 355, shot), 'Not clicked: Use')
        time.sleep(1)
        start = len(q.log())
        check(q.click(165, 355, shot), 'Not clicked: Boot')
        m = q.wait_log(r'boot #02', 60, start=start)
        check(m, 'Not rebooted: no second boot')
        m = q.wait_log(r'boot settings[^\n]*Mac\.card off', 30, start=m.start())
        check(m, 'Not applied: Picasso96 Disabled (settings line after the reboot)')
        check('fast RAM 16384 KB max' in m.group(0), 'Not applied: Memory 16 MB (settings line after the reboot)')
        check('display every second frame' in q.wait_log(r'boot settings[^\n]*', 1, start=m.start()).group(0), 'Not applied: Display Updates Every Second Frame (settings line after the reboot)')
        after = m.start()
        check(q.wait_log(r'fast RAM total 16384 KB', 30, start=after), 'Not applied: Memory 16 MB (fast RAM total)')
        check(q.wait_log(r'DH0: unit', 60, start=after), 'Not booted: DH0 after the reboot')
        time.sleep(20)
        check('SetSwitch on' not in q.log()[after:], 'Not applied: Mac.card started after the reboot')
        no_bad(q)
    # a boot disk without the module: the module table block (bm_calls.h BMOD_TABLE, 2 blocks before the
    # settings block, the payload partition's last block) cleared
    img = boot_copy(d)
    start, count = apm_partition(img, b'AOS31_Payload')
    with open(img, 'r+b') as f:
        f.seek((start + count - 3) * 512)
        check(f.read(4) == b'BMOD', 'Not found: module table of the boot image')
        f.seek((start + count - 3) * 512); f.write(bytes(512))
    with Q.Qemu('menu-nomod', os.path.join(d, 'nomod'), scsi(0, img) + scsi(1, hdf)) as q:
        check(q.wait_log(r'taking over', 60), 'Not reached: stage 2 countdown (no module)')
        q.mouse_button(1)
        m = q.wait_log(r'\[bootmenu\] Not loaded: menu module \(no module table on the boot disk\)', 60)
        check(m, 'Not logged: boot disk without the menu module')
        q.mouse_button(0)
        check(q.wait_log(r'SetSwitch on', 90, start=m.start()), 'Not reached: Workbench without the menu module')
        no_bad(q)
    os.remove(img)
    return 'Picasso96 Disabled, Memory 16 MB and Display Updates Every Second Frame applied via ColdReboot; no module: logged, Workbench'


def t_ghost(args, d):
    """ghosting with faked capabilities: a boot image whose stage 2 reports no serial port, no video
    chip and no sound chip (make S2FLAGS=-DCAPS_FAKE=...): Serial Options... ghosted (a click opens
    nothing), Hardware Options shows Picasso96 Enabled ghosted and Automatic (Disabled) chosen, the
    Paula levels but Disabled ghosted, a click on Enabled is refused; Use, Boot: Mac.card off after
    the ColdReboot"""
    o = os.path.join(OUT, 'capsfake')
    sh(['make', '-s', '-C', BOOT, '-j8', 'O=' + o, 'S2FLAGS=-DCAPS_FAKE=c[CAPS_SERIAL]=0,c[CAPS_VIDEO]=0,c[CAPS_SND]=0',
        os.path.join(o, 'HD00_512.hda')])
    hdf = prep_hdf(args, d)
    shot = os.path.join(d, 'p.ppm')
    with Q.Qemu('ghost', d, scsi(0, os.path.join(o, 'HD00_512.hda')) + scsi(1, hdf)) as q:
        check(q.wait_log(r'taking over', 60), 'Not reached: stage 2 countdown')
        q.mouse_button(1)
        check(q.wait_log(r'Early Startup Control', 60), 'Not opened: Early Startup Control')
        q.mouse_button(0)
        check(q.wait_log(r'\[bootmenu\] ghosted: Serial Options\.\.\. \(id 18\)', 10), 'Not ghosted: Serial Options...')
        time.sleep(2)
        q.screendump(os.path.join(d, 'main.ppm'))
        n = len(q.log())
        check(q.click(465, 182, shot), 'Not clicked: Serial Options...')
        time.sleep(1)
        check(q.click(465, 118, shot), 'Not clicked: Hardware Options...')
        m = q.wait_log(r'\[bootmenu\] ghosted: Enabled \(id 30\)', 10, start=n)
        check(m, 'Not ghosted: Picasso96 Enabled (or Serial Options... opened its page)')
        check('[bootmenu] entry: Automatic (Disabled)' in q.log()[n:], 'Not resolved: Picasso96 Automatic (Disabled) without a video chip')
        check('[bootmenu] ghosted: Minimum Standard Maximum (id 110)' in q.log()[n:], 'Not ghosted: Paula levels without a sound chip')
        time.sleep(1)
        q.screendump(os.path.join(d, 'hardware.ppm'))
        n = len(q.log())
        check(q.click(388, 115, shot), 'Not clicked: Picasso96 Enabled')
        check(q.wait_log(r'\[bootmenu\] refused: ghosted entry', 5, start=n), 'Not refused: Picasso96 Enabled')
        check(q.click(111, 355, shot), 'Not clicked: Use')
        time.sleep(1)
        start = len(q.log())
        check(q.click(165, 355, shot), 'Not clicked: Boot')
        m = q.wait_log(r'boot #02', 60, start=start)
        check(m, 'Not rebooted: no second boot')
        check(q.wait_log(r'boot settings[^\n]*Mac\.card off', 30, start=m.start()), 'Not applied: Picasso96 Disabled')
        no_bad(q)
    return 'Serial Options... and Picasso96 Enabled ghosted, the click refused, Disabled applied'


def settings_block(img, words, version=4):
    """write a settings block (bootcfg.h, version 4, 5 or 6) into the image: words = {index: value}"""
    start, count = apm_partition(img, b'AOS31_Payload')
    b = [0] * 128
    for k, v in words.items(): b[k] = v & 0xFFFFFFFF
    b[0], b[1] = 0x414F5343, version
    b[10] = ~sum(b[:10]) & 0xFFFFFFFF
    b[13] = ~sum(b[:13]) & 0xFFFFFFFF
    b[15] = ~sum(b[:15]) & 0xFFFFFFFF
    b[50] = ~(b[48] + b[49]) & 0xFFFFFFFF
    with open(img, 'r+b') as f:
        f.seek((start + count - 1) * 512)
        f.write(struct.pack('>128I', *b))


def t_auto(args, d):
    """Automatic settings (autocfg.h). A settings block saved "on another machine": every setting manual,
    Picasso96 Enabled, a 512 MB fast RAM limit and a 1024x768 display mode (neither fits qemu's 64 MB
    Quadra 800), Paula Maximum. Stage 2 takes the two that do not fit back to Automatic (mask $0A), and
    the settings versions 5 and 6 added (MIDI Clock, Paula Serial; Display Updates) are Automatic in a version 4
    block ($3000, $4000).
    The menu shows the resolved entries (Automatic (AGA), (Enabled), (Mac Default), (Maximum)); a manual
    choice (Joystick Options, Layer Enabled, Use), then Optimal Settings and Boot: after the ColdReboot
    the joystick layer is off again and every setting is automatic. Then a version 6 block with Display Updates
    Every Second Frame ([14] bit 16) and every setting manual: stage 2 keeps it manual (mask $0A, the two that
    do not fit), and the cartridge draws every second frame"""
    hdf = prep_hdf(args, d)
    img = boot_copy(d)
    dm = (1024 << 20) | (768 << 8) | 8
    settings_block(img, {2: 3, 3: 0x20000000, 4: 0, 5: 2, 6: 0x5B575658, 7: 0x31524C41, 8: 0x23454EFF, 9: 0,
                         11: dm, 14: 0, 48: 0, 49: 3})
    shot = os.path.join(d, 'p.ppm')
    with Q.Qemu('auto', d, scsi(0, img) + scsi(1, hdf)) as q:
        m = q.wait_log(r'\[s2\] automatic settings ([0-9a-f]{8})', 60)
        check(m and m.group(1) == '0000700a', 'Not fallen back: memory and display mode (%s)' % (m.group(0) if m else 'no line'))
        check(q.wait_log(r'taking over', 60), 'Not reached: stage 2 countdown')
        q.mouse_button(1)
        check(q.wait_log(r'Early Startup Control', 60), 'Not opened: Early Startup Control')
        q.mouse_button(0); time.sleep(2)
        n = len(q.log())
        check(q.click(465, 118, shot), 'Not clicked: Hardware Options...')
        for e in ('Automatic (AGA)', 'Automatic (Enabled)', 'Automatic (Mac Default)'):
            check(q.wait_log(r'\[bootmenu\] entry: ' + e.replace('(', '\\(').replace(')', '\\)'), 10, start=n), 'Not shown: ' + e)
        time.sleep(1)
        q.screendump(os.path.join(d, 'hardware.ppm'))
        check(q.click(275, 128, shot), 'Not clicked: Memory Options...')
        check(q.wait_log(r'\[bootmenu\] entry: Automatic \(Maximum\)', 10, start=n), 'Not shown: Automatic (Maximum)')
        time.sleep(1)
        q.screendump(os.path.join(d, 'memory.ppm'))
        check(q.click(527, 355, shot), 'Not clicked: Cancel (Memory Options)')
        time.sleep(1)
        check(q.click(527, 355, shot), 'Not clicked: Cancel (Hardware Options)')
        time.sleep(1)
        check(q.click(465, 150, shot), 'Not clicked: Joystick Options...')
        time.sleep(1)
        q.screendump(os.path.join(d, 'joystick.ppm'))
        check(q.click(24, 173, shot), 'Not clicked: Layer Enabled')
        check(q.click(111, 355, shot), 'Not clicked: Use (Joystick Options)')
        time.sleep(1)
        n = len(q.log())
        check(q.click(320, 287, shot), 'Not clicked: Optimal Settings')
        check(q.wait_log(r'Optimal Settings: every setting Automatic', 5, start=n), 'Not set: Optimal Settings')
        time.sleep(1)
        start = len(q.log())
        check(q.click(165, 355, shot), 'Not clicked: Boot')
        m = q.wait_log(r'boot #02', 60, start=start)
        check(m, 'Not rebooted: no second boot')
        m2 = q.wait_log(r'boot settings[^\n]*', 30, start=m.start())
        check(m2 and 'joystick layer off' in m2.group(0) and 'fast RAM all' in m2.group(0) and 'display every frame' in m2.group(0),
              'Not applied: Optimal Settings (%s)' % (m2.group(0) if m2 else 'no settings line'))
        no_bad(q)
    os.remove(img)
    img = boot_copy(d)
    settings_block(img, {2: 3, 3: 0x20000000, 4: 0, 5: 2, 6: 0x5B575658, 7: 0x31524C41, 8: 0x23454EFF, 9: 0,
                         11: dm, 14: 0x10000, 48: 0, 49: 3}, version=6)
    with Q.Qemu('auto-v6', os.path.join(d, 'v6'), scsi(0, img) + scsi(1, hdf)) as q:
        m = q.wait_log(r'\[s2\] automatic settings ([0-9a-f]{8})', 60)
        check(m and m.group(1) == '0000000a', 'Not kept: Display Updates of a version 6 block (%s)' % (m.group(0) if m else 'no line'))
        m2 = q.wait_log(r'\[vecs\] boot settings[^\n]*', 60, start=m.end())
        check(m2 and 'display every second frame' in m2.group(0), 'Not applied: Display Updates Every Second Frame (%s)' % (m2.group(0) if m2 else 'no settings line'))
        check(q.wait_log(r'SetSwitch on', 120, start=m2.end()), 'Not reached: Workbench drawn every second frame')
        no_bad(q)
    os.remove(img)
    return 'memory and display mode fell back to Automatic; entries resolved; Optimal Settings applied; version 6 block: every second frame'


def t_profiles(args, d):
    """Profiles page (bootmenu.c, docs/bootmenu.md "Profiles"): Joystick Options Layer Enabled, Use; Hardware Options
    Display Updates Every Second Frame, Use; Profiles...,
    Save As "game" (profile 1), Save As "gamex" (profile 2), Delete profile 2, Rename profile 1 to
    "games"; Cancel, Optimal Settings, Boot: the layer is off and every frame drawn after the ColdReboot.
    Then a Mac restart with key 1 held through the stage 2 countdown: profile 1 in effect without the menu
    (ColdReboot), the layer is on and every second frame drawn"""
    hdf = prep_hdf(args, d)
    img = boot_copy(d)
    shot = os.path.join(d, 'p.ppm')
    def typ(q, text):
        for ch in text: q.sendkey(ch); time.sleep(0.2)
    with Q.Qemu('profiles', d, scsi(0, img, snapshot=False) + scsi(1, hdf)) as q:
        check(q.wait_log(r'taking over', 60), 'Not reached: stage 2 countdown')
        q.mouse_button(1)
        check(q.wait_log(r'Early Startup Control', 60), 'Not opened: Early Startup Control')
        q.mouse_button(0); time.sleep(2)
        check(q.click(465, 150, shot), 'Not clicked: Joystick Options...')
        time.sleep(1)
        check(q.click(24, 173, shot), 'Not clicked: Layer Enabled')
        check(q.click(111, 355, shot), 'Not clicked: Use (Joystick Options)')
        time.sleep(1)
        check(q.click(465, 118, shot), 'Not clicked: Hardware Options...')
        time.sleep(1)
        for i in range(2):                      # Display Updates: Every Frame, then Every Second Frame
            check(q.click(195, 244, shot), 'Not clicked: Display Updates')
            time.sleep(0.5)
        check(q.click(111, 355, shot), 'Not clicked: Use (Hardware Options)')
        time.sleep(1)
        check(q.click(465, 214, shot), 'Not clicked: Profiles...')
        time.sleep(1)
        n = len(q.log())
        check(q.click(250, 276, shot), 'Not clicked: Name')
        typ(q, 'game')
        check(q.click(510, 96, shot), 'Not clicked: Save As')
        check(q.wait_log(r'\[bootmenu\] profile 1 saved: game\n', 10, start=n), 'Not saved: profile 1 game')
        n = len(q.log())
        check(q.click(300, 276, shot), 'Not clicked: Name (end)')
        typ(q, 'x')
        time.sleep(0.5)
        q.screendump(os.path.join(d, 'typed.ppm'))
        check(q.click(510, 96, shot), 'Not clicked: Save As')
        check(q.wait_log(r'\[bootmenu\] profile 2 saved: gamex\n', 10, start=n), 'Not saved: profile 2 gamex')
        time.sleep(1)
        q.screendump(os.path.join(d, 'profiles.ppm'))
        n = len(q.log())
        check(q.click(200, 124, shot), 'Not clicked: profile 2 in the list')
        check(q.click(510, 174, shot), 'Not clicked: Delete')
        check(q.wait_log(r'\[bootmenu\] profile 2 deleted', 10, start=n), 'Not deleted: profile 2')
        n = len(q.log())
        check(q.click(200, 109, shot), 'Not clicked: profile 1 in the list')
        check(q.click(300, 276, shot), 'Not clicked: Name (end)')
        typ(q, 's')
        check(q.click(510, 135, shot), 'Not clicked: Rename')
        check(q.wait_log(r'\[bootmenu\] profile 1 renamed: games\n', 10, start=n), 'Not renamed: profile 1')
        time.sleep(1)
        check(q.click(527, 355, shot), 'Not clicked: Cancel (Profiles)')
        time.sleep(1)
        check(q.click(320, 287, shot), 'Not clicked: Optimal Settings')
        time.sleep(1)
        start = len(q.log())
        check(q.click(165, 355, shot), 'Not clicked: Boot')
        m = q.wait_log(r'boot #02', 60, start=start)
        check(m, 'Not rebooted: no second boot')
        m2 = q.wait_log(r'boot settings[^\n]*', 30, start=m.start())
        check(m2 and 'joystick layer off' in m2.group(0) and 'display every frame' in m2.group(0), 'Not applied: Optimal Settings (%s)' % (m2.group(0) if m2 else 'none'))
        check(q.wait_log(r'SetSwitch on', 120, start=m.start()), 'Not reached: Workbench')
        no_bad(q)
    # a Mac restart (a new qemu on the same boot disk; qemu's system_reset aborts in translate.c with
    # this ROM), key 1 held through the countdown
    with Q.Qemu('profiles-key', os.path.join(d, 'key'), scsi(0, img, snapshot=False) + scsi(1, hdf)) as q:
        start = 0
        check(q.wait_log(r'taking over', 90), 'Not reached: stage 2 countdown after the restart')
        q.sendkey('1', 5000)
        check(q.wait_log(r'number key held: profile 1', 20, start=start), 'Not seen: key 1 at the takeover')
        m = q.wait_log(r'\[bootmenu\] profile 1: games \(number key\), ColdReboot', 60, start=start)
        check(m, 'Not chosen: profile 1 by its number key')
        m2 = q.wait_log(r'boot settings[^\n]*', 60, start=m.end())
        check(m2 and 'joystick layer on' in m2.group(0) and 'display every second frame' in m2.group(0), 'Not applied: profile 1 (%s)' % (m2.group(0) if m2 else 'none'))
        check('Early Startup Control (mouse button held)' not in q.log()[start:], 'Opened: the menu on a number-key start')
        check(q.wait_log(r'SetSwitch on', 120, start=m2.end()), 'Not reached: Workbench with profile 1')
        no_bad(q)
    os.remove(img)
    return 'Save As, Delete, Rename; Optimal Settings; key 1 started profile 1 without the menu'


def wav_left(path):
    """(rate, left channel samples) of a 16-bit PCM WAV (RIFF sizes not used, as in tone)"""
    d = open(path, 'rb').read()
    check(d[:4] == b'RIFF' and d[8:12] == b'WAVE', 'Not analysed: no WAV header')
    _, ch, rate, _, _, bits = struct.unpack('<HHIIHH', d[20:36])
    p = 12
    while p + 8 <= len(d) and d[p:p + 4] != b'data':
        p += 8 + struct.unpack('<I', d[p + 4:p + 8])[0]
    raw = d[p + 8:]
    raw = raw[:len(raw) // (2 * ch) * 2 * ch]
    return rate, struct.unpack('<%dh' % (len(raw) // 2), raw)[::ch]


def segment_a(rate, x, skip):
    """bench/paulatest segment A on the left channel: the first stretch louder than 1000 after skip
    seconds; its loop part (0.3 s to 3.3 s after the onset) -> (frequency, high-frequency ratio): the
    energy of the first difference against the signal's, divided by that of a pure sine of the same
    frequency (1.0 = a clean sine; resampling images and noise raise it, filters lower it)"""
    import math
    on = next((i for i in range(int(skip * rate), len(x)) if abs(x[i]) > 1000), None)
    check(on is not None, 'Not heard: segment A (left channel silent)')
    seg = x[on + int(0.3 * rate):on + int(3.3 * rate)]
    check(len(seg) > rate, 'Not complete: segment A in the WAV')
    m = sum(seg) / len(seg)
    seg = [v - m for v in seg]
    cross = sum(1 for i in range(1, len(seg)) if seg[i - 1] < 0 <= seg[i])
    f = cross / (len(seg) / rate)
    e = sum(v * v for v in seg)
    ed = sum((seg[i] - seg[i - 1]) ** 2 for i in range(1, len(seg)))
    return f, (ed / e) / (2 - 2 * math.cos(2 * math.pi * f / rate))


# seconds of the WAV before bench/paulatest: the Mac startup sounds end by 4.1 s; segment A starts once
# Workbench is up (8.0 s measured), which a faster startup moves earlier
PAULA_SKIP = 5


def t_paula(args, d):
    """Paula levels (cart/paula.c, audio.c; Hardware Options, Paula): one boot per level, the level set in
    a settings block of the boot disk (the other settings automatic); bench/paulatest from
    S:User-Startup with qemu's WAV output. Segment A (channel 0, left, 554.2 Hz loop): Disabled silent
    on the left (audio.device in segment D still heard on the right); Minimum, Standard and Maximum at
    554.2 Hz (2 %), Maximum's filters lowering the high-frequency ratio below Minimum's; the CPU cost of
    each level from the cartridge's log"""
    hdf = prep_hdf(args, d, [(os.path.join(OUT, 'paulatest'), 'c/paulatest')], ['paulatest'])
    names = ['Disabled', 'Minimum', 'Standard', 'Maximum']
    res = {}
    for lvl in range(4):
        sub = os.path.join(d, names[lvl].lower())
        os.makedirs(sub, exist_ok=True)
        img = os.path.join(sub, 'HD00_512.hda')
        clone(os.path.join(OUT, 'HD00_512.hda'), img)
        settings_block(img, {2: 3, 3: 0, 4: 0, 5: 2, 6: 0x5B575658, 7: 0x31524C41, 8: 0x23454EFF, 9: 0, 11: 0, 14: 0,
                             48: 0x00FF03FF & ~0x0200, 49: lvl})
        wav = os.path.join(sub, 'paula.wav')
        if os.path.exists(wav): os.remove(wav)
        with Q.Qemu('paula-' + names[lvl], sub, scsi(0, img) + scsi(1, hdf), audio_wav=wav) as q:
            m = q.wait_log(r'boot settings[^\n]*Paula (\w+)', 90)
            check(m and m.group(1) == names[lvl], 'Not set: Paula %s (%s)' % (names[lvl], m.group(0) if m else 'no line'))
            check(q.wait_log(r'\[pt\] E2 done', 180), 'Not played: paulatest (%s)' % names[lvl])
            c = q.wait_log(r'\[paula\] level %s: (\d+) per mille' % names[lvl], 10)
            check(c, 'Not measured: CPU cost of %s' % names[lvl])
            time.sleep(1)
            no_bad(q)
        os.remove(img)
        rate, x = wav_left(wav)
        cost = int(c.group(1))
        if lvl == 0:
            late = x[int(PAULA_SKIP * rate):]
            peak = max((abs(v) for v in late), default=0)
            check(peak < 300, 'Not silent: Paula Disabled, left channel peak %d' % peak)
            res[lvl] = (0, 0, cost)
        else:
            f, hf = segment_a(rate, x, PAULA_SKIP)
            check(abs(f - 554.2) <= 554.2 * 0.02, 'Not matched: %s pitch %.1f Hz (554.2 Hz)' % (names[lvl], f))
            res[lvl] = (f, hf, cost)
    check(res[2][1] < res[1][1], 'Not resampled cleanly: Standard high-frequency ratio %.3f, Minimum %.3f' % (res[2][1], res[1][1]))
    check(res[3][1] < res[2][1], 'Not filtered: Maximum high-frequency ratio %.3f, Standard %.3f' % (res[3][1], res[2][1]))
    return '; '.join('%s %s%d per mille' % (names[l], ('%.1f Hz hf %.3f, ' % res[l][:2]) if l else 'silent, ', res[l][2])
                     for l in range(4))


def tone(path):
    """(frequency, duration) of the tone in a 16-bit PCM WAV; the RIFF sizes are not used (a WAV
    of a qemu that did not quit cleanly has them 0)"""
    d = open(path, 'rb').read()
    check(d[:4] == b'RIFF' and d[8:12] == b'WAVE' and d[12:16] == b'fmt ', 'Not analysed: no WAV header')
    _, ch, rate, _, _, bits = struct.unpack('<HHIIHH', d[20:36])
    sw = bits // 8
    p = 12
    while p + 8 <= len(d) and d[p:p + 4] != b'data':
        p += 8 + struct.unpack('<I', d[p + 4:p + 8])[0]
    raw = d[p + 8:]
    raw = raw[:len(raw) // (2 * ch) * 2 * ch]
    check(sw == 2, 'Not analysed: WAV sample width %d' % sw)
    left = struct.unpack('<%dh' % (len(raw) // 2), raw)[::ch]
    peak = max(abs(v) for v in left) if left else 0
    check(peak > 1000, 'Not heard: WAV silent (peak %d)' % peak)
    thr = peak // 4
    idx = [i for i, v in enumerate(left) if abs(v) > thr]
    a, b = idx[0], idx[-1]
    seg = left[a:b]
    cross = sum(1 for i in range(1, len(seg)) if seg[i - 1] < 0 <= seg[i])
    dur = (b - a) / rate
    return cross / dur if dur else 0, dur


def t_sound(args, d):
    hdf = prep_hdf(args, d, [(os.path.join(OUT, 'audtest'), 'c/audtest')], ['audtest'])
    wav = os.path.join(d, 'sound.wav')
    if os.path.exists(wav): os.remove(wav)
    with Q.Qemu('sound', d, bench_args(hdf), bios=False, audio_wav=wav, console='A') as q:
        check(q.wait_log(r'\[audtest\] done, errors 0000', 120), 'Not played: audtest (no "done, errors 0000")')
        time.sleep(1)
    hz, dur = tone(wav)
    check(abs(hz - 998.6) <= 998.6 * 0.02, 'Not matched: pitch %.1f Hz (998.6 Hz expected)' % hz)
    check(abs(dur - 1.0) <= 0.15, 'Not matched: duration %.2f s (1.00 s expected)' % dur)
    return '%.1f Hz, %.2f s' % (hz, dur)


def free_port():
    s = socket.socket(); s.bind(('127.0.0.1', 0)); p = s.getsockname()[1]; s.close()
    return p


def t_serial(args, d):
    hdf = prep_hdf(args, d, [(os.path.join(OUT, 'sertest'), 'c/sertest')], ['Run >NIL: sertest'])
    port = free_port()
    ser = ['-chardev', 'socket,id=sa,host=127.0.0.1,port=%d,server=on,wait=off' % port, '-serial', 'chardev:sa']
    with Q.Qemu('serial', d, rom_args(hdf), extra_serial=ser) as q:
        r = subprocess.run(PY + [os.path.join(BOOT, 'bench', 'sertest_host.py'), 'tcp:127.0.0.1:%d' % port,
                                 '--wait', '180', '--log', os.path.join(d, 'host.log')],
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=900)
        with open(os.path.join(d, 'host.txt'), 'w') as f: f.write(r.stdout)
        fails = [l for l in r.stdout.split('\n') if l.startswith('FAIL')]
        passes = [l for l in r.stdout.split('\n') if l.startswith('PASS')]
        check(r.returncode == 0 and passes, 'Not passed: %d check(s) failed, first %r' % (len(fails), fails[:1] or r.stdout[-200:]))
        # serial.device's receive interrupt (Mac level 4): a good part of the characters taken by it
        # (the rest by the VIA tick, which runs often under qemu: 45-70 % seen), fewer interrupts than
        # twice the characters (no interrupt storm)
        import re
        m = q.wait_log(r'unit closed: (\d+) characters received, (\d+) by the receive interrupt, (\d+) interrupts', 10)
        check(m, 'Not logged: serial.device counters at the close')
        rx, rxi, irqs = (int(v) for v in m.groups())
        check(rxi * 4 > rx and irqs < 2 * rx, 'Not interrupt driven: %d of %d characters by the interrupt, %d interrupts' % (rxi, rx, irqs))
        no_bad(q)
        use = istack_use(q)
    return '%d checks passed, %d of %d characters by the receive interrupt; interrupt stack deepest %s bytes' % (len(passes), rxi, rx, use)


def t_midi(args, d):
    """MIDI mode of serial.device (cart/devices/serial.c) and its settings. The Mac startup measures no
    clock on qemu's SCC (stage 2, sccclk.h: no TRxC clock, nothing sent). Early Startup Control, Serial
    Options: MIDI Clock Automatic (None), Paula Serial Automatic (Modem Port); MIDI Clock 1 MHz, Save,
    Boot. After the ColdReboot serial.device has the clock for both ports and bench/sertest_host.py
    scenario midi passes (31250 accepted, transfers and MIDI messages at 31250: qemu ignores the clock
    source, so this is the data path at the nominal rate). The saved block is version 5 with the clock
    and the setting manual; the next Mac startup hands it over again"""
    hdf = prep_hdf(args, d, [(os.path.join(OUT, 'sertest'), 'c/sertest')], ['Run >NIL: sertest'])
    img = boot_copy(d)
    port = free_port()
    ser = ['-chardev', 'socket,id=sa,host=127.0.0.1,port=%d,server=on,wait=off' % port, '-serial', 'chardev:sa']
    shot = os.path.join(d, 'p.ppm')
    with Q.Qemu('midi', d, scsi(0, img, snapshot=False) + scsi(1, hdf), extra_serial=ser) as q:
        m = q.wait_log(r'\[s2\] TRxC clock: modem port (\d+) kHz \((\d+) CTS changes\), printer port (\d+) kHz', 60)
        check(m and m.group(1) == '0' and m.group(3) == '0', 'Not measured: TRxC clock (%s)' % (m.group(0) if m else 'no line'))
        check(q.wait_log(r'taking over', 60), 'Not reached: stage 2 countdown')
        q.mouse_button(1)
        check(q.wait_log(r'Early Startup Control', 60), 'Not opened: Early Startup Control')
        q.mouse_button(0); time.sleep(2)
        n = len(q.log())
        check(q.click(465, 182, shot), 'Not clicked: Serial Options...')
        for e in ('Automatic (None)', 'Automatic (Modem Port)', 'Automatic (Enabled)'):
            check(q.wait_log(r'\[bootmenu\] entry: ' + e.replace('(', '\\(').replace(')', '\\)'), 10, start=n), 'Not shown: ' + e)
        time.sleep(1)
        q.screendump(os.path.join(d, 'serial_options.ppm'))
        for i in range(3):                                   # Automatic -> None -> 0.5 MHz -> 1 MHz
            check(q.click(300, 295, shot), 'Not clicked: MIDI Clock')
            time.sleep(0.5)
        q.screendump(os.path.join(d, 'midi_1mhz.ppm'))
        check(q.click(319, 355, shot), 'Not clicked: Save (Serial Options)')
        ms = q.wait_log(r'settings saved to block (\d+)', 20)
        check(ms, 'Not saved: settings')
        sblk = int(ms.group(1))
        time.sleep(1)
        start = len(q.log())
        check(q.click(165, 355, shot), 'Not clicked: Boot')
        m = q.wait_log(r'boot #02', 60, start=start)
        check(m, 'Not rebooted: no second boot')
        check(q.wait_log(r'serial\.device 40\.1:[^\n]*MIDI Clock 2/2', 60, start=m.start()), 'Not applied: MIDI Clock 1 MHz (serial.device)')
        r = subprocess.run(PY + [os.path.join(BOOT, 'bench', 'sertest_host.py'), 'tcp:127.0.0.1:%d' % port, '--scenario', 'midi',
                                 '--wait', '240', '--log', os.path.join(d, 'host.log')],
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=900)
        with open(os.path.join(d, 'host.txt'), 'w') as f: f.write(r.stdout)
        fails = [l for l in r.stdout.split('\n') if l.startswith('FAIL')]
        passes = [l for l in r.stdout.split('\n') if l.startswith('PASS')]
        check(r.returncode == 0 and passes, 'Not passed: %d check(s) failed, first %r' % (len(fails), fails[:1] or r.stdout[-200:]))
        check('[dev] serial.device: MIDI mode, TRxC x32' in q.log()[m.start():], 'Not set up: MIDI mode (TRxC x32)')
        no_bad(q)
    with open(img, 'rb') as f:
        f.seek(sblk * 512); b = struct.unpack('>128I', f.read(512))
    check(b[0] == 0x414F5343 and b[1] == CFG_VERSION and (b[9] >> 16) & 0x1F == 0x0A and not (b[48] & 0x1000) and (b[48] & 0x2000),
          'Not saved: version %d block with MIDI Clock 1 MHz (version %d, [9] %08x, mask %08x)' % (CFG_VERSION, b[1], b[9], b[48]))
    with Q.Qemu('midi-restart', os.path.join(d, 'restart'), scsi(0, img) + scsi(1, hdf)) as q:
        m = q.wait_log(r'\[s2\] automatic settings ([0-9a-f]{8})', 60)
        m2 = q.wait_log(r'serial \[48\] ([0-9a-f]{8})', 30)
        check(m and m2 and not int(m.group(1), 16) & 0x1000 and int(m2.group(1), 16) & 0x1F0000 == 0x0A0000,
              'Not handed over: saved MIDI Clock (%s, %s)' % (m.group(0) if m else '-', m2.group(0) if m2 else '-'))
    os.remove(img)
    return '%d checks at 31250 passed; MIDI Clock saved (version %d) and handed over at the next Mac startup' % (len(passes), CFG_VERSION)


def t_paulaser(args, d):
    """Paula's serial port on the SCC (cart/devices/serial.c): bench/paulaser drives SERPER, SERDAT,
    SERDATR, the TBE and RBF interrupts and ADKCON UARTBRK on the modem port, against
    bench/paulaser_host.py; a settings block (version 5) with MIDI Clock 1 MHz on both ports, so
    SERPER 112 (31388 baud) is taken as 31250 through the TRxC clock (qemu ignores the clock source:
    the data path at the nominal rate)"""
    hdf = prep_hdf(args, d, [(os.path.join(OUT, 'paulaser'), 'c/paulaser')], ['Run >NIL: paulaser'])
    img = boot_copy(d)
    settings_block(img, {2: 3, 3: 0, 5: 2, 6: 0x5B575658, 7: 0x31524C41, 8: 0x23454EFF, 9: 0x000A0000, 48: 0x00FF2FFF, 49: 1}, version=5)
    port = free_port()
    ser = ['-chardev', 'socket,id=sa,host=127.0.0.1,port=%d,server=on,wait=off' % port, '-serial', 'chardev:sa']
    with Q.Qemu('paulaser', d, scsi(0, img) + scsi(1, hdf), extra_serial=ser) as q:
        r = subprocess.run(PY + [os.path.join(BOOT, 'bench', 'paulaser_host.py'), 'tcp:127.0.0.1:%d' % port,
                                 '--wait', '240', '--log', os.path.join(d, 'host.log')],
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=900)
        with open(os.path.join(d, 'host.txt'), 'w') as f: f.write(r.stdout)
        m = q.wait_log(r'\[paulaser\] done, errors ([0-9a-f]{8})', 60)
        fails = [l for l in r.stdout.split('\n') if l.startswith('FAIL')]
        passes = [l for l in r.stdout.split('\n') if l.startswith('PASS')]
        check(r.returncode == 0 and passes, 'Not passed (host): %d check(s) failed, first %r' % (len(fails), fails[:1] or r.stdout[-200:]))
        check(m and m.group(1) == '00000000', 'Not passed (Amiga side): %s' % (m.group(0) if m else 'no "done" line'))
        check('[dev] Paula serial port: MIDI mode, TRxC x32' in q.log(), 'Not set up: MIDI mode for SERPER 112')
        no_bad(q)
    os.remove(img)
    return '%d host checks, Amiga side without errors; SERPER 112 in MIDI mode' % len(passes)


def t_camd(args, d):
    """the CAMD driver amiga/macmidi.c: camd.library 40.5 (Aminet mus/midi/camd40) and DEVS:Midi/macmidi
    installed by amiga/midi_install.py; bench/camdtest against bench/camdtest_host.py on the modem
    port: the plain interface (port 0) and the MIDI Timepiece ports with $F5 addressing both ways; a
    settings block (version 5) sets MIDI Clock 1 MHz"""
    hdf = prep_hdf(args, d, [(os.path.join(OUT, 'camdtest'), 'c/camdtest')], ['Run >NIL: camdtest'])
    sh(PY + [os.path.join(BOOT, 'amiga', 'midi_install.py'), hdf])
    img = boot_copy(d)
    settings_block(img, {2: 3, 3: 0, 5: 2, 6: 0x5B575658, 7: 0x31524C41, 8: 0x23454EFF, 9: 0x000A0000, 48: 0x00FF2FFF, 49: 1}, version=5)
    port = free_port()
    ser = ['-chardev', 'socket,id=sa,host=127.0.0.1,port=%d,server=on,wait=off' % port, '-serial', 'chardev:sa']
    with Q.Qemu('camd', d, scsi(0, img) + scsi(1, hdf), extra_serial=ser) as q:
        r = subprocess.run(PY + [os.path.join(BOOT, 'bench', 'camdtest_host.py'), 'tcp:127.0.0.1:%d' % port,
                                 '--wait', '240', '--log', os.path.join(d, 'host.log')],
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=900)
        with open(os.path.join(d, 'host.txt'), 'w') as f: f.write(r.stdout)
        m = q.wait_log(r'\[camdtest\] done, errors ([0-9a-f]{8})', 60)
        fails = [l for l in r.stdout.split('\n') if l.startswith('FAIL')]
        passes = [l for l in r.stdout.split('\n') if l.startswith('PASS')]
        check(r.returncode == 0 and passes, 'Not passed (host): %d check(s) failed, first %r' % (len(fails), fails[:1] or r.stdout[-200:]))
        check(m and m.group(1) == '00000000', 'Not passed (Amiga side): %s' % (m.group(0) if m else 'no "done" line'))
        no_bad(q)
    os.remove(img)
    return '%d host checks, Amiga side without errors' % len(passes)


def t_print(args, d):
    """printing through printer.device with Workbench 3.1's ImagewriterII driver on the modem port
    (amiga/printer_prefs.py: the driver from Storage/Printers, printer.prefs with the serial port, unit 0),
    a text with ANSI sequences copied to PRT:; the bytes at the host hold the driver's translation (aRIN
    initThisPrinter, underline ESC X / ESC Y, bold ESC ! / ESC "; v40_src/workbench/devs/printer/imagewriter
    data.c, dospecial.c) and the text"""
    txt = os.path.join(d, 'print.txt')
    with open(txt, 'wb') as f:
        f.write(b'\x1b#1Serial printer test\n\x1b[4mUnderlined\x1b[24m and \x1b[1mBold\x1b[22m\nEnd of the page\n')
    hdf = prep_hdf(args, d, [(txt, 'S/print.txt')], ['Copy S:print.txt PRT:', 'Wait 2', 'Echo >SER: "PRINTDONE"'])
    sh(PY + [os.path.join(BOOT, 'amiga', 'printer_prefs.py'), hdf, '--driver', 'ImagewriterII', '--unit', '0'])
    port = free_port()
    ser = ['-chardev', 'socket,id=sa,host=127.0.0.1,port=%d,server=on,wait=off' % port, '-serial', 'chardev:sa']
    got = bytearray()
    with Q.Qemu('print', d, rom_args(hdf), extra_serial=ser) as q:
        s = None
        for _ in range(100):
            try: s = socket.create_connection(('127.0.0.1', port), timeout=2); break
            except OSError: time.sleep(0.2)
        check(s, 'Not connected: modem port socket')
        s.settimeout(1)
        end = time.time() + 240
        while time.time() < end and b'PRINTDONE' not in got:
            try:
                b = s.recv(4096)
                if b: got += b
            except socket.timeout:
                pass
        s.close()
        with open(os.path.join(d, 'printer.bin'), 'wb') as f: f.write(got)
        check(b'PRINTDONE' in got, 'Not finished: no PRINTDONE after the print')
        no_bad(q)
    data = bytes(got[got.find(b'\x1bc'):]) if b'\x1bc' in got else bytes(got)
    for what, want in (('initialisation (aRIN)', b'\x1bc\x1bl0\x1bA'), ('text', b'Serial printer test'),
                       ('underline on/off', b'\x1bXUnderlined\x1bY'), ('bold on/off', b'\x1b!Bold\x1b"'),
                       ('last line', b'End of the page')):
        check(want in data, 'Not printed: %s (%r)' % (what, data[:120]))
    return 'ImagewriterII codes and text received (%d bytes)' % len(data)


KERMIT_LHA = os.environ.get('KERMIT_LHA', '/Volumes/osport/resources/soft/amigaos/m68k/aminet/C-Kermit-5A.lha')


def t_xfer(args, d):
    """null-modem file transfer with Kermit both ways: C-Kermit 5A for the Amiga (Aminet
    comm/misc/C-Kermit-5A, kermit/bin/ckiker.exe as C:kermit, serial.device unit 0 shared). 6 KB Amiga ->
    host into bench/kermit_rx.py (the host's C-Kermit 9.0.302 refuses every received file on macOS:
    "Write access denied"), 6 KB host -> Amiga sent by the host's C-Kermit over a raw TCP socket; both
    compared byte for byte (the received file copied to SYS: and read from the volume image)"""
    import random
    t = os.path.join(d, 'kermit')
    os.makedirs(t, exist_ok=True)
    sh(['lha', 'xqw=' + t, KERMIT_LHA, 'kermit/bin/ckiker.exe'])
    rnd = random.Random(5)
    amiga = bytes(rnd.randrange(256) for _ in range(6144)); host = bytes(rnd.randrange(256) for _ in range(6144))
    pa, ph = os.path.join(d, 'amiga.bin'), os.path.join(d, 'host.bin')
    with open(pa, 'wb') as f: f.write(amiga)
    with open(ph, 'wb') as f: f.write(host)
    hdf = prep_hdf(args, d, [(os.path.join(t, 'kermit', 'bin', 'ckiker.exe'), 'c/kermit'), (pa, 'amiga.bin')],
                   ['CD RAM:', 'Copy SYS:amiga.bin RAM:', 'Echo >SER: "KERMITREADY"',
                    'C:kermit <NIL: >NIL: -q -i -b 9600 -s amiga.bin', 'C:kermit <NIL: >NIL: -q -i -b 9600 -r',
                    'Copy RAM:host.bin SYS:host.bin', 'Wait 3', 'Echo >SER: "XFERDONE"'])
    port = free_port()
    ser = ['-chardev', 'socket,id=sa,host=127.0.0.1,port=%d,server=on,wait=off' % port, '-serial', 'chardev:sa']

    def wait_for(word, timeout):
        s = None
        for _ in range(100):
            try: s = socket.create_connection(('127.0.0.1', port), timeout=2); break
            except OSError: time.sleep(0.2)
        check(s, 'Not connected: modem port socket')
        s.settimeout(1); got = b''; end = time.time() + timeout
        while time.time() < end and word not in got:
            try: got += s.recv(4096)
            except socket.timeout: pass
        s.close()
        return word in got

    rx = os.path.join(d, 'amiga_rx.bin')
    if os.path.exists(rx): os.remove(rx)
    with Q.Qemu('xfer', d, scsi(0, os.path.join(OUT, 'HD00_512.hda')) + scsi(1, hdf, snapshot=False), extra_serial=ser) as q:
        check(wait_for(b'KERMITREADY', 240), 'Not started: Kermit (no KERMITREADY)')
        r0 = subprocess.run(PY + [os.path.join(BOOT, 'bench', 'kermit_rx.py'), 'tcp:127.0.0.1:%d' % port, rx, '--wait', '180'],
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=300)
        ksc = os.path.join(d, 'xfer.ksc')
        with open(ksc, 'w') as f:
            f.write('set host 127.0.0.1 %d /raw-socket\nset carrier-watch off\nset flow none\nset parity none\n'
                    'set file type binary\nset retry-limit 40\nsend %s\necho send status \\v(status)\nquit\n' % (port, ph))
        r = subprocess.run(['kermit', ksc], cwd=d, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=600)
        with open(os.path.join(d, 'kermit.txt'), 'w') as f: f.write(r0.stdout + r.stdout)
        check(wait_for(b'XFERDONE', 120), 'Not finished: no XFERDONE (host kermit: %s)' % r.stdout.strip()[-200:])
        time.sleep(5)
        no_bad(q)
    check(os.path.exists(rx) and open(rx, 'rb').read() == amiga, 'Not matched: the file from the Amiga')
    back = os.path.join(d, 'host_back.bin')
    if os.path.exists(back): os.remove(back)
    sh([XDF, hdf, 'read', 'host.bin', back])
    check(open(back, 'rb').read() == host, 'Not matched: the file on the Amiga volume')
    return '6 KB each way with Kermit, both files equal'


def t_slip(args, d):
    """AmiTCP/IP 3.0b2 with SLIP on the modem port (net/slip_install.py --test: rhslip.device, serial.device
    unit 0 at 38400, 10.0.2.15 -> 10.0.2.2): ping -c 3 to the far end, which bench/slip_peer.py plays on the
    TCP socket (ICMP echo replies); the ping report written to SYS:slip-ping.txt"""
    hdf = prep_hdf(args, d)
    sh(PY + [os.path.join(BOOT, 'net', 'slip_install.py'), hdf, '--test'])
    port = free_port()
    ser = ['-chardev', 'socket,id=sa,host=127.0.0.1,port=%d,server=on,wait=off' % port, '-serial', 'chardev:sa']
    with Q.Qemu('slip', d, scsi(0, os.path.join(OUT, 'HD00_512.hda')) + scsi(1, hdf, snapshot=False), extra_serial=ser) as q:
        r = subprocess.run(PY + [os.path.join(BOOT, 'bench', 'slip_peer.py'), 'tcp:127.0.0.1:%d' % port, '--peer', '10.0.2.2'],
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=400)
        with open(os.path.join(d, 'peer.txt'), 'w') as f: f.write(r.stdout)
        time.sleep(10)
        no_bad(q)
    st = os.path.join(d, 'slip-start.txt')
    if os.path.exists(st): os.remove(st)
    subprocess.run([XDF, hdf, 'read', 'slip-start.txt', st], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    check(r.returncode == 0, 'Not answered: 3 ICMP echo requests (%s; startslip: %r)' % (r.stdout.strip()[-200:], open(st, encoding='latin-1').read()[-300:] if os.path.exists(st) else '-'))
    rep = os.path.join(d, 'slip-ping.txt')
    if os.path.exists(rep): os.remove(rep)
    sh([XDF, hdf, 'read', 'slip-ping.txt', rep])
    text = open(rep, encoding='latin-1').read()
    check('3 packets transmitted, 3 packets received' in text, 'Not matched: the ping report (%r)' % text[-200:])
    return 'ping over SLIP: 3 of 3 answered'


def t_joystick(args, d):
    import re
    hdf = prep_hdf(args, d, [(os.path.join(OUT, 'joytest'), 'c/joytest')], ['Run >NIL: joytest'])
    with Q.Qemu('joystick', d, bench_args(hdf), bios=False, console='A') as q:
        check(q.wait_log(r'\[joytest\] start', 120), 'Not started: joytest')
        time.sleep(2)
        q.sendkey('ctrl-meta_l-j')
        check(q.wait_log(r'joystick layer on', 10), 'Not switched on: joystick layer (Command-Control-J)')
        seen = []
        for key, bit, what in (('kp_8', 1 << 3, 'up'), ('kp_5', 1 << 2, 'down'), ('kp_4', 1 << 1, 'left'),
                               ('kp_6', 1 << 0, 'right'), ('spc', 1 << 22, 'red')):
            start = len(q.log())
            q.sendkey(key, 600)
            time.sleep(1.2)
            vals = [int(v, 16) for v in re.findall(r'ReadJoyPort\(1\) ([0-9a-f]{8})', q.log()[start:])]
            check(any(v & bit for v in vals), 'Not seen: %s (ReadJoyPort(1) values %s)' % (what, ['%08x' % v for v in vals]))
            seen.append(what)
        no_bad(q)
    return ', '.join(seen)


def ilbm(path, w=160, h=100):
    """IFF ILBM, 2 bitplanes: vertical bars of black, green, blue and white"""
    cmap = bytes([0, 0, 0, 0, 255, 0, 0, 0, 255, 255, 255, 255])
    rb = (w + 15) // 16 * 2
    body = bytearray()
    for y in range(h):
        for plane in range(2):
            row = bytearray(rb)
            for x in range(w):
                c = x * 4 // w
                if c >> plane & 1: row[x >> 3] |= 0x80 >> (x & 7)
            body += row
    bmhd = struct.pack('>HHhhBBBBHBBhh', w, h, 0, 0, 2, 0, 0, 0, 0, 10, 11, w, h)
    chunks = b''.join(c + struct.pack('>I', len(p)) + p + (b'\0' if len(p) & 1 else b'')
                      for c, p in ((b'BMHD', bmhd), (b'CMAP', cmap), (b'BODY', bytes(body))))
    with open(path, 'wb') as f: f.write(b'FORM' + struct.pack('>I', 4 + len(chunks)) + b'ILBM' + chunks)


def t_multiview(args, d):
    pic = os.path.join(d, 'bars.iff')
    ilbm(pic)
    hdf = prep_hdf(args, d, [(pic, 'bars.iff')], ['Run >NIL: SYS:Utilities/MultiView SYS:bars.iff'])
    with Q.Qemu('multiview', d, rom_args(hdf)) as q:
        check(q.wait_log(r'SetSwitch on', 120), 'Not reached: Workbench (no "SetSwitch on")')
        time.sleep(20)
        img = q.screendump(os.path.join(d, 'multiview.ppm'))
        px = img[2]
        green = sum(1 for i in range(0, len(px), 3) if px[i] < 90 and px[i + 1] > 160 and px[i + 2] < 90)
        blue = sum(1 for i in range(0, len(px), 3) if px[i] < 90 and px[i + 1] < 90 and px[i + 2] > 160)
        check(green > 2000 and blue > 2000, 'Not shown: picture (green %d, blue %d pixels)' % (green, blue))
        no_bad(q)
    return 'picture shown (green %d, blue %d pixels)' % (green, blue)


def t_fpu(args, d):
    """stage 2 (stage2.S fsave_reset): FRESTORE of a null frame, then FSAVE; a 68040 writes a null frame.
    An idle frame (stock qemu 11.1) makes exec store the FPU registers at every task switch, and the ROM
    FastFileSystem's 512-byte coroutine stacks overflow (access faults at $FAEA60 on DH0)"""
    with Q.Qemu('fpu', d, scsi(0, os.path.join(OUT, 'HD00_512.hda'))) as q:
        m = q.wait_log(r'\[s2\] FPU reset state: FSAVE frame ([0-9a-f]{8})', 90)
        check(m, 'Not found: "[s2] FPU reset state" line')
        check(m.group(1) == '00000000', 'Not null: FSAVE frame in the FPU reset state, %s (qemu without tests/qemu-m68k-fsave.patch)' % m.group(1))
    return 'FSAVE frame in the reset state: null'


def t_traps(args, d):
    """bench/traptest: on VBR 0 one instruction that traps twice in the write trap (custom-page read,
    then a write into page 0) leaves the IPL it had before (0), not IPL 7 (cart/chip.c trace_one); with
    BPLCON0 LACE, VPOSR LOF takes both values (vecs.c lof); a trapped custom-register write writes no
    more than the access fault frame (60 bytes) below sp (cart.S ISTACKM); a read of CIA-B ICR clears
    timer B's flag (chip.c, CIA pages on VBR 0); a level 6 handler written at $78 runs at IPL 6
    (vecs.c disp_set); at IPL 6 a polled CIA-B timer B underflows and shows in ICR, at IPL 7 in
    INTREQR (vecs.c cia_live); after 52 ms without a CIA read, a polled one-shot timer is found in its
    window before it underflows (vecs.c CIA_STEP); the fault contract's cases (cart/chip.c acc_fault_c,
    analysis/gap-plan.md P1a): MOVE16 and TAS into the custom page and page 0, a long write whose second half
    is in the custom page, TAS on the custom page on VBR 0, MOVEM.W of CIA-B ICR on VBR 0 (TB seen once, cleared),
    each by its bytes (qemu has no write-back slots, MA or LK); the M bit (analysis/gap-plan.md G3a): the extension's
    check at the start right (cart/chip.c mbit_check), and in user mode on a chip RAM page through the collector
    (chip_mod_pages): clear after a read 16 of 16 times, set after a read then a write 16 of 16; Line-A sites
    (analysis/gap-plan.md G5a, cart/cart.S aline_hook): eight writes made sites, each right by the cells it wrote (a plain
    register, INTENA through custom_write, word, long, immediate, an address register, a d16(As) source word and long
    (G5b), the CCR, RAM, supervisor mode),
    counted, on VBR 0 too (slot $28 guarded) with another A-line word passed on to the handler at $28, put back; after a SERPER write on the Mac ROM start (console on
    SCC channel B) the program goes on (devices/serial.c macser_irq, Tx IP reset by RR0)"""
    import re
    hdf = prep_hdf(args, d, [(os.path.join(OUT, 'traptest'), 'c/traptest')], ['traptest'])
    with Q.Qemu('traps', d, rom_args(hdf)) as q:
        m = q.wait_log(r'\[traptest\] IPL after the instruction: (\d)', 150)
        check(m, 'Not run: traptest')
        check(m.group(1) == '0', 'Not restored: IPL after the instruction that trapped twice is %s' % m.group(1))
        m = q.wait_log(r'\[traptest\] LOF values with LACE: (\d)', 60)
        check(m, 'Not run: traptest LOF reads')
        check(m.group(1) == '2', 'Not alternating: VPOSR LOF with LACE on VBR 0 (%s value(s) seen)' % m.group(1))
        m = q.wait_log(r'\[traptest\] bytes below sp \(write\): (\d+)', 30)
        check(m, 'Not run: traptest stack check')
        below = int(m.group(1))
        check(below <= 60, 'Too deep: a trapped write wrote %d bytes below sp (the format 7 frame is 60)' % below)
        m = q.wait_log(r'\[traptest\] ICR cleared by a read: (\w), TB flag seen: (\w)', 60)
        check(m, 'Not run: traptest ICR check')
        check(m.group(2) == 'y', 'Not seen: CIA-B timer B flag in ICR on VBR 0')
        check(m.group(1) == 'y', 'Not cleared: CIA-B ICR after a read on VBR 0')
        m = q.wait_log(r'\[traptest\] level 6 handler: ([0-9A-F]{8}), frame SR ([0-9A-F]{4}), handler SR ([0-9A-F]{4}), vector ([0-9A-F]{4})', 30)
        check(m, 'Not run: traptest level 6 handler')
        check(int(m.group(1), 16) >= 1, 'Not entered: the level 6 handler written at $78 on VBR 0')
        check(int(m.group(3), 16) & 0x0700 == 0x0600, 'Not at IPL 6: the level 6 handler on VBR 0 runs with SR %s' % m.group(3))
        check(int(m.group(2), 16) & 0x0700 == 0 and int(m.group(4), 16) & 0x0FFF == 0x078, 'Not an autovector frame: frame SR %s, vector %s' % (m.group(2), m.group(4)))
        m = q.wait_log(r'\[traptest\] CIA-B TB at IPL 6: seen (\w), cleared by a read (\w); INTREQR EXTER at IPL 7: (\w)', 30)
        check(m, 'Not run: traptest CIA reads at IPL 6-7')
        check(m.group(1) == 'y', 'Not seen: CIA-B timer B underflow polled in ICR at IPL 6 (the timers count only in the tick)')
        check(m.group(2) == 'y', 'Not cleared: CIA-B ICR after a read at IPL 6')
        check(m.group(3) == 'y', 'Not seen: INTREQR EXTER polled at IPL 7 after a CIA-B timer B underflow')
        m = q.wait_log(r'\[traptest\] CIA-B TB one-shot polled after 52 ms without a read: window seen (\S)', 30)
        check(m, 'Not run: traptest CIA-B TB poll after a gap')
        check(m.group(1) != '-', 'Not timed: traptest busy loop (CIA-B TB did not count at IPL 7)')
        check(m.group(1) == 'y', 'Not seen: CIA-B TB below $3000 after a 52 ms gap (the gap counted in one step past 0)')
        m = q.wait_log(r'\[traptest\] MOVE16 into the custom page: (\w), TAS there: (\w); into page 0: (\w), TAS there: (\w); long across into the custom page: (\w); TAS on the custom page on VBR 0: (\w); MOVEM.W of ICR: TB seen (\w), cleared (\w)', 30)
        check(m, 'Not run: traptest fault contract steps (MOVE16, TAS, misaligned, MOVEM)')
        p1 = ['MOVE16 into the custom page', 'TAS on the custom page', 'MOVE16 into page 0', 'TAS on page 0',
              'long write across into the custom page', 'TAS on the custom page on VBR 0', 'CIA-B TB in ICR read by MOVEM.W on VBR 0',
              'ICR cleared by the MOVEM.W read']
        bad = [p1[i] for i in range(8) if m.group(i + 1) != 'y']
        check(not bad, 'Not right: %s' % ', '.join(bad))
        m = q.wait_log(r'\[traptest\] M bit (?:at the start: (\S); in user mode set after a read (\d+) of 16, after a read then a write (\d+) of 16|in user mode: no collector)', 30)
        check(m, 'Not run: traptest M bit step')
        check(m.group(1), 'Not run: traptest M bit step (no collector in the diagnostic table or no chip memory)')
        check(m.group(1) == '1', "Not right: the extension's M bit check at the start (%s: 2 no M after a read then a write, 3 M after a read)" % m.group(1))
        check(int(m.group(2)) == 0, 'Not clear: M after a read alone in user mode (%s of 16)' % m.group(2))
        check(int(m.group(3)) == 16, 'Not set: M after a read then a write in user mode (%s of 16; qemu issue 3486, tests/qemu-m68k-tlb-modified.patch)' % m.group(3))
        al = ['sites made', 'BLTAFWM word', 'N and Z', 'long', 'INTENA off', 'on', 'immediate long', 'An source', 'RAM',
              'supervisor mode', 'writes counted', 'site on VBR 0', 'another A-line word to the handler at $28 on VBR 0', 'sites put back',
              'd16(As) source word', 'd16(As) source long']
        m = q.wait_log(r'\[traptest\] Line-A: (?:sites made (\w), BLTAFWM word (\w), N and Z (\w), long (\w), INTENA off (\w), on (\w), '
                       r'immediate long (\w), An source (\w), RAM (\w), supervisor mode (\w), writes counted (\w); on VBR 0: site (\w), '
                       r'another A-line word to the handler at \$28 (\w); sites put back (\w); d16\(As\) source: word (\w), long (\w)|no Line-A function)', 30)
        check(m and m.group(1), 'Not run: traptest Line-A step (cart/cart.S aline_hook, diag.h D_FN_ALINE)')
        bad = [al[i] for i in range(16) if m.group(i + 1) != 'y']
        check(not bad, 'Not right: Line-A %s' % ', '.join(bad))
        check(q.wait_log(r'SERPER written, 50 frames later', 30), 'Not run on: traptest after its SERPER write (SCC interrupt storm)')
        check(q.wait_log(r'SetSwitch on', 60), 'Not reached: Workbench after traptest')
        time.sleep(3)
        no_bad(q)
        use = istack_use(q)
    return ('interrupt stack deepest %s bytes; ' % use) + 'IPL after the instruction that trapped twice: 0; LOF with LACE: both values; %d bytes below sp for a trapped write; ICR cleared by a read; level 6 handler at IPL 6; CIA timers count at IPL 6-7; timer window seen after a gap; MOVE16, TAS, a long across a page start, MOVEM.W of ICR right; M bit right at the start and in user mode (16 of 16); Line-A sites right (16 checks)' % below


def wt_grad(over):
    """bench/wintest's copper gradients (grad0, grad1, over0, over1 there): colour 0 and colour 1 of display line L
    as 12-bit values"""
    if over:
        return (lambda l: (l >> 4) << 8 | (l & 15) << 4 | 3), (lambda l: (15 - (l >> 4)) << 8 | 5 << 4 | (l & 15))
    return (lambda l: (l >> 4) << 8 | (15 - (l >> 4)) << 4 | ((l >> 1 & 7) + 4)), \
        (lambda l: (15 - (l >> 4)) << 8 | ((l >> 2 & 3) * 4 + 1) << 4 | 9)


def t_windows(args, d):
    """bench/wintest: a frame of two display windows (a 5-line DIWHIGH bar ending at line $23, then a lores
    view from line $2A): the view fills the middle of the screen (vecs.c vecs_render scales the frame by
    the span of its lines with bitplanes, not by the first window); then a frame whose window stop lies below
    its start (DIWSTRT $2C81, DIWSTOP $2C21, DIWHIGH $0100: stop $021, start $081), open to the line's end:
    yellow across the screen; then one closed between $A1 and $C0 (DIWSTRT $2CC1, DIWSTOP $2CA1) with sprite 0 in
    the closed part (not shown, colour 0) and sprite 1 in the open part (red); then two copper gradients on colours 0 and 1 (analysis/gap-plan.md G6, vecs.c
    xm_build): 192 colours, each row of the Mac screen in its line's exact colours (the frame CLUT), and 512
    colours, more than the CLUT holds: each row in its line's colours through the RGB332 CLUT"""
    hdf = prep_hdf(args, d, [(os.path.join(OUT, 'wintest'), 'c/wintest')], ['Run >NIL: wintest'])
    with Q.Qemu('windows', d, bench_args(hdf), bios=False, console='A') as q:
        check(q.wait_log(r'\[wintest\] shown', 150), 'Not shown: wintest display')
        time.sleep(3)
        w, h, px = q.screendump(os.path.join(d, 'windows.ppm'))
        def rgb(x, y):
            i = (y * w + x) * 3
            return px[i], px[i + 1], px[i + 2]
        bad = [(x, y, rgb(x, y)) for x, y in ((320, 240), (100, 120), (540, 400)) if not (rgb(x, y)[1] > 180 and rgb(x, y)[0] < 80)]
        check(not bad, 'Not shown: the view in green across the screen %s' % bad)
        # line $FF (row 412) on: blue after WAIT $FE,$DF passed at once; line $110 (row 445) on: magenta
        blue, mag = rgb(320, 430), rgb(320, 470)
        check(blue[2] > 180 and blue[0] < 80 and blue[1] < 80, 'Not blue: colour 1 after WAIT $FF07 and WAIT $FE,$DF (row 430: %s)' % (blue,))
        check(mag[0] > 180 and mag[2] > 180 and mag[1] < 80, 'Not magenta: colour 1 from line $110 after WAIT $FF,$DF and WAIT $10,$07 (row 470: %s)' % (mag,))
        check(q.wait_log(r'\[wintest\] wrapped', 30), 'Not shown: wintest wrapped window')
        time.sleep(3)
        w, h, px = q.screendump(os.path.join(d, 'windows-wrapped.ppm'))
        bad = [(x, y, rgb(x, y)) for x, y in ((320, 240), (600, 240)) if not (rgb(x, y)[0] > 180 and rgb(x, y)[1] > 180 and rgb(x, y)[2] < 80)]
        check(not bad, 'Not shown: the window whose stop lies below its start, in yellow to the right side %s' % bad)
        # the window open from the fetch's start ($81) to $A0 and from $C1 on, closed between; sprite 0 at H $B0 in the
        # closed part, sprite 1 at H $E0 in the open part, each shown one lores pixel right of H (lores doubled from
        # $81: x = (H - $81) * 2 when 640 fit; lines $2C-$12B on the screen's rows)
        check(q.wait_log(r'\[wintest\] wrapped sprites', 30), 'Not shown: wintest wrapped window with sprites')
        time.sleep(3)
        w, h, px = q.screendump(os.path.join(d, 'windows-wrapped-sprites.ppm'))
        xs = 2 if w >= 640 else 1
        hx = lambda H: (w - 320 * xs) // 2 + (H - 0x81) * xs
        r48 = ((0x48 - 0x2C) * h // 256 + (0x49 - 0x2C) * h // 256) // 2          # line $48: the sprites' middle
        is0 = lambda c: max(c) < 40
        isred = lambda c: c[0] > 180 and c[1] < 80 and c[2] < 80
        isyel = lambda c: c[0] > 180 and c[1] > 180 and c[2] < 80
        want = [(hx(0xB9), r48, 'colour 0 (sprite 0 in the closed part)', is0),
                (hx(0xA8), r48, 'colour 0 (the closed part)', is0),
                (hx(0xE9), r48, 'red (sprite 1 in the open part)', isred),
                (hx(0xD0), r48, 'yellow (the open part left of sprite 1)', isyel),
                (hx(0x100), r48, 'yellow (the open part right of sprite 1)', isyel),
                (hx(0xB9), (0x60 - 0x2C) * h // 256, 'colour 0 (the closed part below the sprites)', is0)]
        bad = [(x, y, name, rgb(x, y)) for x, y, name, ok in want if not ok(rgb(x, y))]
        check(not bad, 'Not shown: sprites clipped to the wrapped window %s' % bad)
        # lines $2C-$12B on 480 rows; the plane's left half (x < 320) shows colour 1, its right half colour 0
        c24 = lambda c: ((c >> 8 & 15) * 17, (c >> 4 & 15) * 17, (c & 15) * 17)
        q332 = lambda t: ((t[0] >> 5) * 255 // 7, (t[1] >> 5) * 255 // 7, (t[2] >> 6) * 85)
        for over, tag, name in ((0, r'\[wintest\] gradient\s', 'gradient'), (1, r'\[wintest\] gradient, too many', 'gradient-over')):
            check(q.wait_log(tag, 30), 'Not shown: wintest %s' % name)
            time.sleep(3)
            w, h, px = q.screendump(os.path.join(d, 'windows-%s.ppm' % name))
            g0, g1 = wt_grad(over)
            bad = []
            for l in range(256):
                for r in range(l * h // 256, (l + 1) * h // 256):
                    for x, c in ((160, g1(l)), (480, g0(l))):
                        want = q332(c24(c)) if over else c24(c)
                        if rgb(x, r) != want:
                            bad.append((x, r, l, rgb(x, r), want))
            check(not bad, 'Not shown: the %s in its %s colours: %d pixels unlike, first %s' % (name, 'RGB332' if over else 'exact', len(bad), bad[:4]))
        check(q.wait_log(r'\[wintest\] done', 30), 'Not done: wintest')
        time.sleep(2)
        no_bad(q)
    return 'view of the second window across the screen (green at the centre); copper waits past line 255: blue from $FF, magenta from $110; stop below the start: yellow at the centre and at x 600; sprites in a wrapped window: the one in the closed part hidden, the one in the open part red; copper gradients: 192 colours exact, 512 through RGB332, every row'


def t_vbr0(args, d):
    """bench/vbrtest as C:WHDLoad: the virtual VBR 0 (cart/vbr.c vbr_movec): after a write into page 0 above the
    vectors, MOVEC D0,VBR with 0 is rerouted, MOVEC VBR,D1 reads 0, a TRAP #0 is taken with its handler at
    $80 and the supervisor stack at $600 in page 0, an A-line word reaches the handler written at $28 (cart/cart.S
    aline_hook passes it on), and the old VBR goes back"""
    hdf = prep_hdf(args, d, [(os.path.join(OUT, 'vbrtest'), 'c/WHDLoad')], ['WHDLoad'])
    with Q.Qemu('vbr0', d, bench_args(hdf), bios=False, console='A') as q:
        m = q.wait_log(r'\[vbrtest\] VBR read 0: (\w), trap on a page-0 stack: (\w), MOVEC rerouted: (\w), A-line word to the handler at \$28: (\w)', 150)
        check(m, 'Not run: vbrtest')
        check(m.group(3) == 'y', 'Not rerouted: the MOVEC to VBR of the program named WHDLoad')
        check(m.group(1) == 'y', 'Not 0: VBR read back after MOVEC 0')
        check(m.group(2) == 'y', 'Not taken: TRAP #0 with the supervisor stack in page 0')
        check(m.group(4) == 'y', 'Not passed on: an A-line word that is no Line-A site, to the handler written at $28 (cart/cart.S aline_hook)')
        check(q.wait_log(r'SetSwitch on', 60), 'Not reached: Workbench after vbrtest')
        time.sleep(3)
        no_bad(q)
        use = istack_use(q)
    return 'MOVEC rerouted, VBR read 0, trap on a page-0 stack taken, A-line word passed on' + (', interrupt stack deepest %d bytes' % use if use is not None else '')


def t_reboot(args, d):
    hdf = prep_hdf(args, d, [(os.path.join(OUT, 'reboot'), 'c/reboot')], ['reboot'])
    with Q.Qemu('reboot', d, rom_args(hdf)) as q:
        check(q.wait_log(r'\[reboot\] calling ColdReboot', 120), 'Not called: ColdReboot')
        m = q.wait_log(r'boot #02', 60)
        check(m, 'Not rebooted: no second boot')
        check(q.wait_log(r'\[reboot\] later boot', 120, start=m.start()), 'Not run: reboot on the second boot')
        check(q.wait_log(r'SetSwitch on', 60, start=m.start()), 'Not reached: Workbench after the reboot')
        time.sleep(3)
        no_bad(q)
        check('[bootmenu] menu module' not in q.log(), 'Loaded: menu module without the mouse button')
        # Kickstart's Line-A sites (analysis/gap-plan.md G5b, cart/vecs.c ks_aline): made at each start, their original
        # words put back first at the second (exec runs on its own Line-A handler until vecs_init)
        made = re.findall(r'Kickstart writes made Line-A sites: (\S+)', q.log())
        back = re.findall(r'Line-A words put back: (\S+)', q.log())
        check(len(made) >= 2 and made[0] == made[1] and made[0] not in ('00', '--'), 'Not made at both starts: Kickstart Line-A sites %s' % made)
        check(len(back) >= 2 and back[0] == '00' and back[1] == made[0], 'Not put back at the second start: Line-A words %s (sites %s)' % (back, made))
    return 'second boot reached Workbench, no menu module loaded, %d Kickstart Line-A sites made at both starts, put back at the second' % int(made[0], 16)


def t_sprites(args, d):
    import re
    sys.path.insert(0, os.path.join(BOOT, 'bench'))
    import check_sprtest as C
    hdf = prep_hdf(args, d, [(os.path.join(OUT, 'sprtest'), 'c/sprtest')], ['Run >NIL: sprtest'])
    shots, clx, ovl = [], {}, {}

    def overlay(on):
        """the status overlay (cart/vecs.c ovl_draw, adb.c Command + Control + O) switched on or off"""
        n = len(q.log())
        q.sendkey('ctrl-meta_l-o')
        check(q.wait_log(r'\[vecs\] status overlay %s' % ('on' if on else 'off'), 10, start=n), 'Not logged: status overlay %s' % ('on' if on else 'off'))
    with Q.Qemu('sprites', d, bench_args(hdf), bios=False, console='A') as q:
        check(q.wait_log(r'\[sprtest\] start', 150), 'Not started: sprtest')
        for ph in (1, 2, 3, 4):
            m = q.wait_log(r'\[sprtest\] phase %d (ready clxdat ([0-9a-f]{4})|skipped)' % ph, 60)
            check(m, 'Not reached: sprtest phase %d' % ph)
            if 'skipped' in m.group(1): continue
            time.sleep(0.5)
            p = os.path.join(d, 'phase%d.ppm' % ph)
            img = q.screendump(p)
            shots.append((ph, p, img[1] - OVL_H if ph in (3, 4) else None))
            clx[ph] = [int(m.group(2), 16)]
            if ph in (3, 4): ovl[ph] = overlay_text(img)
            if ph == 1:
                m = q.wait_log(r'\[sprtest\] phase 1 clxcon 1082 clxdat ([0-9a-f]{4})', 30)
                check(m, 'Not printed: CLXDAT with CLXCON $1082')
                clx[1].append(int(m.group(1), 16))
            if ph == 2: overlay(True)          # shown for phases 3 and 4 (each held 3 s after its ready)
            if ph == 4:
                overlay(False)
                time.sleep(1)
                p = os.path.join(d, 'phase4-off.ppm')
                q.screendump(p)
                shots.append((4, p, None))
        check(q.wait_log(r'\[sprtest\] done', 60), 'Not completed: sprtest')
        no_bad(q)
    for ph, p, rows in shots:
        bad, n = C.check(p, ph, rows)
        if bad:
            raise Fail('Not matched: %s, %d of %d pixels (first x %d y %d colour %d want %s got %s)' % ((os.path.basename(p)[:-4], len(bad), n) + bad[0][:2] + bad[0][4:]))
        want = C.expected_clx(ph)
        check(clx[ph] == want, 'Not matched: phase %d CLXDAT %s (expected %s)' % (ph, ' '.join('%04x' % v for v in clx[ph]), ' '.join('%04x' % v for v in want)))
    for ph, text in ovl.items():
        m = OVL_RX.match(text)
        check(m, 'Not read: status overlay line in phase %d (%r)' % (ph, text))
        rend, us = int(m.group(2)), int(m.group(3))
        check(40 <= rend <= 50, 'Not in range: overlay renders per second %d in phase %d (40-50)' % (rend, ph))
        check(0 < us < 20000, 'Not in range: overlay render time %d us in phase %d' % (us, ph))
    return '%s: every pixel (with the overlay: above it) and CLXDAT as expected; overlay %s' % (
        ','.join(os.path.basename(p)[:-4] for ph, p, r in shots), '; '.join('phase %d "%s"' % (ph, ' '.join(t.split())) for ph, t in ovl.items()))


def t_shres(args, d):
    """bench/shrtest (super-hires) once on the ECS chip set (qemu -append chipset=ecs: cart/vecs.c bootinfo)
    and once on the AGA chip set: every pixel of the Mac screen of each phase and the CLXDAT values against
    bench/check_shrtest.py's model"""
    sys.path.insert(0, os.path.join(BOOT, 'bench'))
    import check_shrtest as C
    hdf = prep_hdf(args, d, [(os.path.join(OUT, 'shrtest'), 'c/shrtest')], ['Run >NIL: shrtest'])
    notes = []
    for chip in ('ecs', 'aga'):
        aga = chip == 'aga'
        sub = os.path.join(d, chip)
        shots, clx = [], {}
        with Q.Qemu('shres-' + chip, sub, bench_args(hdf) + ['-append', 'chipset=' + chip], bios=False, console='A') as q:
            m = q.wait_log(r'\[shrtest\] start (\w+)', 150)
            check(m, 'Not started: shrtest (%s)' % chip)
            check(m.group(1) == chip, 'Not presented: chip set %s (shrtest found %s)' % (chip, m.group(1)))
            for ph in C.PHASES[aga]:
                m = q.wait_log(r'\[shrtest\] phase %d ready clxdat ([0-9a-f]{4})' % ph, 90)
                check(m, 'Not reached: shrtest phase %d (%s)' % (ph, chip))
                time.sleep(0.7)
                p = os.path.join(sub, 'phase%d.ppm' % ph)
                q.screendump(p)
                shots.append((ph, p))
                clx[ph] = [int(m.group(1), 16)]
                if ph == 2:
                    m = q.wait_log(r'\[shrtest\] phase 2 clxcon 1041 clxdat ([0-9a-f]{4})', 30)
                    check(m, 'Not printed: CLXDAT with CLXCON $1041 (%s)' % chip)
                    clx[2].append(int(m.group(1), 16))
            check(q.wait_log(r'\[shrtest\] done', 60), 'Not completed: shrtest (%s)' % chip)
            no_bad(q)
        for ph, p in shots:
            bad, n = C.check(p, aga, ph)
            if bad:
                raise Fail('Not matched: %s phase %d, %d of %d pixels (first X %d Y %d want %s got %s)' % ((chip, ph, len(bad), n) + bad[0]))
            want = C.expected_clx(ph, aga)
            check(clx[ph] == want, 'Not matched: %s phase %d CLXDAT %s (expected %s)' % (chip, ph, ' '.join('%04x' % v for v in clx[ph]), ' '.join('%04x' % v for v in want)))
        notes.append('%s phases %s' % (chip.upper(), ','.join(str(ph) for ph, _ in shots)))
    return '%s: every pixel and CLXDAT as expected' % '; '.join(notes)


def t_release(args, d):
    rel = os.path.join(OUT, 'release')
    sh(['make', '-s', '-C', BOOT, '-j8', 'RELEASE=1', 'all', 'p96'])
    hdf = prep_hdf(args, d, card=os.path.join(rel, 'p96', 'Mac.card'))
    img = os.path.join(d, 'HD0_512-single.hda')
    scan = sh(['make', '-s', '-C', BOOT, 'RELEASE=1', 'single', 'AMIGA_PART=' + hdf, 'SINGLE=' + img])
    check('clean' in scan, 'Not scanned: release image')
    os.remove(hdf)
    with Q.Qemu('release', d, scsi(0, img)) as q:
        time.sleep(45)
        note = screen_check(args, q, d, 'release')
        text = (q.log('A') + q.log('B')).strip()
        check(not text, 'Not silent: serial output %r' % text[:80])
    return 'trace scan clean, no serial output, ' + note


AROS_REQ = (102, 136, 187)     # the AROS ROM's title bar of an active window (a system requester's)


def aros_screen(img):
    """what the AROS ROM shows: 'req' (a system requester: a title bar of 200 or more active-window pixels in a row
    of the screen's middle, y 120-359; requesters are centred), 'workbook' (the screen title bar white, the rest
    below the icons grey but for the pointer: no window open) or None"""
    w, h, px = img
    row = lambda y: px[3 * w * y:3 * w * (y + 1)]
    blue = bytes(AROS_REQ)
    for y in range(120, min(h, 360), 4):
        r = row(y)
        if sum(1 for x in range(0, w * 3, 3) if r[x:x + 3] == blue) >= 200: return 'req'
    grey = bytes((170, 170, 170))
    white = sum(1 for x in range(0, w * 3, 3) if row(14)[x:x + 3] == bytes((255, 255, 255)))
    other = sum(1 for y in range(110, h) for x in range(0, w * 3, 3) if row(y)[x:x + 3] != grey)
    return 'workbook' if white >= w // 2 and other <= 400 else None


def t_aros(args, d):
    """the public build's ROM: built without cart/ks.rom (KSROM=rom/aros/aros-rom.bin, its extension image at
    $E00000; out/aros), the test volume at SCSI ID 1: AROS runs its Startup-Sequence; each system requester on the
    way (DF0 from AddBuffers, IPrefs's screen resets: 3 or 4) answered with Left Amiga (F11) + B, the negative gadget
    (AROS rom/intuition/sysrequest_intern.c: LCOMMAND + IControl ic_ReqFalse); AROS's Workbook with no window,
    screen against tests/ref/aros.ppm.gz (title bar masked: memory figures), no [alert]/[exc]"""
    ao = os.path.join(OUT, 'aros')
    sh(['make', '-s', '-C', BOOT, '-j8', 'O=' + ao, 'KSROM=rom/aros/aros-rom.bin', os.path.join(ao, 'HD00_512.hda')])
    sel = open(os.path.join(ao, 'rom.sel')).read().split()
    check(sel == ['rom/aros/aros-rom.bin', 'rom/aros/aros-ext.bin'], 'Not the AROS ROM: out/aros/rom.sel %s' % sel)
    hdf = prep_hdf(args, d)
    shot = os.path.join(d, 'aros_poll.ppm')
    with Q.Qemu('aros', d, scsi(0, os.path.join(ao, 'HD00_512.hda')) + scsi(1, hdf)) as q:
        check(q.wait_log(r"\[s2\] AROS ROM patched", 90), 'Not started: the AROS ROM (no "[s2] AROS ROM patched")')
        check(q.wait_log(r'\[scsi\] DH0: unit 1', 60), 'Not mounted: DH0 (the test volume)')
        answered, seen, end = 0, None, time.time() + 300
        while time.time() < end and q.alive():
            seen = aros_screen(q.screendump(shot))
            if seen == 'req':
                check(answered < 8, 'Not ending: system requesters (%d answered)' % answered)
                q.screendump(os.path.join(d, 'req%d.ppm' % (answered + 1)))
                q.sendkey('f11-b', 100); answered += 1     # held 300 ms: B repeated into the shell (analysis/aros-rom.md)
                time.sleep(3)
            elif seen == 'workbook':
                break
            else:
                time.sleep(2)
        check(seen == 'workbook', 'Not reached: AROS Workbook (%d requester(s) answered; last screen %s)' % (answered, shot))
        time.sleep(10)
        check(aros_screen(q.screendump(shot)) == 'workbook', 'Not kept: AROS Workbook (10 s after)')
        no_bad(q)
        note = screen_check(args, q, d, 'aros', top=28)
        drops = len(re.findall(r'INTREQ bit 05 never cleared', q.log()))
    return '%s, %d system requester(s) answered, %s, VERTB dropped %d times' % (' '.join(sel), answered, note, drops)


def pdma_iso(d):
    """a CD-ROM image of 2048-byte blocks for HWProbe PDMA UNIT=3: 3 MB of random bytes"""
    tree, iso = os.path.join(d, 'cdtree'), os.path.join(d, 'pdma.iso')
    shutil.rmtree(tree, ignore_errors=True); os.makedirs(tree)
    with open(os.path.join(tree, 'random.dat'), 'wb') as f: f.write(random.Random(4).randbytes(3 << 20))
    if os.path.exists(iso): os.remove(iso)
    sh(['hdiutil', 'makehybrid', '-quiet', '-iso', '-iso-volume-name', 'PDMA', '-o', iso, tree])
    return iso


def check_pdma(pd, cdr):
    """HWProbe PDMA SIZE=256 WRITE (pd) and PDMA UNIT=3 SIZE=1024 (cdr): blind reads (long and word moves) equal to
    the polled ones, the write compare, a READ past the end; returns pd's KB/s per kind"""
    rates = dict((m.group(1), int(m.group(2))) for m in re.finditer(r'^(Blind read, long moves|Blind read, word moves|Polled read|Blind write, long moves|Blind write, word moves): \d+ KB in \d+ commands, \d+ ms = (\d+) KB/s; longest command \d+ us; errors 0$', pd, re.M))
    check(len(rates) == 5 and pd.count('Bytes different from the polled read: 0 in 0 commands') == 2 and
          pd.count('0 bytes different in 0 commands (errors 0); ') == 2 and pd.count('0 bytes different in 0 commands (errors 0)\n') == 2,
          'Not matched: PDMA read and write compare (%s)' % [l for l in pd.splitlines() if 'Error' in l or 'different' in l][:4])
    check(re.search(r'READ\(10\) of 16 blocks at block \d+ \(past the end\): io_Error 45, status 2, status \$02, sense key 5, ASC \$21', pd) and
          pd.count('TEST UNIT READY after it: io_Error 0, status 0') == 2 and pd.count('by blind transfer after it: 0 bytes different') == 2,
          'Not matched: PDMA commands past the end (%s)' % [l for l in pd.splitlines() if 'past the end' in l or 'after it' in l])
    check(re.search(r'ID 3: .*type 5, \d+ blocks of 2048 bytes', cdr) and cdr.count('Bytes different from the polled read: 0 in 0 commands') == 2 and
          len(re.findall(r'^(Blind read, long moves|Blind read, word moves|Polled read): 1024 KB in \d+ commands, .*errors 0$', cdr, re.M)) == 3 and
          'past the end): io_Error 45, status 2' in cdr and 'by blind transfer after it: 0 bytes different' in cdr,
          'Not matched: PDMA of the CD-ROM (%s)' % [l for l in cdr.splitlines() if 'ID 3' in l or 'rror' in l or 'different' in l][:4])
    return rates


def t_hwprobe(args, d):
    """bench/hwprobe on the Workbench volume: SYSTEM, CART, TEST, SCSI, DAFB, DISPLAY50, PDMA, EASC, COHERENCY, FPU and
    NMI reports written to S:Probe, every blitter pattern matching its reference, the DAFB set's qemu values (docs/tests.md), the system running on (serial.device answers afterwards)"""
    hdf = prep_hdf(args, d, [(os.path.join(OUT, 'hwp', 'HWProbe'), 'c/HWProbe')],
                   ['MakeDir S:Probe', 'HWProbe SYSTEM', 'HWProbe CART', 'HWProbe TEST', 'HWProbe SCSI', 'HWProbe DAFB',
                    'HWProbe DISPLAY50 SECS=2', 'HWProbe PDMA SIZE=256 WRITE', 'HWProbe PDMA UNIT=3 SIZE=1024 TO=S:Probe/PDMA_CD.txt',
                    'HWProbe EASC', 'HWProbe COHERENCY', 'HWProbe FPU', 'Echo >SER: nmi window', 'HWProbe NMI SECS=6', 'Echo >SER: done'])
    sargs = scsi(0, os.path.join(OUT, 'HD00_512.hda')) + scsi(1, hdf, snapshot=False) + cdrom(3, pdma_iso(d))
    with Q.Qemu('hwprobe', d, sargs) as q:
        check(q.wait_log(r'nmi window', 600, ch='A'), 'Not reached: HWProbe NMI (no "nmi window" on serial.device unit 0)')
        time.sleep(2.5)
        q.mon.cmd('nmi')        # inside window 1 (6 s): qemu holds the NMI 100 ms of its clock, the storm of entries delays the release
        check(q.wait_log(r'done', 120, ch='A'), 'Not finished: HWProbe runs (no "done" on serial.device unit 0)')
        no_bad(q)
    reps = {}
    for n in ('System', 'Extension', 'Test', 'SCSI', 'DAFB', 'Display50', 'PDMA', 'PDMA_CD', 'EASC', 'NMI', 'Coherency', 'FPU'):
        p = os.path.join(d, n + '.txt')
        if os.path.exists(p): os.remove(p)
        subprocess.run([XDF, hdf, 'read', 's/Probe/%s.txt' % n, p], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        check(os.path.exists(p), 'Not written: S:Probe/%s.txt' % n)
        reps[n] = open(p, encoding='latin-1').read()
    dafb, d50 = reps['DAFB'], reps['Display50']
    want = ['Mac ROM checksum: $F1ACAD13', 'the frame buffer base: yes', '(a field, specification figure 61): yes',
            'Bit 2 (cursor line): asserted', 'cleared by a write to +$10C', 'Block write: none', 'read back $41424344',
            'Long writes in sequence, page mode off:', 'MOVE16 VRAM to RAM, page mode on:', 'the reads equal',
            'without NOP between the bytes (as Mac.card writes): 0 of 768', 'Put back: mask $4, cursor line 515']
    miss = [w for w in want if w not in dafb]
    check(not miss and 'access fault' not in dafb, 'Not in S:Probe/DAFB.txt: %s' % (miss or 'an access fault'))
    per = re.search(r'Frame period (\d+) us \(([0-9.]+) Hz, bit 2\)', dafb)
    check(per and abs(int(per.group(1)) - 16626) < 300, 'Not matched: frame period %s (qemu macfb 16626 us)' % (per.group(0) if per else 'none'))
    # qemu takes no Swatch timing: DISPLAY50 puts the registers back at once
    f = re.search(r'Vertical registers as found: (.*)', d50)
    n = re.search(r'Vertical registers now: (.*)', d50)
    vh = re.search(r'Set: VHLINE (\d+)', d50)
    check(f and n and f.group(1) == n.group(1) and 'Previous timing back at once' in d50,
          'Not put back: DISPLAY50 (%s)' % d50.strip().splitlines()[-1:])
    check(vh and 1240 <= int(vh.group(1)) <= 1290, 'Not matched: DISPLAY50 VHLINE %s (1050 x 60 / 50 = 1260)' % (vh.group(1) if vh else 'none'))
    passes = reps['Test'].count(' pass')
    check(passes == 10 and ' fail' not in reps['Test'], 'Not matched: blitter patterns (%d of 10 pass)' % passes)
    check('Tasks (' in reps['System'] and 'MMU translation' in reps['Extension'] and 'SCSI ID 0' in reps['SCSI'],
          'Not complete: a report misses a section')
    rates = check_pdma(reps['PDMA'], reps['PDMA_CD'])
    # EASC: qemu takes 22257 bytes a second whatever the increment, the pointers stay, the registers read back
    ea = reps['EASC']
    hz = [int(x) for x in re.findall(r'FIFO B refilled \d+ times by 256 bytes: (\d+) bytes a second', ea)]
    # qemu's consumption follows the host audio timer of the "none" backend: single steps vary by up to 40 %
    check('version $B0' in ea and len(hz) == 9 and all(15000 < x < 40000 for x in hz) and abs(sorted(hz)[4] - 22257) < 2700,
          'Not matched: EASC rates %s (qemu 22257 bytes a second, the median within 12 %%; 8 increments and play with record)' % hz)
    check(ea.count('Read back $') == 6 and ea.count(': equal') == 6 and ea.count('FIFO A write pointer did not move') == 3 and
          re.search(r'^Put back: .*: as found$', ea, re.M) and 'access fault' not in ea,
          'Not matched: EASC pan, record or put back (%s)' % ea.strip().splitlines()[-1:])
    # NMI: the monitor's nmi in window 1; every entry of the handler counted by the extension too
    nm = reps['NMI']
    w1 = re.search(r'Window 1: (\d+) entries of the handler; the extension counted (\d+)', nm)
    w2 = re.search(r'Window 2: (\d+) entries', nm)
    hold = re.search(r'Burst 1 at [0-9.]+ s: \d+ entries, the level taken again for (\d+)\.\d+ ms', nm)
    check(w1 and int(w1.group(1)) >= 1 and w1.group(1) == w1.group(2) and w2 and w2.group(1) == '0' and
          hold and 60 <= int(hold.group(1)) <= 20000 and 'Put back: slot 31' in nm and 'vector offset $07C' in nm,
          'Not matched: NMI (%s)' % (w1.group(0) if w1 else nm.strip().splitlines()[-3:]))
    # COHERENCY: qemu has no cache model, so every case reads as written, in chip and in fast memory
    co = reps['Coherency']
    want = [('C1: moveq #1 written over moveq #3 (in memory), run without a push: d0 = 1 (', 2), ('C1: run after CPUSHA BC: d0 = 1 (', 2),
            ('run without a push: d0 = 2 (', 2), ('the instruction line kept): d0 = 2 (', 2), ('C1: after CINVL IC: d0 = 2 (', 2),
            ('MOVEC 0 to CACR, read: $22222222 (', 2), (' back, read: $33333333 (', 2), ('read with the caches off: $33333333 (', 2),
            ('the new one in 999 of 999 passes', 8)]
    miss = [w for w, k in want if co.count(w) != k]
    check(not miss and 'Not run' not in co and re.search(r'^CACR \$80008000 as found', co, re.M),
          'Not matched: COHERENCY (%s)' % (miss or [l for l in co.splitlines() if 'Not' in l or 'CACR' in l][:3]))
    # FPU: qemu computes every instruction (softfloat), none traps; with 68040.library and with the skipping handler
    fp = reps['FPU']
    res = re.findall(r'^\S+ +\$[0-9A-F]{16}, expected \$[0-9A-F]{16}: (equal|within 4 ulp); F-line exceptions 0$', fp, re.M)
    nt = re.findall(r'^\S+ +not trapped: \$[0-9A-F]{16}, expected \$[0-9A-F]{16}: (equal|within 4 ulp)$', fp, re.M)
    check(len(res) == 12 and len(nt) == 12 and 'Trapped without 68040.library: 0 of 12; M68040 UM table 9-10 lists 8' in fp and
          '68040.library: version 37.' in fp and 'FSAVE after FRESTORE of a null frame: $00000000 (null, 4 bytes); after an FMOVE: $41000000 (idle, 4 bytes)' in fp and
          'Handler check, the F-line word $F800 (no coprocessor 4): trapped, frame format 0, vector offset $02C, stacked PC = the word + 0, FSAVE $' in fp and
          'FPU registers kept: yes' in fp and 'Put back: slot 11' in fp and 'Not ' not in fp,
          'Not matched: FPU (%d with the library, %d without; %s)' % (len(res), len(nt), [l for l in fp.splitlines() if 'Not' in l or 'FSAVE' in l or 'library' in l][:4]))
    return ('%d blitter patterns, 12 reports; DAFB frame %s us, DISPLAY50 VHLINE %s, put back; PDMA KB/s blind %d/%d polled %d, '
            'write %d/%d, equal; EASC %d bytes/s; NMI %s entries in window 1, held %s ms') % (
        passes, per.group(1), vh.group(1), rates['Blind read, long moves'], rates['Blind read, word moves'], rates['Polled read'],
        rates['Blind write, long moves'], rates['Blind write, word moves'], hz[0], w1.group(1), hold.group(1)) + '; COHERENCY as written, FPU 0 of 12 trapped'


PDMA_STALL = 5000      # bytes of pseudo-DMA data between the 2 ms stalls of test pdmafault (not a multiple of 512)


def t_pdmafault(args, d):
    """macscsi.device's blind transfers through bus errors in the pseudo-DMA loops (analysis/gap-plan.md P2): qemu's
    53C96 stops filling or emptying its FIFO for 2 ms after every PDMA_STALL bytes, and a move the FIFO cannot serve
    ends in a bus error (tests/qemu-esp-pdma-stall.patch, -global sysbus-esp.pdma-stall); the boot and HWProbe PDMA
    on the Workbench disk (with the write compare) and on a CD-ROM run through them (their output on serial.device unit
    0, in A.log): every compare clean, no drive
    turned to polled transfers, the bus errors the fix-up table resumed counted in both reports"""
    hdf = prep_hdf(args, d, [(os.path.join(OUT, 'hwp', 'HWProbe'), 'c/HWProbe')],
                   ['MakeDir S:Probe', 'HWProbe >SER: PDMA SIZE=256 WRITE', 'HWProbe >SER: PDMA UNIT=3 SIZE=1024 TO=S:Probe/PDMA_CD.txt',
                    'Echo >SER: pdmafault done'])
    sargs = (scsi(0, os.path.join(OUT, 'HD00_512.hda')) + scsi(1, hdf, snapshot=False) + cdrom(3, pdma_iso(d)) +
             ['-global', 'sysbus-esp.pdma-stall=%d' % PDMA_STALL])
    with Q.Qemu('pdmafault', d, sargs) as q:
        check(q.wait_log(r'pdmafault done', 600, ch='A'), 'Not finished: HWProbe PDMA (no "pdmafault done" on serial.device unit 0; the sets print there)')
        no_bad(q)
        log = q.log()
    check('polled from now on' not in log, 'Not kept: blind transfers (%s)' % [l for l in log.splitlines() if 'polled from now on' in l][:2])
    reps = {}
    for n in ('PDMA', 'PDMA_CD'):
        p = os.path.join(d, n + '.txt')
        if os.path.exists(p): os.remove(p)
        subprocess.run([XDF, hdf, 'read', 's/Probe/%s.txt' % n, p], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        check(os.path.exists(p), 'Not written: S:Probe/%s.txt' % n)
        reps[n] = open(p, encoding='latin-1').read()
    check_pdma(reps['PDMA'], reps['PDMA_CD'])
    tea = [re.search(r'resumed by the fix-up table \(cart.S fix_tab\): (\d+)', reps[n]) for n in ('PDMA', 'PDMA_CD')]
    check(all(t and int(t.group(1)) > 0 for t in tea), 'Not counted: bus errors resumed (%s)' % [t.group(0) if t else None for t in tea])
    return 'bus errors resumed: disk set %s, CD-ROM set %s; every compare clean, blind transfers kept' % (tea[0].group(1), tea[1].group(1))

def reports(img, *opt):
    """reports.py (the machine reports on the HFS partition of a boot image) on img"""
    r = subprocess.run(PY + [os.path.join(BOOT, 'reports.py'), img] + list(opt), stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT, text=True)
    check(r.returncode == 0, 'Not read: reports of %s (%s)' % (img, r.stdout.strip()[-200:]))
    return r.stdout


def boot_copy(d):
    """a copy of the boot image the test may write to (the machine reports)"""
    img = os.path.join(d, 'HD00_512.hda')
    clone(os.path.join(OUT, 'HD00_512.hda'), img)
    return img


def t_profile(args, d):
    """P held during stage 2's countdown: the Mac profile (level 1) written through the Mac ROM's File
    Manager to Mac profile.txt/.bin; its sections read back from the image, the HFS volume readable by
    hfsutils, the boot going on to the takeover"""
    hdf = prep_hdf(args, d)
    img = boot_copy(d)
    with Q.Qemu('profile', d, scsi(0, img, snapshot=False) + scsi(1, hdf)) as q:
        check(q.wait_log(r'taking over', 90), 'Not reached: stage 2 countdown')
        q.sendkey('p', 2500)
        m = q.wait_log(r'Mac profile: (written|not)[^\n]*', 60)
        check(m and 'written,' in m.group(0), 'Not written: Mac profile (%s)' % (m.group(0) if m else 'no line'))
        check(q.wait_log(r'cartridge early hook', 60), 'Not taken over after the Mac profile')
    text = reports(img, '--show', 'Mac profile.txt')
    with open(os.path.join(d, 'Mac profile.txt'), 'w') as f: f.write(text)
    want = ['== Machine ==', 'Machine: Macintosh Quadra 800', 'Started by: P held', '== Gestalt ==', "'mach': $00000023",
            'calculated: $F1ACAD13 (matches)', '== Slots ==', 'Slot 0: state', '== sResources ==', '== Video modes ==',
            'mode $83: 640x480x8', '== PRAM ==', '== ADB devices ==', 'Devices: 2', '== SCSI bus ==', 'ID 0: type 0',
            '(boot disk)', 'ID 7: host adapter', '== End ==']
    miss = [w for w in want if w not in text]
    check(not miss, 'Not in the Mac profile: %s' % miss)
    dump = reports(img, '--dump', 'Mac profile.bin')
    check('MPRF version 1' in dump and 'PRAM: 256 bytes' in dump and 'LOWM: 8192 bytes' in dump, 'Not complete: Mac profile.bin (%s)' % dump[:200])
    hfs = os.path.join(d, 'hfs.img')
    start, count = 96, 8192
    with open(img, 'rb') as f, open(hfs, 'wb') as o:
        f.seek(start * 512); o.write(f.read(count * 512))
    env = dict(os.environ, HOME=d)
    r = subprocess.run(['hmount', hfs], env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    check(r.returncode == 0, 'Not mounted by hfsutils: HFS partition (%s)' % r.stdout.strip())
    r = subprocess.run(['hcopy', '-t', ':Mac profile.txt', '-'], env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    subprocess.run(['humount'], env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    os.remove(hfs)
    check(r.returncode == 0 and b'== End ==' in r.stdout, 'Not read by hfsutils: Mac profile.txt')
    return '%d sections, ROM checksum matches, HFS volume readable' % text.count('== ')


def t_crash(args, d):
    """bench/crashtest: five crashes and an interrupt stack overflow, each recorded by the crash capture (level 2)
    in Crash report.txt/.bin: an illegal instruction (written at once), an A-line word that is no Line-A site (cart/cart.S
    aline_hook: reported and passed on to exec's handler; written at once), an access fault that comes back until the
    fault-loop guard (cart/chip.c acc_fault_c) gives it up (written at once, with its "Fault loop" line), the
    canary at the bottom of the interrupt stack written over (found by the VIA1 tick, cart/vbr.c istack_check;
    written at once), a zero divide with the SCSI bus held (written by the VIA1 tick after 10 s) and a dead-end
    Alert() with the bus held (written at the next start)"""
    hdf = prep_hdf(args, d, [(os.path.join(OUT, 'crashtest'), 'c/crashtest')], ['Run >NIL: crashtest'])
    img = boot_copy(d)
    with Q.Qemu('crash', d, scsi(0, img, snapshot=False) + scsi(1, hdf)) as q:
        check(q.wait_log(r'\[crash\] report 1 written', 150), 'Not written: crash report 1 (illegal instruction)')
        check(q.wait_log(r'\[exc\] vector 0[aA] ', 60), 'Not reported: the A-line word of step 1a ("[exc] vector 0A")')
        check(q.wait_log(r'\[crash\] report 2 written', 60), 'Not written: crash report 2 (A-line word)')
        check(q.wait_log(r'\[mmu\] fault loop given up', 60), 'Not given up: the fault loop of step 1b')
        check(q.wait_log(r'\[crash\] report 3 written', 60), 'Not written: crash report 3 (fault loop)')
        check(q.wait_log(r'\[istack\] overflow: the canary', 60), 'Not found: the interrupt stack canary written over (step 1c)')
        check(q.wait_log(r'\[crash\] report 4 written', 60), 'Not written: crash report 4 (interrupt stack overflow)')
        check(q.wait_log(r'\[crash\] report 5 written', 60), 'Not written: crash report 5 (zero divide, bus held)')
        m = q.wait_log(r'boot #02', 120)
        check(m, 'Not reset: dead-end Alert() of step 3')
        check(q.wait_log(r'\[crash\] report 6 written', 60, start=m.start()), 'Not written: crash report 6 (Alert(), next start)')
        hb = re.search(r'\[hb\] [^\n]* is [0-9a-fA-F]{4} isover ([0-9a-fA-F]{2})', q.log()[:m.start()])
        check(hb and int(hb.group(1), 16) == 1, 'Not counted: the overflow in the heartbeat ("isover")')
        time.sleep(10)
        q.mouse_button(1); time.sleep(0.3); q.mouse_button(0)      # the alert shown after the reset
        check(q.wait_log(r'\[crashtest\] later boot', 120, start=m.start()), 'Not booted: Workbench after the reset')
    text = reports(img, '--crash')
    with open(os.path.join(d, 'crash.txt'), 'w') as f: f.write(text)
    ents = text.split('---- entry ')[1:]
    check(len(ents) == 6, 'Not 6 entries: %d crash report entries' % len(ents))
    want = [['Exception: vector 4 (illegal instruction)', 'Mode: user', '"crashtest child 1" (process)',
             'PC in program "crashtest", hunk 0', '== Registers ==', '== Code ==', '== Stack ==', 'registers: D0='],
            ['Exception: vector 10 (line 1010 emulator)', 'Mode: user', '"crashtest A-line" (process)',
             'PC in program "crashtest", hunk 0'],
            ['Exception: vector 2 (access fault)', 'Access: address $00DFF1FE', 'Fault loop: the same access fault 16 times',
             '"crashtest loop" (process)', 'Mode: user'],
            ["Interrupt stack overflow: the canary at the bottom of the Kickstart extension's interrupt stack",
             'Found by the VIA1 tick at PC', 'Not recorded: registers', '== Stack ==', ': $0000 $0000 $4953 $544B $4953 $544B'],
            ['Exception: vector 5 (zero divide)', 'Written after 10 s', 'STAK: 4096 bytes'],
            ['Alert: $81000009 (dead end)', 'Command: "crashtest"', 'Written at the next start']]
    for k, (e, w) in enumerate(zip(ents, want)):
        miss = [x for x in w if x not in e]
        check(not miss, 'Not in crash report entry %d: %s' % (k + 1, miss))
    return '6 entries: written at once (an A-line word passed on, a fault loop and an interrupt stack overflow among them), after 10 s, at the next start'


def t_diag(args, d):
    """Early Startup Control, Hardware Diagnostic...: the diagnostic run (level 2) without DOS; its page
    shows the parts' results, Diagnostics.txt/.bin hold its sections"""
    hdf = prep_hdf(args, d)
    img = boot_copy(d)
    shot = os.path.join(d, 'p.ppm')
    with Q.Qemu('diag', d, scsi(0, img, snapshot=False) + scsi(1, hdf)) as q:
        check(q.wait_log(r'taking over', 60), 'Not reached: stage 2 countdown')
        q.mouse_button(1)
        check(q.wait_log(r'Early Startup Control', 60), 'Not opened: Early Startup Control')
        q.mouse_button(0); time.sleep(2)
        check(q.click(175, 214, shot), 'Not clicked: Hardware Diagnostic...')
        m = q.wait_log(r'\[diag\] report (written|not)[^\n]*', 90)
        check(m and 'written to' in m.group(0), 'Not written: Diagnostics (%s)' % (m.group(0) if m else 'no line'))
        time.sleep(2)
        q.screendump(os.path.join(d, 'hwdiag.ppm'))
    text = reports(img, '--show', 'Diagnostics.txt')
    with open(os.path.join(d, 'Diagnostics.txt'), 'w') as f: f.write(text)
    want = ['Diagnostics (level 2', '== Hand-off ==', '== CPU and MMU ==', 'TC $00008000', '== Memory list ==',
            '== RAM test ==', 'errors: 0', '== Mac chips ==', 'VIA1:', 'timer 2 counting', '== Timer ==', '== ADB ==',
            '== SCSI bus ==', 'ID 0: type 0', '== Resident modules ==', '"exec.library"', '== Diagnostic table ==',
            '== Crash report entries ==', '== Summary ==', 'Part memory: working', 'Part SCSI bus: working', '== End ==']
    miss = [w for w in want if w not in text]
    check(not miss, 'Not in Diagnostics.txt: %s' % miss)
    dump = reports(img, '--dump', 'Diagnostics.bin')
    check('DIAG version 1' in dump and 'HWIN: 256 bytes' in dump and 'DXCE' in dump, 'Not complete: Diagnostics.bin (%s)' % dump[:200])
    return 'Diagnostics.txt %d lines, page shown' % text.count('\n')


def t_snapshot(args, d):
    """level 3: HWProbe SOFTWARE, REPORTS, SNAPSHOT and PROFILE from S:User-Startup (P held during the countdown,
    so the Mac profile exists); S:Probe/Software.txt and Snapshot.txt, the copies of the level 1 files, and
    Snapshot.txt on the HFS partition of the boot disk"""
    hdf = prep_hdf(args, d, [(os.path.join(OUT, 'hwp', 'HWProbe'), 'c/HWProbe')],
                   ['MakeDir S:Probe', 'HWProbe SOFTWARE', 'HWProbe REPORTS', 'HWProbe SNAPSHOT QUIET', 'HWProbe PROFILE',
                    'Echo >SER: done'])
    img = boot_copy(d)
    with Q.Qemu('snapshot', d, scsi(0, img, snapshot=False) + scsi(1, hdf, snapshot=False)) as q:
        check(q.wait_log(r'taking over', 90), 'Not reached: stage 2 countdown')
        q.sendkey('p', 2500)
        check(q.wait_log(r'done', 900, ch='A'), 'Not finished: HWProbe runs (no "done" on serial.device unit 0)')
        no_bad(q)
    reps = {}
    for n in ('Software.txt', 'Snapshot.txt', 'Reports.txt', 'Mac profile.txt'):
        p = os.path.join(d, n)
        if os.path.exists(p): os.remove(p)
        subprocess.run([XDF, hdf, 'read', 's/Probe/' + n, p], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        check(os.path.exists(p), 'Not written: S:Probe/%s' % n)
        reps[n] = open(p, encoding='latin-1').read()
    sw = ['Resident modules', 'exec.library', 'Trap and exception code of tasks', 'CPU vectors through the vector layer',
          'Amiga table: $', '(to the Amiga table)', 'Memory lists and fragmentation', 'Crash report log']
    miss = [w for w in sw if w not in reps['Software.txt']]
    check(not miss, 'Not in S:Probe/Software.txt: %s' % miss)
    sn = ['Snapshot (level 3', 'Level 1: Mac profile.txt', 'Mac profile (level 1', 'Level 2: Diagnostics.txt',
          'Level 2: Crash report.txt', 'Level 3: probe sets', 'Tasks (', 'Resident modules', 'MMU translation', 'SCSI ID 0']
    miss = [w for w in sn if w not in reps['Snapshot.txt']]
    check(not miss, 'Not in S:Probe/Snapshot.txt: %s' % miss)
    check('Machine: Macintosh Quadra 800' in reps['Mac profile.txt'], 'Not copied: Mac profile.txt by REPORTS')
    hfs = reports(img, '--show', 'Snapshot.txt')
    check('Snapshot (level 3' in hfs and 'Level 3: probe sets' in hfs, 'Not written: Snapshot.txt on the HFS partition')
    return 'Software.txt, Snapshot.txt (%d KB, also on the HFS partition), level 1 copied' % (len(reps['Snapshot.txt']) >> 10)


def t_floppy(args, d):
    """floppy drives (cart/floppy/): a trackloader-style boot with the hardware test (bench/fdhw) from an
    ADF on SCSI ID 4, trackdisk.device and DOS on images inserted by C:Floppy (bench/fdtest), the
    image written back to its file, a disk kept across ColdReboot (Floppy ... BOOT) and booted"""
    fd = os.path.join(OUT, 'fdhw')
    test_adf = os.path.join(d, 'test.adf')
    hello = os.path.join(d, 'hello.txt')
    with open(hello, 'w') as f: f.write('Hello from a floppy image.\n')
    if os.path.exists(test_adf): os.remove(test_adf)
    sh([XDF, test_adf, 'create', '+', 'format', 'Test Disk', 'ffs', '+', 'write', hello, 'hello.txt'])
    script = ['If NOT EXISTS SYS:floppy.done', 'Floppy DF0: SYS:blank.adf', 'Floppy DF1: SYS:test.adf', 'fdtest',
              'Floppy DF1: EJECT', 'Floppy', 'Echo >SYS:floppy.done 1', 'Floppy DF0: SYS:hw2.adf BOOT', 'EndIf',
              'fdtest LATE']
    hdf = prep_hdf(args, d, [(os.path.join(OUT, 'Floppy'), 'c/Floppy'), (os.path.join(OUT, 'fdtest'), 'c/fdtest'),
                             (test_adf, 'test.adf'), (os.path.join(fd, 'blank.adf'), 'blank.adf'),
                             (os.path.join(fd, 'fdhw2.adf'), 'hw2.adf')], script)
    # Mac ROM path: images kept across ColdReboot are tested on the real-Mac boot path
    qargs = scsi(0, os.path.join(OUT, 'HD00_512.hda')) + scsi(1, hdf, snapshot=False) + scsi(4, os.path.join(fd, 'fdhw.adf'))
    with Q.Qemu('floppy', d, qargs) as q:
        m = q.wait_log(r'\[fdhw\] done, errors ([0-9a-f]+)', 120)
        check(m, 'Not run: hardware test from the boot block (no "[fdhw] done")')
        fails = [l for l in q.log().split('\n') if '] FAIL' in l]
        check(m.group(1) == '0000', 'Not passed: hardware test %s' % fails[:1])
        m = q.wait_log(r'\[fdtest\] done, errors ([0-9a-f]+)', 180, start=m.end())
        check(m, 'Not run: fdtest (no "[fdtest] done")')
        fails = [l for l in q.log().split('\n') if '] FAIL' in l]
        check(m.group(1) == '0000', 'Not passed: trackdisk.device test %s' % fails[:1])
        m = q.wait_log(r'\[fdhw\] kept image booted', 120, start=m.end())
        check(m, 'Not booted: the image kept across ColdReboot')
        check(q.wait_log(r'\[fdtest\] later boot', 180, start=m.end()), 'Not reached: Workbench after the kept-image boot')
        time.sleep(2)
        no_bad(q)
    out = os.path.join(d, 'test-after.adf'); new = os.path.join(d, 'new.txt')
    for p in (out, new):
        if os.path.exists(p): os.remove(p)
    sh([XDF, hdf, 'read', 'test.adf', out])
    sh([XDF, out, 'read', 'new.txt', new])
    check(open(new).read() == 'Written by fdtest.\n', 'Not saved: DF1: written back to test.adf')
    os.remove(hdf)
    return 'trackloader boot, trackdisk.device, write-back to the file, kept image boot'


def t_fdmenu(args, d):
    """Early Startup Control, Hardware Options, Floppy Options...: 4 Drives; DF0: Image File... opens
    the file picker, which searches the Folder Floppies (hw.adf on DH0:, blank.adf on the Mac's HFS
    boot partition), then with Subdirectories (also Floppies/Games/sub.adf), then the Whole Disk
    (also far.adf in the root); hw.adf is chosen. DF1: Image File... searches the Whole Disk again
    (the choice is kept) and takes the HFS blank.adf. Save (the search choice goes into the settings
    block), Use, Boot. After the ColdReboot: 4 drives, DF0: boots and runs the hardware test, which
    writes track 150 and restarts with the disk in the drive; that start writes the image back into
    hw.adf in place, the disk boots again, finds its track 150 and ejects itself; Workbench."""
    fd = os.path.join(OUT, 'fdhw')
    blank = os.path.join(fd, 'blank.adf')
    hdf = prep_hdf(args, d)
    for c in (['makedir', 'Floppies'], ['write', os.path.join(fd, 'fdhw3.adf'), 'Floppies/hw.adf'],
              ['makedir', 'Floppies/Games'], ['write', blank, 'Floppies/Games/sub.adf'], ['write', blank, 'far.adf']):
        sh([XDF, hdf] + c)
    img = boot_copy(d)
    hfs = os.path.join(d, 'hfs.img')
    with open(img, 'rb') as f:
        f.seek(96 * 512); part = f.read(8192 * 512)
    with open(hfs, 'wb') as f: f.write(part)
    env = dict(os.environ, HOME=d)
    for c in (['hmount', hfs], ['hmkdir', ':Floppies'], ['hcopy', '-r', blank, ':Floppies:blank.adf'], ['humount']):
        r = subprocess.run(c, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        check(r.returncode == 0, 'Not done: %s (%s)' % (' '.join(c[:2]), r.stdout.strip()))
    with open(hfs, 'rb') as f: part = f.read()
    with open(img, 'r+b') as f:
        f.seek(96 * 512); f.write(part)
    os.remove(hfs)
    shot = os.path.join(d, 'p.ppm')
    with Q.Qemu('fdmenu', d, scsi(0, img, snapshot=False) + scsi(1, hdf, snapshot=False)) as q:
        check(q.wait_log(r'taking over', 60), 'Not reached: stage 2 countdown')
        q.mouse_button(1)
        check(q.wait_log(r'Early Startup Control', 60), 'Not opened: Early Startup Control')
        q.mouse_button(0); time.sleep(2)
        check(q.click(465, 118, shot), 'Not clicked: Hardware Options...')
        time.sleep(1)
        check(q.click(275, 163, shot), 'Not clicked: Floppy Options...')
        time.sleep(3)
        check(q.click(24, 241, shot), 'Not clicked: 4 Drives')
        n = len(q.log())
        check(q.click(346, 128, shot), 'Not clicked: DF0: cycle (Image File...)')
        check(q.wait_log(r'\[fd\] search Floppies: 2 files\n', 30, start=n), 'Not found: Folder Floppies, 2 files')
        time.sleep(1)
        q.screendump(os.path.join(d, 'picker_folder.ppm'))
        n = len(q.log())
        check(q.click(343, 300, shot), 'Not clicked: Subdirectories')
        check(q.wait_log(r'\[fd\] search Floppies with subdrawers: 3 files\n', 30, start=n), 'Not found: Floppies with Subdirectories, 3 files')
        n = len(q.log())
        check(q.click(98, 266, shot), 'Not clicked: Whole Disk')
        check(q.wait_log(r'\[fd\] search \(whole disk\): 4 files\n', 60, start=n), 'Not found: Whole Disk, 4 files')
        time.sleep(1)
        q.screendump(os.path.join(d, 'picker_whole.ppm'))
        check(q.click(100, 84, shot), 'Not clicked: hw.adf in the list')
        n = len(q.log())
        check(q.click(111, 355, shot), 'Not clicked: Use (file picker)')
        check(q.wait_log(r'picked hw\.adf', 10, start=n), 'Not chosen: hw.adf')
        time.sleep(1)
        n = len(q.log())
        check(q.click(346, 162, shot), 'Not clicked: DF1: cycle (Image File...)')
        check(q.wait_log(r'\[fd\] search \(whole disk\): 4 files\n', 60, start=n), 'Not kept: Whole Disk')
        time.sleep(1)
        check(q.click(100, 114, shot), 'Not clicked: blank.adf in the list')
        n = len(q.log())
        check(q.click(111, 355, shot), 'Not clicked: Use (file picker)')
        check(q.wait_log(r'picked blank\.adf', 10, start=n), 'Not chosen: blank.adf')
        time.sleep(1)
        q.screendump(os.path.join(d, 'floppy_options.ppm'))
        check(q.click(319, 355, shot), 'Not clicked: Save (Floppy Options)')
        check(q.wait_log(r'DF0: DH0:Floppies/hw\.adf', 20), 'Not loaded: DF0: from DH0:Floppies/hw.adf')
        check(q.wait_log(r'DF1: Mac:Floppies/blank\.adf', 20), 'Not loaded: DF1: from the HFS Floppies folder')
        ms = q.wait_log(r'settings saved to block (\d+)', 20)
        check(ms, 'Not saved: settings')
        sblk = int(ms.group(1))
        time.sleep(1)
        check(q.click(111, 355, shot), 'Not clicked: Use (Hardware Options)')
        time.sleep(1)
        start = len(q.log())
        check(q.click(165, 355, shot), 'Not clicked: Boot')
        m = q.wait_log(r'boot #02', 60, start=start)
        check(m, 'Not rebooted: no second boot')
        check(q.wait_log(r'trackdisk\.device: 4 drives', 30, start=m.start()), 'Not applied: 4 Drives')
        m2 = q.wait_log(r'\[fdhw\] done, errors ([0-9a-f]+)', 120, start=m.start())
        check(m2 and m2.group(1) == '0000', 'Not passed: hardware test booted from the drawer file')
        check(q.wait_log(r'DF0: written back to DH0:Floppies/hw\.adf', 120, start=m2.end()), 'Not written back: hw.adf')
        check(q.wait_log(r'track 150 as written at the last start', 120, start=m2.end()), 'Not booted again: the written-back disk')
        check(q.wait_log(r'SetSwitch on', 120, start=m2.end()), 'Not reached: Workbench')
        no_bad(q)
    back = os.path.join(d, 'hw-after.adf')
    if os.path.exists(back): os.remove(back)
    sh([XDF, hdf, 'read', 'Floppies/hw.adf', back])
    data = open(back, 'rb').read()
    blk = 150 * 11
    want = bytes(((blk + i // 512) * 13 + i % 512 + 0x55) & 255 for i in range(11 * 512))
    check(data[blk * 512:(blk + 11) * 512] == want, 'Not written back: track 150 of Floppies/hw.adf')
    with open(img, 'rb') as f:
        f.seek(sblk * 512); blkp = f.read(512)
    check(blkp[256:260] == b'PICK' and blkp[264] == 0x82 and blkp[266:275] == b'Floppies\0',
          'Not saved: the search choice (%s)' % blkp[256:300].hex())
    os.remove(hdf); os.remove(img)
    return '4 Drives; picker: Folder 2, Subdirectories 3, Whole Disk 4 files, saved; DF0: DH0:Floppies/hw.adf booted, written back in place; DF1: HFS'


def t_cpu(args, d):
    hdf = prep_hdf(args, d, [(os.path.join(OUT, 'cputest'), 'c/cputest')], ['cputest'])
    with Q.Qemu('cpu', d, bench_args(hdf), bios=False, console='A') as q:
        m = q.wait_log(r'\[cputest\] done, errors ([0-9a-f]+)', 120)
        check(m, 'Not finished: cputest (no "done")')
        fails = [l for l in q.log().split('\n') if l.startswith('[cputest] FAIL')]
        check(m.group(1) == '0000', 'Not passed: %s' % (fails[:1] or m.group(0)))
        no_bad(q)
    return 'MOVE from SR, 68000 RTE, writes at VBR, program autovector, A-line word passed on'


def t_cpumenu(args, d):
    """Early Startup Control, CPU Options...: 68000 (caches Disabled and 68000 Compatibility Enabled
    by its defaults), Use, Boot. After the ColdReboot the cartridge reports the settings and
    AttnFlags 0 (bit 15, exec's private FPU flag, as it was); Workbench runs "cputest INFO REBOOT": AttnFlags 0, CacheControl with no cache on,
    then ColdReboot. With the mouse button held the menu opens again: CPU Options shows 68000;
    68040 (Equipped), Use, Boot; the next start reports the CPU equipped with Copyback, cputest the
    68040's AttnFlags and both caches on."""
    hdf = prep_hdf(args, d, [(os.path.join(OUT, 'cputest'), 'c/cputest')], ['cputest INFO REBOOT'])
    shot = os.path.join(d, 'p.ppm')
    with Q.Qemu('cpumenu', d, rom_args(hdf)) as q:
        check(q.wait_log(r'taking over', 60), 'Not reached: stage 2 countdown')
        q.mouse_button(1)
        check(q.wait_log(r'Early Startup Control', 60), 'Not opened: Early Startup Control')
        q.mouse_button(0); time.sleep(2)
        check(q.click(465, 254, shot), 'Not clicked: CPU Options...')
        time.sleep(1)
        check(q.click(118, 146, shot), 'Not clicked: CPU 68000')
        time.sleep(1)
        q.screendump(os.path.join(d, 'cpu_options.ppm'))
        check(q.click(111, 355, shot), 'Not clicked: Use (CPU Options)')
        time.sleep(1)
        start = len(q.log())
        check(q.click(165, 355, shot), 'Not clicked: Boot')
        m = q.wait_log(r'boot #02', 60, start=start)
        check(m, 'Not rebooted: no second boot')
        check(q.wait_log(r'CPU Options: CPU 68000, caches Disabled, 68000 compatibility on', 30, start=m.start()), 'Not applied: CPU 68000 (settings line)')
        check(q.wait_log(r'\[vecs\] AttnFlags \$[08]000 ', 30, start=m.start()), 'Not set: AttnFlags 0 for the 68000')
        m2 = q.wait_log(r'\[cputest\] AttnFlags \$([0-9a-f]+) CacheControl \$([0-9a-f]+)', 120, start=m.start())
        check(m2, 'Not run: cputest INFO on the 68000 start')
        check(int(m2.group(1), 16) & 0xFF == 0 and int(m2.group(2), 16) & 0x101 == 0,
              'Not as a 68000: AttnFlags $%s, CacheControl $%s' % (m2.group(1), m2.group(2)))
        q.mouse_button(1)                     # held through cputest's ColdReboot: the menu opens
        m3 = q.wait_log(r'boot #03', 60, start=m2.end())
        check(m3, 'Not rebooted: cputest REBOOT')
        check(q.wait_log(r'Early Startup Control', 60, start=m3.start()), 'Not opened: Early Startup Control (third start)')
        q.mouse_button(0); time.sleep(2)
        check(q.click(465, 254, shot), 'Not clicked: CPU Options... (third start)')
        time.sleep(1)
        check(q.click(118, 120, shot), 'Not clicked: CPU Automatic (68040)')
        time.sleep(1)
        check(q.click(111, 355, shot), 'Not clicked: Use (CPU Options, third start)')
        time.sleep(1)
        start = len(q.log())
        check(q.click(165, 355, shot), 'Not clicked: Boot (third start)')
        m = q.wait_log(r'boot #04', 60, start=start)
        check(m, 'Not rebooted: no fourth boot')
        check(q.wait_log(r'CPU Options: CPU equipped, caches Copyback, 68000 compatibility on', 30, start=m.start()), 'Not applied: Automatic (the CPU equipped)')
        m2 = q.wait_log(r'\[cputest\] AttnFlags \$([0-9a-f]+) CacheControl \$([0-9a-f]+)', 120, start=m.start())
        check(m2, 'Not run: cputest INFO on the 68040 start')
        check(int(m2.group(1), 16) & 0x0F == 0x0F and int(m2.group(2), 16) & 0x101 == 0x101,
              'Not as the 68040: AttnFlags $%s, CacheControl $%s' % (m2.group(1), m2.group(2)))
        no_bad(q)
    return 'CPU 68000: AttnFlags 0, caches off; 68040 (Equipped): AttnFlags $%s, caches on' % m2.group(1)


# ---- install CD (mkcd.py, amiga/installer.c)
# ---- filesystem handler for Mac and CD volumes (macfs/, bench/fstest)
def fs_make_tree(root, seed, many=40):
    """a test tree with deterministic content: sizes around the 2048-byte sector, long and accented names,
    a directory deeper than the eight levels of ISO 9660, a file with a resource fork, type and creator"""
    rnd = random.Random(seed)
    def put(rel, size):
        p = os.path.join(root, rel)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, 'wb') as f: f.write(rnd.randbytes(size))
        return p
    for name, size in (('empty', 0), ('one', 1), ('s2047.bin', 2047), ('s2048.bin', 2048), ('s2049.bin', 2049),
                       ('Read Me', 70000), ('big.dat', (1 << 20) + 123)):
        put(name, size)
    put('Drawer/Sub/Deeper/Deepest/leaf.txt', 5000)
    put('Drawer/A name of more than thirty-one characters.text', 4321)
    put('Drawer/MixedCase.Info', 999)
    put('Drawer/café über Ä', 777)
    put('Drawer/' + 'L' * 59 + '.long', 1500)             # 64 characters: the longest Joliet name
    put('d1/d2/d3/d4/d5/d6/d7/d8/d9/deep.txt', 1234)
    for i in range(many): put('Many/file%03d.dat' % i, 100 + i * 7)
    os.makedirs(os.path.join(root, 'EmptyDrawer'), exist_ok=True)
    p = put('WithFork', 12345)
    with open(p + '/..namedfork/rsrc', 'wb') as f: f.write(rnd.randbytes(6789))
    sh(['xattr', '-wx', 'com.apple.FinderInfo', (b'TEXTttxt' + bytes(24)).hex(), p])


def fs_host_tree(root, forks):
    """{path in ISO Latin-1: (type, CRC-32, size)} of a directory of the host"""
    lat = lambda s: unicodedata.normalize('NFC', s).encode('latin-1', 'replace').decode('latin-1')
    want = {}
    for d, ds, fs in os.walk(root):
        rel = os.path.relpath(d, root)
        rel = '' if rel == '.' else rel
        for x in ds: want[lat(os.path.join(rel, x))] = ('D', 0, 0)
        for x in fs:
            if x.startswith('.'): continue
            data = open(os.path.join(d, x), 'rb').read()
            want[lat(os.path.join(rel, x))] = ('F', zlib.crc32(data), len(data))
            try: r = open(os.path.join(d, x, '..namedfork', 'rsrc'), 'rb').read()
            except OSError: r = b''
            if r and forks: want[lat(os.path.join(rel, x)) + '.rsrc'] = ('R', zlib.crc32(r), len(r))
    return want


def fs_listing(path, forks=True, full=False):
    """a listing of fstest TREE: {path: (type, CRC-32, size)}, or with protection bits, date and comment"""
    got = {}
    for line in open(path, 'rb').read().decode('latin-1').split('\n'):
        if len(line) < 2 or line[0] not in 'DFR' or line[1] != ' ': continue
        t, crc, size, prot, mtime, rest = line.split(' ', 5)
        p, comment = rest.split('\t', 1)
        if os.path.basename(p).startswith('.') or p.split('/')[0].startswith('.'): continue
        if t == 'R' and not forks: continue
        got[p] = (t, int(crc, 16), int(size)) + ((int(prot, 16), int(mtime), comment) if full else ())
    return got


def fs_same(want, got, what):
    diff = sorted(k for k in set(want) | set(got) if want.get(k) != got.get(k))
    check(not diff, 'Not equal: %s (%d of %d objects, first %r: %s on the host, %s listed)' %
          (what, len(diff), len(want), diff[0] if diff else '', want.get(diff[0]) if diff else '', got.get(diff[0]) if diff else ''))


def fs_install(hdf, *opt):
    sh(PY + [os.path.join(BOOT, 'cdfs', 'install.py'), hdf] + list(opt))


def fs_args(hdf):
    """the bench with the test volume written in place: the listings of bench/fstest are read from it afterwards"""
    return ['-kernel', os.path.join(OUT, 'vecs.elf'), '-g', '640x480x8'] + scsi(0, os.path.join(OUT, 'HD00_512.hda')) + scsi(1, hdf, snapshot=False)


def fs_get(hdf, d, name):
    dst = os.path.join(d, name)
    sh([XDF, hdf, 'read', name, dst])
    return dst


def hfs_image(path, mb, label, files=()):
    """a bare HFS volume made with hfsutils; files: (host file, Mac path)"""
    with open(path, 'wb') as f: f.truncate(mb << 20)
    env = dict(os.environ, HOME=os.path.dirname(path))
    sh(['hformat', '-l', label, path], env=env)
    for src, dst in files: sh(['hcopy', '-r', src, dst], env=env)
    sh(['humount'], env=env)


def fsck_run(img):
    """macOS fsck_hfs -fn on a raw volume image, attached without mounting: the finished process"""
    out = sh(['hdiutil', 'attach', '-nomount', '-imagekey', 'diskimage-class=CRawDiskImage', img])
    m = re.search(r'^(/dev/disk\d+)', out, re.M)     # macOS 27's hdiutil puts a deprecation warning first
    check(m, 'Not attached: %s (hdiutil: %s)' % (os.path.basename(img), out.strip()[-300:]))
    dev = m.group(1)
    try:
        return subprocess.run(['/sbin/fsck_hfs', '-fn', dev], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    finally:
        subprocess.run(['hdiutil', 'detach', dev], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def fsck_hfs(img):
    """fsck_hfs on an HFS volume image: "clean", or a note when the host's fsck_hfs cannot check HFS volumes.
    macOS 27.0.1's (hfs-751) dies by a signal on every HFS volume with a file in it, one made by hfsutils
    alone included (SIGTRAP; its x86_64 code under Rosetta SIGILL), while HFS+ volumes and an empty HFS
    volume check clean (2026-12-10). When it dies, a control volume of one file made by hfsutils is checked:
    dying there too, fsck_hfs is not used and the note says so; the other checks of the test stay"""
    r = fsck_run(img)
    if r.returncode < 0:
        ctl, one = img + '.control', img + '.file'
        with open(one, 'wb') as f: f.write(b'control\n' * 64)
        try:
            hfs_image(ctl, 2, 'Control', [(one, ':file')])
            c = fsck_run(ctl)
        finally:
            for p in (ctl, one):
                if os.path.exists(p): os.remove(p)
        check(c.returncode < 0, 'Not checked: fsck_hfs died by signal %d on %s, not on a control volume' % (-r.returncode, os.path.basename(img)))
        return 'fsck_hfs not used (it dies by signal %d on any HFS volume with a file on this host, a control volume too)' % -c.returncode
    check('appears to be OK' in r.stdout, 'Not clean: %s (fsck_hfs: %s)' % (os.path.basename(img), ' / '.join(
        l.strip() for l in r.stdout.split('\n') if l.strip() and not l.startswith('**'))[:300]))
    return 'fsck_hfs clean'


def t_cdfs(args, d):
    """CD0: on the handler of Mac and CD volumes: an ISO 9660 disc with Joliet names made by hdiutil, read in
    full; a second disc and an HFS disc after medium changes; a Mac volume without the WRITE option"""
    t1, t2 = os.path.join(d, 'tree1'), os.path.join(d, 'tree2')
    fs_make_tree(t1, 1); fs_make_tree(t2, 2, many=5)
    cd1, cd2, cd3, mac = (os.path.join(d, n) for n in ('cd1.iso', 'cd2.iso', 'cd3.hda', 'mac.hda'))
    sh(['hdiutil', 'makehybrid', '-quiet', '-iso', '-joliet', '-iso-volume-name', 'FIRST', '-joliet-volume-name', 'First', '-o', cd1, t1])
    sh(['hdiutil', 'makehybrid', '-quiet', '-iso', '-joliet', '-iso-volume-name', 'SECOND', '-joliet-volume-name', 'Second', '-o', cd2, t2])
    hfs_image(cd3, 4, 'HFSDisc', [(os.path.join(t1, 'Read Me'), ':Read Me'), (os.path.join(t1, 'big.dat'), ':big.dat')])
    hfs_image(mac, 4, 'Locked', [(os.path.join(t1, 'one'), ':one')])
    hdf = prep_hdf(args, d, [(os.path.join(OUT, 'fstest'), 'c/fstest')],
                   ['fstest TREE CD0: SYS:cd1.txt', 'fstest TREE MAC1: SYS:mac.txt', 'fstest STRESS MAC1:x 1 5',
                    'fstest WAIT Second: 120', 'fstest TREE Second: SYS:cd2.txt',
                    'fstest WAIT HFSDisc: 120', 'fstest TREE HFSDisc: SYS:cd3.txt'])
    fs_install(hdf)
    with Q.Qemu('cdfs', d, fs_args(hdf) + scsi(2, mac, snapshot=False) + cdrom(3, cd1), bios=False, console='A') as q:
        check(q.wait_log(r'\[fstest\] tree CD0:: \d+ objects, \d+ bytes, 0 problems', 240), 'Not read: the first disc on CD0:')
        check(q.wait_log(r'\[fstest\] not made: MAC1:x \(error 214\)', 60), 'Not refused: a write to a Mac volume without the WRITE option')
        q.mon.cmd('eject -f cd3'); time.sleep(1); q.mon.cmd('change cd3 %s' % cd2)
        check(q.wait_log(r'\[fstest\] tree Second:: \d+ objects, \d+ bytes, 0 problems', 200), 'Not read: the second disc after the medium change')
        q.mon.cmd('eject -f cd3'); time.sleep(1); q.mon.cmd('change cd3 %s' % cd3)
        check(q.wait_log(r'\[fstest\] tree HFSDisc:: \d+ objects, \d+ bytes, 0 problems', 200), 'Not read: the HFS disc after the medium change')
        time.sleep(2)
        no_bad(q)
    fs_same(fs_host_tree(t1, False), fs_listing(fs_get(hdf, d, 'cd1.txt'), False), 'the first disc (Joliet names, checksums)')
    fs_same(fs_host_tree(t2, False), fs_listing(fs_get(hdf, d, 'cd2.txt'), False), 'the second disc')
    h = fs_host_tree(t1, False)
    fs_same({k: h[k] for k in ('Read Me', 'big.dat')}, {k: v for k, v in fs_listing(fs_get(hdf, d, 'cd3.txt'), False).items() if not k.startswith('Desktop')}, 'the HFS disc')
    fs_same({'one': h['one']}, {k: v for k, v in fs_listing(fs_get(hdf, d, 'mac.txt'), False).items() if not k.startswith('Desktop')}, 'the Mac volume')
    return '3 discs read with equal checksums (ISO 9660 with Joliet twice, HFS), medium changes followed, write refused without WRITE'


def t_macvol(args, d):
    """Mac volumes on the handler: an HFS+ volume made by hdiutil read with its resource fork; an HFS volume
    with the WRITE option: Copy, Protect, Filenote, Rename, then random operations (bench/fstest STRESS); the
    volume checked on the host by fsck_hfs, hfsutils and the handler's own volume layer (macfs/host/fstool)"""
    tree = os.path.join(d, 'tree')
    fs_make_tree(tree, 3)
    hfsp, hfs = os.path.join(d, 'hfsplus.dmg'), os.path.join(d, 'hfs.hda')
    sh(['hdiutil', 'create', '-quiet', '-srcfolder', tree, '-fs', 'HFS+', '-volname', 'Plus', '-format', 'UDRW', '-layout', 'SPUD', hfsp])
    hfs_image(hfs, 10, 'Stress')
    hdf = prep_hdf(args, d, [(os.path.join(OUT, 'fstest'), 'c/fstest')],
                   ['fstest TREE MAC2: SYS:hfsp.txt', 'MakeDir MAC1:cmd', 'fstest NOTIFY MAC1:cmd',
                    'Copy SYS:C MAC1:cmd/C ALL CLONE QUIET',
                    'Protect MAC1:cmd/C/Dir +s', 'Filenote MAC1:cmd/C/List "a comment"', 'Filenote MAC1:cmd/C/Sort "TEXT/ttxt"',
                    'Rename MAC1:cmd/C/Type MAC1:cmd/Typ2', 'Copy MAC1:cmd/C RAM:back ALL CLONE QUIET',
                    'Copy SYS:C/Dir MAC1:cmd/C/Sort.rsrc', 'Relabel MAC1: Changed',
                    'fstest TREE SYS:C SYS:c.txt', 'fstest TREE RAM:back SYS:back.txt', 'fstest STRESS MAC1:stress 5 600'])
    fs_install(hdf, '--write')
    with Q.Qemu('macvol', d, fs_args(hdf) + scsi(2, hfs, snapshot=False) + scsi(4, hfsp), bios=False, console='A') as q:
        check(q.wait_log(r'\[fstest\] tree MAC2:: \d+ objects, \d+ bytes, 0 problems', 240), 'Not read: the HFS+ volume')
        m = q.wait_log(r'\[fstest\] notify (passed|FAILED)', 60)
        check(m and m.group(1) == 'passed', 'Not notified: a write to a file, a delete in a directory (StartNotify)')
        m = q.wait_log(r'\[fstest\] stress (passed|FAILED)', 600)
        check(m and m.group(1) == 'passed', 'Not passed: random operations on the HFS volume (%s)' %
              ' / '.join(re.findall(r'\[fstest\] (?:MISMATCH|not)[^\n]*', q.log())[:3]))
        st = re.search(r'\[fstest\] stress: (\d+) operations, 0 mismatches, (\d+) files', q.log())
        time.sleep(2)
        no_bad(q)
    fs_same(fs_host_tree(tree, True), fs_listing(fs_get(hdf, d, 'hfsp.txt')), 'the HFS+ volume (names, checksums, resource fork)')
    c, back = fs_listing(fs_get(hdf, d, 'c.txt'), full=True), fs_listing(fs_get(hdf, d, 'back.txt'), full=True)
    check('Type' in c and 'Type' not in back and len(back) == len(c) - 1, 'Not renamed: C/Type on the HFS volume')
    for k, v in back.items():
        w = list(c[k])
        if k == 'Dir': w[3] |= 0x40
        if k == 'List': w[5] = 'a comment'
        if k == 'Sort': w[5] = 'TEXT/ttxt'
        check(tuple(w) == v, 'Not equal after Copy CLONE to the HFS volume and back: %s (%s, %s)' % (k, tuple(w), v))
    fsck = fsck_hfs(hfs)
    env = dict(os.environ, HOME=d)
    vol = sh(['hmount', hfs], env=env)
    ls = sh(['hls', '-l', ':cmd:C'], env=env)
    sh(['humount'], env=env)
    check('"Changed"' in vol, 'Not renamed: the HFS volume (Relabel; %s)' % vol.strip()[:80])
    m = re.search(r'TEXT/ttxt\s+(\d+)\s+(\d+).* Sort', ls)
    check(m, 'Not set: type and creator of C/Sort (%s)' % ls[:200])
    check(int(m.group(1)) == c['Dir'][2] and int(m.group(2)) == c['Sort'][2], 'Not written: the resource fork of C/Sort as Sort.rsrc (%s bytes)' % m.group(1))
    out = sh([os.path.join(OUT, 'macfs', 'host-' + platform.machine(), 'fstool'), hfs, 'check', 'stress'])
    check('all equal' in out, 'Not equal: the stress manifest read back on the host (%s)' % out.strip()[-200:])
    return 'HFS+ read with equal checksums and resource fork; HFS: Copy CLONE both ways equal, notification, resource fork, Relabel, %s random operations (%s files), %s' % (st.group(1), st.group(2), fsck)


VENV_PY = os.path.join(os.path.dirname(XDF), 'python')


def make_cd(args, d, autorun=None):
    """an install CD of this build (out/) with the test volume as its Workbench 3.1 system and install system"""
    hdf = prep_hdf(args, d)
    cd = os.path.join(d, 'install.hda')
    cmd = [VENV_PY, '-I', os.path.join(BOOT, 'mkcd.py'), '--build', OUT, '--out', cd, '--wb31', hdf, '--systems', 'wb31',
           '--work', os.path.join(d, 'work')]
    if autorun: cmd += ['--autorun', autorun]
    sh(cmd)
    os.remove(hdf)
    shutil.rmtree(os.path.join(d, 'work'), ignore_errors=True)
    return cd


def cdrom(i, path):
    return ['-device', 'scsi-cd,scsi-id=%d,drive=cd%d' % (i, i), '-drive',
            'if=none,id=cd%d,file=%s,media=cdrom,readonly=on' % (i, path)]


def blank(d, mb):
    p = os.path.join(d, 'target.hda')
    with open(p, 'wb') as f: f.truncate(mb << 20)
    return p


def t_cdinstall(args, d):
    """the install CD at SCSI ID 3 (2048-byte blocks) with an empty disk at ID 0: the Mac ROM loads the driver
    and the boot blocks from the CD, the install system boots from it and runs Install DISK=0 SYSTEMS=1 from
    S:User-Startup (return code on SER:); then the disk alone boots Workbench 3.1 from its first partition"""
    cd = make_cd(args, d, 'DISK=0 SYSTEMS=1')
    tgt = blank(d, 512)
    with Q.Qemu('cdinstall', d, scsi(0, tgt, snapshot=False) + cdrom(3, cd)) as q:
        m = q.wait_log(r'Install return code (\d+)', 600, ch='A')
        check(m, 'Not ended: Install (no return code on the modem port)')
        check(m.group(1) == '0', 'Not installed: return code %s (%s)' % (m.group(1), q.log('A')[-300:].strip()))
        check(q.wait_log(r'\[scsi\] DH0: unit 3', 1), 'Not booted: the install system from the CD')
        no_bad(q)
    with Q.Qemu('cdinstall-disk', os.path.join(d, 'disk'), scsi(0, tgt, snapshot=False)) as q:
        ok = q.wait_log(r'SetSwitch on', 240)
        if not ok: q.screendump(os.path.join(d, 'disk', 'screen.ppm'))
        check(ok, 'Not reached: Workbench from the installed disk (no "SetSwitch on")')
        check(q.wait_log(r'\[scsi\] DH0: unit 0 ', 1), 'Not mounted: DH0 on the installed disk')
        no_bad(q)
    return 'installed from the CD, Workbench booted from the disk'


def wait_screen(args, q, d, name, timeout, settle=60, limit=0.01):
    """until the screen matches tests/ref/<name> (timeout s); while references are stored: settle s"""
    ref = os.path.join(REF, name + '.ppm.gz')
    if args.update_refs or not os.path.exists(ref):
        time.sleep(settle); return
    with gzip.open(ref, 'rb') as f: data = f.read()
    tmp = os.path.join(d, name + '.ref.ppm')
    with open(tmp, 'wb') as f: f.write(data)
    want = masked(Q.read_ppm(tmp))
    end = time.time() + timeout
    while time.time() < end and q.alive():
        if Q.compare(masked(q.screendump(os.path.join(d, name + '.ppm'))), want) <= limit: return
        time.sleep(5)


def t_cdgui(args, d):
    """the install CD at SCSI ID 3 with an empty disk at ID 0: Workbench of the install system starts the
    installer from WBStartup; its window (the disk, Workbench 3.1, its size) against tests/ref/cdgui;
    Install..., Install in the requester; the last requester (Installed on SCSI ID 0) against
    tests/ref/cdgui_done; then the disk alone boots Workbench"""
    cd = make_cd(args, d)
    tgt = blank(d, 512)
    ptr = os.path.join(d, 'pointer.ppm')
    with Q.Qemu('cdgui', d, scsi(0, tgt, snapshot=False) + cdrom(3, cd)) as q:
        check(q.wait_log(r'SetSwitch on', 240), 'Not reached: Workbench of the install system')
        wait_screen(args, q, d, 'cdgui', 120)
        r1 = screen_check(args, q, d, 'cdgui')
        check(q.click(100, 298, ptr), 'Not clicked: Install...')
        time.sleep(4)
        check(q.click(48, 48, ptr), 'Not clicked: Install in the requester')
        wait_screen(args, q, d, 'cdgui_done', 600, settle=180)
        r2 = screen_check(args, q, d, 'cdgui_done')
        no_bad(q)
    with Q.Qemu('cdgui-disk', os.path.join(d, 'disk'), scsi(0, tgt, snapshot=False)) as q:
        check(q.wait_log(r'SetSwitch on', 240), 'Not reached: Workbench from the installed disk (no "SetSwitch on")')
        check(q.wait_log(r'\[scsi\] DH0: unit 0 ', 1), 'Not mounted: DH0 on the installed disk')
        no_bad(q)
    return 'window %s; done %s; Workbench booted from the disk' % (r1, r2)


import re


def items(text):
    """item lines of reports.py --summary: {(part title, item): (status, measured)}"""
    out, part = {}, ''
    for l in text.split('\n'):
        if l.startswith('== ') and l.endswith(' =='): part = l[3:-3]; continue
        if l[:6].strip() in ('PASS', 'FAIL', 'CHECK') and not l.startswith('Status'):
            f = re.split(r' {2,}', l[7:].strip()) + ['']
            out[(part, f[0])] = (l[:6].strip(), f[1])
    return out


def need(found, part, want):
    """every (item, status) of want in the part of found"""
    miss = []
    for name, st in want:
        got = next((v for (p, n), v in found.items() if p.startswith(part) and n == name), None)
        if not got or (st and got[0] != st): miss.append('%s %s (%s)' % (name, st, got[0] if got else 'absent'))
    check(not miss, 'Not as expected in %s: %s' % (part, '; '.join(miss)))


MAC_PART = [('Machine (Gestalt)', 'PASS'), ('ROM checksum', 'PASS'), ('RAM layout against the Mac ROM', 'PASS'),
            ('VIA1 clock against the clock chip', ''), ('Parameter RAM validity', 'PASS'), ('Sound chip version', 'PASS'),
            ('Monitor sense lines', 'PASS'), ('ADB keyboard', 'PASS'), ('ADB mouse', 'PASS'),
            ('SCSI bus (boot disk answers)', 'PASS'), ('Floppy controller', 'PASS'), ('Ethernet address PROM', 'PASS'),
            ('Soft power off', ''), ('Slot 0 declaration ROM CRC', '')]
AMIGA_PART = [('RAM layout against the Mac ROM', 'PASS'), ('Memory lists of exec', 'PASS'), ('Clock chip (battery)', 'PASS'),
              ('VIA1 clock against the clock chip', ''), ('VIA1 tick rate', ''), ('E-clock rate', ''), ('CIA-A TOD rate', ''),
              ('CIA-B TOD rate', ''), ('System time against the clock chip', ''), ('Trapped custom-chip write', ''),
              ('Frame rate', ''), ('Renderer frame time', ''), ('Cache speed (copyback, write-through, off)', ''),
              ('Sound chip version', 'PASS'), ('Sound chip status bits', 'PASS'), ('Sound chip FIFO rate', ''),
              ('Tone 440 Hz (set-up 1)', 'CHECK'), ('Tone 880 Hz (set-up 4)', 'CHECK'), ('Left channel only', 'CHECK'),
              ('Right channel only', 'CHECK'), ('audio.device output', ''), ('Paula DMA interrupt rate', ''),
              ('SCC modem port baud timing', ''), ('SCC printer port baud timing', ''), ('ADB keyboard (Talk R3)', 'PASS'),
              ('ADB mouse (Talk R3)', 'PASS'), ('Key-up loss', ''), ('F11 (Left Amiga)', ''), ('Display mode in use', 'PASS'),
              ('Monitor sense lines', 'PASS'), ('Picasso96 depths offered', 'PASS'), ('SCSI read rate', ''),
              ('DaynaPORT Wi-Fi link', 'CHECK'), ('Floppy controller', 'PASS'), ('Internal floppy drive', 'PASS'),
              ('Trackloader timing (DF0: index)', ''), ('Ethernet address PROM', 'PASS'), ('Soft power off', 'CHECK')]


def t_fullcheck(args, d):
    """Early Startup Control, Full Check...: Restart sets the report table's one-shot flag and restarts the
    Mac through its ROM; stage 2 runs the Mac part (hwtest/check.c) into Full check.txt and clears the flag;
    AmigaOS starts and S:User-Startup runs HWProbe VALIDATE PENDING (the AmigaOS part); both parts in
    Full check.txt, read with reports.py --summary"""
    hdf = prep_hdf(args, d, [(os.path.join(OUT, 'hwp', 'HWProbe'), 'c/HWProbe')],
                   ['C:HWProbe VALIDATE PENDING KEYS=2 QUIET', 'Echo >SER: done'])
    img = boot_copy(d)
    shot = os.path.join(d, 'p.ppm')
    with Q.Qemu('fullcheck', d, scsi(0, img, snapshot=False) + scsi(1, hdf)) as q:
        check(q.wait_log(r'taking over', 90), 'Not reached: stage 2 countdown')
        q.mouse_button(1)
        check(q.wait_log(r'Early Startup Control', 60), 'Not opened: Early Startup Control')
        q.mouse_button(0); time.sleep(2)
        check(q.click(175, 248, shot), 'Not clicked: Full Check...')
        time.sleep(1)
        q.screendump(os.path.join(d, 'fullcheck_page.ppm'))
        start = len(q.log())
        check(q.click(111, 355, shot), 'Not clicked: Restart')
        m = q.wait_log(r'stage 2 loader', 120, start=start)
        check(m, 'Not restarted: the Mac (no second stage 2)')
        m = q.wait_log(r'Full Check, Mac part: (written|not written)', 120, start=m.start())
        check(m and m.group(1) == 'written', 'Not written: Mac part (%s)' % (m.group(0) if m else 'no line'))
        check(q.wait_log(r'done', 600, ch='A'), 'Not finished: HWProbe VALIDATE PENDING (no "done" on serial.device unit 0)')
        no_bad(q)
    text = reports(img, '--summary')
    with open(os.path.join(d, 'summary.txt'), 'w') as f: f.write(text)
    check('Early Startup Control' in reports(img, '--show', 'Full check.txt'), 'Not recorded: started by the Early Startup Control')
    found = items(text)
    need(found, 'Full check, Mac part', MAC_PART)
    need(found, 'Full check, AmigaOS part', AMIGA_PART)
    flags = reports(img)
    check('flags 00000000' in flags, 'Not cleared: the one-shot flag of the report table (%s)' % flags.split('\n')[0])
    return '%d items (Mac part %d, AmigaOS part %d)' % (len(found), sum(1 for p, _ in found if 'Mac part' in p), sum(1 for p, _ in found if 'AmigaOS part' in p))


def channel_tones(path):
    """(left-only Hz, right-only Hz) of a stereo WAV: the first stretch of 0.4 s or more with one channel
    loud and the other silent, per side (0 when none); later one-sided sounds (Paula on channel 0) are
    not taken"""
    dat = open(path, 'rb').read()
    _, ch, rate, _, _, bits = struct.unpack('<HHIIHH', dat[20:36])
    p = 12
    while p + 8 <= len(dat) and dat[p:p + 4] != b'data': p += 8 + struct.unpack('<I', dat[p + 4:p + 8])[0]
    raw = dat[p + 8:]
    raw = raw[:len(raw) // (2 * ch) * 2 * ch]
    s = struct.unpack('<%dh' % (len(raw) // 2), raw)
    L, R = s[0::ch], s[1::ch]
    def side(x, y):
        w = rate // 20
        wins = set(i for i in range(0, len(x) - w, w) if max(abs(v) for v in x[i:i + w]) > 2000 and max(abs(v) for v in y[i:i + w]) < 300)
        if not wins: return 0
        runs, a = [], None
        for i in sorted(wins):                 # stretches of such windows
            if a is None or i - w not in wins:
                a = i; runs.append([a, a + w])
            else: runs[-1][1] = i + w
        long_ = [r for r in runs if r[1] - r[0] >= rate * 2 // 5]
        best = long_[0] if long_ else max(runs, key=lambda r: r[1] - r[0])   # the first of 0.4 s or more
        z = x[best[0]:best[1]]
        thr, ups, low = max(abs(v) for v in z) // 4, [], False
        for k, v in enumerate(z):              # rising crossings with hysteresis (filter ringing near 0)
            if v < -thr: low = True
            elif v > thr and low: ups.append(k); low = False
        # periods from the first rising crossing to the last: the stretch's 50 ms windows take in up to
        # 50 ms of silence before the tone starts, which a count over the whole stretch reads as a lower pitch
        return (len(ups) - 1) * rate / (ups[-1] - ups[0]) if len(ups) > 1 else 0
    return side(L, R), side(R, L)


def t_validate(args, d):
    """F held at the Mac startup: the Full Check's Mac part; S:User-Startup: HWProbe VALIDATE PENDING with
    WRITE (scratch area write test) and POWEROFF; F11 and Shift sent during its key window; the tones on
    qemu's WAV output (left only 440 Hz, right only 880 Hz); the Mac switched off by soft power (qemu ends)"""
    hdf = prep_hdf(args, d, [(os.path.join(OUT, 'hwp', 'HWProbe'), 'c/HWProbe')],
                   ['C:HWProbe VALIDATE PENDING KEYS=20 WRITE POWEROFF'])
    img = boot_copy(d)
    wav = os.path.join(d, 'sound.wav')
    if os.path.exists(wav): os.remove(wav)
    with Q.Qemu('validate', d, scsi(0, img, snapshot=False) + scsi(1, hdf), audio_wav=wav) as q:
        check(q.wait_log(r'taking over', 90), 'Not reached: stage 2 countdown')
        for _ in range(5):
            q.sendkey('f', 600); time.sleep(0.4)
        m = q.wait_log(r'Full Check, Mac part: (written|not written)', 120)
        check(m and m.group(1) == 'written', 'Not written: Mac part (%s)' % (m.group(0) if m else 'no line'))
        check(q.wait_log(r'SetSwitch on', 180), 'Not reached: Workbench')
        kw = q.wait_log(r'\[hwp\] VALIDATE key window', 900)
        q.screendump(os.path.join(d, 'validate.ppm'))
        check(kw, 'Not reached: the key window of VALIDATE')
        for _ in range(4):                     # F11 and Shift, each pressed and released
            q.sendkey('f11', 200); time.sleep(0.8)
            q.sendkey('shift', 200); time.sleep(0.8)
        end = time.time() + 1500               # guest time runs slow when the host is loaded
        while q.alive() and time.time() < end: time.sleep(2)
        check(not q.alive(), 'Not switched off: the Mac (qemu still running after 1500 s)')
    text = reports(img, '--summary')
    with open(os.path.join(d, 'summary.txt'), 'w') as f: f.write(text)
    found = items(text)
    need(found, 'Full check, Mac part', MAC_PART)
    need(found, 'Full check, AmigaOS part', AMIGA_PART + [('F11 (Left Amiga)', 'PASS'), ('Key-up loss', 'PASS'),
                                                          ('SCSI write rate, scratch area', 'PASS')])
    left, right = channel_tones(wav)
    check(abs(left - 440) <= 44 and abs(right - 880) <= 88, 'Not matched: tones left %.0f Hz, right %.0f Hz (440, 880 expected)' % (left, right))
    return '%d items, F11 and key-up passed, left %.0f Hz, right %.0f Hz, switched off' % (len(found), left, right)


HWTEST_PASS = [('Video mode in use', 'PASS'), ('Video RAM March C-', 'PASS'), ('Video test patterns, 8 bits', 'PASS'),
               ('FPU results', 'PASS'), ('FPU functions (FPSP)', 'PASS'), ('Integer instructions', 'PASS'), ('MMU table walk', 'PASS'),
               ('Instruction cache coherency', 'PASS'), ('Data cache coherency', 'PASS'), ('VIA1 registers', 'PASS'),
               ('VIA2 registers', 'PASS'), ('VIA2 timer 1 one-shot', 'PASS'), ('VIA1 timer 2', 'PASS'),
               ('Sound chip version', 'PASS'), ('Sound chip registers', 'PASS'), ('Sound output, left channel', 'CHECK'),
               ('Clock chip read directly', 'PASS'), ('Parameter RAM read directly', 'PASS'), ('ADB Talk R3, addresses 1-15', 'PASS'),
               ('ADB keyboard', 'PASS'), ('ADB mouse', 'PASS'), ('53C96 registers', 'PASS'), ('SCSI bus scan', 'PASS'),
               ('SCSI parity checking', 'PASS'), ('SCSI read rate, boot disk', 'PASS'), ('SCSI write test, scratch area', 'PASS'),
               ('Floppy controller', 'PASS'), ('Floppy controller parameter RAM', 'PASS'), ('Ethernet address PROM', 'PASS'),
               ('SONIC MAC loopback', 'PASS'), ('RAM bank 0 data lines', 'PASS'), ('RAM bank 0 address lines', 'PASS'),
               ('RAM bank 0 March C-', 'PASS')]


def t_hwtest(args, d):
    """D held at the Mac startup: the hardware test (hwtest/) without AmigaOS: video patterns per depth,
    then with the Mac ROM left every chip, RAM and video RAM; Hardware test.txt with every item, the tones
    on qemu's WAV output (left only, right only); a key restarts the Mac (a second stage 2 start)"""
    img = boot_copy(d)
    wav = os.path.join(d, 'sound.wav')
    if os.path.exists(wav): os.remove(wav)
    with Q.Qemu('hwtest', d, scsi(0, img, snapshot=False), audio_wav=wav) as q:
        check(q.wait_log(r'taking over', 90), 'Not reached: stage 2 countdown')
        for _ in range(5):
            q.sendkey('d', 600); time.sleep(0.4)
        check(q.wait_log(r'Video test patterns, 8 bits', 120), 'Not shown: video test patterns')
        m = q.wait_log(r'A key or the mouse button restarts the Mac', 600)
        check(m, 'Not finished: hardware test')
        q.screendump(os.path.join(d, 'hwtest.ppm'))
        start = len(q.log())
        time.sleep(3)
        q.sendkey('spc', 300)
        check(q.wait_log(r'stage 2 loader', 120, start=start), 'Not restarted: the Mac after a key')
    text = reports(img, '--summary')
    with open(os.path.join(d, 'summary.txt'), 'w') as f: f.write(text)
    found = items(text)
    need(found, 'Hardware test', HWTEST_PASS)
    left, right = channel_tones(wav)
    check(abs(left - 440) <= 44 and abs(right - 880) <= 88, 'Not matched: tones left %.0f Hz, right %.0f Hz (440, 880 expected)' % (left, right))
    return '%d items, left %.0f Hz, right %.0f Hz, restarted' % (len(found), left, right)


# ---- speed (HWProbe SPEED, bench/hwprobe/speed.c)
SPEED_REF = os.path.join(REF, 'speed.txt')
# qemu's instruction counter: guest time = instructions x 2^shift ns, so a value repeats from run to run
# whatever the host's load (sleep=off: idle time skipped); SPEED_ICOUNT= (empty) times on the host clock
SPEED_ICOUNT = os.environ.get('SPEED_ICOUNT', 'shift=5,sleep=off')
SPEED_MARGIN = float(os.environ.get('SPEED_MARGIN', '0.15'))
# values that depend on the host's architecture: their reference is tests/ref/speed-<platform.machine()>.txt,
# the others' tests/ref/speed.txt. SCSI read 512 bytes, qemu build d6b3ee27bca3: arm64 runs 12653-13441
# commands per second in five of six (bugs bed9d39: 13076, -17.6 % against 15875, every other of the 144
# values within 1.7 %, SCSI read 64 KB -0.8 %); x86_64 references of builds e8f19efff050 and d6b3ee27bca3
# 15388-15956 (git log of tests/ref/speed.txt, 6caae90 to 2bede09). An item joins only when two runs on one
# architecture put it beyond SPEED_MARGIN while the other architecture's references of the same build agree
# within it.
SPEED_HOST_ITEMS = ('SCSI read 512 bytes',)
SPEED_ARCH = platform.machine()


def speed_ref_path(arch):
    return os.path.join(REF, 'speed-%s.txt' % arch)


def speed_head(text):
    """the "# commit:", "# qemu:", "# host:" lines of a reference -> {key: value}"""
    return dict(re.findall(r'^# (commit|qemu|host): (.*)$', text, re.M))


def speed_values(text):
    """the "<item>: <value> <unit>" lines of a Speed.txt -> {item: (value, unit)}, in file order"""
    import re
    out = {}
    for l in text.split('\n'):
        if l.startswith('#'): continue
        m = re.match(r'^(\S.*?): (\d+) ([A-Za-z/ ]+)$', l.rstrip())
        if m: out[m.group(1)] = (int(m.group(2)), m.group(3))
    return out


def speed_rate(unit):
    """a unit where more is better (a rate)"""
    return unit.endswith('/s') or unit.endswith('per second')


def speed_worse(v, rv, unit, margin):
    """v beyond the margin on the wrong side of the reference rv (2 units of slack for small values)"""
    return v < rv * (1 - margin) - 2 if speed_rate(unit) else v > rv * (1 + margin) + 2


def speed_reference(arch):
    """the reference for a host of architecture arch: tests/ref/speed.txt's values without SPEED_HOST_ITEMS and
    tests/ref/speed-<arch>.txt's SPEED_HOST_ITEMS -> {item: (value, unit)}"""
    shared = speed_values(open(SPEED_REF, encoding='latin-1').read())
    host = speed_values(open(speed_ref_path(arch), encoding='latin-1').read())
    out = {k: v for k, v in shared.items() if k not in SPEED_HOST_ITEMS}
    out.update((k, v) for k, v in host.items() if k in SPEED_HOST_ITEMS)
    return out


def t_speed(args, d):
    """HWProbe SPEED (bench/hwprobe/speed.c) on the -kernel bench, from S:User-Startup through Run once
    the Workbench is quiet: tick, trapped writes, renderer per display mode, Mac.card, macscsi.device
    on a scratch disk at SCSI ID 2 (reads and writes), Paula mixer per level, Workbench window drag and
    drawer opening (the volume icon at 52,72 as in tests/ref/wb_bench), blitter, exceptions, flushes, VIA, the write
    forms (FORCE: all 15, each "right"), reads on VBR 0. qemu runs with
    -icount SPEED_ICOUNT. Each value of S:Probe/Speed.txt against tests/ref/speed.txt, SPEED_HOST_ITEMS against
    tests/ref/speed-<arch>.txt (speed_reference): a cost more than SPEED_MARGIN (15 %) above its reference,
    or a rate that far below, fails; out/tests/speed/compare.txt holds both columns"""
    qemu_now = PIN.qemu_build_id()
    if not args.update_refs:                    # the reference's provenance, before the qemu run
        check(os.path.exists(SPEED_REF), 'Not compared: no reference %s (--update-refs)' % SPEED_REF)
        head = speed_head(open(SPEED_REF, encoding='latin-1').read())
        check('qemu' in head, 'Not compared: %s names no qemu build (--update-refs)' % SPEED_REF)
        check(head['qemu'] == qemu_now, 'Not comparable: %s from qemu %s, this run qemu %s (--update-refs)'
              % (SPEED_REF, head['qemu'], qemu_now))
    hdf = prep_hdf(args, d, [(os.path.join(OUT, 'hwp', 'HWProbe'), 'c/HWProbe')],
                   ['MakeDir S:Probe', 'Run >NIL: HWProbe SPEED WRITE FORCE UNIT=2 ICON=52,72'])
    scratch = os.path.join(d, 'scratch.hda')
    with open(scratch, 'wb') as f: f.truncate(8 << 20)
    wav = os.path.join(d, 'speed.wav')
    sargs = ['-kernel', os.path.join(OUT, 'vecs.elf'), '-g', '640x480x8']
    if SPEED_ICOUNT: sargs += ['-icount', SPEED_ICOUNT]
    sargs += scsi(0, os.path.join(OUT, 'HD00_512.hda')) + scsi(1, hdf, snapshot=False) + scsi(2, scratch, snapshot=False)
    with Q.Qemu('speed', d, sargs, bios=False, console='A', audio_wav=wav) as q:
        check(q.wait_log(r'\[hwp\] SPEED done', 2400), 'Not finished: HWProbe SPEED (no "[hwp] SPEED done")')
        time.sleep(2)
        no_bad(q)
    os.remove(scratch)
    if os.path.exists(wav): os.remove(wav)
    p = os.path.join(d, 'Speed.txt')
    if os.path.exists(p): os.remove(p)
    subprocess.run([XDF, hdf, 'read', 's/Probe/Speed.txt', p], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    check(os.path.exists(p), 'Not written: S:Probe/Speed.txt')
    text = open(p, encoding='latin-1').read()
    got = speed_values(text)
    check(got, 'Not found: values in S:Probe/Speed.txt')
    # the write forms (FORCE: all 15): each one's bytes as expected
    forms = [l for l in text.split('\n') if l.startswith('Write form, ')]
    wrong = [l for l in forms if ': right, ' not in l]
    check(len(forms) == 15 and not wrong, 'Write forms: %d of 15 right%s' % (len(forms) - len(wrong), ('; ' + wrong[0]) if wrong else ''))
    # the trapped writes' sites since the start (tests/sites.py; a development build writes them)
    sl, nsites = SITES.site_list([text], open(os.path.join(BOOT, 'cart', 'ks.rom'), 'rb').read())
    with open(os.path.join(d, 'sites.txt'), 'w') as f: f.write(sl)
    if args.update_refs:
        os.makedirs(REF, exist_ok=True)
        head = '# commit: %s\n# qemu: %s\n' % (PIN.commit(), qemu_now)     # before the files are rewritten
        line = lambda k: '%s: %d %s\n' % (k, got[k][0], got[k][1])
        with open(SPEED_REF, 'w') as f:
            f.write(head + ''.join(line(k) for k in got if k not in SPEED_HOST_ITEMS))
        with open(speed_ref_path(SPEED_ARCH), 'w') as f:         # this host's only, never the other's
            f.write(head + '# host: %s\n' % SPEED_ARCH + ''.join(line(k) for k in got if k in SPEED_HOST_ITEMS))
        return 'reference stored (%d values, %d of them for %s; qemu %s)' % (
            len(got), len([k for k in got if k in SPEED_HOST_ITEMS]), SPEED_ARCH, qemu_now)
    # this host's file, after Speed.txt is read: a run that fails here still leaves it in out/tests/speed
    apath = speed_ref_path(SPEED_ARCH)
    aname = 'tests/ref/' + os.path.basename(apath)
    check(os.path.exists(apath), 'Not compared: no reference %s' % aname)
    ahead = speed_head(open(apath, encoding='latin-1').read())
    check('qemu' in ahead, 'Not compared: %s names no qemu build (--update-refs)' % aname)
    check(ahead['qemu'] == qemu_now, 'Not comparable: %s from qemu %s, this run qemu %s (--update-refs)'
          % (aname, ahead['qemu'], qemu_now))
    ref = speed_reference(SPEED_ARCH)
    slow, rows = [], []
    for k in [k for k in got if k in ref] + [k for k in ref if k not in got]:   # in this run's order
        rv, unit = ref[k]
        v = got.get(k, (None,))[0]
        bad = v is None or speed_worse(v, rv, unit, SPEED_MARGIN)
        rows.append('%-60s %10d %10s  %s%s' % (k, rv, '-' if v is None else v, unit, '  <-' if bad else ''))
        if bad: slow.append('%s %s (reference %d %s)' % (k, 'not measured' if v is None else v, rv, unit))
    with open(os.path.join(d, 'compare.txt'), 'w') as f:
        f.write('host: %s\nreference: tests/ref/speed.txt commit %s, qemu %s; %s (%s) commit %s, qemu %s, host %s\n'
                'this run:  commit %s, qemu %s\n\n' % (SPEED_ARCH, head.get('commit', '?'), head['qemu'], aname,
                ', '.join(SPEED_HOST_ITEMS), ahead.get('commit', '?'), ahead['qemu'], ahead.get('host', '?'),
                PIN.commit(), qemu_now))
        f.write('%-60s %10s %10s\n' % ('item', 'reference', 'this run') + '\n'.join(rows) + '\n')
    check(not slow, 'Slower or missing: %d of %d value(s) beyond %d %%: %s' % (len(slow), len(ref), round(SPEED_MARGIN * 100), '; '.join(slow[:3])))
    return '%d values within %d %% of tests/ref/speed.txt and %s; %d trap sites (sites.txt)' % (len(ref), round(SPEED_MARGIN * 100), aname, nsites)


TESTS = [('wb_rom', 'rom', t_wb_rom), ('wb_bench', 'bench', t_wb_bench), ('menu', 'rom', t_menu),
         ('sound', 'bench', t_sound), ('serial', 'rom', t_serial), ('joystick', 'bench', t_joystick),
         ('multiview', 'rom', t_multiview), ('reboot', 'rom', t_reboot), ('sprites', 'bench', t_sprites), ('shres', 'bench', t_shres),
         ('release', 'rom', t_release), ('hwprobe', 'rom', t_hwprobe), ('pdmafault', 'rom', t_pdmafault), ('profile', 'rom', t_profile),
         ('crash', 'rom', t_crash), ('diag', 'rom', t_diag), ('snapshot', 'rom', t_snapshot),
         ('floppy', 'rom', t_floppy), ('fdmenu', 'rom', t_fdmenu), ('ghost', 'rom', t_ghost), ('auto', 'rom', t_auto),
         ('profiles', 'rom', t_profiles), ('paula', 'rom', t_paula),
         ('fpu', 'rom', t_fpu), ('traps', 'rom', t_traps),
         ('cpu', 'bench', t_cpu), ('cpumenu', 'rom', t_cpumenu),
         ('midi', 'rom', t_midi), ('paulaser', 'rom', t_paulaser), ('camd', 'rom', t_camd),
         ('print', 'rom', t_print), ('xfer', 'rom', t_xfer), ('slip', 'rom', t_slip),
         ('cdinstall', 'rom', t_cdinstall), ('cdgui', 'rom', t_cdgui),
         ('cdfs', 'bench', t_cdfs), ('macvol', 'bench', t_macvol),
         ('windows', 'bench', t_windows), ('vbr0', 'bench', t_vbr0), ('speed', 'bench', t_speed),
         ('fullcheck', 'rom', t_fullcheck), ('validate', 'rom', t_validate), ('hwtest', 'rom', t_hwtest),
         ('aros', 'rom', t_aros)]


def main():
    ap = argparse.ArgumentParser(description='Builds and runs the qemu test suite.')
    ap.add_argument('--hdf', default=os.environ.get('TEST_HDF'))
    ap.add_argument('-j', type=int, default=3)
    ap.add_argument('--only')
    ap.add_argument('--list', action='store_true')
    ap.add_argument('--no-build', action='store_true')
    ap.add_argument('--keep', action='store_true')
    ap.add_argument('--update-refs', action='store_true')
    ap.add_argument('--mem', type=int, help='RAM of every qemu run in MB (default 64)')
    ap.add_argument('--retries', type=int, default=1)
    ap.add_argument('--unpinned', action='store_true')
    args = ap.parse_args()
    if args.mem: Q.MEM = args.mem
    if args.list:
        for n, p, _ in TESTS: print('%-10s %s' % (n, p))
        return 0
    if not args.hdf or not os.path.exists(args.hdf):
        print('Not started: no Workbench volume image (--hdf or TEST_HDF)'); return 2
    tests = [t for t in TESTS if not args.only or t[0] in args.only.split(',')]
    pinned = PIN.check_all(args.hdf, XDF, Q.QEMU, Q.AOS_QEMU, Q.MAC_ROM)
    pin_lines = ['pin %-4s %s%s' % ('BAD' if bad else 'ok', what, ': ' + '; '.join(bad) if bad else '') for what, bad in pinned]
    print('\n'.join(pin_lines), flush=True)
    os.makedirs(TOUT, exist_ok=True)
    with open(os.path.join(TOUT, 'pins.txt'), 'w') as f: f.write('\n'.join(pin_lines) + '\n')
    nbad = sum(1 for _, bad in pinned if bad)
    if nbad and (args.update_refs or not args.unpinned):
        print('Not started: %d pinned item(s) differ (tests/pins.py, docs/tests.md "Pinned versions")%s'
              % (nbad, '; references are stored only from a pinned run' if args.update_refs else '; --unpinned runs anyway'))
        return 2
    if not args.no_build:
        print('build: make all p96 macfs macfs-host audtest sertest paulaser camdtest macmidi joytest reboot hwprobe crashtest fdhw fdtest floppy sprtest shrtest paulatest traptest cputest shutdown installer wintest vbrtest chkautoinc-test')
        r = subprocess.run(['make', '-s', '-C', BOOT, '-j8', 'all', 'p96', 'macfs', 'macfs-host', 'audtest', 'sertest', 'paulaser', 'camdtest', 'macmidi', 'joytest', 'reboot', 'hwprobe', 'crashtest', 'fdhw', 'fdtest', 'floppy', 'sprtest', 'shrtest', 'paulatest', 'traptest', 'cputest', 'shutdown', 'installer', 'wintest', 'vbrtest', 'chkautoinc-test'],
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        if r.returncode:
            print(r.stdout[-2000:]); print('Not built: make exit %d' % r.returncode); return 1
    results, lock = {}, threading.Lock()

    def stage2_seen(d):
        """a "[s2]" line in a serial log of the test (A.log or B.log, in d or a run's subfolder; tests that
        use port A for a host program have stage 2 in B.log only): the Mac ROM started the boot image; a test
        that stopped before qemu wrote any serial log is a failure too, not a start problem"""
        logs = [os.path.join(r, n) for r, _, fs in os.walk(d) for n in fs if n in ('A.log', 'B.log')]
        for p in logs:
            try:
                with open(p, encoding='latin-1') as f:
                    if '[s2]' in f.read(): return True
            except OSError:
                pass
        return not logs
    sem = threading.Semaphore(max(1, args.j))

    def run(name, path, fn):
        with sem:
            d = os.path.join(TOUT, name)
            if os.path.isdir(d): shutil.rmtree(d)
            os.makedirs(d)
            t0 = time.time()
            first = None
            for attempt in range(1 + max(0, args.retries)):
                try:
                    res = ('PASS', fn(args, d))
                except Fail as e:
                    res = ('FAIL', str(e))
                except Exception as e:
                    res = ('FAIL', 'Not completed: %s' % e)
                if res[0] == 'FAIL' and path == 'rom' and name != 'release' and not stage2_seen(d):
                    res = ('START', 'Not started: no stage 2 line on the serial port (Mac ROM start; %s)' % res[1])
                if res[0] == 'PASS' or attempt == args.retries: break
                first = first or res[1]
                keep = d + '.run%d' % (attempt + 1)      # the failed run's logs and screens
                if os.path.isdir(keep): shutil.rmtree(keep)
                os.rename(d, keep); os.makedirs(d)
            if first:
                res = (res[0], '%s (run %d; first run: %s)' % (res[1], attempt + 1, first))
            if not args.keep:
                for f in os.listdir(d):
                    if f.endswith(('.hdf', '.hda')): os.remove(os.path.join(d, f))
            with lock:
                results[name] = (path, res[0], time.time() - t0, res[1])
                print('%-10s %s  %s' % (name, res[0], res[1]), flush=True)

    th = [threading.Thread(target=run, args=t) for t in tests]
    for t in th:
        t.start()
        time.sleep(3)                          # staggered qemu starts
    for t in th: t.join()
    lines = pin_lines + ['', '%-10s %-6s %-5s %6s  %s' % ('test', 'path', 'result', 'time', 'detail')]
    for n, _, _ in tests:
        p, r, s, det = results[n]
        lines.append('%-10s %-6s %-5s %5.0fs  %s' % (n, p, r, s, det))
    nfail = sum(1 for v in results.values() if v[1] == 'FAIL')
    nstart = sum(1 for v in results.values() if v[1] == 'START')
    lines.append('%d of %d passed' % (len(tests) - nfail - nstart, len(tests))
                 + (', %d not started (Mac ROM start)' % nstart if nstart else ''))
    print('\n' + '\n'.join(lines))
    os.makedirs(TOUT, exist_ok=True)
    with open(os.path.join(TOUT, 'summary.txt'), 'w') as f: f.write('\n'.join(lines) + '\n')
    return 1 if nfail or nstart else 0


if __name__ == '__main__':
    sys.exit(main())
