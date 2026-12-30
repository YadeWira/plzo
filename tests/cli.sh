#!/bin/bash
# The plzo command, from the outside (after PJA's pas/tests/cli.sh, MIT):
# round trips, lzop compatibility, pc and .plpc (lzop files and squashfs images), rr and .plc, r and .plr, existing outputs, links, damage, a write
# cut short, every usage error; t, info, report and its privacy, bench,
# selftest, --stats and --json.
#
#   tests/cli.sh <plzo binary> <work directory>
# env: LZOP_BIN (the lzop 1.04 binary; its cells are skipped without it),
#      CORPUS (a directory of sample files), LZOP_SAMPLES (lzop files of
#      every variant; read only, copied first)
set -uo pipefail
PLZO=$(realpath "$1"); W=$(realpath -m "$2")
LZOP_BIN=${LZOP_BIN:-/mnt/IA_LAB/agentes/plzo/tools-bin/x/usr/bin/lzop}
CORPUS=${CORPUS:-/mnt/IA_LAB/agentes/plzo/corpus}
LZOP_SAMPLES=${LZOP_SAMPLES:-/mnt/OSR_D3/fileFormatSamples/fileFormatSamples/archive/lzopVariantes}
cells=0; failures=0
check() {   # check <description> <command...>: the command has to succeed
  local what=$1; shift
  cells=$((cells + 1))
  if "$@" > /dev/null 2>&1; then printf '  %-74s ok\n' "$what"
  else printf '  %-74s FAIL\n' "$what"; failures=$((failures + 1)); fi
}
rc() { "$@" > /dev/null 2>&1; echo $?; }
export PLZO LZOP_BIN W
export -f rc

rm -rf "$W"; mkdir -p "$W/in" "$W/s"
# corpus copies: up to 40 files under 2 MB, spread over the corpus
if [ -d "$CORPUS" ]; then
  find "$CORPUS" -maxdepth 1 -type f -size -2M | sort | awk 'NR % 10 == 1' | head -40 | while read -r f; do cp "$f" "$W/in/"; done
fi
# and the edges: empty, one byte, one block, a block and one, incompressible, text
: > "$W/in/empty"; printf x > "$W/in/one"
head -c 262144 /dev/zero | tr '\0' 'a' > "$W/in/block"
{ cat "$W/in/block"; printf b; } > "$W/in/block1"
head -c 300000 /dev/urandom > "$W/in/random"
for i in $(seq 1 3000); do echo "line $i of a text that repeats itself, more or less"; done > "$W/in/text.txt"
n=$(ls "$W/in" | wc -l)
check "samples: $n files" test "$n" -ge 6
HAVE_LZOP=0; [ -x "$LZOP_BIN" ] && HAVE_LZOP=1

