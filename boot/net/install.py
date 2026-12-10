#!/usr/bin/env python3
"""install.py <hdf> [options]: networking for aosmac68k over BlueSCSI's Wi-Fi DaynaPORT, written with xdftool
onto an AmigaOS 3.1 / 3.9 system volume image (an HDF / partition image):

  SYS:AmiTCP/...                      AmiTCP/IP 3.0b2 (Aminet comm/net/AmiTCP-bin-30b2.lha: AmiTCP, bin/, db/,
                                      devs/, help/, l/, libs/, serv/, doc/; export/ is not needed)
  SYS:AmiTCP/bin/dhcpc, httpget       ours (make -C net): DHCP client, HTTP/1.0 fetch
  SYS:AmiTCP/bin/startnet             start script: AmiTCP, ifconfig, DHCP or static fallback, TCP: handler;
                                      messages in T:startnet.log
  SYS:AmiTCP/db/interfaces            + "dayna dev=DEVS:Networks/daynaport.device"
  SYS:AmiTCP/db/netdb-myhost          (netdb includes it; name servers come from DHCP or static-net)
  SYS:AmiTCP/db/static-net            static fallback (--static), used when no DHCP lease arrives
  SYS:AmiTCP/db/passwd, group         from the archive's -example files (usergroup.library)
  SYS:Libs/usergroup.library, SYS:Devs/netinfo.device
  SYS:Devs/Networks/daynaport.device  ours (make -C net): SANA-II driver for the DaynaPORT on macscsi.device,
                                      unit = SCSI ID
  S:User-Startup                      block between ;BEGIN/;END aosmac68k-net: assign, path, run startnet
The AmiTCP interface is dayna<id> (db/interfaces "dayna", unit = SCSI ID of the DaynaPORT).
BlueSCSI side: NE<id>.hda (empty file) and the Wi-Fi keys of bluescsi.ini.example on the SD card.

Options:
  --amitcp LHA   AmiTCP-bin-30b2.lha (default: $AMITCP_LHA or ../work/dl_amitcp/AmiTCP-bin-30b2.lha)
  --id N         SCSI ID of the DaynaPORT (file NE<N>.hda on the BlueSCSI SD card), default 4
  --static IP/MASK/GATEWAY[/DNS]   static fallback (default: none, startnet only reports the failure)
  --nostart      install only (no User-Startup block)
  --test URL     test image: startnet runs synchronously at boot with its output and a test sequence
                 (dhcp-net, ping -c 3 <host of URL>, httpget URL) on SER: (serial port A), e.g.
                 --test http://10.0.2.2:8000/aos-net-test.txt
Usage: python3 -I net/install.py work/test.hdf --id 4   (needs ../out/net/*: make net)"""
import os, platform, re, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
VENV = '/Volumes/osport/common/venv' + ('-arm64' if platform.machine() == 'arm64' else '')  # this host's amitools
XDF = os.environ.get('XDFTOOL', VENV + '/bin/xdftool')
LHA = os.environ.get('LHA', 'lha')
MARK_B, MARK_E = ';BEGIN aosmac68k-net', ';END aosmac68k-net'

STARTNET = r'''; AmiTCP:bin/startnet (aosmac68k, net/install.py): AmiTCP/IP 3.0b2 on the BlueSCSI DaynaPORT
; (daynaport.device over macscsi.device). DHCP with dhcpc, else AmiTCP:db/static-net. Messages: @LOG@
; Interface names are name+unit (AmiTCP 3.0b2 new style): lo0, dayna@ID@ (db/interfaces "dayna", unit = SCSI ID).
; DHCP before an address is known: the interface gets 0.0.0.0 and a host route for 255.255.255.255 straight
; to it (route -interface), so dhcpc's broadcast leaves with source 0.0.0.0 (AmiTCP in_ifinit keeps at
; least the class A mask for 0.0.0.0, so there is no 0/0 interface route).
FailAt 21
Stack 20000
IF EXISTS SYS:System/RexxMast
  SYS:System/RexxMast >NIL:
EndIF
Run >NIL: AmiTCP:AmiTCP
SYS:Rexxc/WaitForPort AMITCP
IF WARN
  Echo @OUT@ "startnet: AmiTCP did not start"
  Skip done
EndIF
AmiTCP:bin/ifconfig @OUT@ lo0 localhost
AmiTCP:bin/ifconfig @OUT@ dayna@ID@ 0.0.0.0
IF $RC GT 0 VAL
  Echo @OUT@ "startnet: no DaynaPORT at SCSI ID @ID@, AmiTCP stopped"
  Execute AmiTCP:bin/stopnet
  Skip done
EndIF
AmiTCP:bin/route >NIL: add -host 255.255.255.255 0.0.0.0 -interface
AmiTCP:bin/dhcpc @OUT@ dayna@ID@ daynaport.device UNIT @ID@ TO T:dhcp-net
IF $RC GT 0 VAL
  Echo @OUT@ "startnet: no DHCP lease, AmiTCP:db/static-net"
  Execute AmiTCP:db/static-net
ELSE
  Execute T:dhcp-net
EndIF
Assign >NIL: TCP: EXISTS
IF WARN
  Mount TCP: FROM AmiTCP:devs/inet-mountlist
EndIF
AmiTCP:bin/ifconfig @OUT@ dayna@ID@
Echo @OUT@ "startnet: done"
Lab done
'''

