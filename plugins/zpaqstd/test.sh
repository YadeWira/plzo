#!/bin/bash
# The plugin in a real zpaq-std, and its blocks in a zpaq without it.
#
#   ZPAQSTD_BIN=<zpaq-std executable> plugins/zpaqstd/test.sh <dir> [damaged, default 100]
#
# zpaq-std is copied to a scratch folder with build/zpaqstd/plzo.so in its
# codecs/ folder. For levels 1, 5 and 9: -mat (zpaq-std decodes every block
# with the plugin and with the ZPAQL decoder and compares), then extraction
# by zpaq-std (plugin) and, if `zpaq` (7.15) is on the PATH, by zpaq, which
# can only run the ZPAQL. Then -mae, and damaged archives: zpaq-std and zpaq
# must stop with an error or extract, never crash or hang (60 s each).
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
PLZO=$(cd "$HERE/../.." && pwd)
SRC=${1:?usage: plugins/zpaqstd/test.sh <dir> [damaged]}
NDMG=${2:-100}
: "${ZPAQSTD_BIN:?set ZPAQSTD_BIN to a zpaq-std executable}"
W=$(mktemp -d "${TMPDIR:-/tmp}/plzozs.XXXXXX")
trap 'rm -rf "$W"' EXIT
mkdir -p "$W/bin/codecs"
cp "$ZPAQSTD_BIN" "$W/bin/zpaq-std"
cp "$PLZO/build/zpaqstd/plzo.so" "$W/bin/codecs/"
Z="$W/bin/zpaq-std"
ZPAQ=$(command -v zpaq || true)
ABS=$(cd "$SRC" && pwd)

same() {   # $1: the extraction folder
  diff -r "$1$ABS" "$ABS" > /dev/null || { echo "FAIL: files differ ($1)"; exit 1; }
}
for lv in 1 5 9; do
  rm -rf "$W/a.zpaq" "$W/x"
  "$Z" a "$W/a.zpaq" "$ABS" -mat:plzo:lzo1x:$lv > "$W/log" 2>&1 || { cat "$W/log"; echo "FAIL: -mat level $lv"; exit 1; }
  nb=$(grep -c 'plugin decode .* OK; ZPAQL OK' "$W/log" || true)
  if grep -E 'WRONG|ZPAQL (error|ERR)' "$W/log"; then echo "FAIL: -mat level $lv"; exit 1; fi
  [ "$nb" -gt 0 ] || { cat "$W/log"; echo "FAIL: no block checked"; exit 1; }
  "$Z" x "$W/a.zpaq" -to "$W/x" > /dev/null 2>&1 || { echo "FAIL: zpaq-std x"; exit 1; }
  same "$W/x"; rm -rf "$W/x"
  msg="zpaq-std extracts"
  if [ -n "$ZPAQ" ]; then
    "$ZPAQ" x "$W/a.zpaq" -to "$W/x" > /dev/null 2>&1 || { echo "FAIL: zpaq x"; exit 1; }
    same "$W/x"; rm -rf "$W/x"
    msg="$msg, zpaq 7.15 extracts (ZPAQL)"
  fi
  echo "level $lv: $nb blocks, plugin and ZPAQL decode OK; $msg; $(stat -c %s "$W/a.zpaq") bytes"
done

rm -f "$W/a.zpaq"
"$Z" a "$W/a.zpaq" "$ABS" -mae:plzo:lzo1x:5 > /dev/null 2>&1 || { echo "FAIL: -mae"; exit 1; }
"$Z" x "$W/a.zpaq" -to "$W/x" > /dev/null 2>&1 || { echo "FAIL: zpaq-std x (-mae)"; exit 1; }
same "$W/x"; rm -rf "$W/x"
echo "-mae: OK"

# damaged archives: a small one (40 files up to 400 KB, 1 MB blocks)
mkdir -p "$W/small"
set +o pipefail
find "$ABS" -type f -size -400k -print0 | sort -z | head -z -n 40 | xargs -0 cp -t "$W/small"
set -o pipefail
rm -f "$W/a.zpaq"
"$Z" a "$W/a.zpaq" "$W/small" -mae:plzo:lzo1x:5 -m10 > /dev/null 2>&1 || "$Z" a "$W/a.zpaq" "$W/small" -mae:plzo:lzo1x:5 > /dev/null 2>&1
python3 - "$Z" "$ZPAQ" "$W/a.zpaq" "$W" "$NDMG" "$PLZO" <<'PYEOF'
import os, random, shutil, subprocess, sys
z, zpaq, src, w, n, plzo = sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4], int(sys.argv[5]), sys.argv[6]
data = open(src, 'rb').read()
r = random.Random(11)
counts = {}
for k in range(n):
    d = bytearray(data)
    if k % 4 == 3:
        d = d[:r.randrange(len(d))]
    else:
        for _ in range(1 if k % 4 == 0 else r.randrange(1, 9)):
            i = r.randrange(len(d))
            d[i] = d[i] ^ (1 << r.randrange(8)) if k % 4 == 0 else r.randrange(256)
    dmg = os.path.join(w, 'd.zpaq')
    open(dmg, 'wb').write(d)
    for name, cmd in (('zpaq-std', [z, 'x', dmg, '-to', os.path.join(w, 'dx'), '-force']),
                      ('zpaq', [zpaq, 'x', dmg, '-to', os.path.join(w, 'dx'), '-force'])):
        if not cmd[0]:
            continue
        try:
            rc = subprocess.run(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=60).returncode
        except subprocess.TimeoutExpired:
            rc = 'hang'
        shutil.rmtree(os.path.join(w, 'dx'), ignore_errors=True)
        if rc == 'hang' or rc < 0:
            shutil.copy(dmg, os.path.join(plzo, 'fail_zpaq_%04d.bin' % k))
            sys.exit('FAIL: %s on a damaged archive: %s (fail_zpaq_%04d.bin)' % (name, rc, k))
        counts[(name, rc)] = counts.get((name, rc), 0) + 1
print('damaged archives: %d, no crash or hang; exit codes %s' % (n, sorted(counts.items())))
PYEOF
