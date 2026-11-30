import sys, os
from amitools.binfmt.hunk.HunkReader import HunkReader
from amitools.binfmt.hunk import Hunk
def code_hunks(path):
    r = HunkReader()
    if r.read_file(path) != Hunk.RESULT_OK:
        return None
    out = []
    for h in r.hunks:
        if h.get('type') in (Hunk.HUNK_CODE, Hunk.HUNK_DATA):
            d = h.get('data')
            if d is not None:
                out.append(bytes(d))
    return out
ref_dir, new_dir = sys.argv[1], sys.argv[2]
tot_same = tot = 0
for name in sys.argv[3:]:
    a = code_hunks(os.path.join(ref_dir, name + '.o')); b = code_hunks(os.path.join(new_dir, name + '.o')) if os.path.exists(os.path.join(new_dir, name + '.o')) else None
    if a is None: print('%-14s ref unreadable' % name); continue
    if b is None: print('%-14s NOT ASSEMBLED' % name); continue
    ra, rb = b''.join(a), b''.join(b)
    n = min(len(ra), len(rb)); diff = sum(1 for i in range(n) if ra[i] != rb[i])
    first = next((i for i in range(n) if ra[i] != rb[i]), None)
    tot += 1; tot_same += (ra == rb)
    print('%-14s ref %5d B  vasm %5d B  %s' % (name, len(ra), len(rb), 'IDENTICAL' if ra == rb else 'differ: %d bytes, first at 0x%x' % (diff + abs(len(ra)-len(rb)), first if first is not None else n)))
print('identical %d of %d' % (tot_same, tot))
