# lzo1c_999 and lzo2a_999: reconstructed compressor behaviour

Written from black-box observation only. The only oracle was the system
`liblzo2.so.2` (`lzo1c_999_compress`, `lzo2a_999_compress`) loaded at run time;
crafted probes and real files were compressed and the output token streams
were compared with plzo's model. No LZO source was read and the library was
not disassembled. Implementation: `c/plzo_1c_999.c`, `c/plzo_2a_999.c`;
harness: `tests/cmp_1c2a.c`.

Neither function has a level parameter. Both use the same match finder as
plzo's lzo1x_999 model (see `c/plzo_1x_999.c`), with fixed parameters.

## Shared match finder

* Every input position is inserted (also positions inside matches).
* Hash chains keyed by a 3-byte bucket
  `h = ((0x9f5f * (((a << 5 ^ b) << 5) ^ c)) >> 5) & 16383`.
  Different keys that land in one bucket share the chain. Candidates are
  visited newest first, and **every** visited entry (even one whose 3 bytes
  differ) costs one unit of the per-search budget.
* `max_chain = 2048` for both formats (probe: 2047 decoys with the same key,
  or with colliding keys, still let the true match be found; 2048 hide it).
  The lookahead search uses the full budget too (no "good length" cut).
* Longest match wins; ties go to the first found (most recent, smallest
  offset). A search stops early when the match reaches the maximum possible
  length (2048 or the end of the input).
* Maximum match length 2048 in both formats.
* Window: 1C max offset 16383, 2A max offset 8191.
* 2A only: length-2 matches come from an exact "most recent occurrence of
  this byte pair" table, used when the chains give nothing of length >= 3.
* No "better match" substitutions (a one-byte-shorter match at a cheaper
  offset is never preferred).

## Parse: one position of lazy evaluation

Both use `try_lazy = 1` (a better match two positions ahead is never taken)
and no `max_lazy` limit (a 2047-byte match is still checked against the next
position). At position `p` with a codable match `(L, off)`, the match at
`p + 1`, `(L1, off1)`, if codable, makes `p` a literal when

    L1 >= L + gain

### LZO1C

Codable: `L >= 4`, or `L == 3` with `off <= 8192`. Let "M2-type" mean
`L <= 8 && off <= 8192` (coded as M2, or as M1 when it qualifies).

`gain = base + penalty`, where `penalty = 1` if the current match is
M2-type and `off1 > 8192`, else 0 (note: this depends only on the offset, not
on whether L1 itself would be M2-coded).

`base` depends on how the extra literal would be coded. Let `lits` be the
number of literals since the previous match and `fold` what the previous match
can absorb: 3 after an M3-coded match, 1 after a 3-byte match that was itself
preceded by 1..279 literals (it may become M1), 0 otherwise (M2, or start of
input).

| situation | base |
|---|---|
| `lits < fold` (literal folds into the previous M3/M1) | 0 |
| `lits == fold` (literal would open a new literal run, incl. `lits == 0` after M2) | never lazy |
| `lits > fold` (extends an existing run) | 1 |

The cost of crossing 31 -> 32 literals (one-byte to two-byte run header) is
not considered.

### LZO2A

Codable: `L >= 3`, or `L == 2` with `off <= 256`. "Short" means
`L <= 5 && off <= 256`. `gain = 1`, plus 3 if the current match is short and
the next is not (by its own L1/off1).

## Encoding

### LZO1C

* Literal runs: chunks of `256 << k` (k = 7..1, each at most once while it
  fits), then 280 (`00 f8`) if >= 280 remain, then `00 n-32` (32..279) or one
  byte (1..31). Same as the other 1B/1C compressors.
* A 3-byte match with `off <= 8192` is coded as **M1** (match + exactly one
  literal) when it is preceded by a literal run of 1..279 bytes (or follows an
  M1 / an M3 with folded literals), exactly one literal follows it, and
  another match follows that literal (never at the end of the input). A
  preceding run of 280 or more literals disables M1 even though the run's last
  chunk leaves the decoder in literal state.
* Otherwise M2 when `L <= 8 && off <= 8192`.
* Otherwise M3; 1..3 following literals are folded into it only if another
  match follows (literals at the end of the input always form a separate run).
* End marker `21 00 00`.

### LZO2A

Short form for `L <= 5 && off <= 256`, long form otherwise (`L >= 10` uses the
extended length). Flag bytes are reserved at the moment the first bit of a new
flag byte is needed. End marker: bits `1 1`, then `20 00`.

## Verification

`tests/cmp_1c2a.c` compares both compressors with the reference byte for byte
on files and on structured random inputs (noise, small alphabets, runs, near
and far copies, many candidates for one key, sizes up to 300 KB), and checks
that plzo's decoders round-trip every stream.
