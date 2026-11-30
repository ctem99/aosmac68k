#!/usr/bin/env python3
"""wb31_hdf_prep.py - after erasing (xdftool format) the WB31 HDF, recreate what Format and the
Install3.1 Installer leave on a fresh volume before any disk is copied and that no ADF contains:
the Trashcan drawer and Trashcan.info (Format, "Put Trashcan"), and Storage.info (the Installer's
(makedir ... (infos)) default drawer icon). The bytes, protection, date and comment come from the
image of the earlier Install3.1 run (analysis/evidence/wb31_hdf_install/WB31-CLEAN.pre-install.hdf.gz),
where both icons had been written by Format/Installer and then the Installer's "unstick" step.
The empty drawers of the makedir step are created by wb31_hdf_install.py itself.

usage: python -I wb31_hdf_prep.py PRE_INSTALL.hdf TARGET.hdf
"""
import sys
from amitools.fs.blkdev.BlkDevFactory import BlkDevFactory
from amitools.fs.ADFSVolume import ADFSVolume
from amitools.fs.FSString import FSString
from amitools.fs.MetaInfo import MetaInfo


def open_vol(path, ro):
    b = BlkDevFactory().open(path, read_only=ro)
    v = ADFSVolume(b)
    v.open()
    return b, v


def find(d, name):
    for e in d.get_entries():
        if e.name.get_unicode_name().lower() == name.lower():
            return e
    return None


def meta(node):
    mi = node.meta_info
    return MetaInfo(protect=mi.get_protect(), mod_ts=mi.get_mod_ts(), comment=mi.get_comment())


src_b, src = open_vol(sys.argv[1], True)
dst_b, dst = open_vol(sys.argv[2], False)
try:
    sroot, droot = src.get_root_dir(), dst.get_root_dir()
    if len(droot.get_entries()):
        raise SystemExit("target volume is not empty")
    t = find(sroot, "Trashcan")
    droot.create_dir(FSString("Trashcan"), meta_info=meta(t), update_ts=False)
    for n in ("Trashcan.info", "Storage.info"):
        s = find(sroot, n)
        droot.create_file(FSString(n), s.get_file_data(), meta_info=meta(s), update_ts=False)
        print("wrote", n, len(s.get_file_data()), s.meta_info.get_protect_str(), s.meta_info.get_mod_ts())
    print("wrote Trashcan/ ", t.meta_info.get_mod_ts())
finally:
    dst.close(); dst_b.close(); src.close(); src_b.close()
