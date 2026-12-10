"""pins.py: the versions the test suite and its references are pinned to (analysis/pitfalls.md 4.8), checked at
every start of tests/run.py (docs/tests.md "Pinned versions"). A changed item is changed here on purpose, in
the same commit as the references it moves (tests/ref/speed.txt and this host's speed-<arch>.txt: --update-refs;
after a qemu build change the other host's speed-<arch>.txt stays "Not comparable" until that host runs
--update-refs).
  qemu         the binary tests/qemu.py runs is the project's build: its version line is VER of
               tests/build_qemu.sh, and PREFIX/BUILD.txt names the script's tarball, its patch list in order
               with the sha256 of each patch file of this checkout, and the binary's sha256
  gcc          m68k-elf-gcc --version
  Kickstart    cart/ks.rom: sha256; the ROM header's version and its checksum (sum with carry = $FFFFFFFF)
  Mac ROM      the ROM tests/qemu.py starts (MAC_ROM): the stored checksum = the sum of its words from offset 4
  volume       files of the --hdf volume against their sha256 (68040.library, Picasso96 2.0); C:WHDLoad when
               the volume has one
Stdlib only (runs under python3 -I)."""
import hashlib, os, re, struct, subprocess, tempfile, zlib

HERE = os.path.dirname(os.path.abspath(__file__))
BOOT = os.path.dirname(HERE)

GCC = '16.2.0'
KS_SHA256 = '8c8a0cf04f91b88eaf0c4f1126041987067e2286a8ee590bdbae447a8000c5ee'
MAC_ROM_CHECKSUM = 0xF1ACAD13
# path on the volume, sha256, required: the Workbench 3.1 install's 68040.library and the files
# p96/install.py copies from the Picasso96 2.0 archive (Picasso96Install/Libs)
VOLUME = [('Libs/68040.library', 'b8c26d42369fb22719296a26b67e357640a82ee3dcf6fa8f42c953de41679fbf', True),
          ('Libs/Picasso96/rtg.library', '006bba1d54d0417f8c1c2e3ca2698bda4274ddd46b5fe4f348a28fcd899e6ae2', True),
          ('Libs/Picasso96/emulation.library', 'b3dfbc85de6f5ccc926c721f71322a5c5deaadbcbc2423c0eb08d2ad71bfbf31', True),
          ('Libs/Picasso96/fastlayers.library', 'b40bd73973fd584aec6f82c63ef385539f1d98fdbec15cce1e61d9ad837c743d', True),
          ('Libs/Picasso96API.library', 'b8302e37e0ec2fb8b54da9e7333b4b21451943e8a4309c9c184c1337fe249fda', True),
          # WHDLoad 20.1 (13.10.2026), C/WHDLoad of resources/soft/amigaos/m68k/WHDLoad/WHDLoad_20.1_usr.lha
          ('C/WHDLoad', 'e904dbe9494f85475fedf926b53ee8597dcdf581209f00122d7baf7b7df4cd8e', False)]


