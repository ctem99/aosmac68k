import os, re, sys, collections
root = sys.argv[1]
rx = re.compile(r'\b_(intena|intenar|intreq|intreqr|dmacon|dmaconr|adkcon|adkconr|vposr|vhposr|vhpos|serdat|serdatr|serper|potgo|potinp|joy[01]dat|joytest|bpl\w*|cop[0-9a-z]+|color\w*|clxdat|ciaa\w*|ciab\w*)\b', re.I)
per = collections.Counter(); syms = collections.Counter(); ex = []
for d, ds, fs in os.walk(root):
    ds[:] = [x for x in ds if x not in ('rcs', 'RCS')]
    for f in fs:
        if not f.lower().endswith(('.asm', '.a', '.i', '.c', '.h', '.s')): continue
        p = os.path.join(d, f); mod = os.path.relpath(p, root).split(os.sep)[0]
        for i, l in enumerate(open(p, encoding='latin-1').read().split('\n'), 1):
            code = l.split(';')[0]
            for m in rx.finditer(code):
                per[mod] += 1; syms[m.group(0).lower()] += 1
                if mod == 'exec': ex.append('%s:%d %s' % (os.path.relpath(p, root), i, l.strip()[:100]))
print('per module:', ', '.join('%s %d' % kv for kv in per.most_common()))
print('symbols:', ', '.join('%s %d' % kv for kv in syms.most_common(25)))
print('exec lines (%d):' % len(ex)); print('\n'.join(ex[:60]))
