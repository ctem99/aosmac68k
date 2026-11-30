#!/usr/bin/env python3
"""wb31_hdf_install.py - install AmigaOS Workbench 3.1 from the six original
ADFs onto a plain FFS partition image (no RDB), following the hard-disk path
of Commodore's Install3.1 Installer script (Install3.1:Install/Install).

Run with the amitools venv python and -I:
  python -I wb31_hdf_install.py check   ADF_DIR HDF
  python -I wb31_hdf_install.py install ADF_DIR HDF MANIFEST.json LOG.txt
  python -I wb31_hdf_install.py verify  ADF_DIR HDF MANIFEST.json

All structures are big-endian (struct '>').  Nodes are created with the
protection, date and comment of the source node; directory dates are not
touched when entries are added (update_ts=False), so no host time is written.
"""
import hashlib
import json
import os
import struct
import sys

from amitools.fs.blkdev.BlkDevFactory import BlkDevFactory
from amitools.fs.ADFSVolume import ADFSVolume
from amitools.fs.FSString import FSString
from amitools.fs.FileName import FileName
from amitools.fs.MetaInfo import MetaInfo

DISKS = ["workbench", "locale", "extras", "fonts", "storage", "install"]


def adf_path(adf_dir, key):
    return os.path.join(adf_dir, "amiga-wb31_%s.adf" % key)


class Vol:
    def __init__(self, path, ro):
        self.path = path
        self.blkdev = BlkDevFactory().open(path, read_only=ro)
        self.vol = ADFSVolume(self.blkdev)
        self.vol.open()
        self.root = self.vol.get_root_dir()

    def close(self):
        self.vol.close()
        self.blkdev.close()


def nm(node):
    return node.name.get_unicode_name()


def up(vol, name):
    return FileName(FSString(name), is_intl=vol.is_intl,
                    is_longname=vol.is_longname).get_upper_ami_str()


def child(vol, d, name):
    key = up(vol, name)
    for e in d.get_entries():
        if e.name.get_upper_ami_str() == key:
            return e
    return None


def lookup(v, path):
    node = v.root
    for part in [p for p in path.split("/") if p]:
        if not node.is_dir():
            return None
        node = child(v.vol, node, part)
        if node is None:
            return None
    return node


def ts_key(ts):
    return None if ts is None else (ts.days, ts.mins, ts.ticks)


def meta_of(node):
    mi = node.meta_info
    return MetaInfo(protect=mi.get_protect(), mod_ts=mi.get_mod_ts(),
                    comment=mi.get_comment())


def meta_dict(node):
    mi = node.meta_info
    c = mi.get_comment()
    return {"protect": mi.get_protect_str(), "protect_raw": mi.get_protect(),
            "date": str(mi.get_mod_ts()), "date_key": ts_key(mi.get_mod_ts()),
            "comment": c.get_unicode() if c is not None else ""}


def same_meta(a, b):
    ca, cb = a.meta_info.get_comment(), b.meta_info.get_comment()
    ca = ca.get_unicode() if ca is not None else ""
    cb = cb.get_unicode() if cb is not None else ""
    return (a.meta_info.get_protect() == b.meta_info.get_protect()
            and ts_key(a.meta_info.get_mod_ts()) == ts_key(b.meta_info.get_mod_ts())
            and ca == cb)


def sha(data):
    return hashlib.sha256(data).hexdigest()


def walk(d, prefix=""):
    """yield (path, node) for every entry below dir d, depth first"""
    for e in sorted(d.get_entries(), key=lambda n: nm(n).lower()):
        p = prefix + nm(e)
        yield p, e
        if e.is_dir():
            yield from walk(e, p + "/")


# ---------------------------------------------------------------- install

