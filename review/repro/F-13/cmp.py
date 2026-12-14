import sys
def recs(fn):
    out, cur = [], None
    for l in open(fn, encoding='latin-1'):
        if l.startswith('CNT'): continue
        if l.startswith('FILE '):
            cur = [l]; out.append(cur)
        else: cur.append(l)
    return out
A, B = recs(sys.argv[1]), recs(sys.argv[2])
assert len(A) == len(B)
bad = tolerated = 0
for a, b in zip(A, B):
    if a == b: continue
    if len(a) != len(b):
        bad += 1; print('LEN', a[0].strip()); continue
    fail = any(l.startswith('VT ret=0') for l in a)
    ok = True
    for i, (x, y) in enumerate(zip(a, b)):
        if x == y: continue
        if fail and (x.startswith('VT path=') or x.startswith('path=')): continue
        ok = False; print('DIFF', a[0].strip(), '|', x.strip()[:120], '|', y.strip()[:120])
    if ok: tolerated += 1
    else: bad += 1
print(f'files={len(A)} identical={sum(1 for a,b in zip(A,B) if a==b)} path_only_after_failure={tolerated} bad={bad}')
