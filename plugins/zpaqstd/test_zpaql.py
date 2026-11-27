#!/usr/bin/env python3
"""lzo1x.zpaql run by PJA's ZPAQL interpreter (tools/zpaql/zpaqlvm.py in
PJA's repository; ZPAQLVM=<that folder>), without zpaq:

    ZPAQLVM=.../pja/tools/zpaql python3 plugins/zpaqstd/test_zpaql.py [-fuzz N] file...

Each file (its first 64 KB) compressed by plzo (build/libplzo.so) at
LZO1X-1(15), LZO1X-1 and LZO1X-999 levels 7 and 9, decoded by the ZPAQL
program: the same bytes back. Then damaged and cut segments: the program
must end, with the ZPAQL error instruction or with some output that is
never longer than the size the segment declares."""
import ctypes, os, random, struct, sys

sys.path.insert(0, os.environ.get('ZPAQLVM', ''))
import zpaqlvm  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
lib = ctypes.CDLL(os.path.join(HERE, '..', '..', 'build', 'libplzo.so'))
cfg = open(os.path.join(HERE, 'lzo1x.zpaql')).read()


def compress(data, level):
    out = ctypes.create_string_buffer(len(data) + len(data) // 16 + 64 + 3)
    n = ctypes.c_size_t(len(out))
    wrk = ctypes.create_string_buffer(1 << 15)
    if level <= 6:
        r = lib.plzo_1x_1_compress_bits(data, ctypes.c_size_t(len(data)), out, ctypes.byref(n), wrk,
                                        13 if level == 1 else 14)
    else:
        r = lib.plzo_1x_999_compress_level(data, ctypes.c_size_t(len(data)), out, ctypes.byref(n), level)
    assert r == 0
    return out.raw[:n.value]


def run(seg):
    try:
        return zpaqlvm.run_config(cfg, seg, [])[0], None
    except RuntimeError as e:
        return None, str(e)


args = sys.argv[1:]
nfuzz = 100
if args[:1] == ['-fuzz']:
    nfuzz, args = int(args[1]), args[2:]
rng = random.Random(5)
trips = damaged = errors = 0
segs = []
for f in args:
    d = open(f, 'rb').read()[:65536]
    for lv in (1, 5, 7, 9):
        seg = struct.pack('<I', len(d)) + compress(d, lv)
        out, e = run(seg)
        if out != d:
            sys.exit('FAIL: %s level %d: %s' % (f, lv, e or 'other bytes'))
        trips += 1
    segs.append((len(d), seg))
for k in range(nfuzz):
    size, seg = segs[k % len(segs)]
    s = bytearray(seg)
    kind = k % 4
    if kind == 3:
        s = s[:rng.randrange(len(s))]
    else:
        for _ in range(1 if kind == 0 else rng.randrange(1, 6)):
            i = rng.randrange(4, len(s)) if len(s) > 4 else 0
            s[i] = s[i] ^ (1 << rng.randrange(8)) if kind != 1 else rng.randrange(256)
    out, e = run(bytes(s))
    if e:
        errors += 1
    elif len(out) > size:
        sys.exit('FAIL: damaged segment %d: %d bytes out, the size says %d' % (k, len(out), size))
    damaged += 1
print('ZPAQL: %d round trips, %d damaged segments (%d stopped with an error), program %d bytes'
      % (trips, damaged, errors, len(zpaqlvm.parse_config(cfg, [])[2])))
