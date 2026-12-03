#!/usr/bin/env python3
"""Damaged .lzo through plzo x and lzop -d: bit flips, truncation, random bytes.
Each case: error (rc != 0, no output left) / error+left (rc != 0, a file left
under the output name) / silent (rc 0, wrong output) / same (rc 0, identical) /
crash (signal) / timeout (30 s)."""
import os, random, shutil, subprocess, sys, tempfile, collections
from multiprocessing import Pool
R = os.environ['ROB']                      # a folder with orig/: the sample files
PLZO = os.path.abspath(os.environ.get('PLZO', 'build/plzo'))
LZOP = os.environ.get('LZOP_BIN', 'lzop')
ENV = dict(os.environ)
files = sorted(os.listdir(os.path.join(R, 'orig')), key=lambda s: int(s[1:]))
orig = {f: open(os.path.join(R, 'orig', f), 'rb').read() for f in files}
lzo = {}
for f in files:
    lzo[f] = subprocess.run([LZOP, '-3', '-c', os.path.join(R, 'orig', f)], env=ENV, capture_output=True, check=True).stdout

def run(args):
    tool, f, data = args
    d = tempfile.mkdtemp(dir=os.environ.get('TMPDIR', '/tmp'))
    try:
        src = os.path.join(d, 'in.lzo'); out = os.path.join(d, 'out')
        open(src, 'wb').write(data)
        cmd = [PLZO, 'x', '-q', '-o', out, src] if tool == 'plzo' else [LZOP, '-d', '-q', '-o', out, src]
        try:
            p = subprocess.run(cmd, env=ENV, capture_output=True, timeout=30)
        except subprocess.TimeoutExpired:
            return tool, 'timeout'
        if p.returncode < 0:
            return tool, 'crash'
        left = os.path.exists(out)
        if p.returncode != 0:
            return tool, 'error+left' if left else 'error'
        got = open(out, 'rb').read() if left else b''
        return tool, 'same' if got == orig[f] else 'silent'
    finally:
        shutil.rmtree(d, ignore_errors=True)

def cases(kind, n, seed):
    r = random.Random(seed); out = []
    for k in range(n):
        f = files[k % len(files)]; d = bytearray(lzo[f])
        if kind == 'flip':
            i = r.randrange(len(d)); d[i] ^= 1 << r.randrange(8)
        elif kind == 'trunc':
            d = d[:r.randrange(len(d))]
        else:
            for _ in range(r.randrange(1, 17)):
                d[r.randrange(len(d))] = r.randrange(256)
        out.append((f, bytes(d)))
    return out

if __name__ == '__main__':
    kind, n = sys.argv[1], int(sys.argv[2])
    cs = cases(kind, n, {'flip': 1, 'trunc': 2, 'bytes': 3}[kind])
    jobs = [(t, f, d) for f, d in cs for t in ('plzo', 'lzop')]
    with Pool(48) as pool:
        res = pool.map(run, jobs, chunksize=8)
    c = collections.Counter(res)
    for t in ('plzo', 'lzop'):
        print(kind, n, t, {k: v for (tt, k), v in sorted(c.items()) if tt == t})
