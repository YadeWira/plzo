# lzo1 / lzo1a / lzo1f compressors: reconstructed behaviour

Written from black-box observation only. The only oracle was the system
`liblzo2.so.2` (`lzo1_compress`, `lzo1a_compress`, `lzo1_99_compress`,
`lzo1a_99_compress`, `lzo1f_1_compress`, `lzo1f_999_compress`), loaded at run
time with dlopen/ctypes. Crafted probes and real files were compressed, the
output token streams were decoded, and the results were compared with plzo's
model. No LZO, miniLZO or lzop source was read, and the library was not
disassembled. Implementation: `c/plzo_1_c.c`, `c/plzo_1f_c.c`. Harness:
`tests/cmp_1_1f.c`. Bitstreams: `doc/FORMAT-1-1A-2A.md`,
`doc/FORMAT-1B-1C-1F.md`.

## Status

| function | plzo | byte-exact |
|---|---|---|
| lzo1_compress | `plzo_1_compress` | yes |
| lzo1a_compress | `plzo_1a_compress` | yes |
| lzo1f_1_compress | `plzo_1f_1_compress` | yes (reference called with zero-filled work memory, see below) |
| lzo1f_999_compress | `plzo_1f_999_compress` | yes |
| lzo1_99_compress | `plzo_1_99_compress` | **no**: valid streams, about 55 % of fuzz inputs and 23 % of corpus files identical |
| lzo1a_99_compress | `plzo_1a_99_compress` | **no**: same parser as lzo1_99, same rates |

All six take `(src, slen, dst, &dlen, wrk)`. `wrk` is not used (it may be
NULL). Tables are allocated internally: 32 KiB (lzo1, lzo1a), 64 KiB
(lzo1f_1), 256 KiB (lzo1_99), 128 KiB (lzo1f_999). The work memory written
by the reference is 65536 bytes for lzo1/lzo1a, 524288 for the `_99`
versions, 131072 for lzo1f_1 and 159924 for lzo1f_999.

## Shared encoders

LZO1 / LZO1A (`p1_enc` in `plzo_1_c.c`):

* Literal runs are split greedily: the largest `256 << k` (k = 7..1, i.e.
  32768 down to 512) that fits, again and again, then one 280 chunk
  (`00 f8`) if at least 280 remain, then `00 n-32` (32..279) or one byte
  (1..31).
* Match: length 3..8 in the short form, 9..264 in the long form. Maximum
  length 264.
* LZO1A only: a 3-byte match is coded with the combined "match + one
  literal" form when the decoder is in literal state (after a literal run of
  fewer than 280 bytes **in total**, or after another combined form) and
  exactly one literal follows before the next match. With that rule the
  LZO1A output is the LZO1 parse re-encoded; the parsers are identical.

LZO1F (`f_enc` in `plzo_1f_c.c`):

* 1..3 literals that follow a match are folded into it, also at the end of
  the input. 4 or more form a literal run (`1..31`, or `00` + extension).
* M2 for `L <= 8 && off <= 2048`, otherwise M3 (with length extension above
  33). The 3-byte short form for offsets 2049..4096 is used only by
  lzo1f_999, only for `L == 3` and only in literal state.
* End marker `e1 00 00`.

Both encoders keep a match pending until the next match (or the end) is
known.

## lzo1_compress / lzo1a_compress

* 8192 slots holding input positions. Index of position p:
  `z = p2<<10 ^ p1<<5 ^ p0`, `G = ((33 * z) >> 5) & 8191`. Recovered from
  collision classes: flipping bits 5..7 of byte 1 together with bits 0..2 of
  byte 2 keeps the slot, and so on.
* Two probes: `s1 = G`, `s2 = G ^ 0x1fff`.
  * `s1` empty or more than 8192 bytes back: `s1 = p`, literal. `s2` is not
    looked at (a single collider is not enough to evict an entry: two are
    needed, in a specific order).
  * the entry in `s1` matches 3 bytes: match, `s1 = p`;
  * else the entry in `s2` matches: match, `s2 = p`;
  * else `s2 = p`, literal.
* Position 0 is entered before the loop into slot
  `((0x9f5f * (p0<<10 ^ p1<<5 ^ p2)) >> 5) & 8191` (a different hash, which
  is why a run of zeros finds position 0 but a run of 'a' does not). The loop
  starts at position 1.
* A match may start only while at least 13 bytes remain (`p <= n - 13`), and
  stops 3 bytes before the end (`L <= n - 3 - p`), maximum 264. Positions
  inside a match are not entered. No lazy evaluation.

## lzo1f_1_compress

* One table of 16384 positions, indexed by a hash of **four** bytes:
  `z = p3<<16 ^ p2<<10 ^ p1<<5 ^ p0`, `h = ((33 * z) >> 5) & 16383`. Only the
  low 3 bits of `p3` reach the index (a 3-byte match is found only when the
  4th bytes agree in those bits).
* Probe `h`. An empty slot, or one more than 16383 bytes back, ends the search
  (`T[h] = p`, literal). The candidate is examined when its offset is at most
  2048 **or** its 4th byte equals `p3`. Otherwise the second slot
  `h2 = (h & 0x7ff) ^ 0x201f` is probed with the same rules. The position is
  written to the last slot probed in every case (match or not). A 3-byte
  compare decides; a match is then extended without limit (it may run to the
  end of the input). This is the same scheme as lzo1b levels 1..3 in
  COMPRESSOR-1B-1C.md, with the "near" limit 2048 instead of 8192.