class Installer:
    def __init__(self, hdf, log):
        self.hdf = hdf
        self.log = log
        self.manifest = {}   # upper path -> record of the final expected file
        self.stats = {}      # disk -> counters

    def say(self, *a):
        line = " ".join(str(x) for x in a)
        self.log.write(line + "\n")

    def tpath(self, d):
        p = d.get_node_path_name().get_unicode()
        return p

    def record(self, dst_node, src_disk, src_path, data, note=""):
        path = self.tpath(dst_node)
        rec = {"path": path, "src": "%s:%s" % (src_disk, src_path),
               "size": len(data), "sha256": sha(data)}
        rec.update(meta_dict(dst_node))
        if note:
            rec["note"] = note
        key = up(self.hdf.vol, path)
        if key in self.manifest:
            rec["supersedes"] = self.manifest[key]["src"]
        self.manifest[key] = rec

    def bump(self, disk, what, n=1):
        self.stats.setdefault(disk, {}).setdefault(what, 0)
        self.stats[disk][what] += n

    def ensure_dir(self, parent, name, src=None, disk=""):
        ex = child(self.hdf.vol, parent, name)
        if ex is not None:
            if not ex.is_dir():
                raise RuntimeError("target %s/%s is a file, want a directory"
                                   % (self.tpath(parent), name))
            return ex
        mi = meta_of(src) if src is not None else None
        d = parent.create_dir(FSString(name), meta_info=mi, update_ts=False)
        self.say("mkdir   ", self.tpath(d), "(%s)" % disk)
        self.bump(disk, "dirs_created")
        return d

    def put_file(self, src_node, dst_dir, disk, src_path, name=None,
                 data=None, note=""):
        name = name or nm(src_node)
        if data is None:
            data = src_node.get_file_data()
        ex = child(self.hdf.vol, dst_dir, name)
        if ex is not None:
            if ex.is_dir():
                raise RuntimeError("target %s/%s is a directory, want a file"
                                   % (self.tpath(dst_dir), name))
            if (ex.get_file_data() == data and same_meta(ex, src_node)
                    and nm(ex) == name):
                self.say("same    ", self.tpath(ex), "<-", disk + ":" + src_path)
                self.bump(disk, "files_already_identical")
                self.bump(disk, "bytes_already_identical", len(data))
                self.record(ex, disk, src_path, data, note)
                return ex
            what = "replace "
            ex.delete(wipe=False, all=False, update_ts=False)
            self.bump(disk, "files_replaced")
        else:
            what = "write   "
        node = dst_dir.create_file(FSString(name), data,
                                   meta_info=meta_of(src_node), update_ts=False)
        self.say(what, self.tpath(node), "<-", disk + ":" + src_path,
                 node.meta_info.get_protect_str(), note)
        self.bump(disk, "files_written")
        self.bump(disk, "bytes_written", len(data))
        self.record(node, disk, src_path, data, note)
        return node

    def copy_tree(self, src_dir, dst_dir, disk, src_prefix="", filt=None):
        for e in sorted(src_dir.get_entries(), key=lambda n: nm(n).lower()):
            name = nm(e)
            sp = src_prefix + name
            if filt is not None and not filt(name, e):
                self.say("skip    ", disk + ":" + sp, "(rule)")
                continue
            if e.is_dir():
                d = self.ensure_dir(dst_dir, name, e, disk)
                self.copy_tree(e, d, disk, sp + "/")
            elif e.is_file():
                self.put_file(e, dst_dir, disk, sp)
            else:
                raise RuntimeError("link in source: %s:%s" % (disk, sp))

    def move(self, src_path, dst_dir_path, reason):
        """rename like Installer (rename a b): same name, other directory"""
        n = lookup(self.hdf, src_path)
        if n is None:
            return False
        dst = lookup(self.hdf, dst_dir_path)
        new_path = dst_dir_path + "/" + nm(n)
        self.hdf.vol.rename(FSString(src_path), FSString(new_path))
        # move the manifest record
        old_key = up(self.hdf.vol, src_path)
        rec = self.manifest.pop(old_key, None)
        moved = lookup(self.hdf, new_path)
        if rec is not None:
            rec["path"] = moved.get_node_path_name().get_unicode()
            rec["note"] = (rec.get("note", "") + " moved from %s (%s)"
                           % (src_path, reason)).strip()
            self.manifest[up(self.hdf.vol, rec["path"])] = rec
        self.say("rename  ", src_path, "->", new_path, "(%s)" % reason)
        return True

    def update_proc(self, old_dir, new_dir, target_dir):
        """Install3.1 procedure UPDATE: for each non-.info entry of old_dir that
        also exists in new_dir: delete it (and its .info) from old_dir, then
        rename the new one (and its .info) into target_dir"""
        od = lookup(self.hdf, old_dir)
        if od is None or not od.is_dir():
            self.say("UPDATE  ", old_dir, "missing: nothing to do")
            return
        nd = lookup(self.hdf, new_dir)
        names = [nm(e) for e in od.get_entries()
                 if not nm(e).lower().endswith(".info")]
        done = 0
        for name in names:
            if nd is not None and child(self.hdf.vol, nd, name) is not None:
                for suffix in ("", ".info"):
                    o = child(self.hdf.vol, od, name + suffix)
                    if o is not None:
                        o.delete(update_ts=False)
                        self.manifest.pop(up(self.hdf.vol, old_dir + "/" + name + suffix), None)
                        self.say("delete  ", old_dir + "/" + name + suffix, "(UPDATE)")
                    self.move(new_dir + "/" + name + suffix, target_dir, "UPDATE")
                done += 1
        self.say("UPDATE  ", old_dir, new_dir, target_dir, "-> %d moved" % done)

    def iconpos(self, path, x=None, y=None, dx=None, dy=None, dw=None, dh=None):
        """what Install3.1:C/IconPos does to <path>.info: do_CurrentX/Y
        (DiskObject +0x3A/+0x3E, LONG) and, for DXPOS.., the drawer window
        (DrawerData NewWindow LeftEdge/TopEdge/Width/Height, WORDs at +0x4E)"""
        ipath = path + ".info"
        n = lookup(self.hdf, ipath)
        if n is None:
            raise RuntimeError("IconPos: %s missing" % ipath)
        data = bytearray(n.get_file_data())
        magic, ver = struct.unpack_from(">HH", data, 0)
        if magic != 0xE310 or ver != 1:
            raise RuntimeError("IconPos: %s is not a DiskObject" % ipath)
        before = struct.unpack_from(">ii", data, 0x3A)
        dd_ptr = struct.unpack_from(">I", data, 0x42)[0]
        wb = struct.unpack_from(">hhhh", data, 0x4E) if dd_ptr else None
        if x is not None:
            struct.pack_into(">ii", data, 0x3A, x, y)
        if dx is not None:
            if not dd_ptr:
                raise RuntimeError("IconPos: %s has no DrawerData" % ipath)
            struct.pack_into(">hhhh", data, 0x4E, dx, dy, dw, dh)
        data = bytes(data)
        key = up(self.hdf.vol, ipath)
        rec = self.manifest.get(key)
        src = rec["src"].split(":", 1) if rec else ["preexisting", ipath]
        parent = n.parent
        meta_src = n
        # rewrite with the same protection/date/comment
        name = nm(n)
        mi = meta_of(n)
        n.delete(update_ts=False)
        new = parent.create_file(FSString(name), data, meta_info=mi, update_ts=False)
        note = "IconPos pos %s->%s" % (before, (x, y) if x is not None else before)
        if dx is not None:
            note += " win %s->%s" % (wb, (dx, dy, dw, dh))
        self.say("iconpos ", ipath, note)
        self.record(new, src[0], src[1], data, ((rec or {}).get("note", "") + " " + note).strip())
        if rec and "supersedes" in rec:
            self.manifest[key]["supersedes"] = rec["supersedes"]


