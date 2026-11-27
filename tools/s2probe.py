import sys, random; sys.path.insert(0,'tools'); import oracle as o, tok1x
# S2: lazy accepted to p+1; at p+1: idx0 candidate of length m (>= or < good), deep target (len 200) at chain index ~k
def probe(level, m, k, a=4, seed=1):
    R = random.Random(seed)
    F = lambda n: bytes(R.randrange(0x80,0x100) for _ in range(n))
    tgt = b'kQz' + bytes(R.randrange(0x21,0x7f) for _ in range(200))
    srcA = b'Y' + bytes(R.randrange(0x21,0x7f) for _ in range(a-1))   # match of length a at p
    d = F(30) + tgt + F(8)
    for i in range(k):
        d += b'kQz' + bytes([R.randrange(0x01,0x20)]) + F(6)
    d += tgt[:m] + b'\x02' + F(6)                  # idx0 candidate at p+1 with length m
    d += srcA + b'\x03' + F(6)
    p = len(d); d += srcA[:a] + b'kQz'[1:]  # p: srcA (len a) ... wait build below
    return None
def probe2(level, m, k, seed=1):
    R = random.Random(seed)
    F = lambda n: bytes(R.randrange(0x80,0x100) for _ in range(n))
    tgt = b'kQz' + bytes(R.randrange(0x21,0x7f) for _ in range(200))
    pre = b'\x7e\x7d\x7c'                           # p starts with pre[2]? simpler: at p byte 'J' then tgt
    srcA = b'J' + tgt[:2] + b'\x04'                  # gives a 3-byte match at p ('J','k','Q') -> L=3
    d = F(30) + tgt + F(8)
    for i in range(k):
        d += b'kQz' + bytes([R.randrange(0x01,0x20)]) + F(6)
    d += tgt[:m] + b'\x02' + F(6)
    d += srcA + F(6)
    p = len(d); d += b'J' + tgt + F(40)
    toks = tok1x.tokens(o.compress_level('lzo1x_999_compress_level', d, level))
    st = {q: ln for kind, ln, off, lits, q in toks if kind[0]=='M'}
    return st.get(p), st.get(p+1)
for lv in (5,8):
    for m in (4, 7, 8, 12, 31, 32, 40):
        res=[]
        for k in (0, 4, 6, 7, 8, 10, 20, 30, 40, 100):
            res.append('%d:%s' % (k, probe2(lv, m, k)))
        print(lv, 'm=%d' % m, ' '.join(res))
