#!/bin/sh
# A built command, checked from outside: a, pc, rr and r on a fixed input, each
# extracted back; prints the SHA-256 of every file written, which must be the
# same on every platform.
#   scripts/release-check.sh PATH-TO-plzo
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
exe=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
w=$(mktemp -d); trap 'rm -rf "$w"' EXIT; cd "$w"
cat "$root/c/plzo_1x_999.c" "$root/doc/CLI.md" | tr -d '\r' > in
chmod 644 in
TZ=UTC touch -t 202601010000 in
"$exe" a -q in
for c in pc:plpc rr:plc r:plr; do
  cmd=${c%:*}; ext=${c#*:}
  "$exe" "$cmd" -q in.lzo
  "$exe" x -q -o back.lzo -f "in.lzo.$ext"
  cmp back.lzo in.lzo
done
"$exe" x -q -o back in.lzo
cmp back in
if command -v sha256sum >/dev/null; then sha256sum in.lzo in.lzo.plpc in.lzo.plc in.lzo.plr
else shasum -a 256 in.lzo in.lzo.plpc in.lzo.plc in.lzo.plr; fi | sed 's/ \*/  /'
