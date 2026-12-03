# lzo1b / lzo1c compressors (levels 1..9, 99, 999): reconstructed behaviour

Written from black-box observation only. The only oracle was the system
`liblzo2.so.2` (`lzo1b_N_compress`, `lzo1c_N_compress`, `lzo1b_compress`,
`lzo1c_compress`) loaded at run time. Crafted inputs and real files were
compressed, the output token streams were decoded, and the results were
compared with plzo's model. For levels 6, 8, 9 and 99 the work memory the
caller passes was also read back after each call: it holds the dictionary,
so it shows which positions were written to which slot (`tests/wrkdump.c`).
No LZO source was read and the library was not disassembled. Implementation: `c/plzo_1bc_c.c`. Harness: `tests/cmp_1bc.c`.
Bitstreams: `doc/FORMAT-1B-1C-1F.md`.

## Status

| function | byte-exact |
|---|---|
| lzo1b_1..9, lzo1b_99, lzo1b_999 | yes (corpus + fuzz) |
| lzo1c_1..9, lzo1c_99 | yes (corpus + fuzz) |
| lzo1c_999 | yes, separately: `plzo_1c_999_compress` (see COMPRESSOR-1C-2A.md) |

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
* **One write counter `g`, shared by all buckets.** A write "through the
  counter" goes to entry `g mod DD` and advances `g`. This is why a
  position's survival depends on unrelated earlier matches.
* The search starts at position 0 and stops when fewer than 10 bytes remain.
  Each searched position is written once through the counter, after its
  search, whether it matched or not.
* A 3-byte result with offset > 8192 is dropped *after* the scan, so a far
  3-byte match found first hides an equally long near one.

| level | bits | DD | family | search |
|---|---|---|---|---|
| 4 | 13 | 2 | plain, inserts ip+1 | stop at 9 |
| 5 | 13 | 2 | plain, inserts ip+1, ip+2 | stop at 9 |
| 6 | 13 | 2 | short-match, K = 4 | stop at 9 |
| 7 | 12 | 4 | plain, inserts ip+1, ip+2 | stop at 9 |
| 8 | 12 | 4 | short-match, K = 8 | stop at 9 |
| 9 | 12 | 4 | fill | nearer from 9 |
| 99 | 13 | 8 | fill | longest |

**Families** (what is written besides the searched position):

* *plain* (4, 5, 7): after a match of length L, the listed `ip+k` (k < L)
  go through the counter.
* *short-match* (6, 8): after a match of L <= 8 bytes, **every** position
  inside it (`ip+1 .. ip+L-1`) is written to **entry 0** of its own bucket,
  without the counter; after a longer match, `ip+1 .. ip+K` go through the
  counter.
* *fill* (9, 99): before its counter write, a searched position (except
  position 0) also takes **every entry of its bucket that is empty or out of
  the window**, so a fresh bucket holds DD copies of it. After a match,
  every position inside it goes to entry 0 of its bucket, without the
  counter.

**Search rules** (the bucket is scanned in entry order, 0 to DD-1):

* *stop at 9*: keep the longest match, the first one on ties, and stop at
  the first one of 9 bytes or more.
* *longest*: keep the longest, first one on ties, never stop.
* *nearer from 9*: keep the longest (first on ties) while the best is
  shorter than 9 bytes. From 9 bytes on, a later candidate replaces the best
  only if it is **nearer** and, with both lengths counted up to 10, **longer
  or also at 10**. So a farther 17-byte match does not displace a 9-byte one
  found first, and a nearer 10-byte match does displace a 15-byte one.

### How they were found

Reading the work memory after each call gives the dictionary itself. Slots
are pointer-sized; slot `b*DD + j` is entry j of bucket b. Compressing
growing prefixes of a file and diffing the dumps gives the writes made at
each step. That showed the bucket shapes (12/4 for level 9, 13/8 for 99),
the entry-0 writes of positions inside a match, the fill of empty entries,
and that the counter entry is (number of searched positions so far) mod DD
(165/165 writes on a text file). The search rules were then fitted on the
candidate sets visible in the dump (bucket contents, true match lengths,
chosen offset): "nearer from 9" explains 405 of 406 decisions on five
files; the last one is a position written inside the preceding match,
which a prefix dump only shows one step later.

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
with plzo's decoders. Every level is byte-identical on all 438 corpus files
(whole, up to 2 MB) and on 3000 fuzz inputs per level:

    cc -O2 -std=c99 -Ic tests/cmp_1bc.c c/plzo_1bc_c.c c/plzo_1b_d.c \
       c/plzo_1c_d.c -ldl -o cmp_1bc
    ./cmp_1bc [-l b1,c4,b999] file...      # or: --fuzz COUNT [SEED]