def do_install(adf_dir, hdf_path, manifest_path, log_path):
    src = {k: Vol(adf_path(adf_dir, k), True) for k in DISKS}
    hdf = Vol(hdf_path, False)
    log = open(log_path, "w", encoding="utf-8")
    I = Installer(hdf, log)
    root = hdf.root
    V = hdf.vol
    try:
        I.say("# target volume", V.name.get_unicode(), "dos_type 0x%08x" % V.boot.dos_type)
        # Install3.1 (makedir ...) list: these exist from the earlier run
        for p in ["Prefs", "Prefs/Env-Archive", "Prefs/Env-Archive/Sys", "Fonts",
                  "Expansion", "WBStartup", "Locale", "Locale/Catalogs",
                  "Locale/Languages", "Locale/Countries", "Locale/Help", "Classes",
                  "Classes/Gadgets", "Classes/DataTypes", "Classes/Images", "Devs",
                  "Devs/Monitors", "Devs/DataTypes", "Devs/DOSDrivers",
                  "Devs/Printers", "Devs/Keymaps", "Storage", "Storage/DOSDrivers",
                  "Storage/Printers", "Storage/Monitors", "Storage/Keymaps",
                  "Storage/DataTypes"]:
            n = lookup(hdf, p)
            if n is None:
                parent_path, _, leaf = p.rpartition("/")
                parent = lookup(hdf, parent_path) if parent_path else root
                I.ensure_dir(parent, leaf, None, "makedir")
            elif not n.is_dir():
                raise RuntimeError(p + " is not a directory")
        if lookup(hdf, "Storage.info") is None:
            raise RuntimeError("Storage.info (makedir (infos)) missing")

        # 1. Workbench disk -> target, pattern ~(Locale)
        I.say("# workbench -> /")
        I.copy_tree(src["workbench"].root, root, "workbench",
                    filt=lambda name, e: up(V, name) != up(V, "Locale"))
        # 2. Locale disk -> Locale/ (whole disk, without its Disk.info)
        I.say("# locale -> Locale/")
        I.copy_tree(src["locale"].root, lookup(hdf, "Locale"), "locale",
                    filt=lambda name, e: up(V, name) != up(V, "Disk.info"))
        # 3. Extras disk -> target, pattern ~(Fonts)
        I.say("# extras -> /")
        I.copy_tree(src["extras"].root, root, "extras",
                    filt=lambda name, e: up(V, name) != up(V, "Fonts"))
        # 4. Fonts disk -> Fonts/ (all)
        I.say("# fonts -> Fonts/")
        I.copy_tree(src["fonts"].root, lookup(hdf, "Fonts"), "fonts")
        # 5. Storage disk -> Storage/ (whole disk)
        I.say("# storage -> Storage/")
        I.copy_tree(src["storage"].root, lookup(hdf, "Storage"), "storage")
        # printers/keymaps into Devs: defaults select none
        # 6. Install disk, HD part
        I.say("# install (HD files)")
        ins = src["install"]
        I.put_file(lookup(ins, "Update/Disk.info"), root, "install", "Update/Disk.info")
        tools = lookup(hdf, "Tools")
        for e in sorted(lookup(ins, "HDTools").get_entries(), key=lambda n: nm(n).lower()):
            u = nm(e).upper()
            if e.is_file() and (u.startswith("HD") or u.startswith("BRU")):
                I.put_file(e, tools, "install", "HDTools/" + nm(e))
            else:
                I.say("skip    ", "install:HDTools/" + nm(e), "(pattern (hd|bru)#?)")
        I.copy_tree(lookup(ins, "HDTools/S"), lookup(hdf, "S"), "install", "HDTools/S/")
        I.put_file(lookup(ins, "Libs/68040.library"), lookup(hdf, "Libs"), "install",
                   "Libs/68040.library")
        if lookup(hdf, "C/MapROM") is not None:
            raise RuntimeError("C/MapROM present: unexpected")
        I.put_file(lookup(ins, "Update/Startup-HardDrive"), lookup(hdf, "S"), "install",
                   "Update/Startup-HardDrive", name="Startup-Sequence",
                   note="newname Startup-Sequence")
        for cond, what in (("L/FastFileSystem", "L/FastFileSystem"),
                           ("Devs/oldser.device", "Update/oldser.device etc.")):
            if lookup(hdf, cond) is not None:
                raise RuntimeError(cond + " present: not handled")
            I.say("skip    ", "install:" + what, "(target has no " + cond + ")")
        # 7. reorganise (procedure UPDATE), then the vblank monitor
        I.say("# reorganise")
        I.update_proc("Devs/Monitors", "Storage/Monitors", "Devs/Monitors")
        I.update_proc("Monitors", "Storage/Monitors", "Devs/Monitors")
        I.update_proc("Devs/DOSDrivers", "Storage/DOSDrivers", "Devs/DOSDrivers")
        I.update_proc("WBStartup", "Utilities", "WBStartup")
        I.update_proc("WBStartup", "System", "WBStartup")
        I.update_proc("WBStartup", "Tools", "WBStartup")
        I.update_proc("WBStartup", "Tools/Commodities", "WBStartup")
        # (database "vblank") = "60" on an NTSC machine: USA default
        I.move("Storage/Monitors/NTSC", "Devs/Monitors", "vblank 60, NTSC")
        I.move("Storage/Monitors/NTSC.info", "Devs/Monitors", "vblank 60, NTSC")
        # UpdateWBFiles: converts old prefs files / .backdrop: none exist
        for p in ["Prefs/Env-Archive/Sys/wbpattern.prefs", "Prefs/Env-Archive/Sys/wb.pat",
                  "Prefs/Env-Archive/Sys/win.pat", "Prefs/Env-Archive/Sys/pointer.prefs",
                  "Prefs/Env-Archive/Sys/palette.prefs", "Prefs/Env-Archive/Sys/font.prefs",
                  "Prefs/Env-Archive/Sys/screenfont.prefs", "Prefs/Env-Archive/Sys/sysfont.prefs",
                  "Prefs/Env-Archive/Sys/wbfont.prefs", ".backdrop"]:
            if lookup(hdf, p) is not None:
                raise RuntimeError(p + " present: UpdateWBFiles would act")
        I.say("skip    ", "install:C/UpdateWBFiles (none of its input files exist)")
        # 8. icon positions (the IconPos lines at the end of the script)
        I.say("# IconPos")
        for args in [("Prefs", 12, 20), ("Prefs/Printer", 160, 48),
                     ("Utilities", 98, 4), ("Utilities/Clock", 91, 11),
                     ("Utilities/MultiView", 7, 4), ("Tools", 98, 38),
                     ("Tools/IconEdit", 111, 4), ("Tools/Commodities/Blanker", 8, 84),
                     ("Tools/Commodities/ClickToFront", 99, 4),
                     ("Tools/Commodities/CrossDOS", 99, 44),
                     ("Tools/Commodities/Exchange", 8, 4),
                     ("Tools/Commodities/FKey", 99, 84), ("System", 184, 4),
                     ("WBStartup", 184, 38), ("Devs", 270, 4)]:
            I.iconpos(args[0], args[1], args[2])
        I.iconpos("Storage", 270, 38, 480, 77, 107, 199)
        I.iconpos("Storage/Monitors", 10, 106, 480, 77, 107, 199)
        I.iconpos("Storage/Printers", 10, 140, 480, 77, 107, 199)
        I.iconpos("Expansion", 356, 20)
        I.iconpos("Disk", None, None, 28, 29, 452, 93)
    finally:
        hdf.close()
        for v in src.values():
            v.close()
        log.close()
    with open(manifest_path, "w", encoding="utf-8") as f:
        json.dump({"files": sorted(I.manifest.values(), key=lambda r: r["path"].lower()),
                   "stats": I.stats}, f, indent=1, ensure_ascii=False)
    print(json.dumps(I.stats, indent=1))