def sha256(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for b in iter(lambda: f.read(1 << 20), b''): h.update(b)
    return h.hexdigest()


def version_text(data):
    """the $VER string, else the first "name version.revision (d.m.y)" (a RomTag id string)"""
    m = re.search(rb'\$VER: ([^\0\r\n]+)', data) or re.search(rb'([\w.]+ \d+\.\d+ \(\d+\.\d+\.\d+\))', data)
    return m.group(1).decode('latin-1').split('\xa9')[0].strip() if m else 'no version string'


def qemu_script():
    """VER, SHA and PATCHES of tests/build_qemu.sh"""
    t = open(os.path.join(HERE, 'build_qemu.sh')).read()
    get = lambda k: re.search(r'^%s=(\S+)$' % k, t, re.M).group(1)
    return get('VER'), get('SHA'), re.search(r'^PATCHES="([^"]*)"$', t, re.M).group(1).split()


def qemu_build_id():
    """the qemu build the scripts of this checkout make: version, tarball and patches (name and sha256)
    -> "11.1.2 + 7 patches, build <12 hex digits>" (the line tests/ref/speed.txt carries)"""
    ver, sha, patches = qemu_script()
    h = hashlib.sha256(('%s %s\n' % (ver, sha)).encode())
    for p in patches: h.update(('%s %s\n' % (p, sha256(os.path.join(HERE, p)))).encode())
    return '%s + %d patches, build %s' % (ver, len(patches), h.hexdigest()[:12])


def check_qemu(binary, aos_binary):
    ver, sha, patches = qemu_script()
    bad = []
    if os.path.realpath(binary) != os.path.realpath(aos_binary):
        return 'qemu %s' % binary, ['not the project build %s (QEMU set; tests/build_qemu.sh)' % aos_binary]
    try:
        line = subprocess.run([binary, '--version'], stdout=subprocess.PIPE, text=True).stdout.split('\n')[0]
    except OSError as e:
        return 'qemu %s' % binary, ['not started: %s' % e]
    if line != 'QEMU emulator version %s' % ver: bad.append('"%s", tests/build_qemu.sh builds %s' % (line, ver))
    build = os.path.join(os.path.dirname(os.path.dirname(aos_binary)), 'BUILD.txt')
    try:
        rec = open(build).read()
    except OSError:
        return 'qemu %s' % line, bad + ['no %s (tests/build_qemu.sh)' % build]
    m = re.search(r'^tarball sha256 (\w+)', rec, re.M)
    if not m or m.group(1) != sha: bad.append('BUILD.txt tarball %s, tests/build_qemu.sh %s' % (m and m.group(1), sha))
    built = []
    for p, s in re.findall(r'^(\S+\.patch) sha256 (\w+)', rec, re.M):
        if p not in (b[0] for b in built): built.append((p, s))
    if [b[0] for b in built] != patches:
        bad.append('patches built %s, tests/build_qemu.sh %s' % (' '.join(b[0] for b in built), ' '.join(patches)))
    for p, s in built:
        f = os.path.join(HERE, p)
        if os.path.exists(f) and sha256(f) != s: bad.append('%s changed since the build (sha256 %s built, %s now)' % (p, s[:12], sha256(f)[:12]))
    m = re.search(r'^binary sha256 (\w+)', rec, re.M)
    if not m: bad.append('BUILD.txt names no binary sha256 (built before tests/build_qemu.sh recorded it)')
    elif m.group(1) != sha256(binary): bad.append('the binary is not the one BUILD.txt records')
    return 'qemu %s' % qemu_build_id(), bad


def check_gcc(cc='m68k-elf-gcc'):
    try:
        line = subprocess.run([cc, '--version'], stdout=subprocess.PIPE, text=True).stdout.split('\n')[0]
    except OSError as e:
        return cc, ['not found: %s' % e]
    return line, [] if line.endswith(' ' + GCC) else ['pinned %s' % GCC]


def check_ks(path=os.path.join(BOOT, 'cart', 'ks.rom')):
    try:
        d = open(path, 'rb').read()
    except OSError:
        return 'Kickstart cart/ks.rom', ['missing (copied from the main checkout)']
    s = 0
    for (w,) in struct.iter_unpack('>I', d[:len(d) & ~3]):
        s += w
        if s > 0xFFFFFFFF: s = (s & 0xFFFFFFFF) + 1
    ver, rev = struct.unpack_from('>HH', d, 12)
    what = 'Kickstart cart/ks.rom %d.%d, CRC32 %08X' % (ver, rev, zlib.crc32(d))
    bad = [] if s == 0xFFFFFFFF else ['ROM checksum wrong (sum %08X)' % s]
    if hashlib.sha256(d).hexdigest() != KS_SHA256: bad.append('sha256 %s, pinned %s' % (hashlib.sha256(d).hexdigest()[:12], KS_SHA256[:12]))
    return what, bad


def check_mac_rom(path):
    try:
        d = open(path, 'rb').read()
    except OSError:
        return 'Mac ROM %s' % path, ['missing']
    stored = struct.unpack_from('>I', d, 0)[0]
    summed = sum(struct.unpack_from('>%dH' % ((len(d) - 4) // 2), d, 4)) & 0xFFFFFFFF
    bad = [] if stored == summed else ['stored checksum %08X, sum %08X' % (stored, summed)]
    if stored != MAC_ROM_CHECKSUM: bad.append('pinned %08X' % MAC_ROM_CHECKSUM)
    return 'Mac ROM %08X (%d KB)' % (stored, len(d) >> 10), bad


def check_volume(hdf, xdf):
    """[(what, bad)] for the files of VOLUME, read in one xdftool call"""
    out = []
    with tempfile.TemporaryDirectory() as t:
        cmd = [xdf, hdf]
        for i, (p, _, _) in enumerate(VOLUME):
            cmd += (['+'] if i else []) + ['read', p, os.path.join(t, str(i))]
        subprocess.run(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        for i, (p, want, need) in enumerate(VOLUME):
            f = os.path.join(t, str(i))
            if not os.path.exists(f):
                # xdftool stops at the first missing file: read the rest one by one
                subprocess.run([xdf, hdf, 'read', p, f], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            if not os.path.exists(f):
                out.append(('%s: not on the volume' % p, ['missing'] if need else []))
                continue
            d = open(f, 'rb').read()
            got = hashlib.sha256(d).hexdigest()
            out.append(('%s: %s' % (p, version_text(d)), [] if got == want else ['sha256 %s, pinned %s' % (got[:12], want[:12])]))
    return out


def check_all(hdf, xdf, qemu_binary, aos_qemu, mac_rom):
    """[(what, problems)] for every pinned item, problems empty when it matches"""
    return ([check_qemu(qemu_binary, aos_qemu), check_gcc(), check_ks(), check_mac_rom(mac_rom)]
            + check_volume(hdf, xdf))


def commit():
    """this checkout's commit (12 hex digits), "with uncommitted changes" when tracked files differ from it"""
    run = lambda *a: subprocess.run(['git', '-C', BOOT] + list(a), stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True).stdout.strip()
    c = run('rev-parse', '--short=12', 'HEAD') or 'unknown'
    return c + (' with uncommitted changes' if run('status', '--porcelain', '--untracked-files=no') else '')