* The search starts at position 1, so position 0 is never entered. Matches
  start only while 10 or more bytes remain. Positions inside a match are not
  entered.
* **The reference does not initialise its table.** Its output depends on
  what the work memory held before the call (12 of 40 corpus files changed
  when the work memory contained data from an earlier call). With
  zero-filled work memory every old entry is out of range, and plzo
  reproduces that case exactly. The harness clears the work memory before
  every reference call.

## lzo1f_999_compress

* Match finder: the one of lzo1c_999 (COMPRESSOR-1C-2A.md): 3-byte hash
  chains with a 14-bit bucket `((0x9f5f * (((p0<<5 ^ p1)<<5) ^ p2)) >> 5)`,
  every visited entry (even a colliding key) costs one unit of a 2048 budget,
  newest first, longest wins, first found wins ties, maximum length 2048,
  window 16383, every position inserted. The reference's chosen matches agree
  100 % with this finder (checked at every match start on 100 corpus files).
* Parse: one position of lazy evaluation. A match `(L, off)` at p is dropped
  for a literal when the match `(L1, off1)` at p + 1 satisfies
  `L1 >= L + base + pen`:
  * `base = 3` when that literal would be the 4th after a match (it can no
    longer be folded into the match) or the 32nd of a literal run (the run
    header grows from 1 to 2 bytes); otherwise `base = 1`;
  * `pen = +1` when the current match is "short" (`L <= 8 && off <= 2048`)
    and `off1 > 2048`; `pen = -1` when the current match is not short and
    the next one would take 2 bytes (`L1 <= 8 && off1 <= 2048`, or `L1 == 3
    && off1 <= 4096`); otherwise 0.
  The rule was read off a table of about 260000 decisions keyed by (literal
  count class, state, length and offset classes, L1 - L); every cell was
  one-sided except a handful of single cases, which the 31/32 run-header
  term then explained.
* Every 3-byte match is codable (M2, the short form in literal state, or a
  3-byte M3).

## lzo1_99_compress / lzo1a_99_compress (not solved)

Established by probes:

* 8192 buckets of 8 entries; bucket hash
  `((0x9f5f * (p0<<10 ^ p1<<5 ^ p2)) >> 5) & 8191` (8 colliding decoys evict
  an entry, 7 do not).
* One write counter `c` selects the entry written for a searched position
  (`c & 7`). `c` advances once per searched position; a match counts once,
  whatever its length (measured by moving a probe across matches of length
  3..20).
* When a position is written into a bucket that still has empty entries,
  every empty entry receives it.
* Positions inside a match are written to entry 0 of their own bucket (the
  last one wins). Position 0 is written to entry 0 before the loop.
* The search scans the entries in order, keeps the longest match and the
  first one on ties, and stops early once a match of length >= 9 is found
  (a 9-byte match in entry 3 beats a 43-byte one in entries 4..7 but not one
  in entries 0..2; an 8-byte match never stops the scan).
* Window 8192, maximum length 264, matches start while 10 or more bytes
  remain and may run to the end of the input.

Not explained: a candidate whose own earlier match was 10 bytes or longer is
chosen over a longer candidate in an *earlier* entry (for example a
12-byte match in entry 3 beats a 43-byte one in entry 0). Because the shared
counter decides which entries survive, small modelling errors cascade, and
plzo's parser (which ignores this rule and the early stop) gives identical
output for about 55 % of fuzz inputs and 23 % of corpus files. Streams are
always valid. lzo1b_99 (COMPRESSOR-1B-1C.md) shows the same unsolved
behaviour and is probably the same dictionary.

## Verification

`tests/cmp_1_1f.c` compares the six functions with the reference byte for
byte, on files and on structured random inputs (noise, small alphabets,
runs, near and far copies, short repeated keys, up to 300 KB), and decodes
every plzo stream with plzo's decoders. It clears the work memory before each
reference call and fills it with garbage before each plzo call.

    cc -O2 -std=c99 -Ic tests/cmp_1_1f.c c/plzo_1_c.c c/plzo_1f_c.c \
       c/plzo_1_d.c c/plzo_1f_d.c -ldl -o cmp_1_1f
    ./cmp_1_1f [--only lzo1f_999] file...      # or: --fuzz COUNT [SEED]

Results at the time of writing (corpus files up to 200 KB: 355; larger
files up to 2 MB: 63; fuzz: 300 + 2000 inputs):

| function | corpus <= 200 KB | corpus > 300 KB | fuzz |
|---|---|---|---|
| lzo1 | 355/355 | 63/63 | 2300/2300 |
| lzo1a | 355/355 | 63/63 | 2300/2300 |
| lzo1f_1 | 355/355 | 63/63 | 2300/2300 |
| lzo1f_999 | 355/355 | 63/63 | 2300/2300 |
| lzo1_99 | 83/355 | 8/63 | 167/300 |
| lzo1a_99 | 83/355 | not run | 167/300 |

No round-trip failure.
