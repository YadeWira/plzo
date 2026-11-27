import sys, random; sys.path.insert(0,'tools'); import oracle as o, tok1x
def probe(level, k, m, seed=1):
    R = random.Random(seed)
    F = lambda n: bytes(R.randrange(0x80,0x100) for _ in range(n))
    tgt = b'abcQ' + bytes(R.randrange(0x21,0x7f) for _ in range(400))
    A = b'Z' + tgt[:m-1]                      # at p: 'Z'+tgt..., match len m with src A
    d = F(30) + tgt + F(8)
    for i in range(k):
        d += b'abcQ' + bytes([R.randrange(0x02,0x20)]) + F(6)
    d += A + b'\x01' + F(8)
    p = len(d); d += b'Z' + tgt + F(40)
    for kind, ln, off, lits, q in tok1x.tokens(o.compress_level('lzo1x_999_compress_level', d, level)):
        if kind[0]=='M' and q == p+1 and ln >= 350: return True
    return False
def maxk(level, m, hi=4300):
    if not probe(level, 0, m): return -1
    lo, h = 0, hi
    while lo < h:
        mid = (lo + h + 1)//2
        if probe(level, mid, m): lo = mid
        else: h = mid - 1
    return lo
for lv in map(int, sys.argv[1:]):
    print(lv, [(m, maxk(lv, m)) for m in [4, 8, 16, 24, 32, 48, 64, 100]])
