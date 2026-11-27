import sys, random; sys.path.insert(0,'tools'); import oracle as o, tok1x
def probe(level, k, j, dist, seed=1):
    """k decoys before p (target at idx k), j same-key decoys placed after p starting at distance dist"""
    R = random.Random(seed)
    F = lambda n: bytes(R.randrange(0x80,0x100) for _ in range(n))
    tgt = b'kQz' + bytes(R.randrange(0x21,0x7f) for _ in range(100))
    d = F(30) + tgt + F(8)
    for i in range(k):
        d += b'kQz' + bytes([R.randrange(0x01,0x20)]) + F(6)
    d += F(10)
    p = len(d); d += tgt + F(max(0, dist - len(tgt)))
    for i in range(j):
        d += b'kQz' + bytes([R.randrange(0x01,0x20)]) + F(6)
    d += F(40)
    for kind, ln, off, lits, q in tok1x.tokens(o.compress_level('lzo1x_999_compress_level', d, level)):
        if kind[0]=='M' and q == p: return ln >= 90
    return False
def maxk(level, j, dist):
    lo, h = 0, 40
    if not probe(level, 0, j, dist): return -1
    while lo < h:
        mid = (lo+h+1)//2
        if probe(level, mid, j, dist): lo = mid
        else: h = mid-1
    return lo
for dist in (200, 1000, 2000, 3000, 4000, 4500, 6000, 10000):
    print('dist', dist, [ (j, maxk(5, j, dist)) for j in (0, 5, 10, 20)])
