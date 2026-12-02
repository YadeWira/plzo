# lzo1x_999, lzo1y_999, lzo1z_999: reconstructed compressor behaviour

Written from black-box observation only. The only oracle was the system
`liblzo2.so.2` (`lzo1x_999_compress_level`, `lzo1y_999_compress_level`,
`lzo1z_999_compress_level`, with and without a preset dictionary) loaded at
run time; crafted probes, mutated real files and differential runs over a
corpus were compared with plzo's model. No LZO source was read and the library
was not disassembled. Implementation: `c/plzo_1x_999.c` (C) and
`pas/plzo999.pas` (FreePascal, identical output); harnesses:
`tests/cmp_999.c`, `tests/test_compat.py`, `tests/pas_diff.pas`.

Status: byte-identical for all three formats at levels 1 to 9, with and
without a dictionary, on 438 corpus files (200 KB each), on 1500 further files
(256 KB each) and on 60 whole files of up to 3 MB. `lzo1x_999_compress` is
level 8.

## Levels

| level | try_lazy | max_lazy | good_length | max_chain | better |
|---|---|---|---|---|---|
| 1 | 0 | - | - | 4 | no |
| 2 | 0 | - | - | 8 | no |
| 3 | 0 | - | - | 16 | no |
| 4 | 1 | 4 | - | 16 | no |
| 5 | 1 | 16 | 8 | 32 | no |
| 6 | 1 | 16 | 8 | 128 | no |
| 7 | 2 | 32 | 8 | 256 | no |
| 8 | 2 | 128 | 32 | 2048 | yes |
| 9 | 2 | 4096 | 4096 | 4096 | yes |

## Match finder

* Every input position is inserted, also positions inside matches.
* Hash chains keyed by a 3-byte bucket
  `h = ((0x9f5f * (((a << 5 ^ b) << 5) ^ c)) >> 5) & 16383`. Keys that
  collide share the chain; candidates are visited newest first and every
  visited entry, matching or not, costs one unit of `max_chain`.
* Length-2 matches come from an exact "most recent occurrence of this byte
  pair" table, used when the chains give nothing of length 3 or more.
* Window 0xbfff (49151) bytes, maximum length 2048. The longest match wins;
  ties go to the most recent candidate (smallest offset).
* Each position is searched at most once: by the step that reaches it first
  (as the current position or as a lookahead position); later steps reuse that
  result.
* **Stop rule.** Each searched position remembers the length its own search
  found. While searching at `p`, when a candidate `q` gives a new longest
  match `l` (and `l` is not already the maximum possible), the search ends
  there if `l` is longer than what `q`'s own search found. A position that
  was never searched (it was skipped inside a match) does not stop the
  search. This is what explains the "reduced budgets" that showed up in about
  0.5 % of the searches: the visible budget depends on the earlier parse, not
  only on the chain.
* The lookahead search (positions `p+1`, `p+2`) uses `max_chain / 4` when the
  current match is at least `good_length` long, `max_chain` otherwise.

## Parse

At the current position `p` with match `(L, off)` after the rules below:

* Not codable means a literal: `L < 2`; `L == 2` unless `off <= 1024` and
  1..3 literals precede it; `L == 3` beyond the M1-after-literals offsets
  (`M2_OFF + 1024`) after 4 or more literals.
* The stream never starts with a match (`lits == 0` at the start of the
  output), and never with a 2-byte match before the first match.
* Lazy evaluation, `try_lazy` positions ahead while `L < max_lazy`: the
  match `(L1, off1)` at `p + a` replaces the current one when
  `L1 >= L + gain`, with
  `gain = a + litpen(lits, lits + a) + 2 * (cost(L1, off1) - cost(L, off))`,
  floored at 0. `cost` is the bytes of the match code (2 for M1/M2, 3 for
  M3/M4 plus extension bytes); `litpen` is 2 when the literal run leaves the
  0..3 range, 1 when it leaves 4..18, else 0. The second position ahead is
  only looked at when the current match costs 3 bytes or more.
* When the better position is 2 or more ahead, the current match is first
  truncated to that many bytes with the same offset, if that is codable and
  not longer to code than the bytes it covers; otherwise the positions in
  between become literals.

## "Better match" rules (levels 8 and 9)

Applied to every search result, with `bo[k]` = the smallest offset seen in
that search reaching length `k`:

1. `L >= 10` beyond 16384 (an M4 that needs an extra length byte):
   `L - 1` at `bo[L - 1]` if that offset is within 16384. Then, if
   `(L - 1, that offset)` is not an M2, `L - 2` at `bo[L - 2]` if that is an
   M2 offset and smaller than `bo[L - 1]`.
2. Otherwise, an M2-sized match (`L <= M2_LEN + 1`) beyond M2's offsets:
   `L - 1` at `bo[L - 1]` if that is an M2 offset.

## LZO1Y

Same model; only the code parameters change: M2 is up to 14 bytes at offsets
up to 1024, and the M1 after literals reaches offset 2048.

## LZO1Z

M2 up to 8 bytes at offsets up to 1792 (M1 after literals up to 2816), and a
1-byte code for "the previous offset again" for 3 to 8 bytes (`R` below).

* The lazy gain counts `R` as free for the current match only, not for a
  match ahead.
* When the current match is an `R`, the position ahead is still searched (its
  result is remembered) but the `R` is kept.
* Levels 8 and 9:
  * a search result that is already an `R` skips the better-match rules;
  * the current (and each lookahead) match `(L, off)` becomes
    `(L - 1, previous offset)` when 4 <= L <= 9 and the previous offset is the
    nearest offset reaching `L - 1`. "Nearest" is taken for the raw length of
    the search when the better-match rules did not change it, and is not
    applied when they did, except at a position reached by a lazy step,
    where it is taken for the length after the rules;
  * an `R` made this way is emitted even where a 3-byte match would not be
    codable (after 4 or more literals).
* Literal counts of 1..3 go into the last byte of the previous match code.

## Preset dictionary

`*_999_compress_dict`: the dictionary's last 0xbfff bytes are indexed as if
they preceded the input (inserted, never searched, never written out); the
rest of the model is unchanged.
