#!/usr/bin/env python3
"""slip_install.py <hdf> [options]: AmiTCP/IP 3.0b2 with SLIP over a Mac serial port, written with xdftool onto
an AmiTCP-less AmigaOS volume image: a modem (dialled beforehand) or a null-modem cable to another computer.

  SYS:AmiTCP/...                       AmiTCP/IP 3.0b2 (Aminet comm/net/AmiTCP-bin-30b2.lha, without export/)
  SYS:Devs/Networks/rhslip.device      the archive's SANA-II SLIP driver (export/Devs/Networks; rhcslip.device
                                       for header compression: --cslip)
  ENVARC:Sana2/rhslip0.config          SERNAME SERUNIT SERBAUD IPSTR [MTU=n] [7WIRE]: serial.device, the unit
                                       (0 modem port, 1 printer port with the debug console off), the bit rate
                                       (at most 57600 on serial.device), the local address
  SYS:AmiTCP/bin/startslip             RexxMast, AmiTCP, ifconfig lo0 and slip0 <local> <peer>, the default
                                       route to the peer, a name server (--dns), TCP: mounted
  SYS:AmiTCP/db/netdb-myhost           the two addresses as hosts amiga and peer (db/netdb includes the file)
  SYS:Libs/usergroup.library, SYS:Devs/netinfo.device, AmiTCP:db/passwd, group (the -example files)
  S:User-Startup                       block between ;BEGIN/;END slip: assign, path, run startslip
Options:
  --amitcp LHA        AmiTCP-bin-30b2.lha (default: $AMITCP_LHA or the Aminet folder of the resources)
  --local IP --peer IP  the two ends of the line (default 10.0.2.15, 10.0.2.2)
  --baud N            default 38400;  --unit N  default 0;  --mtu N  default 576;  --7wire
  --dns IP            a name server;  --cslip  rhcslip.device (cslip0);  --nostart  no User-Startup block
  --test              test image: startslip runs at boot (its messages and the interface into SYS:slip-start.txt),
                      then ping -c 3 <peer> into SYS:slip-ping.txt
Usage: python3 -I net/slip_install.py work/test.hdf --local 10.0.2.15 --peer 10.0.2.2"""
import argparse, os, platform, re, shutil, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
VENV = '/Volumes/osport/common/venv' + ('-arm64' if platform.machine() == 'arm64' else '')  # this host's amitools
XDF = os.environ.get('XDFTOOL', VENV + '/bin/xdftool')
LHA = os.environ.get('LHA', 'lha')
AMINET = '/Volumes/osport/resources/soft/amigaos/m68k/aminet/'
MARK_B, MARK_E = ';BEGIN slip', ';END slip'

