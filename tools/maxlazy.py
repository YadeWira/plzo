import sys, random; sys.path.insert(0,'tools'); import oracle as o, tok1x
def probe(level, m, extra=60, seed=1):
    R = random.Random(seed)
    F = lambda n: bytes(R.randrange(0x80,0x100) for _ in range(n))
    A = bytes(R.randrange(0x20,0x7f) for _ in range(m + extra + 10))
    # source1 provides m bytes at p ; source2 provides m+extra at p+1
    src1 = b'Z' + A[:m] + b'\x01'          # at p we have 'Z'+A..., match len m+1 with src1
    src2 = A[:m+extra] + b'\x02'
    d = F(30) + src1 + F(20) + src2 + F(20)
    p = len(d); d += b'Z' + A[:m+extra] + F(30)
    for kind, ln, off, lits, q in tok1x.tokens(o.compress_level('lzo1x_999_compress_level', d, level)):
        if kind[0]=='M' and p <= q <= p+2: return q - p, ln
for lv in range(1,10):
    print(lv, ' '.join('%d:%s' % (m, probe(lv, m)) for m in [4,8,16,24,30,31,32,33,40,48,64,100,128,200,255,256,257,300]))
