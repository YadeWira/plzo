import sys; sys.path.insert(0,'tools'); import chain999 as c, oracle as o, tok1x, random
def probe(level, k, seed, keylen, func='lzo1x_999_compress_level'):
    R = random.Random(seed); c.R = R
    tgt = b'abcQRSTU'[:keylen] + b'\x01' + bytes(R.randrange(0x30, 0x7f) for _ in range(30))
    d = c.filler(40) + tgt + c.filler(6)
    for i in range(k):
        d += b'abcQRSTU'[:keylen] + bytes([R.randrange(0x02,0x20)]) + c.filler(6)
    p = len(d); d += tgt + c.filler(40)
    for kind, ln, off, lits, q in tok1x.tokens(o.compress_level(func, d, level)):
        if p-2 <= q <= p+3 and kind[0]=='M' and ln >= 20: return True
    return False
if __name__ == '__main__':
    keylen = int(sys.argv[1])
    for lv in range(1,10):
        fails=[]
        for k in list(range(0,40))+[50,64,100,128,200,256,300,500,1000,2000,4000]:
            if sum(probe(lv,k,s,keylen) for s in range(3)) < 3: fails.append(k)
        print('keylen',keylen,'level',lv,'fails at',fails[:8])
