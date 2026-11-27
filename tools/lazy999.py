import sys, glob; sys.path.insert(0,'tools'); import oracle as o, tok1x
from model999 import best_table, codable
def clen(L, off, lits):
    if L == 2: return 2
    if L <= 8 and off <= 2048: return 2
    if L == 3 and lits >= 4 and off <= 3072: return 2
    ext = lambda L, lim: 1 if L <= lim else 2 + (L - lim - 1)//255
    if off <= 16384: return 2 + ext(L-2, 31)
    return 2 + ext(L-2, 7)
rows = []
for f in sys.argv[3:]:
    d = open(f,'rb').read()[:int(sys.argv[2])]; lv = int(sys.argv[1])
    bt = best_table(d)
    toks = tok1x.tokens(o.compress_level('lzo1x_999_compress_level', d, lv))
    mstart = {p:(ln,off) for kind,ln,off,lits,p in toks if kind[0]=='M'}
    p = 0; lits = 0; n = len(d)
    while p < n:
        L, best = bt[p]; off = best.get(L)
        if codable(L, off, lits) and p+1 < n and bt[p+1][0] > L:
            L1, b1 = bt[p+1]; off1 = b1[L1]
            took = p in mstart
            rows.append((took, L, off, clen(L,off,lits), lits, L1, off1, clen(L1,off1,lits+1), f[-20:], p))
        if p in mstart:
            p += mstart[p][0]; lits = 0
        else:
            p += 1; lits += 1
for r in sorted(rows, key=lambda r: (r[1], r[5])):
    print('TOOK' if r[0] else 'lazy', 'cur L=%d off=%d c=%d lits=%d | next L=%d off=%d c=%d' % r[1:8], r[8], r[9])