def main():
    ap = argparse.ArgumentParser(description='Installs AmiTCP/IP with SLIP over a serial port on a volume image.')
    ap.add_argument('hdf')
    ap.add_argument('--amitcp', default=os.environ.get('AMITCP_LHA', AMINET + 'AmiTCP-bin-30b2.lha'))
    ap.add_argument('--local', default='10.0.2.15'); ap.add_argument('--peer', default='10.0.2.2')
    ap.add_argument('--baud', type=int, default=38400); ap.add_argument('--unit', type=int, default=0)
    ap.add_argument('--mtu', type=int, default=576); ap.add_argument('--7wire', dest='wire7', action='store_true')
    ap.add_argument('--dns'); ap.add_argument('--cslip', action='store_true')
    ap.add_argument('--nostart', action='store_true'); ap.add_argument('--test', action='store_true')
    a = ap.parse_args()
    for ip in [a.local, a.peer] + ([a.dns] if a.dns else []):
        if not re.fullmatch(r'\d+\.\d+\.\d+\.\d+', ip): sys.exit('Not an IP address: %s' % ip)
    if not os.path.isfile(a.amitcp): sys.exit('Not found: %s (Aminet comm/net/AmiTCP-bin-30b2.lha)' % a.amitcp)
    drv, ifn = ('rhcslip.device', 'cslip0') if a.cslip else ('rhslip.device', 'slip0')
    t = tempfile.mkdtemp(prefix='slipinst')
    try:
        subprocess.run([LHA, 'xqw=' + t, os.path.abspath(a.amitcp)], check=True)
        src = os.path.join(t, 'AmiTCP-3.0b2')
        if not os.path.isfile(os.path.join(src, 'AmiTCP')): sys.exit('Not matched: archive contents (no AmiTCP-3.0b2/AmiTCP)')
        def tmp(name, data):
            p = os.path.join(t, name); open(p, 'wb').write(data.encode('latin-1')); return p
        files, dirs = [], ['AmiTCP', 'Devs/Networks', 'Prefs/Env-Archive/Sana2']
        for root, ds, fs in os.walk(src):
            rel = os.path.relpath(root, src)
            if rel.split(os.sep)[0] == 'export': continue
            for dname in ds:
                if rel == '.' and dname == 'export': continue
                dirs.append('AmiTCP/' + (dname if rel == '.' else rel.replace(os.sep, '/') + '/' + dname))
            for f in fs:
                files.append((os.path.join(root, f), 'AmiTCP/' + (f if rel == '.' else rel.replace(os.sep, '/') + '/' + f)))
        cfg = 'serial.device %d %d %s MTU=%d%s\n' % (a.unit, a.baud, a.local, a.mtu, ' 7WIRE' if a.wire7 else '')
        start = ('; AmiTCP:bin/startslip (net/slip_install.py): AmiTCP/IP 3.0b2, SLIP on serial.device unit %d at %d baud\n'
                 'FailAt 21\nStack 20000\nIF EXISTS SYS:System/RexxMast\n  SYS:System/RexxMast >NIL:\nEndIF\n'
                 'Run >NIL: AmiTCP:AmiTCP\nSYS:Rexxc/WaitForPort AMITCP\nIF WARN\n  Echo "startslip: AmiTCP did not start"\n  Skip done\nEndIF\n'
                 'AmiTCP:bin/ifconfig lo0 localhost\nAmiTCP:bin/ifconfig %s %s %s\nAmiTCP:bin/route add default %s\n'
                 % (a.unit, a.baud, ifn, a.local, a.peer, a.peer))
        if a.dns: start += 'SYS:Rexxc/RX "ADDRESS AMITCP \'ADD NAMESERVER %s\'"\n' % a.dns
        start += 'Assign >NIL: TCP: EXISTS\nIF WARN\n  Mount TCP: FROM AmiTCP:devs/inet-mountlist\nEndIF\nEcho "startslip: done"\nLab done\n'
        files += [(os.path.join(src, 'export/Devs/Networks', drv), 'Devs/Networks/' + drv),
                  (tmp('rhslip0.config', cfg), 'Prefs/Env-Archive/Sana2/%s0.config' % drv.split('.')[0]),
                  (tmp('startslip', start), 'AmiTCP/bin/startslip'),
                  (tmp('netdb-myhost', '; netdb-myhost (net/slip_install.py): db/netdb includes it (WITH netdb-myhost)\n'
                       'HOST %s amiga\nHOST %s peer\n' % (a.local, a.peer)), 'AmiTCP/db/netdb-myhost'),
                  (os.path.join(src, 'db/passwd-example'), 'AmiTCP/db/passwd'),
                  (os.path.join(src, 'db/group-example'), 'AmiTCP/db/group'),
                  (os.path.join(src, 'libs/usergroup.library'), 'Libs/usergroup.library'),
                  (os.path.join(src, 'devs/netinfo.device'), 'Devs/netinfo.device')]
        r = subprocess.run([XDF, a.hdf, 'read', 'S/User-Startup', os.path.join(t, 'us.old')], capture_output=True, text=True)
        us = open(os.path.join(t, 'us.old'), 'rb').read().decode('latin-1') if r.returncode == 0 else ''
        us = re.sub(re.escape(MARK_B) + r'.*?' + re.escape(MARK_E) + r'\n?', '', us, flags=re.S)
        if not a.nostart:
            blk = MARK_B + ' (net/slip_install.py)\nAssign AmiTCP: SYS:AmiTCP\nPath AmiTCP:bin ADD\n'
            if a.test:
                blk += ('Execute AmiTCP:bin/startslip >RAM:slip-start.txt\nAmiTCP:bin/ifconfig >>RAM:slip-start.txt %s\n'
                        'AmiTCP:bin/ping >RAM:slip-ping.txt -c 3 %s\n'
                        'Copy RAM:slip-ping.txt RAM:slip-start.txt SYS:\n' % (ifn, a.peer))
            else:
                blk += 'Run >NIL: Execute AmiTCP:bin/startslip\n'
            us = us.rstrip('\n') + ('\n' if us.strip() else '') + blk + MARK_E + '\n'
        files.append((tmp('User-Startup', us), 'S/User-Startup'))
        for dname in dirs:
            subprocess.run([XDF, a.hdf, 'makedir', dname], capture_output=True)
        for s, dst in files:
            subprocess.run([XDF, a.hdf, 'delete', dst], capture_output=True)
        for k in range(0, len(files), 40):
            args = []
            for s, dst in files[k:k + 40]:
                args += (['+'] if args else []) + ['write', s, dst]
            r = subprocess.run([XDF, a.hdf] + args, capture_output=True, text=True)
            if r.returncode: sys.exit('Not written: %s%s' % (r.stdout, r.stderr))
        subprocess.run([XDF, a.hdf, 'protect', 'AmiTCP/bin/startslip', 'srwed'], capture_output=True)
        print('AmiTCP/IP and %s (%s, unit %d, %d baud, %s -> %s) written to %s' % (drv, ifn, a.unit, a.baud, a.local, a.peer, a.hdf))
    finally:
        shutil.rmtree(t, ignore_errors=True)

main()
