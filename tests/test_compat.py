"""Drop-in check: build/liblzo2.so.2 (plzo) vs the system liblzo2, same calls as ytool."""
import ctypes, glob, sys
ours = ctypes.CDLL('./build/liblzo2.so.2'); ref = ctypes.CDLL('liblzo2.so.2')
WRK = ctypes.create_string_buffer(1 << 21)
def comp(lib, fn, d, level=None):
    cap = len(d) + len(d)//8 + 256; dst = ctypes.create_string_buffer(cap); dl = ctypes.c_size_t(cap)
    f = getattr(lib, fn)
    ctypes.memset(WRK, 0, len(WRK))   # LZO 2.10 does not clear its dictionary (doc/COMPRESSOR-1B-1C.md)
    if level is None: r = f(d, ctypes.c_size_t(len(d)), dst, ctypes.byref(dl), WRK)
    else: r = f(d, ctypes.c_size_t(len(d)), dst, ctypes.byref(dl), WRK, None, ctypes.c_size_t(0), None, ctypes.c_int(level))
    return r, dst.raw[:dl.value]
def dec(lib, fn, c, n):
    dst = ctypes.create_string_buffer(n + 1); dl = ctypes.c_size_t(n)
    r = getattr(lib, fn)(c, ctypes.c_size_t(len(c)), dst, ctypes.byref(dl), None)
    return r, dst.raw[:dl.value]
files = sorted(glob.glob('/mnt/IA_LAB/agentes/plzo/corpus/*'))[::int(sys.argv[1]) if len(sys.argv) > 1 else 10]
tests = [('lzo1x_1_compress', None, 'lzo1x_decompress_safe'), ('lzo1x_1_11_compress', None, 'lzo1x_decompress_safe'),
         ('lzo1x_1_12_compress', None, 'lzo1x_decompress_safe'), ('lzo1x_1_15_compress', None, 'lzo1x_decompress_safe'),
         ('lzo1x_999_compress', None, 'lzo1x_decompress_safe')] + \
        [('lzo1x_999_compress_level', l, 'lzo1x_decompress_safe') for l in range(1, 10)] + \
        [('lzo1c_999_compress', None, 'lzo1c_decompress_safe'), ('lzo2a_999_compress', None, 'lzo2a_decompress_safe'),
         ('lzo1y_1_compress', None, 'lzo1y_decompress_safe'), ('lzo1y_999_compress', None, 'lzo1y_decompress_safe'),
         ('lzo1_compress', None, 'lzo1_decompress'), ('lzo1a_compress', None, 'lzo1a_decompress'), ('lzo1f_1_compress', None, 'lzo1f_decompress_safe'), ('lzo1f_999_compress', None, 'lzo1f_decompress_safe'),
         ('lzo1b_1_compress', None, 'lzo1b_decompress_safe'), ('lzo1b_999_compress', None, 'lzo1b_decompress_safe'), ('lzo1c_5_compress', None, 'lzo1c_decompress_safe'),
         ('lzo1_99_compress', None, 'lzo1_decompress'), ('lzo1a_99_compress', None, 'lzo1a_decompress')] + \
        [('lzo1%s_%d_compress' % (v, l), None, 'lzo1%s_decompress_safe' % v) for v in 'bc' for l in (6, 8, 9, 99)]
for fn, lv, dfn in tests:
    same = cross = 0
    for f in files:
        d = open(f, 'rb').read()[:200000]
        r1, a = comp(ref, fn, d, lv); r2, b = comp(ours, fn, d, lv)
        same += (r1 == r2 == 0 and a == b)
        ra, x = dec(ref, dfn, b, len(d)); rb, y = dec(ours, dfn, a, len(d))
        cross += (ra == rb == 0 and x == y == d)
    print('%-26s %-5s identical %3d/%d   cross-decode ok %3d/%d' % (fn, lv or '', same, len(files), cross, len(files)))
# the post-pass (lzop -7..-9): LZO1X/LZO1Y-999 output, then each library's *_optimize in place
# (dst is an output buffer: it is handed over full of 0xAA, and must come back
# holding the decompressed data)
for v in ('lzo1x', 'lzo1y'):
    same = 0
    for f in files:
        d = open(f, 'rb').read()[:200000]
        _, c = comp(ref, v + '_999_compress', d)
        outs = []
        for lib in (ref, ours):
            buf = ctypes.create_string_buffer(c, len(c)); tmp = ctypes.create_string_buffer(b'\xaa' * len(d), len(d) + 1); tl = ctypes.c_size_t(len(d))
            r = getattr(lib, v + '_optimize')(buf, ctypes.c_size_t(len(c)), tmp, ctypes.byref(tl), None)
            outs.append((r, buf.raw[:len(c)], tmp.raw[:tl.value]))
        same += (outs[0] == outs[1] and outs[0][0] == 0)
    print('%-26s %-5s identical %3d/%d' % (v + '_optimize', '', same, len(files)))
