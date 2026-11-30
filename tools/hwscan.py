import os, re, sys, json, collections
root = sys.argv[1]
pats = {
  'custom': re.compile(r'\b_custom\b|\$dff[0-9a-f]{3}\b|0xdff[0-9a-f]{3}\b', re.I),
  'cia':    re.compile(r'\b_cia[ab]\b|\$bf[ed][0-9a-f]{3}\b|0xbf[ed][0-9a-f]{3}\b', re.I),
  'gary_ramsey': re.compile(r'\$de00[0-9a-f]{2}\b|0xde00[0-9a-f]{2}\b|\b(ramsey|gary)\b', re.I),
  'hw_include':  re.compile(r'(include|INCLUDE)\s+["<]hardware/', re.I),
}
exts = ('.asm', '.a', '.i', '.c', '.h', '.s')
per_mod = collections.defaultdict(collections.Counter); hits = []
for d, ds, fs in os.walk(root):
    ds[:] = [x for x in ds if x not in ('rcs', 'RCS', '.git')]
    for f in fs:
        if not f.lower().endswith(exts): continue
        p = os.path.join(d, f); mod = os.path.relpath(p, root).split(os.sep)[0]
        try: lines = open(p, encoding='latin-1').read().split('\n')
        except Exception: continue
        for i, l in enumerate(lines, 1):
            code = l.split(';')[0] if f.lower().endswith(('.asm', '.a', '.i', '.s')) else l
            for k, rx in pats.items():
                if rx.search(code):
                    per_mod[mod][k] += 1; hits.append((mod, os.path.relpath(p, root), i, k, l.strip()[:120]))
json.dump({'per_mod': per_mod, 'hits': hits}, open(sys.argv[2], 'w'))
tot = sorted(per_mod.items(), key=lambda kv: -sum(kv[1].values()))
print('%-14s %6s %5s %6s %6s' % ('module', 'custom', 'cia', 'gary', 'hwinc'))
for m, c in tot: print('%-14s %6d %5d %6d %6d' % (m, c['custom'], c['cia'], c['gary_ramsey'], c['hw_include']))
print('modules with any hit:', len(tot), 'total hits:', len(hits))
