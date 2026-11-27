import sys, ctypes, glob, itertools; sys.path.insert(0,'tools'); import oracle as o
lib = ctypes.CDLL(sys.argv[1]); lv = int(sys.argv[2])
files = sorted(glob.glob('/mnt/IA_LAB/agentes/plzo/corpus/text_*'))[:int(sys.argv[3])]
data = [open(f,'rb').read()[:30000] for f in files]
refs = [o.compress_level('lzo1x_999_compress_level', d, lv) for d in data]
def score(t, ml, g, ch):
    lib.plzo_999_set_level(lv, t, ml, g, ch); ok = 0
    for d, r in zip(data, refs):
        dst = ctypes.create_string_buffer(len(d)*2+100); dl = ctypes.c_size_t(0)
        lib.plzo_1x_999_compress_level(d, ctypes.c_size_t(len(d)), dst, ctypes.byref(dl), lv)
        ok += dst.raw[:dl.value] == r
    return ok
grid = eval(sys.argv[4])
res = sorted(((score(*c), c) for c in itertools.product(*grid)), reverse=True)
print(res[:8])