def static_net(spec, devid):
    head = '; AmiTCP:db/static-net: static configuration used by startnet when DHCP gives no lease\n'
    if not spec:
        return head + ('; (none configured: net/install.py --static IP/MASK/GATEWAY[/DNS], or edit this file)\n'
                       'Echo "startnet: no static configuration in AmiTCP:db/static-net"\n')
    p = spec.split('/')
    if len(p) not in (3, 4) or not all(re.fullmatch(r'\d+\.\d+\.\d+\.\d+', a) for a in p):
        sys.exit('--static wants IP/MASK/GATEWAY[/DNS]')
    s = head + 'AmiTCP:bin/ifconfig dayna%d %s netmask %s\nAmiTCP:bin/route add default %s\n' % ((devid,) + tuple(p[:3]))
    if len(p) == 4:
        s += 'SYS:Rexxc/RX "ADDRESS AMITCP \'ADD NAMESERVER %s\'"\n' % p[3]
    return s

def main():
    a = sys.argv[1:]
    if not a or a[0].startswith('-'): sys.exit(__doc__)
    hdf, opts = a[0], {}
    i = 1
    while i < len(a):
        if a[i] == '--nostart': opts['nostart'] = True; i += 1
        elif a[i] in ('--amitcp', '--id', '--static', '--test') and i + 1 < len(a): opts[a[i][2:]] = a[i + 1]; i += 2
        else: sys.exit('unknown option %s\n%s' % (a[i], __doc__))
    amitcp = opts.get('amitcp') or os.environ.get('AMITCP_LHA') or os.path.join(HERE, '../work/dl_amitcp/AmiTCP-bin-30b2.lha')
    devid = int(opts.get('id', '4'))
    if not 0 <= devid <= 6: sys.exit('--id: SCSI ID 0..6')
    tools = [os.path.join(HERE, '../out/net', n) for n in ('dhcpc', 'httpget', 'daynaport.device')]
    for f in [amitcp] + tools:
        if not os.path.isfile(f): sys.exit('missing %s' % f)
    t = tempfile.mkdtemp(prefix='netinst')
    for arc, d in ((amitcp, 'amitcp'),):
        os.makedirs(os.path.join(t, d))
        subprocess.run([LHA, 'xqw=' + os.path.join(t, d), os.path.abspath(arc)], check=True)
    src = os.path.join(t, 'amitcp', 'AmiTCP-3.0b2')
    if not os.path.isfile(os.path.join(src, 'AmiTCP')):
        sys.exit('unexpected archive contents')
    def tmp(name, data):
        p = os.path.join(t, name); open(p, 'wb').write(data.encode('latin-1') if isinstance(data, str) else data); return p
    def x(*cmds, ok=False):
        args = [XDF, hdf]
        for k, c in enumerate(cmds):
            if k: args.append('+')
            args += list(c)
        r = subprocess.run(args, capture_output=True, text=True)
        if r.returncode and not ok: sys.exit('xdftool: %s%s' % (r.stdout, r.stderr))
        return r
    def listing():
        """every path on the volume (lower case: AmigaDOS names are case-insensitive)"""
        out, st = set(), []
        for l in subprocess.run([XDF, hdf, 'list'], capture_output=True, text=True).stdout.splitlines():
            m = re.match(r'^(\s*)(.*?)\s{2,}(DIR|\d+)\s+\S+', l)
            if not m or l.startswith(('total', 'used', 'free')): continue
            st = st[:len(m.group(1)) // 2] + [m.group(2)]
            if len(st) > 1: out.add('/'.join(st[1:]).lower())
        return out
    have = listing()
    def exists(p):
        return p.lower() in have
    # files: AmiTCP tree without export/
    files, dirs = [], ['AmiTCP', 'Devs/Networks']
    for root, ds, fs in os.walk(src):
        rel = os.path.relpath(root, src)
        if rel.split(os.sep)[0] == 'export': continue
        for d in ds:
            if rel == '.' and d == 'export': continue
            dirs.append('AmiTCP/' + (d if rel == '.' else rel.replace(os.sep, '/') + '/' + d))
        for f in fs:
            files.append((os.path.join(root, f), 'AmiTCP/' + (f if rel == '.' else rel.replace(os.sep, '/') + '/' + f)))
    ifs = open(os.path.join(src, 'db/interfaces'), 'rb').read().decode('latin-1')
    if 'daynaport.device' not in ifs:
        ifs = ifs.rstrip('\n') + '\n# BlueSCSI DaynaPORT (Wi-Fi), aosmac68k: unit = SCSI ID\ndayna dev=DEVS:Networks/daynaport.device\n'
    files += [
        (tools[0], 'AmiTCP/bin/dhcpc'), (tools[1], 'AmiTCP/bin/httpget'),
        (tmp('startnet', STARTNET.replace('@ID@', str(devid)).replace('@OUT@', '>SER:' if opts.get('test') else '>>T:startnet.log')
              .replace('@LOG@', 'serial port A (SER:)' if opts.get('test') else 'T:startnet.log')), 'AmiTCP/bin/startnet'),
        (tmp('interfaces', ifs), 'AmiTCP/db/interfaces'),
        (tmp('netdb-myhost', '; netdb-myhost (aosmac68k): name servers come from dhcpc (T:dhcp-net) or db/static-net\n'),
         'AmiTCP/db/netdb-myhost'),
        (tmp('static-net', static_net(opts.get('static'), devid)), 'AmiTCP/db/static-net'),
        (os.path.join(src, 'db/passwd-example'), 'AmiTCP/db/passwd'),
        (os.path.join(src, 'db/group-example'), 'AmiTCP/db/group'),
        (os.path.join(src, 'libs/usergroup.library'), 'Libs/usergroup.library'),
        (os.path.join(src, 'devs/netinfo.device'), 'Devs/netinfo.device'),
        (tools[2], 'Devs/Networks/daynaport.device'),
    ]
    test = opts.get('test')
    if test:
        m = re.fullmatch(r'http://([\d.]+)(?::(\d+))?(/\S*)', test)
        if not m: sys.exit('--test wants http://a.b.c.d[:port]/path')
        host, port, path = m.group(1), m.group(2) or '80', m.group(3)
        gw = host
        # startnet runs first (its messages go to SER: in a test image); results go to SER: line by line
        files.append((tmp('nettest', 'FailAt 21\nEcho >SER: "NETTEST begin"\nType >SER: T:dhcp-net\n'
                              'AmiTCP:bin/ping >SER: -c 3 %s\nEcho >SER: "NETTEST ping rc=$RC"\n'
                              'AmiTCP:bin/httpget >SER: %s %s PORT %s TO T:nettest.txt\nEcho >SER: "NETTEST httpget rc=$RC"\n'
                              'Type >SER: T:nettest.txt\nAmiTCP:bin/httpget >SER: aminet.net /\nEcho >SER: "NETTEST dns+internet rc=$RC"\n'
                              'Echo >SER: "NETTEST end"\n' % (gw, host, path, port)),
                      'AmiTCP/bin/nettest'))
    # S:User-Startup block (replaced if present)
    us = ''
    r = x(('read', 'S/User-Startup', os.path.join(t, 'us.old')), ok=True)
    if r.returncode == 0:
        us = open(os.path.join(t, 'us.old'), 'rb').read().decode('latin-1')
    us = re.sub(re.escape(MARK_B) + r'.*?' + re.escape(MARK_E) + r'\n?', '', us, flags=re.S)
    if not opts.get('nostart'):
        blk = MARK_B + ' (net/install.py)\nAssign AmiTCP: SYS:AmiTCP\nPath AmiTCP:bin ADD\n'
        if test:
            blk += 'Execute AmiTCP:bin/startnet\nExecute AmiTCP:bin/nettest\n'
        else:
            blk += 'Run >NIL: Execute AmiTCP:bin/startnet\n'
        us = us.rstrip('\n') + ('\n' if us.strip() else '') + blk + MARK_E + '\n'
    files.append((tmp('User-Startup', us), 'S/User-Startup'))
    x(*[('makedir', d) for d in dirs if not exists(d)])
    uniq = {}
    for s, d in files:                     # a later entry replaces an earlier one (db/interfaces)
        uniq.pop(d.lower(), None)
        uniq[d.lower()] = (s, d)
    batch = []
    for s, d in uniq.values():
        if exists(d): x(('delete', d))
        batch.append(('write', s, d))
        print('  %s' % d)
    for k in range(0, len(batch), 40):
        x(*batch[k:k + 40])
    # scripts: the s bit (stopnet, netstat and ch_nfsctl of the archive are scripts too)
    x(*[('protect', p, 'srwed') for p in ('AmiTCP/bin/startnet', 'AmiTCP/bin/stopnet', 'AmiTCP/bin/netstat',
                                          'AmiTCP/bin/ch_nfsctl', 'AmiTCP/db/static-net') + (('AmiTCP/bin/nettest',) if test else ())])

main()
