#!/usr/bin/env python3
"""Capture every USB serial adapter (/dev/cu.usb*) to one log, following plug/unplug, so adapters can
be swapped while the target runs. Tries 9600 8N1 raw on each port; some drivers (the PL2303HXA here)
refuse tcsetattr and stay at their default, also 9600 8N1.
usage: serialcap.py out.log [seconds]"""
import glob, os, select, sys, termios, time
out = sys.argv[1]
secs = float(sys.argv[2]) if len(sys.argv) > 2 else 6 * 3600
end = time.time() + secs
ports = {}
with open(out, 'ab', buffering=0) as f:
    def note(s):
        f.write(('\n--- %s %s ---\n' % (time.strftime('%Y-%m-%d %H:%M:%S'), s)).encode())
    note('capture start')
    last_scan = 0
    while time.time() < end:
        if time.time() - last_scan > 1.0:
            last_scan = time.time()
            for dev in glob.glob('/dev/cu.usb*'):
                if dev in ports:
                    continue
                try:
                    fd = os.open(dev, os.O_RDONLY | os.O_NOCTTY | os.O_NONBLOCK)
                except OSError as e:
                    continue
                msg = 'open ' + dev
                try:
                    a = termios.tcgetattr(fd)
                    a[0] = 0; a[1] = 0; a[3] = 0
                    a[2] = termios.CS8 | termios.CREAD | termios.CLOCAL
                    a[4] = a[5] = termios.B9600
                    termios.tcsetattr(fd, termios.TCSANOW, a)
                    msg += ' (9600 8N1 set)'
                except Exception as e:
                    msg += ' (settings refused: %s; driver default)' % e
                ports[dev] = fd
                note(msg)
            for dev in list(ports):
                if not os.path.exists(dev):
                    os.close(ports.pop(dev)); note('gone ' + dev)
        if not ports:
            time.sleep(0.5); continue
        r, _, _ = select.select(list(ports.values()), [], [], 0.5)
        for fd in r:
            dev = [d for d, v in ports.items() if v == fd][0]
            try:
                d = os.read(fd, 4096)
            except OSError:
                os.close(fd); ports.pop(dev); note('error, closed ' + dev); continue
            if d:
                f.write(d)