# ---------------------------------------------------------------- check / verify

def do_check(adf_dir, hdf_path):
    """compare what the HDF holds now with the Workbench ADF"""
    wb = Vol(adf_path(adf_dir, "workbench"), True)
    hdf = Vol(hdf_path, True)
    res = {"volume": hdf.vol.name.get_unicode(), "dos_type": "0x%08x" % hdf.vol.boot.dos_type,
           "identical": 0, "differ": [], "missing_on_hdf": [], "only_on_hdf": []}
    wbp = {}
    for p, n in walk(wb.root):
        wbp[up(wb.vol, p)] = (p, n)
    for p, n in walk(hdf.root):
        k = up(hdf.vol, p)
        if k not in wbp:
            res["only_on_hdf"].append("%s %s %s %s" % (p, "DIR" if n.is_dir() else n.get_size(),
                                      n.meta_info.get_protect_str(), n.meta_info.get_mod_ts()))
            continue
        wp, wn = wbp.pop(k)
        if n.is_file():
            if n.get_file_data() == wn.get_file_data() and same_meta(n, wn):
                res["identical"] += 1
            else:
                res["differ"].append(p)
    res["missing_on_hdf"] = [v[0] for v in wbp.values()]
    wb.close()
    hdf.close()
    print(json.dumps(res, indent=1, ensure_ascii=False))


