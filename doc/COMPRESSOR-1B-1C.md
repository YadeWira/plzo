# lzo1b / lzo1c compressors (levels 1..9, 99, 999): reconstructed behaviour

Written from black-box observation only. The only oracle was the system
`liblzo2.so.2` (`lzo1b_N_compress`, `lzo1c_N_compress`, `lzo1b_compress`,
`lzo1c_compress`) loaded at run time. Crafted inputs and real files were
compressed, the output token streams were decoded, and the results were
compared with plzo's model. No LZO source was read and the library was not
disassembled. Implementation: `c/plzo_1bc_c.c`. Harness: `tests/cmp_1bc.c`.
Bitstreams: `doc/FORMAT-1B-1C-1F.md`.

## Status

| function | byte-exact |
|---|---|
| lzo1b_1..5, lzo1b_7, lzo1b_999 | yes (corpus + fuzz) |
| lzo1c_1..5, lzo1c_7 | yes (corpus + fuzz) |
| lzo1c_999 | yes, separately: `plzo_1c_999_compress` (see COMPRESSOR-1C-2A.md) |
| lzo1b/1c 6, 8, 9, 99 | **no**: plzo writes valid streams with a similar parser |

For levels 6, 8, 9 and 99, about 3 to 5 % of corpus files come out
identical (mostly small or incompressible ones). The decoders round-trip
every stream.

## Entry points and quirks of the reference

* `lzo1b_compress(src, n, dst, &dlen, wrk, level)` and `lzo1c_compress(...)`
  take a level of 1..9 and give exactly what `lzo1x_N_compress` gives.
  Level 0, 10, 99 and 999 return -1. Level -1 behaves like level 1, which
  looks like out-of-range table access, so plzo does not copy it.
* **The reference does not initialise its dictionary.** Its output depends on
  what the work memory held before. With stale pointers into a buffer at the
  same address (for example, the same data compressed twice), extra matches
  are found. If the work memory holds zeros or random bytes, every old entry
  is out of range and is ignored. plzo reproduces that clean case, and the
  harness zeroes the work memory before each reference call.
* Work memory written by the reference: 131072 bytes (16384 pointers) for
  levels 1..9, 524288 bytes for 99, and 741552 bytes for lzo1b_999. plzo
  uses 64 KiB of `wrk` (uint32 positions) for 1..9 and 256 KiB for 99.
* lzo1c_999 is not reachable through `lzo1c_compress`. plzo_1c_compress
  rejects level 999. Use `plzo_1c_999_compress` instead.

## Common to all levels

* Matches are at least 3 bytes long. A 3-byte match is used only with offset
  <= 8192, because only M1/M2 can code it. The window is 65535 bytes for
  1B and 16383 for 1C. Levels 1..99 have no maximum match length, and a match
  may run to the last input byte.
* Searching stops when fewer than 10 bytes remain (`ip + 10 > n`). The
  remaining bytes become literals, so inputs of up to 10 bytes are stored
  as literals.
* No lazy evaluation at levels 1..99. The match found at a position is
  always taken. lzo1b_999 is lazy (see below).
* **Encoding is shared by all levels, lzo1c_999 included:**
  * literal runs: `256 << k` chunks (k = 7..1, each used at most once while
    it fits), then 280 (`00 f8`), then `00 n-32` (32..279) or one byte (1..31);
  * a 3-byte match with offset <= 8192 becomes **M1** (match plus one
    literal) when the decoder is in literal state (after a literal run
    shorter than 280, or after an M1 or 1C M3 with literals) and exactly one
    literal follows before another match;
  * otherwise M2 if `L <= 8 && off <= 8192`, otherwise M3. In 1C, an M3
    carries the 1..3 literals that follow it when another match follows;
  * end marker `21 00 00`.
  plzo emits each match one step late, so it knows how many literals follow.

## Levels 1, 2, 3 (4-byte hash, primary and secondary slot)

* One table of 16384 positions. Hash of the 4 bytes at `p`:
  `x = p0 ^ p1<<5 ^ p2<<10 ^ p3<<16`, `h = ((x * 33) >> 5) & 0x3fff`.
  It was recovered from bit-flip pairs that collide: a bit 5 of byte 0 cancels
  bit 0 of byte 1, and so on.
