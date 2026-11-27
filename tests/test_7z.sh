#!/bin/bash
# The 7-Zip plugin in a real 7-Zip (Linux: 7z + 7z.so, which load the
# plugins in the Codecs folder next to 7z.so; the 7zz build has no plugin
# support). 7-Zip is copied to a scratch folder with build/plzo7z.so in its
# Codecs folder.
#
#   tests/test_7z.sh <dir of files> [damaged archives, default 300]
#
# Round trips at -mx 1, 5 and 9, solid and one file per folder, and damaged
# archives: each must give exit code 0 (the damage missed the data) or 2
# (an error), never a crash.
set -euo pipefail
PLZO=$(cd "$(dirname "$0")/.." && pwd)
SRC=${1:?usage: tests/test_7z.sh <dir> [damaged]}
NDMG=${2:-300}
SEVENZ_DIR=${SEVENZ_DIR:-/usr/lib/7zip}
W=$(mktemp -d "${TMPDIR:-/tmp}/plzo7z.XXXXXX")
trap 'rm -rf "$W"' EXIT
mkdir -p "$W/7z/Codecs"
cp "$SEVENZ_DIR/7z" "$SEVENZ_DIR/7z.so" "$W/7z/"
cp "$PLZO/build/plzo7z.so" "$W/7z/Codecs/"
Z="$W/7z/7z"
"$Z" i | grep '37F70 LZO1X' > /dev/null || { echo "FAIL: 7-Zip does not list LZO1X"; exit 1; }

n=0
for args in "-mx=1" "-mx=5" "-mx=9" "-mx=5 -ms=off" "-mx=5 -m0=LZO1X:c=64k -mmt=8"; do
  rm -rf "$W/a.7z" "$W/x"
  # shellcheck disable=SC2086
  "$Z" a -m0=LZO1X $args "$W/a.7z" "$SRC" > "$W/log" || { cat "$W/log"; echo "FAIL: 7z a $args"; exit 1; }
  "$Z" t "$W/a.7z" > "$W/log" || { cat "$W/log"; echo "FAIL: 7z t $args"; exit 1; }
  "$Z" x -o"$W/x" "$W/a.7z" > "$W/log" || { cat "$W/log"; echo "FAIL: 7z x $args"; exit 1; }
  diff -r "$W/x/$(basename "$SRC")" "$SRC" || { echo "FAIL: files differ ($args)"; exit 1; }
  echo "round trip $args: $(stat -c %s "$W/a.7z") bytes, OK"
  n=$((n + 1))
done

# damaged archives: bytes changed in the packed streams (between the 32-byte
# start header and the end header), and cut archives; made from the first
# files of the folder (40 files under 400 KB), one at a time
mkdir -p "$W/small"
set +o pipefail    # head ends the pipe early
find "$SRC" -type f -size -400k -print0 | sort -z | head -z -n 40 | xargs -0 cp -t "$W/small"
set -o pipefail
rm -f "$W/a.7z"
"$Z" a -m0=LZO1X -mx=5 -ms=off "$W/a.7z" "$W/small" > /dev/null
python3 - "$Z" "$W/a.7z" "$W/d.7z" "$NDMG" "$PLZO" <<'EOF'
import random, shutil, struct, subprocess, sys
z, src, dmg, n, plzo = sys.argv[1], sys.argv[2], sys.argv[3], int(sys.argv[4]), sys.argv[5]
data = open(src, 'rb').read()
packed = struct.unpack_from('<Q', data, 12)[0]
r = random.Random(7)
ok = err = 0
for k in range(n):
    d = bytearray(data)
    kind = k % 4
    if kind == 3:
        d = d[:r.randrange(32, len(d))]
    else:
        for _ in range(1 if kind == 0 else r.randrange(1, 9)):
            i = 32 + r.randrange(packed)
            d[i] = d[i] ^ (1 << r.randrange(8)) if kind == 0 else r.randrange(256)
    open(dmg, 'wb').write(d)
    rc = subprocess.run([z, 't', dmg], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode
    if rc == 0:
        ok += 1
    elif rc == 2:
        err += 1
    else:
        shutil.copy(dmg, '%s/fail_7z_%04d.bin' % (plzo, k))
        sys.exit('FAIL: 7z t on a damaged archive: exit code %d (fail_7z_%04d.bin)' % (rc, k))
print('damaged archives: %d (%d errors reported, %d with the damage outside the data), no crash' % (n, err, ok))
EOF
echo "7z: $n round trips OK"
