import sys, random; sys.path.insert(0,'tools'); import oracle as o, tok1x
def filler(R, n): return bytes(R.randrange(0x80,0x100) for _ in range(n))
def probe(level, m, seed, long=300):
    """older candidate matches `long` bytes, newer candidate matches m bytes; which is taken?"""
    R = random.Random(seed)
    body = b'abcd' + bytes(R.randrange(0x30,0x7f) for _ in range(long))
    d = filler(R, 30) + body + filler(R, 20)
    d += body[:m] + b'\x01' + filler(R, 20)          # newer partial copy
    p = len(d); d += body + filler(R, 40)
    for kind, ln, off, lits, q in tok1x.tokens(o.compress_level('lzo1x_999_compress_level', d, level)):
        if p-1 <= q <= p+2 and kind[0] == 'M': return ln
    return None
for lv in range(1,10):
    res = []
    for m in [4,5,6,8,10,12,16,20,24,32,40,48,64,80,100,128,160,200,256]:
        r = probe(lv, m, 1)
        res.append('%d:%s' % (m, 'L' if r and r >= 290 else r))
    print(lv, ' '.join(res))