* The search starts at position 1, so position 0 is never inserted.
* At position `ip`, with primary candidate `c = T[h]`:
  * empty, or beyond the window: no match, `T[h] = ip`;
  * `off <= 8192`, or the 4th bytes are equal: `c` is the only candidate.
    The result is a match if the first 3 bytes are equal, and `T[h] = ip` in
    every case;
  * otherwise (far, and the 4th bytes differ): use the **secondary slot**
    `s = (h & 0x7ff) ^ 0x201f` with the same rules. Then `T[s] = ip`, whether
    or not it matched. The primary entry is kept.
  * A 3-byte result with offset > 8192 is dropped.
* After a match of length L at `ip`, level 2 also writes `ip+1` and level 3
  writes `ip+1` and `ip+2`, to `T[h(q)]` directly. Other positions inside
  a match are not inserted.

## Levels 4..9, 99 (3-byte hash, buckets, shared write counter)

* Bucket index `((0x9f5f * (((p0<<5 ^ p1)<<5) ^ p2)) >> 5) & (2^bits - 1)`,
  with `DD` entries per bucket.
* **Writes go to entry `g mod DD`**, where `g` is one counter shared by all
  buckets and incremented by every write. This is why a position's survival
  depends on unrelated earlier matches (observed as an apparent "parity"
  effect).
* Search: scan the bucket in entry order. Keep the longest match (the first
  one wins ties), and stop as soon as a match of length >= 9 is found. The
  "3 bytes needs offset <= 8192" test is applied *after* the scan, so a far
  3-byte match found first hides an equally long near one.
* Every searched position is written (match or not). After a match, the
  positions `ip+k` for `k` in the level's insert set (and `k < L`) are also
  written, each through the counter.
* The search starts at position 0.

| level | bits | DD | inserted inside a match | status |
|---|---|---|---|---|
| 4 | 13 | 2 | ip+1 | exact |
| 5 | 13 | 2 | ip+1, ip+2 | exact |
| 7 | 12 | 4 | ip+1, ip+2 | exact |
| 6, 8, 9, 99 | ? | ? | includes positions up to the match end | not solved |

### What is known about 6, 8, 9, 99

* Single-collider eviction tests group the levels as {1,2,3}, {4,5,6},
  {7,8}, {9} and {99,999}. That suggests 6 has the bucket shape of 4/5 and 8
  that of 7. 99 has a 4x larger table (524288 bytes).
* After a long run, the next match often has offset 1 relative to the
  **last** position of the previous match. So these levels insert positions
  up to the match end, not only `ip+1..ip+2`. Insert sets "all", "every
  second", "first k plus last", combined with nice = 3/9/∞ and DD = 2/4/8, did
  not reproduce the reference. Each guess changes the counter `g` and
  therefore which entries survive, so near misses are hard to tell apart.
* lzo1b_9 and 99 prefer *older* offsets on equal length more often than
  4/5/7, which may mean another scan order or a larger DD.

## lzo1b_999

This is the lzo1c_999 parser of COMPRESSOR-1C-2A.md (3-byte hash chains,
`max_chain = 2048`, maximum length 2048, one position of lazy evaluation with
the same gain rules) with a 65535-byte window and LZO1B coding. An M3 cannot
absorb literals in LZO1B, so in the lazy rule `fold` is 0 after an M3, and 1
after a 3-byte match that followed 1..279 literals. Byte-exact on all files
and fuzz inputs tested.

## Verification

`tests/cmp_1bc.c` compares every level with the reference, byte for byte, on
files and on structured random inputs (noise, small alphabets, runs, near and
far copies, short repeated keys, up to 300 KB). It also decodes each stream
with plzo's decoders:

    cc -O2 -std=c99 -Ic tests/cmp_1bc.c c/plzo_1bc_c.c c/plzo_1b_d.c \
       c/plzo_1c_d.c -ldl -o cmp_1bc
    ./cmp_1bc [-l b1,c4,b999] file...      # or: --fuzz COUNT [SEED]
