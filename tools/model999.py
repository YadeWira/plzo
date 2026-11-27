import sys; sys.path.insert(0,'tools'); import oracle as o, tok1x
MAXOFF = 49151
def best_table(d):
    n = len(d); res = []
    for p in range(n):
        best = {}; L = 0
        for off in range(1, min(p, MAXOFF)+1):
            q = p-off; k = 0
            while p+k < n and d[q+k] == d[p+k]: k += 1
            if k >= 2:
                for j in range(2, k+1):
                    if j not in best: best[j] = off
                if k > L: L = k
        res.append((L, best))
    return res
def codable(L, off, lits):
    if L < 2 or off is None: return False
    if L == 2: return 1 <= lits <= 3 and off <= 1024
    return True
def clen(L, off, lits):
    if L == 2: return 2
    if L <= 8 and off <= 2048: return 2
    if L == 3 and lits >= 4 and off <= 3072: return 2
    ext = lambda L, lim: 1 if L <= lim else 2 + (L - lim - 1)//255
    if off <= 16384: return 2 + ext(L-2, 31)
    return 2 + ext(L-2, 7)
def litpen(a, b):
    if a <= 3: return 0 if b <= 3 else 2
    if a <= 18: return 0 if b <= 18 else 1
    return 0
CFG = dict(try_lazy=2, commit=True, trunc=True)
def model(d, bt, cfg=CFG):
    n = len(d); p = 0; lits = 0; out = []
    while p < n:
        L, best = bt[p]; off = best.get(L)
        if not codable(L, off, lits):
            p += 1; lits += 1; continue
        lazy = 0
        for ahead in range(1, cfg['try_lazy']+1):
            if p+ahead >= n: break
            if ahead >= 2 and clen(L, off, lits) < 3: break
            L1, b1 = bt[p+ahead]
            if L1 <= L: continue   # hypothesis: only longer matches considered
            off1 = b1[L1]
            gain = ahead + litpen(lits, lits+ahead) + 2*(clen(L1, off1, lits+ahead) - clen(L, off, lits))
            if gain < 0: gain = 0
            if L1 >= L + gain:
                lazy = ahead; break
        if not lazy:
            out.append((p, L, off)); p += L; lits = 0; continue
        if lazy >= 2 and cfg['trunc'] and codable(lazy, off, lits) and clen(lazy, off, lits) <= lazy:
            out.append((p, lazy, off)); p += lazy; lits = 0
        elif cfg['commit']:
            p += lazy; lits += lazy
        else:
            p += 1; lits += 1
    return out
def ref_matches(d, lv):
    return [(p, ln, off) for kind, ln, off, lits, p in tok1x.tokens(o.compress_level('lzo1x_999_compress_level', d, lv)) if kind[0]=='M']
def compare(d, lv, bt=None, show=True):
    bt = bt or best_table(d); a = ref_matches(d, lv); b = model(d, bt)
    i = 0
    while i < min(len(a), len(b)) and a[i] == b[i]: i += 1
    same = a == b
    if show and not same:
        print('ref', len(a), 'model', len(b), 'first diff', i)
        for j in range(max(0,i-2), min(i+4, max(len(a),len(b)))):
            print('  ref', a[j] if j < len(a) else None, ' model', b[j] if j < len(b) else None)
    return same
if __name__ == '__main__':
    lv = int(sys.argv[1]); n = int(sys.argv[2]); ok = 0
    for f in sys.argv[3:]:
        ok += compare(open(f,'rb').read()[:n], lv)
    print('identical', ok, '/', len(sys.argv) - 3)
