import sys, random; sys.path.insert(0,'tools'); import oracle as o, tok1x
def probe(level, M, j, seed=1):
    """long match of length M copied; later a string starting j bytes inside the copy"""
    R = random.Random(seed)
    F = lambda n: bytes(R.randrange(0x80,0x100) for _ in range(n))
    A = bytes(R.randrange(0x21,0x7f) for _ in range(M))
    d = F(20) + A + F(20)
    c0 = len(d); d += A + F(20)              # copy: positions c0..c0+M-1 inside a match
    # unique tail so the later string only matches inside the copy? it also matches original A...
    return d, c0
# better: second occurrence must be the only source -> make original differ after j
def probe2(level, M, j, seed=1):
    R = random.Random(seed)
    F = lambda n: bytes(R.randrange(0x80,0x100) for _ in range(n))
    A = bytes(R.randrange(0x21,0x7f) for _ in range(M + 20))
    B = A[:M]                               # copied part
    X = bytes(R.randrange(0x21,0x7f) for _ in range(12))
    d = F(20) + B + F(20)
    c0 = len(d); d += B + X + F(20)         # copy of B (a long match), followed by X
    # later: B[j:] + X  -> only the copy (not the original) matches beyond B
    p = len(d); d += B[j:] + X + F(20)
    best = None
    for kind, ln, off, lits, q in tok1x.tokens(o.compress_level('lzo1x_999_compress_level', d, level)):
        if kind[0] == 'M' and p <= q < p + 3:
            return q - p, ln, off, (c0 + j == q - off + (q - p) - (q-p))
    return None
if __name__ == '__main__':
    for lv in range(1, 10):
        row = []
        for M in (8, 16, 32, 64):
            j = M // 2
            r = probe2(lv, M, j)
            # matched into the copy if length reaches into X: len >= M-j+1
            row.append('%d:%s' % (M, 'copy' if r and r[1] > M - j else ('orig' if r else '-')))
        print(lv, row)
