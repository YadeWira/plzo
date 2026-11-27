import sys, random; sys.path.insert(0,'tools'); import oracle as o, tok1x
R = random.Random(3)
FILL = bytes(range(0x80, 0x100))
def filler(n): return bytes(R.choice(FILL) for _ in range(n))
def probe(level, k, key=b'abc', gap=6, func='lzo1x_999_compress_level'):
    tgt = key + b'Q' + bytes(R.randrange(0x30, 0x7f) for _ in range(30))
    d = filler(40) + tgt + filler(gap)
    for i in range(k):
        d += key + bytes([R.randrange(0x30,0x51)]) + filler(gap)   # decoy: matches only len(key)
    p = len(d); d += tgt + filler(40)
    toks = tok1x.tokens(o.compress_level(func, d, level))
    for kind, ln, off, lits, q in toks:
        if q == p and kind[0] == 'M': return ln
    return 0
if __name__ == '__main__':
    for lv in range(1, 10):
        res = [probe(lv, k) for k in range(0, 300, 1)]
        # first k where long match not found
        lim = next((k for k, r in enumerate(res) if r < 20), None)
        print('level', lv, 'long match found up to k =', None if lim is None else lim - 1, ' sample', res[:3], res[-3:])
