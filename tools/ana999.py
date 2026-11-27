import sys, glob; sys.path.insert(0,'tools'); import oracle as o, tok1x
from collections import Counter
def matches_at(d, p, maxoff=49151):
    """dict len->smallest offset achieving >= len; and max len"""
    best = {}; L = 0
    for off in range(1, min(p, maxoff)+1):
        q = p-off; n = 0
        while p+n < len(d) and d[q+n] == d[p+n]: n += 1
        if n >= 2:
            for k in range(2, n+1):
                if k not in best: best[k] = off
            L = max(L, n)
    return best, L
def analyse(d, lv, verbose=0):
    toks = tok1x.tokens(o.compress_level('lzo1x_999_compress_level', d, lv))
    c = Counter()
    for kind, ln, off, lits, p in toks:
        if kind[0] != 'M': continue
        best, L = matches_at(d, p)
        c['n'] += 1
        c['len==max'] += ln == L
        c['off==smallest_for_len'] += best.get(ln) == off
        if verbose and (ln != L or best.get(ln) != off):
            print(p, kind, ln, off, 'max', L, 'smallest off for len', best.get(ln), 'for maxlen', best.get(L))
    return c
if __name__ == '__main__':
    f = sys.argv[1]; lv = int(sys.argv[2]); n = int(sys.argv[3]) if len(sys.argv) > 3 else 3000
    d = open(f, 'rb').read()[:n]
    print(analyse(d, lv, verbose=1))
