#!/bin/bash
# plzo - lzop container round-trip / byte-exactness test against the lzop binary.
# Written from black-box observation only. SPDX-License-Identifier: MIT
#
# usage: tests/test_lzop.sh [N]      N = number of corpus files (default 100, 0 = all)
# env:   LZOP=path/to/lzop  CORPUS=dir  WORK=dir (kept)  KEEP=1  OPTS="-1|-3|..." (| separated)
#
# For every option and file it checks:
#   exact  : our writer produces the same bytes as `lzop -c OPTION file`
#   read   : our reader decodes lzop's file back to the original
#   accept : `lzop -t` accepts our file and `lzop -dc` restores the original
set -u
ROOT=$(cd "$(dirname "$0")/.." && pwd)
LZOP=${LZOP:-/mnt/IA_LAB/agentes/plzo/tools-bin/x/usr/bin/lzop}
CORPUS=${CORPUS:-/mnt/IA_LAB/agentes/plzo/corpus}
N=${1:-100}
if [ -z "${WORK:-}" ]; then WORK=$(mktemp -d); OWNWORK=1; else OWNWORK=; fi
mkdir -p "$WORK"
TOOL=$WORK/lzop_tool
CC=${CC:-cc}

$CC -std=c99 -O2 -Wall -Wextra -o "$TOOL" "$ROOT/tests/lzop_tool.c" "$ROOT/c/plzo_lzop.c" "$ROOT/c/plzo_check.c" \
    "$ROOT/c/plzo_1x_opt.c" "$ROOT/c/plzo_1x_c1.c" "$ROOT/c/plzo_1x_999.c" "$ROOT/c/plzo_1x_d.c" \
    2>"$WORK/cc.log" || { cat "$WORK/cc.log"; exit 1; }