echo "--- round trip of every sample"
check "a, all at once, into a directory" "$PLZO" a -q "$W"/in/* -o "$W/lzo/"
check "  one .lzo per input, named FILE.lzo" bash -c "[ \$(ls '$W/lzo' | wc -l) -eq $n ] && [ -e '$W/lzo/text.txt.lzo' ]"
check "x, all at once" "$PLZO" x -q "$W"/lzo/*.lzo -o "$W/out/"
same=0
for f in "$W"/in/*; do cmp -s "$f" "$W/out/$(basename "$f")" && same=$((same + 1)); done
check "  every file back byte for byte ($same of $n)" test "$same" -eq "$n"
check "every level and option back byte for byte (-1 -5 -7 -9 --crc32 --filter=3)" bash -c '
  for o in -1 -5 -7 -9 --crc32 --filter=3; do
    rm -rf "$W/lv" && "$PLZO" a -q $o "$W/in/text.txt" "$W/in/random" "$W/in/block1" -o "$W/lv/" &&
    "$PLZO" x -q "$W"/lv/*.lzo -o "$W/lv/x/" || exit 1
    for f in text.txt random block1; do cmp -s "$W/in/$f" "$W/lv/x/$f" || exit 1; done
  done'
check "the same .lzo with 1 thread and with 4" bash -c "
  '$PLZO' a -q -th 1 '$W'/in/* -o '$W/t1/' && '$PLZO' a -q --threads=4 '$W'/in/* -o '$W/t4/' &&
  for f in '$W'/t1/*; do cmp -s \"\$f\" '$W/t4/'\$(basename \"\$f\") || exit 1; done"
check "with -th 4 and several files, the lines follow the input order" bash -c "
  '$PLZO' a -th 4 '$W'/in/* -o '$W/ord/' | sed 's/ ->.*//' > '$W/ord.txt' &&
  ls -d '$W'/in/* > '$W/ord_in.txt' && cmp -s '$W/ord.txt' '$W/ord_in.txt'"
check "--no-verify: the very same .lzo" bash -c "
  '$PLZO' a -q --no-verify '$W'/in/* -o '$W/nv/' && for f in '$W'/lzo/*; do cmp -s \"\$f\" '$W/nv/'\$(basename \"\$f\") || exit 1; done"
check "-n: a and x write nothing, and say what they would" bash -c "
  '$PLZO' a -n '$W/in/text.txt' -o '$W/dry/' | grep -q 'text.txt.lzo' && [ ! -e '$W/dry' ] &&
  '$PLZO' x -n '$W/lzo/text.txt.lzo' -o '$W/dryx/' | grep -q 'text.txt' && [ ! -e '$W/dryx' ]"
check "a refuses a .lzo (rc 1), nothing written" bash -c "
  cp '$W/lzo/text.txt.lzo' '$W/s/again' && [ \$('$PLZO' a '$W/s/again' >/dev/null 2>&1; echo \$?) -eq 1 ] && [ ! -e '$W/s/again.lzo' ]"
check "x refuses what is not a .lzo (rc 1), nothing written" bash -c "
  cp '$W/in/text.txt' '$W/s/plain.lzo' && [ \$('$PLZO' x '$W/s/plain.lzo' 2>&1 >/dev/null | grep -c 'not a .lzo') -eq 1 ] &&
  [ ! -e '$W/s/plain' ]"
check "x: .tzo gives .tar, a name without .lzo the stored name" bash -c "
  cp '$W/lzo/text.txt.lzo' '$W/s/pack.tzo' && '$PLZO' x -q '$W/s/pack.tzo' && cmp -s '$W/in/text.txt' '$W/s/pack.tar' &&
  mkdir -p '$W/s/sn' && cp '$W/lzo/text.txt.lzo' '$W/s/sn/blob' && '$PLZO' x -q '$W/s/sn/blob' && cmp -s '$W/in/text.txt' '$W/s/sn/text.txt'"
check "x: no suffix and no stored name: rc 1 asking for -o; with -o it goes" bash -c "
  printf x > '$W/s/x1' && '$PLZO' a -q '$W/s/x1' && python3 -I - '$W/s/x1.lzo' '$W/s/noname' <<'EOF'
import sys
d = bytearray(open(sys.argv[1], 'rb').read())
# the header after the magic: name_len at 9+16+8, then the name and the checksum (adler32)
hs = 9; nl_at = hs + 2 + 2 + 2 + 1 + 1 + 4 + 4 + 4 + 4
nl = d[nl_at]
h = d[hs:nl_at] + b'\0'
def adler(b):
    a, s = 1, 0
    for c in b: a = (a + c) % 65521; s = (s + a) % 65521
    return (s << 16) | a
o = d[:hs] + h + adler(h).to_bytes(4, 'big') + d[nl_at + 1 + nl + 4:]
open(sys.argv[2], 'wb').write(o)
EOF
  [ \$('$PLZO' x '$W/s/noname' 2>&1 >/dev/null | grep -c 'give -o') -eq 1 ] &&
  '$PLZO' x -q '$W/s/noname' -o '$W/s/named' && cmp -s '$W/s/x1' '$W/s/named'"

if [ "$HAVE_LZOP" = 1 ]; then
  echo "--- lzop 1.04 compatibility"
  check "a writes what lzop writes, byte for byte (-1 -3 -7 -9 --crc32 --filter=4)" bash -c '
    mkdir -p "$W/lz" && cp "$W/in/text.txt" "$W/in/random" "$W/in/block1" "$W/in/empty" "$W/lz/" && chmod 640 "$W/lz/text.txt"
    for o in -1 -3 -7 -9 --crc32 --filter=4; do
      for f in text.txt random block1 empty; do
        rm -f "$W/lz/ref.lzo" "$W/lz/$f.lzo"
        "$LZOP_BIN" $o -o "$W/lz/ref.lzo" "$W/lz/$f" && "$PLZO" a -q $o "$W/lz/$f" && cmp -s "$W/lz/ref.lzo" "$W/lz/$f.lzo" || exit 1
      done
    done'
  check "  every corpus copy at -3: byte for byte as lzop" bash -c '
    mkdir -p "$W/lzc" && for f in "$W"/in/*; do
      b=$(basename "$f"); "$LZOP_BIN" -o "$W/lzc/$b.ref" "$f" && "$PLZO" a -q "$f" -o "$W/lzc/" && cmp -s "$W/lzc/$b.ref" "$W/lzc/$b.lzo" || exit 1
    done'
  check "lzop -t accepts every .lzo plzo wrote, and lzop -d gives the input back" bash -c '
    for f in "$W"/lzo/*.lzo; do b=$(basename "$f" .lzo); "$LZOP_BIN" -qt "$f" && "$LZOP_BIN" -dc "$f" | cmp -s - "$W/in/$b" || exit 1; done'
  check "x gives back the original's time and permissions, as lzop -d does" bash -c "
    mkdir -p '$W/mt' && cp '$W/in/text.txt' '$W/mt/m.txt' && chmod 604 '$W/mt/m.txt' && touch -d '2001-02-03 04:05:06' '$W/mt/m.txt' &&
    '$PLZO' a -q '$W/mt/m.txt' && mkdir '$W/mt/x' && '$PLZO' x -q '$W/mt/m.txt.lzo' -o '$W/mt/x/' &&
    [ \"\$(stat -c '%a %Y' '$W/mt/m.txt')\" = \"\$(stat -c '%a %Y' '$W/mt/x/m.txt')\" ]"
fi
if [ -d "$LZOP_SAMPLES" ]; then
  echo "--- lzop's own files, every variant (copies)"
  mkdir -p "$W/v"; cp "$LZOP_SAMPLES"/*.lzo "$LZOP_SAMPLES"/*.tzo "$W/v/" 2>/dev/null
  nv=$(ls "$W"/v/*.?zo | wc -l)
  check "t: all $nv verify" "$PLZO" t -q "$W"/v/*.lzo "$W"/v/*.tzo
  if [ "$HAVE_LZOP" = 1 ]; then
    check "x: every one gives what lzop -d gives (.tzo as .tar)" bash -c '
      "$PLZO" x -q "$W"/v/*.lzo "$W"/v/*.tzo -o "$W/vx/" || exit 1
      for f in "$W"/v/*.lzo; do b=$(basename "$f" .lzo); "$LZOP_BIN" -dc "$f" | cmp -s - "$W/vx/$b" || exit 1; done
      for f in "$W"/v/*.tzo; do b=$(basename "$f" .tzo); "$LZOP_BIN" -dc "$f" | cmp -s - "$W/vx/$b.tar" || exit 1; done'
  fi
  check "a file without checksums (lzop -F): t says there was none to verify" bash -c "
    f=\$(ls '$W'/v/*filter_nocheck*.lzo | head -1) && '$PLZO' t \"\$f\" | grep -q 'no checksum to verify'"
  check "list: each one's original size, method and checks" bash -c "
    '$PLZO' list '$W'/v/*.n9.lzo | grep -q 'LZO1X-999 -9' && '$PLZO' list '$W'/v/*.crc32.lzo | grep -q crc32"
fi

echo "--- existing outputs, links, shared names"
mkdir -p "$W/e"; cp "$W/in/text.txt" "$W/e/a.txt"; echo keep > "$W/e/a.txt.lzo"
check "a over an existing output: rc 1, untouched" bash -c "
  [ \$('$PLZO' a '$W/e/a.txt' >/dev/null 2>&1; echo \$?) -eq 1 ] && [ \"\$(cat '$W/e/a.txt.lzo')\" = keep ]"
check "  with -f: replaced, and it extracts" bash -c "
  '$PLZO' a -q -f '$W/e/a.txt' && '$PLZO' t -q '$W/e/a.txt.lzo'"
check "x over an existing output: rc 1, untouched; with -f replaced" bash -c "
  mkdir -p '$W/e/x' && echo keep > '$W/e/x/a.txt' &&
  [ \$('$PLZO' x '$W/e/a.txt.lzo' -o '$W/e/x/' >/dev/null 2>&1; echo \$?) -eq 1 ] && [ \"\$(cat '$W/e/x/a.txt')\" = keep ] &&
  '$PLZO' x -q -f '$W/e/a.txt.lzo' -o '$W/e/x/' && cmp -s '$W/e/a.txt' '$W/e/x/a.txt'"
check "a -f x -o x: rc 1, is the input itself, x untouched" bash -c "
  cp '$W/e/a.txt' '$W/e/self' && [ \$('$PLZO' a -f '$W/e/self' -o '$W/e/self' 2>&1 >/dev/null | grep -c 'is the input itself') -eq 1 ] &&
  [ \$(rc '$PLZO' a -f '$W/e/self' -o '$W/e/self') -eq 1 ] && cmp -s '$W/e/a.txt' '$W/e/self'"
check "x -f x.lzo -o x.lzo: rc 1, is the input itself, the .lzo untouched" bash -c "
  cp '$W/e/a.txt.lzo' '$W/e/s.lzo' && cp '$W/e/s.lzo' '$W/e/s.ref' &&
  [ \$('$PLZO' x -f '$W/e/s.lzo' -o '$W/e/s.lzo' 2>&1 >/dev/null | grep -c 'is the input itself') -eq 1 ] && cmp -s '$W/e/s.lzo' '$W/e/s.ref'"
check "an output name that is a link to the input, with -f: refused, input untouched" bash -c "
  ln -sf self '$W/e/lnk' && [ \$('$PLZO' a -f '$W/e/self' -o '$W/e/lnk' 2>&1 >/dev/null | grep -c 'a link to it') -eq 1 ] &&
  cmp -s '$W/e/a.txt' '$W/e/self' && [ -L '$W/e/lnk' ]"
check "a dangling link at the output name: refused without -f; -f replaces the link, not its target" bash -c "
  ln -sf '$W/e/target' '$W/e/b.txt.lzo' && cp '$W/e/a.txt' '$W/e/b.txt' &&
  [ \$(rc '$PLZO' a '$W/e/b.txt') -eq 1 ] && [ -L '$W/e/b.txt.lzo' ] && [ ! -e '$W/e/target' ] &&
  '$PLZO' a -q -f '$W/e/b.txt' && [ ! -L '$W/e/b.txt.lzo' ] && [ ! -e '$W/e/target' ] && '$PLZO' t -q '$W/e/b.txt.lzo'"
check "two inputs, one output (--output-dir): the second fails naming the first" bash -c "
  mkdir -p '$W/e/d1' '$W/e/d2' && cp '$W/in/text.txt' '$W/e/d1/p' && cp '$W/in/random' '$W/e/d2/p' &&
  ! '$PLZO' a -q '$W/e/d1/p' '$W/e/d2/p' --output-dir='$W/e/od' 2> '$W/e/err.txt' &&
  grep -q 'also the output of' '$W/e/err.txt' && '$PLZO' x -q '$W/e/od/p.lzo' -o '$W/e/odx/' && cmp -s '$W/e/d1/p' '$W/e/odx/p'"
check "  the same file twice: the second fails, with -f too" bash -c "
  ! '$PLZO' a -q -f '$W/e/d1/p' '$W/e/d1/p' --output-dir='$W/e/od2' 2>/dev/null && [ -e '$W/e/od2/p.lzo' ]"
check "an output that is another input of the run: refused" bash -c "
  cp '$W/e/a.txt.lzo' '$W/e/q.lzo' && cp '$W/e/a.txt' '$W/e/q' &&
  ! '$PLZO' a -q -f '$W/e/q' '$W/e/q.lzo' 2> '$W/e/err2.txt' && grep -q 'also an input of this run' '$W/e/err2.txt'"
check "x: two .lzo of the same name into one directory: the second fails" bash -c "
  mkdir -p '$W/e/y1' '$W/e/y2' && cp '$W/e/a.txt.lzo' '$W/e/y1/' && cp '$W/e/a.txt.lzo' '$W/e/y2/' &&
  ! '$PLZO' x -q '$W/e/y1/a.txt.lzo' '$W/e/y2/a.txt.lzo' -o '$W/e/yo/' 2>/dev/null && cmp -s '$W/e/a.txt' '$W/e/yo/a.txt'"
check "-n on an existing output fails as the real run would" bash -c "[ \$(rc '$PLZO' a -n '$W/e/a.txt') -eq 1 ]"

echo "--- damage"
mkdir -p "$W/d"; cp "$W/lzo/text.txt.lzo" "$W/d/t.txt.lzo"
sz=$(stat -c %s "$W/d/t.txt.lzo")
python3 -I -c "
import sys; d = bytearray(open(sys.argv[1], 'rb').read()); d[len(d) // 2] ^= 8; open(sys.argv[2], 'wb').write(d)" "$W/d/t.txt.lzo" "$W/d/bad.txt.lzo"
head -c $((sz - 100)) "$W/d/t.txt.lzo" > "$W/d/cut.txt.lzo"
python3 -I -c "
import sys; d = bytearray(open(sys.argv[1], 'rb').read()); d[20] ^= 1; open(sys.argv[2], 'wb').write(d)" "$W/d/t.txt.lzo" "$W/d/hdr.txt.lzo"
check "one bit in the data: x rc 1, nothing written" bash -c "[ \$(rc '$PLZO' x '$W/d/bad.txt.lzo') -eq 1 ] && [ ! -e '$W/d/bad.txt' ]"
check "  t says FAILED: checksum error, rc 1" bash -c "'$PLZO' t '$W/d/bad.txt.lzo' 2>&1 | grep -q 'FAILED: checksum error'; [ \$(rc '$PLZO' t '$W/d/bad.txt.lzo') -eq 1 ]"
check "  --keep-corrupt: kept as NAME.corrupt, rc 1, never under its name" bash -c "
  [ \$(rc '$PLZO' x --keep-corrupt '$W/d/bad.txt.lzo') -eq 1 ] && [ -e '$W/d/bad.txt.corrupt' ] && [ ! -e '$W/d/bad.txt' ]"
check "  again: NAME.corrupt.1" bash -c "[ \$(rc '$PLZO' x --keep-corrupt '$W/d/bad.txt.lzo') -eq 1 ] && [ -e '$W/d/bad.txt.corrupt.1' ]"
check "cut short: rc 1 (unexpected end of file), nothing written" bash -c "
  '$PLZO' x '$W/d/cut.txt.lzo' 2>&1 | grep -q 'unexpected end of file' ; [ ! -e '$W/d/cut.txt' ]"
check "  --keep-corrupt keeps what came before the cut" bash -c "
  [ \$(rc '$PLZO' x --keep-corrupt '$W/d/cut.txt.lzo') -eq 1 ] && [ -e '$W/d/cut.txt.corrupt' ] && [ ! -e '$W/d/cut.txt' ] &&
  cmp -s '$W/d/cut.txt.corrupt' <(head -c \$(stat -c %s '$W/d/cut.txt.corrupt') '$W/in/text.txt')"
check "a header bit: rc 1, says header corrupted" bash -c "
  '$PLZO' x '$W/d/hdr.txt.lzo' 2>&1 | grep -q 'header corrupted' && [ \$(rc '$PLZO' x '$W/d/hdr.txt.lzo') -eq 1 ] && [ ! -e '$W/d/hdr.txt' ]"
check "--max-output below the original: x and t rc 1 before decoding, nothing written" bash -c "
  [ \$(rc '$PLZO' x --max-output=1K '$W/d/t.txt.lzo') -eq 1 ] && [ ! -e '$W/d/t.txt' ] &&
  '$PLZO' t --max-output=1K '$W/d/t.txt.lzo' 2>&1 | grep -q 'larger than --max-output'"
check "  --max-output=0 (no limit) and one that fits: it goes" bash -c "
  '$PLZO' t -q --max-output=0 '$W/d/t.txt.lzo' && '$PLZO' x -q --max-output=1M '$W/d/t.txt.lzo' && cmp -s '$W/d/t.txt' '$W/in/text.txt'"
check "zeros after the end: ignored; other trailing bytes: a warning, rc 0" bash -c "
  { cat '$W/d/t.txt.lzo'; head -c 100 /dev/zero; } > '$W/d/z.lzo' && [ -z \"\$('$PLZO' t -q '$W/d/z.lzo' 2>&1)\" ] &&
  { cat '$W/d/t.txt.lzo'; printf junk; } > '$W/d/j.lzo' && '$PLZO' t -q '$W/d/j.lzo' 2>&1 | grep -q 'warning'"
check "two members (cat a.lzo b.lzo): joined, with a warning" bash -c "
  cat '$W/lzo/text.txt.lzo' '$W/lzo/one.lzo' > '$W/d/two.lzo' && '$PLZO' x -q '$W/d/two.lzo' 2>&1 | grep -q 'several members' &&
  cat '$W/in/text.txt' '$W/in/one' | cmp -s - '$W/d/two'"

echo "--- interrupted runs"
# text at -9 (LZO1X-999): several seconds to compress
for i in $(seq 1 100); do cat "$W/in/text.txt"; done > "$W/s/big"
for sig in INT TERM HUP; do
  case $sig in INT) want=130;; TERM) want=143;; HUP) want=129;; esac
  check "SIG$sig in the middle of a write: exit $want, no temporary, no output" bash -c "
    set -m; rm -f '$W/s/big.lzo'; '$PLZO' a -9 '$W/s/big' & p=\$!; sleep 0.7; kill -$sig \$p; wait \$p; r=\$?
    [ \$r -eq $want ] && [ ! -e '$W/s/big.lzo' ] && [ -z \"\$(ls -A '$W/s' | grep plzo-tmp)\" ]"
done
# SIGPIPE: run plzo with the signal at its default (CI runners may start us with
# it ignored, and an ignored signal stays ignored, as CLI.md says); enough files
# that the output outgrows a pipe's buffer
check "a closed pipe (SIGPIPE): exit 141" bash -c "
  set --; for i in \$(seq 1 3000); do set -- \"\$@\" '$W/in/text.txt'; done; env --default-signal=PIPE '$PLZO' info \"\$@\" | head -c 1 > /dev/null; [ \${PIPESTATUS[0]} -eq 141 ]"
check "a temporary left by a killed run is named, and --clean-temps deletes it" bash -c "
  mkdir -p '$W/lt' && cp '$W/in/text.txt' '$W/lt/' && : > '$W/lt/.plzo-tmp-999999-0' && touch -d '2 hours ago' '$W/lt/.plzo-tmp-999999-0' &&
  '$PLZO' a -q '$W/lt/text.txt' 2>&1 | grep -q 'found 1 leftover temporary' && [ -e '$W/lt/.plzo-tmp-999999-0' ] &&
  '$PLZO' a -q -f --clean-temps '$W/lt/text.txt' 2>&1 | grep -q 'deleted 1 leftover' && [ ! -e '$W/lt/.plzo-tmp-999999-0' ]"
check "  a young one, or one of a live process, is left alone" bash -c "
  : > '$W/lt/.plzo-tmp-999998-0' && : > '$W/lt/.plzo-tmp-'\$\$'-1' && touch -d '2 hours ago' '$W/lt/.plzo-tmp-'\$\$'-1' &&
  '$PLZO' a -q -f --clean-temps '$W/lt/text.txt' && [ -e '$W/lt/.plzo-tmp-999998-0' ] && [ -e '$W/lt/.plzo-tmp-'\$\$'-1' ]"
check "--threads 2 and --filter 3 with a space: the same .lzo as with =" bash -c "'$PLZO' a -q --threads 2 --filter 3 '$W/in/text.txt' -o '$W/s/sp.lzo' && '$PLZO' a -q --threads=2 --filter=3 '$W/in/text.txt' -o '$W/s/eq.lzo' && cmp -s '$W/s/sp.lzo' '$W/s/eq.lzo'"
check "--no-sync: the same .lzo" bash -c "'$PLZO' a -q --no-sync '$W/in/text.txt' -o '$W/s/ns.lzo' && cmp -s '$W/s/ns.lzo' '$W/lzo/text.txt.lzo'"
check "PLZO_SYNC_INLINE=1 (no committer): the same .lzo files" bash -c "
  PLZO_SYNC_INLINE=1 '$PLZO' a -q '$W'/in/* -o '$W/inl/' && for f in '$W'/lzo/*; do cmp -s \"\$f\" '$W/inl/'\$(basename \"\$f\") || exit 1; done"

echo "--- pc and .plpc"
mkdir -p "$W/pc"
check "r on every level and option: x gives back the very same .lzo" bash -c '
  for o in -1 -3 -7 -9 --crc32 --filter=3; do
    rm -rf "$W/pc/lv" && "$PLZO" a -q $o "$W/in/text.txt" "$W/in/block1" -o "$W/pc/lv/" &&
    "$PLZO" pc -q "$W"/pc/lv/*.lzo && mkdir "$W/pc/lv/x" &&
    "$PLZO" x -q "$W"/pc/lv/*.plpc -o "$W/pc/lv/x/" || exit 1
    for f in text.txt block1; do cmp -s "$W/pc/lv/$f.lzo" "$W/pc/lv/x/$f.lzo" || exit 1; done
  done'
check "  pc says how many blocks it undid; x on the .plpc names x.lzo" bash -c "
  cp '$W/lzo/text.txt.lzo' '$W/pc/' && '$PLZO' pc '$W/pc/text.txt.lzo' | grep -q '1 of 1 block(s) undone' &&
  mv '$W/pc/text.txt.lzo' '$W/pc/orig.lzo' && '$PLZO' x -q '$W/pc/text.txt.lzo.plpc' && cmp -s '$W/pc/text.txt.lzo' '$W/pc/orig.lzo'"
check "  t, list and info read a .plpc" bash -c "
  '$PLZO' t '$W/pc/text.txt.lzo.plpc' | grep -q 'BLAKE3 verified' && '$PLZO' list '$W/pc/text.txt.lzo.plpc' | grep -q 'block(s) undone' &&
  '$PLZO' info '$W/pc/text.txt.lzo.plpc' | grep -q 'format: plpc'"
check "  --no-verify and -th 4: the same .plpc" bash -c "
  '$PLZO' pc -q --no-verify -th 4 '$W/pc/orig.lzo' -o '$W/pc/nv.plpc' && '$PLZO' pc -q '$W/pc/orig.lzo' -o '$W/pc/v.plpc' && cmp -s '$W/pc/nv.plpc' '$W/pc/v.plpc'"
check "  --json: blocks, blocks_undone, lzo_size, plpc_size" bash -c "
  '$PLZO' pc -n --json '$W/pc/orig.lzo' | head -1 | python3 -I -c 'import json,sys; o=json.load(sys.stdin); assert o[\"blocks_undone\"]==o[\"blocks\"]==1 and o[\"lzo_size\"]>0 and o[\"plpc_size\"]>o[\"lzo_size\"] and o[\"ok\"]'"
check "pc refuses what is not a .lzo, a .plpc, and an existing output: rc 1" bash -c "
  [ \$(rc '$PLZO' pc '$W/in/text.txt') -eq 1 ] && [ ! -e '$W/in/text.txt.plpc' ] &&
  [ \$(rc '$PLZO' pc '$W/pc/text.txt.lzo.plpc') -eq 1 ] && [ \$(rc '$PLZO' pc '$W/pc/orig.lzo' -o '$W/pc/v.plpc') -eq 1 ]"
check "r on stored blocks only (incompressible): rc 1, says so, nothing written" bash -c "
  '$PLZO' pc '$W/lzo/random.lzo' -o '$W/pc/rnd.plpc' 2>&1 | grep -q 'stored as it is' && [ ! -e '$W/pc/rnd.plpc' ]"
python3 -I -c "
import sys; d = bytearray(open(sys.argv[1], 'rb').read()); d[len(d) // 2] ^= 8; open(sys.argv[2], 'wb').write(d)" "$W/pc/v.plpc" "$W/pc/bad.lzo.plpc"
head -c 3000 "$W/pc/v.plpc" > "$W/pc/cut.lzo.plpc"
check "a damaged .plpc: x rc 1, nothing written; t FAILED" bash -c "
  [ \$(rc '$PLZO' x '$W/pc/bad.lzo.plpc') -eq 1 ] && [ ! -e '$W/pc/bad.lzo' ] && '$PLZO' t '$W/pc/bad.lzo.plpc' 2>&1 | grep -q FAILED"
check "  cut short: says where, nothing written" bash -c "
  '$PLZO' x '$W/pc/cut.lzo.plpc' 2>&1 | grep -q 'cut short' && [ ! -e '$W/pc/cut.lzo' ]"
check "  --max-output below the .lzo: rc 1 before rebuilding" bash -c "
  '$PLZO' t --max-output=1K '$W/pc/v.plpc' 2>&1 | grep -q 'larger than --max-output'"
if [ "$HAVE_LZOP" = 1 ]; then
  check "lzop 1.04's own files (-1 -3 -7 -9): pc and x give them back" bash -c "
    for l in 1 3 7 9; do '$LZOP_BIN' -q -\$l -f -o '$W/pc/lz\$l.lzo' '$W/in/text.txt' && '$PLZO' pc -q -f '$W/pc/lz\$l.lzo' &&
      '$PLZO' x -q -f '$W/pc/lz\$l.lzo.plpc' -o '$W/pc/back\$l.lzo' && cmp -s '$W/pc/lz\$l.lzo' '$W/pc/back\$l.lzo' || exit 1; done"
fi

echo "--- rr and .plc"
mkdir -p "$W/rr"
if [[ "$("$PLZO" --version)" == *"lz6: 2"* ]]; then
check "pc on levels 1, 5, 13 and 15 and lzop -1/-9 files: x gives back the very same .lzo" bash -c '
  for o in -1 -9; do
    rm -rf "$W/rr/lv" && "$PLZO" a -q $o "$W/in/text.txt" "$W/in/block1" -o "$W/rr/lv/" || exit 1
    for l in -1 -5 -13 -15; do
      "$PLZO" rr -q -f $l "$W"/rr/lv/*.lzo && rm -rf "$W/rr/lv/x" && mkdir "$W/rr/lv/x" &&
      "$PLZO" x -q "$W"/rr/lv/*.plc -o "$W/rr/lv/x/" || exit 1
      for f in text.txt block1; do cmp -s "$W/rr/lv/$f.lzo" "$W/rr/lv/x/$f.lzo" || exit 1; done
    done
  done'
check "  rr says the ratio and the blocks undone; x on the .plc names x.lzo" bash -c "
  cp '$W/lzo/text.txt.lzo' '$W/rr/' && '$PLZO' rr '$W/rr/text.txt.lzo' | grep -q '%, 1 of 1 block(s) undone' &&
  mv '$W/rr/text.txt.lzo' '$W/rr/orig.lzo' && '$PLZO' x -q '$W/rr/text.txt.lzo.plc' && cmp -s '$W/rr/text.txt.lzo' '$W/rr/orig.lzo'"
check "  the .plc is smaller than the .lzo and its .plpc" bash -c "
  '$PLZO' pc -q '$W/rr/orig.lzo' -o '$W/rr/orig.plpc' &&
  [ \$(stat -c%s '$W/rr/text.txt.lzo.plc') -lt \$(stat -c%s '$W/rr/orig.lzo') ] &&
  [ \$(stat -c%s '$W/rr/text.txt.lzo.plc') -lt \$(stat -c%s '$W/rr/orig.plpc') ]"
check "  t, list and info read a .plc" bash -c "
  '$PLZO' t '$W/rr/text.txt.lzo.plc' | grep -q 'BLAKE3 verified' && '$PLZO' list '$W/rr/text.txt.lzo.plc' | grep -q '(lz6 -9)' &&
  '$PLZO' info '$W/rr/text.txt.lzo.plc' | grep -q 'format: plc'"
check "  --no-verify and -th 4: the same .plc" bash -c "
  '$PLZO' rr -q --no-verify -th 4 '$W/rr/orig.lzo' -o '$W/rr/nv.plc' && '$PLZO' rr -q '$W/rr/orig.lzo' -o '$W/rr/v.plc' && cmp -s '$W/rr/nv.plc' '$W/rr/v.plc'"
check "  --json: blocks_undone, lzo_size, plc_size, level" bash -c "
  '$PLZO' rr -n --json -3 '$W/rr/orig.lzo' | head -1 | python3 -I -c 'import json,sys; o=json.load(sys.stdin); assert o[\"blocks_undone\"]==1 and o[\"plc_size\"]<o[\"lzo_size\"] and o[\"level\"]==3 and o[\"ok\"]'"
check "rr refuses what is not a .lzo, a .plpc, a .plc, and an existing output: rc 1" bash -c "
  [ \$(rc '$PLZO' rr '$W/in/text.txt') -eq 1 ] && [ ! -e '$W/in/text.txt.plc' ] &&
  [ \$(rc '$PLZO' rr '$W/rr/orig.plpc') -eq 1 ] && [ \$(rc '$PLZO' rr '$W/rr/v.plc') -eq 1 ] &&
  [ \$(rc '$PLZO' rr '$W/rr/orig.lzo' -o '$W/rr/v.plc') -eq 1 ]"
python3 -I -c "
import sys; d = bytearray(open(sys.argv[1], 'rb').read()); d[len(d) // 2] ^= 8; open(sys.argv[2], 'wb').write(d)" "$W/rr/v.plc" "$W/rr/bad.lzo.plc"
head -c 300 "$W/rr/v.plc" > "$W/rr/cut.lzo.plc"
{ cat "$W/rr/v.plc"; printf x; } > "$W/rr/more.lzo.plc"
check "a damaged .plc: x rc 1, nothing written; t FAILED" bash -c "
  [ \$(rc '$PLZO' x '$W/rr/bad.lzo.plc') -eq 1 ] && [ ! -e '$W/rr/bad.lzo' ] && '$PLZO' t '$W/rr/bad.lzo.plc' 2>&1 | grep -q FAILED"
check "  cut short, or bytes after its end: rc 1, nothing written" bash -c "
  '$PLZO' x '$W/rr/cut.lzo.plc' 2>&1 | grep -q 'cut short' && [ ! -e '$W/rr/cut.lzo' ] &&
  '$PLZO' x '$W/rr/more.lzo.plc' 2>&1 | grep -q 'bytes after' && [ ! -e '$W/rr/more.lzo' ]"
check "  --max-output below the .lzo: rc 1 before rebuilding" bash -c "
  '$PLZO' t --max-output=1K '$W/rr/v.plc' 2>&1 | grep -q 'larger than --max-output'"
python3 -I -c "
import sys; d = open(sys.argv[1], 'rb').read(); open(sys.argv[2], 'wb').write(d[:12] + bytes([0x50, 0x2a, 0x4d, 0x18, 0, 0, 0, 0]))" "$W/rr/v.plc" "$W/rr/skip.lzo.plc"
check "  an lz6 frame with nothing in it (skippable): rc 1, says so" bash -c "
  '$PLZO' t '$W/rr/skip.lzo.plc' 2>&1 | grep -q 'holds nothing'"
check "short of memory (ulimit -v): rr and t say out of memory, rc 1 (not a bug)" bash -c "
  out=\$( (ulimit -v 150000; '$PLZO' rr -9 -f '$W/rr/orig.lzo' -o '$W/rr/oom.plc') 2>&1 ); [ \$? -eq 1 ] && [[ \$out == *'out of memory'* ]] &&
  [ ! -e '$W/rr/oom.plc' ] && out=\$( (ulimit -v 90000; '$PLZO' t '$W/rr/v.plc') 2>&1 ); [ \$? -eq 1 ] && [[ \$out == *'out of memory'* ]]"
else
  echo "  (this build has no lz6: rr skipped)"
fi

echo "--- r and .plr"
mkdir -p "$W/r"
if [[ "$("$PLZO" --version)" == *"cm: lzocm"* ]]; then
check "r at levels 1 to 5 on lzop -1/-3/-9 files: x gives back the very same .lzo" bash -c '
  for o in -1 -3 -9; do
    rm -rf "$W/r/lv" && "$PLZO" a -q $o "$W/in/text.txt" "$W/in/block1" -o "$W/r/lv/" || exit 1
    for l in -1 -2 -3 -4 -5; do
      "$PLZO" r -q -f $l "$W"/r/lv/*.lzo && rm -rf "$W/r/lv/x" && mkdir "$W/r/lv/x" &&
      "$PLZO" x -q "$W"/r/lv/*.plr -o "$W/r/lv/x/" || exit 1
      for f in text.txt block1; do cmp -s "$W/r/lv/$f.lzo" "$W/r/lv/x/$f.lzo" || exit 1; done
    done
  done'
if [ "$HAVE_LZOP" = 1 ]; then
  check "  lzop 1.04's own files (-1 -3 -9), and one of stored blocks: r and x give them back" bash -c "
    for l in 1 3 9; do '$LZOP_BIN' -q -\$l -f -o '$W/r/lz\$l.lzo' '$W/in/text.txt' && '$PLZO' r -q -f -1 '$W/r/lz\$l.lzo' &&
      '$PLZO' x -q -f '$W/r/lz\$l.lzo.plr' -o '$W/r/back\$l.lzo' && cmp -s '$W/r/lz\$l.lzo' '$W/r/back\$l.lzo' || exit 1; done &&
    '$PLZO' r -q -f -1 '$W/lzo/random.lzo' -o '$W/r/rnd.plr' && '$PLZO' x -q -f '$W/r/rnd.plr' -o '$W/r/rnd.lzo' && cmp -s '$W/r/rnd.lzo' '$W/lzo/random.lzo'"
fi
check "  r says the sizes and the ratio; x on the .plr names x.lzo" bash -c "
  cp '$W/lzo/text.txt.lzo' '$W/r/' && '$PLZO' r -1 '$W/r/text.txt.lzo' | grep -q 'text.txt.lzo.plr .*%' &&
  mv '$W/r/text.txt.lzo' '$W/r/orig.lzo' && '$PLZO' x -q '$W/r/text.txt.lzo.plr' && cmp -s '$W/r/text.txt.lzo' '$W/r/orig.lzo'"
check "  the .plr is smaller than the .lzo; its header: magic, version 0, method 1, the level, sizes" bash -c "
  [ \$(stat -c%s '$W/r/text.txt.lzo.plr') -lt \$(stat -c%s '$W/r/orig.lzo') ] &&
  python3 -I -c 'import sys,struct
d=open(sys.argv[1],\"rb\").read(); o=open(sys.argv[2],\"rb\").read()
assert d[:12]==b\"\\x89PLR\\r\\n\\x1a\\n\\x00\\x01\\x01\\x00\"
n,sn=struct.unpack(\"<QQ\",d[12:28]); assert n==len(o) and sn==len(d)-44' '$W/r/text.txt.lzo.plr' '$W/r/orig.lzo'"
check "  t, list and info read a .plr" bash -c "
  '$PLZO' t '$W/r/text.txt.lzo.plr' | grep -q 'BLAKE3 verified' && '$PLZO' list '$W/r/text.txt.lzo.plr' | grep -q 'lzocm -1' &&
  '$PLZO' info '$W/r/text.txt.lzo.plr' | grep -q 'format: plr' && '$PLZO' info '$W/r/text.txt.lzo.plr' | grep -q 'rebuilds it'"
check "  --no-verify and -th 4: the same .plr; the default level is -3" bash -c "
  '$PLZO' r -q --no-verify -th 4 '$W/r/orig.lzo' '$W/lzo/block1.lzo' -o '$W/r/nv/' && '$PLZO' r -q -3 '$W/r/orig.lzo' -o '$W/r/v.plr' &&
  cmp -s '$W/r/nv/orig.lzo.plr' '$W/r/v.plr' && [ \$(od -An -tu1 -j10 -N1 '$W/r/v.plr') -eq 3 ]"
check "  --json: lzo_size, plr_size, level, ratio_percent" bash -c "
  '$PLZO' r -n --json -2 '$W/r/orig.lzo' | head -1 | python3 -I -c 'import json,sys; o=json.load(sys.stdin); assert o[\"plr_size\"]<o[\"lzo_size\"] and o[\"level\"]==2 and 0<o[\"ratio_percent\"]<100 and o[\"ok\"]'"
check "x and t on a .plr of another version: refused as such, not as damage" bash -c "
  cp '$W/r/v.plr' '$W/r/v9.plr' && printf '\\x09' | dd of='$W/r/v9.plr' bs=1 seek=8 conv=notrunc 2>/dev/null &&
  ! '$PLZO' t '$W/r/v9.plr' 2>'$W/r/v9.err' && grep -q 'a .plr of version 9, which this plzo does not read' '$W/r/v9.err' &&
  ! grep -qi damage '$W/r/v9.err'"
check "  --stats: the check after the write" bash -c "
  '$PLZO' r -n -1 --stats '$W/r/orig.lzo' | grep -q 'check .* ms; total .* 1 thread'"
check "r refuses what is not a .lzo, a .plpc, a .plc, a .plr, and an existing output: rc 1" bash -c "
  '$PLZO' pc -q '$W/r/orig.lzo' -o '$W/r/orig.plpc' &&
  [ \$(rc '$PLZO' r '$W/in/text.txt') -eq 1 ] && [ ! -e '$W/in/text.txt.plr' ] &&
  [ \$(rc '$PLZO' r '$W/r/orig.plpc') -eq 1 ] && [ \$(rc '$PLZO' r '$W/r/v.plr') -eq 1 ] &&
  { [[ \"\$('$PLZO' --version)\" != *'lz6: 2'* ]] || { '$PLZO' rr -q '$W/r/orig.lzo' -o '$W/r/orig.plc' && [ \$(rc '$PLZO' r '$W/r/orig.plc') -eq 1 ]; }; } &&
  [ \$(rc '$PLZO' r '$W/r/orig.lzo' -o '$W/r/v.plr') -eq 1 ] && [ \$(rc '$PLZO' pc '$W/r/v.plr') -eq 1 ]"
python3 -I -c "
import sys; d = bytearray(open(sys.argv[1], 'rb').read()); d[len(d) // 2] ^= 8; open(sys.argv[2], 'wb').write(d)" "$W/r/v.plr" "$W/r/bad.lzo.plr"
python3 -I -c "
import sys; d = bytearray(open(sys.argv[1], 'rb').read()); d[30] ^= 1; open(sys.argv[2], 'wb').write(d)" "$W/r/v.plr" "$W/r/badhash.lzo.plr"
head -c 300 "$W/r/v.plr" > "$W/r/cut.lzo.plr"
{ cat "$W/r/v.plr"; printf x; } > "$W/r/more.lzo.plr"
check "a damaged .plr: x rc 1, nothing written; t FAILED" bash -c "
  [ \$(rc '$PLZO' x '$W/r/bad.lzo.plr') -eq 1 ] && [ ! -e '$W/r/bad.lzo' ] && '$PLZO' t '$W/r/bad.lzo.plr' 2>&1 | grep -q FAILED &&
  '$PLZO' t '$W/r/badhash.lzo.plr' 2>&1 | grep -q 'BLAKE3' && [ \$(rc '$PLZO' x '$W/r/badhash.lzo.plr') -eq 1 ] && [ ! -e '$W/r/badhash.lzo' ]"
check "  cut short, or bytes after its end: rc 1, nothing written" bash -c "
  '$PLZO' x '$W/r/cut.lzo.plr' 2>&1 | grep -q 'cut short' && [ ! -e '$W/r/cut.lzo' ] &&
  '$PLZO' x '$W/r/more.lzo.plr' 2>&1 | grep -q 'bytes after' && [ ! -e '$W/r/more.lzo' ]"
check "  --max-output below the .lzo: rc 1 before decoding" bash -c "
  '$PLZO' t --max-output=1K '$W/r/v.plr' 2>&1 | grep -q 'larger than --max-output' &&
  '$PLZO' x --max-output=1K '$W/r/v.plr' -o '$W/r/mo.lzo' 2>&1 | grep -q 'larger than --max-output' && [ ! -e '$W/r/mo.lzo' ]"
check "short of memory (ulimit -v): r and t say out of memory, rc 1 (not a bug)" bash -c "
  out=\$( (ulimit -v 300000; '$PLZO' r -1 -f '$W/r/orig.lzo' -o '$W/r/oom.plr') 2>&1 ); [ \$? -eq 1 ] && [[ \$out == *'out of memory'* ]] &&
  [ ! -e '$W/r/oom.plr' ] && out=\$( (ulimit -v 300000; '$PLZO' t '$W/r/v.plr') 2>&1 ); [ \$? -eq 1 ] && [[ \$out == *'out of memory'* ]]"
else
  echo "  (this build has no lzocm: r skipped)"
fi

echo "--- usage errors: exit 2, nothing written"
u() { local what=$1; shift; check "$what" bash -c "[ \$(rc \"\$@\") -eq 2 ]" _ "$@"; }
u "no arguments" "$PLZO"
u "unknown command" "$PLZO" l "$W/lzo/one.lzo"
u "pc with a level" "$PLZO" pc -9 "$W/lzo/one.lzo"
u "pc with --max-output" "$PLZO" pc --max-output=1M "$W/lzo/one.lzo"
u "rr with level 0" "$PLZO" rr -0 "$W/lzo/one.lzo"
u "rr with level 16" "$PLZO" rr -16 "$W/lzo/one.lzo"
u "rr with --crc32" "$PLZO" rr --crc32 "$W/lzo/one.lzo"
u "r with level 0" "$PLZO" r -0 "$W/lzo/one.lzo"
u "r with level 6" "$PLZO" r -6 "$W/lzo/one.lzo"
u "r with --crc32" "$PLZO" r --crc32 "$W/lzo/one.lzo"
u "r with --max-output" "$PLZO" r --max-output=1M "$W/lzo/one.lzo"
u "a with level 13" "$PLZO" a -13 "$W/in/one"
u "unknown option" "$PLZO" a --bogus "$W/in/one"
u "no input files" "$PLZO" a
u "-th 0" "$PLZO" a -th 0 "$W/in/one"
u "-th 65" "$PLZO" a -th 65 "$W/in/one"
u "-th4 glued" "$PLZO" a -th4 "$W/in/one"
u "--threads=x" "$PLZO" a --threads=x "$W/in/one"
u "--threads x (a space)" "$PLZO" a --threads x "$W/in/one"
u "--threads without a value" "$PLZO" a "$W/in/one" --threads
u "-th without a value" "$PLZO" a "$W/in/one" -th
u "--max-output=abc" "$PLZO" x --max-output=abc "$W/lzo/one.lzo"
u "--max-output for a" "$PLZO" a --max-output=1M "$W/in/one"
u "-o and --output-dir together" "$PLZO" a "$W/in/one" -o "$W/u1" --output-dir="$W/u2"
u "-o with several inputs, not a directory" "$PLZO" a "$W/in/one" "$W/in/text.txt" -o "$W/u.lzo"
u "list -o" "$PLZO" list "$W/lzo/one.lzo" -o "$W/u3"
u "t --output-dir" "$PLZO" t "$W/lzo/one.lzo" --output-dir="$W/u3"
u "--no-verify for x" "$PLZO" x --no-verify "$W/lzo/one.lzo" -o "$W/u4"
u "--stats for list" "$PLZO" list --stats "$W/lzo/one.lzo"
u "--json for bench" "$PLZO" bench --json "$W/in/one"
u "--with-file for a" "$PLZO" a --with-file "$W/in/one"
u "report --with-file without a file" "$PLZO" report --with-file
u "report with two files" "$PLZO" report "$W/in/one" "$W/in/text.txt"
u "report --output-dir" "$PLZO" report "$W/in/one" --output-dir="$W/u5"
u "-r for a" "$PLZO" a -r 2 "$W/in/one"
u "-r 0" "$PLZO" bench -r 0 "$W/in/one"
u "--methods for a" "$PLZO" a --methods "$W/in/one"
u "bench --methods with a level" "$PLZO" bench --methods -9 "$W/in/one"
u "-9 for x" "$PLZO" x -9 "$W/lzo/one.lzo" -o "$W/u6"
u "--crc32 for t" "$PLZO" t --crc32 "$W/lzo/one.lzo"
u "--filter=0" "$PLZO" a --filter=0 "$W/in/one"
u "--filter=17" "$PLZO" a --filter=17 "$W/in/one"
u "-f for t" "$PLZO" t -f "$W/lzo/one.lzo"
u "-n for info" "$PLZO" info -n "$W/in/one"
u "--keep-corrupt for a" "$PLZO" a --keep-corrupt "$W/in/one"
u "--clean-temps for t" "$PLZO" t --clean-temps "$W/lzo/one.lzo"
u "--no-sync for list" "$PLZO" list --no-sync "$W/lzo/one.lzo"
u "--estimate for a" "$PLZO" a --estimate "$W/in/one"
u "selftest with a file" "$PLZO" selftest "$W/in/one"
u "selftest -th 2" "$PLZO" selftest -th 2
u "--cpu=avx2 (not in this build)" "$PLZO" selftest --cpu=avx2
u "--cpu=bogus" "$PLZO" t --cpu=bogus "$W/lzo/one.lzo"
u "--cpu plain, with a space" "$PLZO" t --cpu plain "$W/lzo/one.lzo"
check "  and nothing was written by any of them" bash -c "! ls -d '$W'/u* '$W/in/one.lzo' 2>/dev/null | grep -q ."
check "--cpu=plain, before or after the command: taken" bash -c "'$PLZO' --cpu=plain t -q '$W/lzo/one.lzo' && '$PLZO' t -q --cpu=plain '$W/lzo/one.lzo'"
check "--cpu=avx2 names the path this build has" bash -c "'$PLZO' t --cpu=avx2 '$W/lzo/one.lzo' 2>&1 | grep -q 'it has: plain'"
# the LZO1X decoder's paths: plain, and asm in an x86-64 or AArch64 build with the assembly object
if "$PLZO" --version | grep -q '^cpu_paths_supported: plain asm$'; then
  check "--cpu=asm: taken, and the default (cpu_path: asm)" bash -c "
    '$PLZO' t -q --cpu=asm '$W/lzo/one.lzo' && '$PLZO' --version | grep -q '^cpu_path: asm\$' &&
    '$PLZO' --cpu=plain --version | grep -q '^cpu_path: plain\$'"
  check "PLZO_NOASM=1: plain, unless --cpu=asm" bash -c "
    PLZO_NOASM=1 '$PLZO' --version | grep -q '^cpu_path: plain\$' && PLZO_NOASM=1 '$PLZO' --cpu=asm --version | grep -q '^cpu_path: asm\$'"
  check "x on each path: the same files, the same report of a damaged one" bash -c "
    mkdir -p '$W/s/pp' '$W/s/pa' && for f in '$W'/lzo/*.lzo; do b=\$(basename \"\$f\");
      '$PLZO' x -q -f --cpu=plain \"\$f\" -o '$W/s/pp/'\"\$b\" && '$PLZO' x -q -f --cpu=asm \"\$f\" -o '$W/s/pa/'\"\$b\" || exit 1; done &&
    diff -r '$W/s/pp' '$W/s/pa' >/dev/null &&
    [ \"\$('$PLZO' t --cpu=plain '$W/d/bad.txt.lzo' 2>&1)\" = \"\$('$PLZO' t --cpu=asm '$W/d/bad.txt.lzo' 2>&1)\" ]"
  check "selftest: both paths; --cpu=PATH that one alone" bash -c "
    '$PLZO' selftest | grep -q '^cpu_paths: plain asm (each one checked)' &&
    '$PLZO' selftest --cpu=plain | grep -q '^cpu_path: plain\$' && '$PLZO' selftest --cpu=asm -q | grep -q ' 0 failures, digest ' &&
    [ \"\$('$PLZO' selftest --cpu=asm -q | tail -1)\" = \"\$('$PLZO' selftest --cpu=plain -q | tail -1)\" ]"
else
  u "--cpu=asm (no assembly decoder in this build)" "$PLZO" t --cpu=asm "$W/lzo/one.lzo"
fi
check "-- : a file that starts with a dash" bash -c "cp '$W/in/one' '$W/s/-dash' && cd '$W/s' && '$PLZO' a -q -- -dash && [ -e '$W/s/-dash.lzo' ]"

echo "--- t, list, info, report, bench, selftest, --version"
check "t: a line NAME: OK for each" bash -c "[ \$('$PLZO' t '$W'/lzo/*.lzo | grep -c ': OK ') -eq $n ]"
check "t on what is not a .lzo: FAILED, rc 1" bash -c "'$PLZO' t '$W/in/text.txt' 2>&1 | grep -q 'FAILED: not a .lzo'; [ \$(rc '$PLZO' t '$W/in/text.txt') -eq 1 ]"
check "list: the original's size" bash -c "'$PLZO' list '$W/lzo/text.txt.lzo' | grep -q \"original \$(stat -c %s '$W/in/text.txt') B\""
check "info of a .lzo: the lzop header, the blocks, and that it extracts" bash -c "
  '$PLZO' info '$W/lzo/block1.lzo' > '$W/s/i.txt' && grep -q 'format: lzop' '$W/s/i.txt' && grep -q 'method_name: LZO1X-1' '$W/s/i.txt' &&
  grep -q 'blocks: 2' '$W/s/i.txt' && grep -q 'plzo: extracts it: 262145 B' '$W/s/i.txt'"
check "info of another file: a's dry run, the size a writes" bash -c "
  '$PLZO' info -9 '$W/in/text.txt' | grep -q \"\$(stat -c %s '$W/in/text.txt') B -> \$('$PLZO' a -n -9 --json '$W/in/text.txt' | head -1 | python3 -I -c 'import json,sys; print(json.load(sys.stdin)[\"lzo_size\"])') B\""
check "info of a damaged .lzo: the problem, rc 0 (it was read)" bash -c "
  '$PLZO' info '$W/d/cut.txt.lzo' | grep -q 'unexpected end of file' && '$PLZO' info '$W/d/cut.txt.lzo' >/dev/null"
check "report: the system, the file's facts, a link to a new issue" bash -c "
  '$PLZO' report '$W/lzo/text.txt.lzo' > '$W/s/r.txt' && grep -E -q '^cpu_path: (plain|asm)$' '$W/s/r.txt' && grep -q 'crc32: ' '$W/s/r.txt' &&
  grep -q 'https://github.com/YadeWira/plzo/issues/new?' '$W/s/r.txt'"
check "  no folder names, no stored name, no contents" bash -c "
  ! grep -q '$W' '$W/s/r.txt' && grep -q 'name: (8 B; contents not shown)' '$W/s/r.txt' && ! grep -q 'line 1 of' '$W/s/r.txt' &&
  ! '$PLZO' report \"--max-output=1G\" '$W/in/text.txt' | grep -q '$W'"
check "  -o: into a file, never over one; --with-file copies the file beside it" bash -c "
  '$PLZO' report '$W/in/text.txt' -o '$W/s/rep.txt' --with-file >/dev/null && [ -s '$W/s/rep.txt' ] && cmp -s '$W/s/plzo-report-text.txt' '$W/in/text.txt' &&
  [ \$(rc '$PLZO' report '$W/in/text.txt' -o '$W/s/rep.txt') -eq 1 ]"
check "  without a file: the system part" bash -c "'$PLZO' report | grep -q '== No file'"
check "bench: a, a --no-verify, write and x for each file" bash -c "
  '$PLZO' bench -r 1 '$W/in/text.txt' '$W/lzo/random.lzo' > '$W/s/b.txt' && grep -q '  a --no-verify' '$W/s/b.txt' &&
  grep -q '  write' '$W/s/b.txt' && [ \$(grep -c '^  x ' '$W/s/b.txt') -ge 2 ] && [ -z \"\$(ls -A '$W/in' | grep -v -x -F -f <(ls '$W/out'))\" ]"
check "bench --methods: every method of the library" bash -c "'$PLZO' bench --methods -r 1 '$W/in/text.txt' | grep -q 'lzo2a_999'"
check "selftest: 0 failures, digest 555F67FB" bash -c "'$PLZO' selftest -q | grep -q '0 failures, digest 555F67FB'"
check "--version: the build, the target and the path" bash -c "
  '$PLZO' --version > '$W/s/v.txt' && grep -q '^plzo ' '$W/s/v.txt' && grep -q '^target: ' '$W/s/v.txt' && grep -E -q '^cpu_path: (plain|asm)$' '$W/s/v.txt' &&
  grep -q '^default_threads: ' '$W/s/v.txt'"

echo "--- --stats, --json, and the end of a run that meets a bug"
check "--stats: a line for each file, then the run" bash -c "
  '$PLZO' a -n --stats '$W/in/text.txt' '$W/in/random' > '$W/s/st.txt' && [ \$(grep -c 'stats: ' '$W/s/st.txt') -eq 2 ] &&
  grep -q 'verify .* beside it' '$W/s/st.txt' && grep -q '^plzo: 2 file(s)' '$W/s/st.txt'"
check "--stats -q: the stats still, under each file's name" bash -c "'$PLZO' t -q --stats '$W/lzo/text.txt.lzo' | grep -q 'stats: '"
check "--json: a, x, t, list, info: valid JSON a line, then the summary" bash -c "
  for c in 'a -n' 'x -n' t list info; do
    case \$c in 'a -n') f='$W/in/text.txt';; *) f='$W/lzo/text.txt.lzo';; esac
    '$PLZO' \$c --json \"\$f\" '$W/in/one' -o '$W/s/jo/' 2>/dev/null > '$W/s/j.txt' || '$PLZO' \$c --json \"\$f\" '$W/in/one' 2>/dev/null > '$W/s/j.txt'
    python3 -I -c 'import json,sys
ls=[json.loads(l) for l in open(sys.argv[1])]
assert \"summary\" in ls[-1] and ls[0][\"file\"]' '$W/s/j.txt' || exit 1
  done"
check "  the field names: original_size and lzo_size" bash -c "
  '$PLZO' a -n --json '$W/in/text.txt' | head -1 | python3 -I -c 'import json,sys; o=json.load(sys.stdin); assert o[\"original_size\"]>0 and o[\"lzo_size\"]>0 and o[\"ok\"]'"
check "  a failure: ok false and the error, on stderr too" bash -c "
  '$PLZO' t --json '$W/d/bad.txt.lzo' 2>/dev/null | head -1 | python3 -I -c 'import json,sys; o=json.load(sys.stdin); assert not o[\"ok\"] and \"checksum\" in o[\"error\"]'"
check "a bug (PLZO_TEST_CRASH=range): exit 3, and what to do about it" bash -c "
  PLZO_TEST_CRASH=range '$PLZO' t '$W/lzo/one.lzo' 2> '$W/s/bug.txt'; [ \$? -eq 3 ] && grep -q 'This is a bug in plzo. Please run: plzo report' '$W/s/bug.txt'"
check "  an access violation: exit 3 too" bash -c "PLZO_TEST_CRASH=access '$PLZO' t '$W/lzo/one.lzo' 2>/dev/null; [ \$? -eq 3 ]"
check "a missing input among others: rc 1, the others go through" bash -c "
  ! '$PLZO' a -q '$W/in/text.txt' '$W/nope' -o '$W/s/mi/' 2>/dev/null && [ -e '$W/s/mi/text.txt.lzo' ]"
check "a directory as input: rc 1, says so" bash -c "'$PLZO' a '$W/in' 2>&1 | grep -q 'is a directory'"
check "the output cannot be written (/dev/full): rc 1, says so" bash -c "
  [ -e /dev/full ] || exit 0; '$PLZO' list '$W/lzo/text.txt.lzo' > /dev/full 2> '$W/s/full.txt'; r=\$?; [ \$r -eq 1 ] && grep -q 'could not write the output' '$W/s/full.txt'"

echo "--- pc and rr on squashfs images"
DATA=$(realpath "$(dirname "$0")/data"); export DATA; mkdir -p "$W/sq"
check "pc, x: both images back byte for byte, their blocks undone" bash -c "
  for f in lzo999 lzo1x1; do
    '$PLZO' pc '$DATA'/\$f.sqfs -o '$W/sq/'\$f.plpc | grep -q 'block(s) undone' &&
    '$PLZO' x -q '$W/sq/'\$f.plpc -o '$W/sq/'\$f.back && cmp -s '$DATA'/\$f.sqfs '$W/sq/'\$f.back || exit 1
  done"
check "  rr and x too; the .plc is smaller than the image" bash -c "
  '$PLZO' rr -q '$DATA/lzo999.sqfs' -o '$W/sq/a.plc' && '$PLZO' x -q '$W/sq/a.plc' -o '$W/sq/rr.back' &&
  cmp -s '$DATA/lzo999.sqfs' '$W/sq/rr.back' && [ \$(stat -c%s '$W/sq/a.plc') -lt \$(stat -c%s '$DATA/lzo999.sqfs') ]"
check "  t, list and info say it is a squashfs image" bash -c "
  '$PLZO' t '$W/sq/lzo999.plpc' | grep -q 'the squashfs image' &&
  '$PLZO' list '$W/sq/lzo999.plpc' | grep -q 'squashfs .*lzo1x_999 level 8' &&
  '$PLZO' info '$W/sq/lzo1x1.plpc' | grep -q 'squashfs_method: lzo1x_1'"
check "  another compressor: rc 1, says so, nothing written" bash -c "
  '$PLZO' pc '$DATA/gzip-head.sqfs' -o '$W/sq/g.plpc' 2>&1 | grep -q 'not compressed with LZO' && [ ! -e '$W/sq/g.plpc' ]"
check "  the same bytes with one thread and with eight" bash -c "
  '$PLZO' pc -q -th 1 '$DATA/lzo999.sqfs' -o '$W/sq/t1.plpc' && '$PLZO' pc -q -th 8 '$DATA/lzo999.sqfs' -o '$W/sq/t8.plpc' &&
  cmp -s '$W/sq/t1.plpc' '$W/sq/t8.plpc' && '$PLZO' x -q -th 8 '$W/sq/t8.plpc' -o '$W/sq/t8.back' &&
  cmp -s '$DATA/lzo999.sqfs' '$W/sq/t8.back'"
head -c 700 "$DATA/lzo999.sqfs" > "$W/sq/cut.sqfs"
check "  a cut image: rc 1, nothing written" bash -c "
  [ \$(rc '$PLZO' pc '$W/sq/cut.sqfs') -eq 1 ] && [ ! -e '$W/sq/cut.sqfs.plpc' ]"

echo "$cells cells, $failures failed"
[ "$failures" -eq 0 ]
