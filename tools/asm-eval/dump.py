import sys
from amitools.binfmt.hunk.HunkReader import HunkReader
from amitools.binfmt.hunk import Hunk
def code(p):
    r = HunkReader(); r.read_file(p)
    return b''.join(bytes(h['data']) for h in r.hunks if h.get('type') in (Hunk.HUNK_CODE, Hunk.HUNK_DATA) and h.get('data') is not None)
a, b = code(sys.argv[1]), code(sys.argv[2]); off = int(sys.argv[3], 0)
open(sys.argv[4], 'wb').write(a); open(sys.argv[5], 'wb').write(b)
print('ref ', a[off-6:off+10].hex()); print('vasm', b[off-6:off+10].hex())