mapfile -t ALLF < <(find "$CORPUS" -maxdepth 1 -type f | sort)
if [ "$N" -gt 0 ] && [ "$N" -lt "${#ALLF[@]}" ]; then
    step=$(( ${#ALLF[@]} / N )); FILES=()
    for ((i = 0; i < N; i++)); do FILES+=("${ALLF[$((i * step))]}"); done
else
    FILES=("${ALLF[@]}")
fi
# a few synthetic edge cases: empty, 1 byte, exactly one block, block+1, incompressible
head -c 0 /dev/null > "$WORK/s_empty"
printf 'x' > "$WORK/s_one"
head -c 262144 "${ALLF[0]}" > "$WORK/s_block"; cat "$WORK/s_block" "$WORK/s_block" | head -c 262145 > "$WORK/s_blockp1"
head -c 300000 /dev/urandom > "$WORK/s_random"
FILES+=("$WORK/s_empty" "$WORK/s_one" "$WORK/s_block" "$WORK/s_blockp1" "$WORK/s_random")

IFS='|' read -r -a OPTLIST <<< "${OPTS:--1|-3|-7|-8|-9|--crc32|-F|--filter=1|--filter=4|-1 --crc32 --filter=16|-9 --filter=2}"

fail=0
printf '%-28s %9s %9s %9s\n' option exact read accept
for opt in "${OPTLIST[@]}"; do
    read -r -a oa <<< "$opt"
    ex=0; rd=0; ac=0; tot=0
    for f in "${FILES[@]}"; do
        tot=$((tot + 1))
        "$LZOP" -c "${oa[@]}" "$f" > "$WORK/ref.lzo" 2>/dev/null
        # lzop -c sets the STDOUT flag (0x8)
        "$TOOL" c "${oa[@]}" --or-flags=8 --stat "$f" "$f" "$WORK/our.lzo" && \
            cmp -s "$WORK/ref.lzo" "$WORK/our.lzo" && ex=$((ex + 1))
        "$TOOL" d "$WORK/ref.lzo" "$WORK/out1" && cmp -s "$f" "$WORK/out1" && rd=$((rd + 1))
        "$LZOP" -qt "$WORK/our.lzo" 2>/dev/null && "$LZOP" -dc "$WORK/our.lzo" 2>/dev/null | cmp -s - "$f" \
            && ac=$((ac + 1))
    done
    printf '%-28s %4d/%-4d %4d/%-4d %4d/%-4d\n' "$opt" $ex $tot $rd $tot $ac $tot
    [ $rd -ne $tot ] || [ $ac -ne $tot ] && fail=1
done

# ---- container features ----
chk() { if eval "$2"; then echo "ok   $1"; else echo "FAIL $1"; fail=1; fi; }
f=${FILES[0]}
# stdin (a pipe): lzop stores mode 0, empty name, the current time and STDIN|STDOUT
cat "$f" | "$LZOP" -c > "$WORK/stdin.lzo"
mt=$("$TOOL" h "$WORK/stdin.lzo" | sed 's/.*mtime=\([0-9]*\).*/\1/')
md=$("$TOOL" h "$WORK/stdin.lzo" | sed 's/.*mode=\([0-7]*\).*/0\1/')
"$TOOL" c --or-flags=0xc --mtime "$mt" --mode "$md" --name '' - "$WORK/our_stdin.lzo" < "$f"
chk "stdin pipe: mode 0, empty name" '[ "$md" = 00 ] && "$TOOL" h "$WORK/stdin.lzo" | grep -q "name= members"'
chk "stdin member byte-exact" 'cmp -s "$WORK/stdin.lzo" "$WORK/our_stdin.lzo"'
# multi-member (lzop -c a b) and concatenation
"$LZOP" -c "$f" "${FILES[1]}" > "$WORK/multi.lzo"
cat "$f" "${FILES[1]}" > "$WORK/multi.ref"
"$TOOL" d "$WORK/multi.lzo" "$WORK/multi.out" 2>/dev/null; r=$?
chk "multi-member read (warning exit 2)" '[ $r -eq 2 ] && cmp -s "$WORK/multi.ref" "$WORK/multi.out"'
"$TOOL" c --or-flags=0x408 --stat "$f" "$f" "$WORK/m1.lzo"
"$TOOL" c --or-flags=0x408 --stat "${FILES[1]}" "${FILES[1]}" "$WORK/m2.lzo"
chk "multi-member write byte-exact" 'cat "$WORK/m1.lzo" "$WORK/m2.lzo" | cmp -s - "$WORK/multi.lzo"'
# trailing zero padding is ignored silently, other garbage is a warning
"$LZOP" -c "$f" > "$WORK/pad.lzo"; head -c 1000 /dev/zero >> "$WORK/pad.lzo"
"$TOOL" t "$WORK/pad.lzo"; r=$?
chk "zero padding ignored" '[ $r -eq 0 ]'
printf 'junk' >> "$WORK/pad.lzo"; "$TOOL" t "$WORK/pad.lzo" 2>/dev/null; r=$?
chk "trailing garbage warns" '[ $r -eq 2 ]'
# -P path flag and name fields
"$LZOP" -c -P "$f" > "$WORK/path.lzo"
p=$("$TOOL" h "$WORK/path.lzo" | sed 's/.*name=\(.*\) members.*/\1/')
"$TOOL" c --or-flags=0x2008 --stat "$f" --name "$p" "$f" "$WORK/our_path.lzo"
chk "path (-P) member byte-exact" 'cmp -s "$WORK/path.lzo" "$WORK/our_path.lzo"'
# corruption: both lzop and we must reject
"$LZOP" -c "$f" > "$WORK/c.lzo"
sz=$(stat -c %s "$WORK/c.lzo")
for off in 20 40 $((sz / 2)) $((sz - 10)); do
    cp "$WORK/c.lzo" "$WORK/bad.lzo"
    printf '\x5a' | dd of="$WORK/bad.lzo" bs=1 seek=$off conv=notrunc 2>/dev/null
    "$LZOP" -qt "$WORK/bad.lzo" 2>/dev/null; a=$?
    "$TOOL" t "$WORK/bad.lzo" 2>/dev/null; b=$?
    chk "corrupt byte @$off rejected by both (lzop=$a ours=$b)" '[ $a -ne 0 ] && [ $b -eq $a ]'
done

[ -n "$OWNWORK" ] && [ -z "${KEEP:-}" ] && rm -rf "$WORK"
exit $fail
