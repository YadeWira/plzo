#!/usr/bin/env python3
"""Compressor fuzz: mutated and random inputs through plzo a (levels 1..9) and
lzop; each .lzo extracted by both tools; counts outputs that do not restore."""
import os, random, subprocess, tempfile, shutil, collections
from multiprocessing import Pool
R = os.environ['ROB']                      # a folder with orig/: the sample files
P = os.path.abspath(os.environ.get('PLZO', 'build/plzo'))
L = os.environ.get('LZOP_BIN', 'lzop')
ENV = dict(os.environ)
origs = [open(os.path.join(R, 'orig', f), 'rb').read() for f in sorted(os.listdir(os.path.join(R, 'orig')))]
def one(k):
    r = random.Random(k); kind = k % 4
    if kind == 0: d = bytes(r.randrange(256) for _ in range(r.randrange(0, 5000)))
    elif kind == 1: d = bytes([r.randrange(4)]) * r.randrange(0, 300000)
    else:
        d = bytearray(origs[k % len(origs)][:r.randrange(1, 300000)])
        for _ in range(r.randrange(1, 50)):
            if d: d[r.randrange(len(d))] = r.randrange(256)
        d = bytes(d)
    lv = 1 + k % 9
    t = tempfile.mkdtemp(dir=os.environ.get('TMPDIR', '/tmp')); res = []
    try:
        src = os.path.join(t, 'in'); open(src, 'wb').write(d)
        for tool in ('plzo', 'lzop'):
            z = os.path.join(t, tool + '.lzo')
            cmd = [P, 'a', '-q', '-%d' % lv, '-o', z, src] if tool == 'plzo' else [L, '-%d' % lv, '-q', '-o', z, src]
            p = subprocess.run(cmd, env=ENV, capture_output=True, timeout=120)
            if p.returncode < 0: res.append((tool, 'crash')); continue
            if p.returncode != 0: res.append((tool, 'refused')); continue
            ok = True
            for dec in ('plzo', 'lzop'):
                o = os.path.join(t, 'o_' + tool + dec)
                c = [P, 'x', '-q', '-o', o, z] if dec == 'plzo' else [L, '-d', '-q', '-o', o, z]
                q = subprocess.run(c, env=ENV, capture_output=True, timeout=120)
                if q.returncode != 0 or open(o, 'rb').read() != d: ok = False
            res.append((tool, 'restored' if ok else 'LOST'))
        return res
    finally:
        shutil.rmtree(t, ignore_errors=True)
with Pool(48) as pool:
    c = collections.Counter(x for rs in pool.map(one, range(1000)) for x in rs )
print(dict(c))
