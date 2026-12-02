"""Localize what makes the reference cut a search: mutate earlier bytes and
watch the decision at position p (black-box)."""
import sys; sys.path.insert(0,'tools'); import oracle as o, tok1x
fn, P, LV = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
d = bytearray(open(fn,'rb').read()[:P+400])
def choice(buf):
    for kind, ln, off, lits, q in tok1x.tokens(o.compress_level('lzo1x_999_compress_level', bytes(buf), LV)):
        if q == P and kind[0] == 'M': return (ln, off)
        if q > P: return None
    return None
base = choice(d); print('base choice at', P, base)
# protect bytes used by matches at P (any candidate within 49151 that matches >=3)
prot = set(range(P, P+300))
for off in range(1, min(P, 49151)+1):
    k = 0
    while P+k < len(d) and d[P-off+k] == d[P+k] and k < 300: k += 1
    if k >= 3: prot.update(range(P-off, P-off+k+1))
flips = []
for k in range(P-1, max(-1, P-3000), -1):
    if k in prot: continue
    old = d[k]; d[k] = (old ^ 0x5a) | 0x80
    c = choice(d); d[k] = old
    if c != base: flips.append((k, P-k, c))
    if len(flips) >= 25: break
for f in flips: print('mutate', f)
