#!/usr/bin/env python3
"""printer_prefs.py <hdf> [--driver NAME] [--unit N] [--parallel]: a serial printer on an AmigaOS 3.1 volume
image (xdftool): the driver copied from Storage/Printers to Devs/Printers (Workbench 3.1 keeps the drivers
there, ImagewriterII among them), and Prefs/Env-Archive/Sys/printer.prefs, which the Startup-Sequence
copies to ENV: and IPrefs hands to printer.device: IFF FORM PREF with PRHD, PTXT (struct PrinterTxtPrefs:
the driver, serial port, US letter fanfold, 66 lines, pica, 6 lpi, margins 5-75, draft) and PUNT (struct
PrinterUnitPrefs: the serial.device unit, 0 modem port, 1 printer port with the debug console off);
v40 include/prefs/printertxt.h, prefs/prefhdr.h.
Usage: python3 -I amiga/printer_prefs.py work/test.hdf --driver ImagewriterII --unit 1"""
import argparse, os, platform, struct, subprocess, sys, tempfile

VENV = '/Volumes/osport/common/venv' + ('-arm64' if platform.machine() == 'arm64' else '')  # this host's amitools
XDF = os.environ.get('XDFTOOL', VENV + '/bin/xdftool')

def prefs(driver, serial=True, unit=0):
    def chunk(i, b): return i + struct.pack('>I', len(b)) + b + (b'\0' if len(b) & 1 else b'')
    prhd = struct.pack('>BBI', 0, 0, 0)
    ptxt = bytes(16) + driver.encode().ljust(30, b'\0') + bytes([1 if serial else 0, 0]) + struct.pack('>8H', 0, 0, 66, 0, 0, 5, 75, 0)
    punt = bytes(16) + struct.pack('>iI', unit, 0) + bytes(32)
    body = b'PREF' + chunk(b'PRHD', prhd) + chunk(b'PTXT', ptxt) + chunk(b'PUNT', punt)
    return b'FORM' + struct.pack('>I', len(body)) + body

def main():
    ap = argparse.ArgumentParser(description='Sets up a serial printer driver and its preferences on a volume image.')
    ap.add_argument('hdf'); ap.add_argument('--driver', default='ImagewriterII')
    ap.add_argument('--unit', type=int, default=0); ap.add_argument('--parallel', action='store_true')
    a = ap.parse_args()
    t = tempfile.mkdtemp(prefix='prtprefs')
    drv, pf = os.path.join(t, a.driver), os.path.join(t, 'printer.prefs')
    r = subprocess.run([XDF, a.hdf, 'read', 'Storage/Printers/' + a.driver, drv], capture_output=True, text=True)
    if r.returncode or not os.path.exists(drv):
        r = subprocess.run([XDF, a.hdf, 'read', 'Devs/Printers/' + a.driver, drv], capture_output=True, text=True)
        if r.returncode: sys.exit('Not found: printer driver %s in Storage/Printers or Devs/Printers' % a.driver)
    open(pf, 'wb').write(prefs(a.driver, not a.parallel, a.unit))
    for dst in ('Devs/Printers/' + a.driver, 'Prefs/Env-Archive/Sys/printer.prefs'):
        subprocess.run([XDF, a.hdf, 'delete', dst], capture_output=True)
    r = subprocess.run([XDF, a.hdf, 'write', drv, 'Devs/Printers/' + a.driver, '+', 'write', pf, 'Prefs/Env-Archive/Sys/printer.prefs'],
                       capture_output=True, text=True)
    if r.returncode: sys.exit('Not written: %s%s' % (r.stdout, r.stderr))
    print('%s: printer driver %s, %s port, unit %d' % (a.hdf, a.driver, 'parallel' if a.parallel else 'serial', a.unit))

main()
