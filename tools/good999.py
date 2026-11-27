import sys, random; sys.path.insert(0,'tools'); import oracle as o, tok1x
def probe(level, k, g, seed=1):
    R = random.Random(seed)
    F = lambda n: bytes(R.randrange(0x80,0x100) for _ in range(n))
    tgt = b'abcQ' + bytes(R.randrange(0x21,0x7f) for _ in range(300))
    d = F(30) + tgt + F(8)
    for i in range(k):
        d += b'abcQ' + bytes([R.randrange(0x02,0x20)]) + F(6)
    d += tgt[:g] + b'\x01' + F(6)          # newest candidate: g-byte match
    p = len(d); d += tgt + F(40)
    for kind, ln, off, lits, q in tok1x.tokens(o.compress_level('lzo1x_999_compress_level', d, level)):
        if kind[0]=='M' and p-1 <= q <= p+2: return ln >= 250
    return False
def maxk(level, g, hi=5000):
    # largest k with success (binary search assuming monotone)
    lo, h = 0, hi
    if not probe(level, 0, g): return -1
    while lo < h:
        mid = (lo + h + 1)//2
        if probe(level, mid, g): lo = mid
        else: h = mid - 1
    return lo
for lv in map(int, sys.argv[1:]):
    print(lv, [(g, maxk(lv, g)) for g in [5, 8, 16, 32, 64, 128, 200]])