def do_verify(adf_dir, hdf_path, manifest_path):
    m = json.load(open(manifest_path, encoding="utf-8"))
    want = {}
    hdf = Vol(hdf_path, True)
    for r in m["files"]:
        want[up(hdf.vol, r["path"])] = r
    bad, ok, extra = [], 0, []
    seen = set()
    per_disk = {}
    nfiles = ndirs = nbytes = 0
    for p, n in walk(hdf.root):
        if n.is_dir():
            ndirs += 1
            continue
        nfiles += 1
        data = n.get_file_data()
        nbytes += len(data)
        k = up(hdf.vol, p)
        r = want.get(k)
        if r is None:
            extra.append(p)
            continue
        seen.add(k)
        md = meta_dict(n)
        errs = []
        if sha(data) != r["sha256"]:
            errs.append("data")
        for f in ("protect_raw", "comment"):
            if md[f] != r[f]:
                errs.append(f)
        if tuple(md["date_key"]) != tuple(r["date_key"]):
            errs.append("date")
        if errs:
            bad.append((p, errs))
        else:
            ok += 1
        d = r["src"].split(":")[0]
        pd = per_disk.setdefault(d, [0, 0])
        pd[0] += 1
        pd[1] += len(data)
    missing = [r["path"] for k, r in want.items() if k not in seen]
    # per source disk: files and bytes on the ADF
    adf = {}
    for k in DISKS:
        v = Vol(adf_path(adf_dir, k), True)
        files = [(p, n) for p, n in walk(v.root) if n.is_file()]
        adf[k] = [len(files), sum(n.get_size() for _, n in files),
                  sum(1 for _, n in walk(v.root) if n.is_dir()), v.vol.name.get_unicode()]
        v.close()
    out = {"volume": hdf.vol.name.get_unicode(), "files": nfiles, "dirs": ndirs,
           "bytes": nbytes, "used_blocks": hdf.vol.get_used_blocks(),
           "free_blocks": hdf.vol.get_free_blocks(), "total_blocks": hdf.vol.get_total_blocks(),
           "manifest_ok": ok, "manifest_bad": bad, "manifest_missing": missing,
           "not_in_manifest": extra, "final_files_by_source": per_disk, "adf_totals": adf}
    hdf.close()
    print(json.dumps(out, indent=1, ensure_ascii=False))
    return 0 if not bad and not missing else 1


if __name__ == "__main__":
    cmd = sys.argv[1]
    if cmd == "check":
        do_check(sys.argv[2], sys.argv[3])
    elif cmd == "install":
        do_install(sys.argv[2], sys.argv[3], sys.argv[4], sys.argv[5])
    elif cmd == "verify":
        sys.exit(do_verify(sys.argv[2], sys.argv[3], sys.argv[4]))
    else:
        sys.exit("unknown command " + cmd)
