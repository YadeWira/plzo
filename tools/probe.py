import sys, random; sys.path.insert(0, __file__.rsplit('/',1)[0]); import oracle as o
R = random.Random(7)
HIST = bytes(R.randrange(256) for _ in range(60000))
def litrun(n):
    # state-0 literal run encoding of n>=4 literals at stream start
    if n <= 238: return bytes([17+n])
    k = n - 18; out = b'\x00'
    while k > 255: out += b'\x00'; k -= 255
    return out + bytes([k])
def run(v, body, hist=3000, outmax=200000, fn='decompress_safe'):
    s = litrun(hist) + HIST[:hist] + body + b'\x11\x00\x00'
    r, out = o.decompress(f'lzo1{v}_{fn}', s, outmax)
    return r, out[hist:]
def where(out, hist):
    """infer offsets of output pieces relative to end-of-history"""
    if len(out) < 3: return None
    h = HIST[:hist]; i = h.find(out[:4] if len(out)>=4 else out[:3])
    return hist - i if i >= 0 else None
def show(v, body, hist=3000, **k):
    r, out = run(v, body, hist, **k)
    print(v, body.hex(), 'rc=%d'%r, 'len=%d'%len(out), 'off=%s'%where(out, hist), out[:12].hex())
