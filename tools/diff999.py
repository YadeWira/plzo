import sys, ctypes; sys.path.insert(0,'tools'); import oracle as o, tok1x
from ana999 import matches_at
lib = ctypes.CDLL(sys.argv[1])
def ours(d, lv):
    dst = ctypes.create_string_buffer(len(d)*2+100); dl = ctypes.c_size_t(0)
    lib.plzo_1x_999_compress_level(d, ctypes.c_size_t(len(d)), dst, ctypes.byref(dl), lv); return dst.raw[:dl.value]
def show(d, lv, ctx=3):
    a = tok1x.tokens(o.compress_level('lzo1x_999_compress_level', d, lv)); b = tok1x.tokens(ours(d, lv))
    i = 0
    while i < min(len(a), len(b)) and a[i] == b[i]: i += 1
    if i == len(a) == len(b): print('identical'); return
    print('first token diff', i, 'of', len(a))
    for j in range(max(0, i-ctx), min(i+ctx+1, max(len(a), len(b)))):
        print('  ref', a[j] if j < len(a) else None, '  ours', b[j] if j < len(b) else None)
    p = min(a[i][4], b[i][4])
    for q in range(p, p+3):
        best, L = matches_at(d, q)
        print('  brute @%d: L=%d off=%s' % (q, L, best.get(L)))
if __name__ == '__main__':
    d = open(sys.argv[2], 'rb').read()[:int(sys.argv[4])]
    show(d, int(sys.argv[3]))
