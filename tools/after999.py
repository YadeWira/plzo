import sys, random; sys.path.insert(0,'tools'); import oracle as o, tok1x
def probe(level, X, k, seed=1):
    R = random.Random(seed)
    F = lambda n: bytes(R.randrange(0x80,0x100) for _ in range(n))
    A = bytes(R.randrange(0x21,0x7f) for _ in range(X))            # first match content
    tgt = b'kQz' + bytes(R.randrange(0x21,0x7f) for _ in range(60))
    d = F(30) + A + F(10) + tgt + F(8)
    for i in range(k):
        d += b'kQz' + bytes([R.randrange(0x01,0x20)]) + F(6)
    d += F(5)
    p0 = len(d); d += A                                              # match of length X (src A)
    p = len(d); d += tgt + F(40)
    toks = tok1x.tokens(o.compress_level('lzo1x_999_compress_level', d, level))
    st = {q: (kind, ln) for kind, ln, off, lits, q in toks if kind[0]=='M'}
    if st.get(p0, (0,0))[1] != X: return None                         # first match not as planned
    return st.get(p, (0,0))[1] >= 50
def maxk(level, X, hi=400):
    r = probe(level, X, 0)
    if r is None: return 'setup?'
    if not r: return -1
    lo, h = 0, hi
    while lo < h:
        mid = (lo+h+1)//2
        if probe(level, X, mid): lo = mid
        else: h = mid-1
    return lo
for lv in map(int, sys.argv[1:]):
    print(lv, [(X, maxk(lv, X)) for X in (4,6,8,10,15,16,20,26,32,40,64)])
