import sys; sys.path.insert(0,'tools'); import oracle as o, tok1x
from ana999 import matches_at
f, lv, n = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
d = open(f,'rb').read()[:n]
toks = tok1x.tokens(o.compress_level('lzo1x_999_compress_level', d, lv))
# reconstruct per position: was it start of a match, or literal (with literal-run context)
kind_at = {}
for kind, ln, off, lits, p in toks:
    if kind[0] == 'M': kind_at[p] = (kind, ln, off)
    elif kind in ('L','l'):
        for i in range(ln): kind_at[p+i] = ('lit', i, ln)
for p in range(n):
    k = kind_at.get(p)
    if k and k[0] == 'lit':
        best, L = matches_at(d, p)
        if L >= 2:
            nb, nL = matches_at(d, p+1)
            print(p, 'lit(%d/%d)'%(k[1],k[2]), 'avail L=%d off=%s'%(L, best.get(L)), 'offs', {l: best[l] for l in sorted(best)[:4]}, '| next L=%d off=%s'%(nL, nb.get(nL)))
