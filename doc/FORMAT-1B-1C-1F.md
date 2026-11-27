# LZO1B, LZO1C and LZO1F bitstreams

Written from black-box observation only: crafted streams were fed to the
`lzo1b/1c/1f_decompress_safe` functions of the system `liblzo2.so.2` and the
return code, output length and output bytes were recorded (see
`PROVENANCE.md`). No LZO source code was read and the library was not
disassembled. Every rule here is checked by `tests/fuzz_1bcf.c` against the
reference decoders.

Notation: `t` is the instruction byte, `o` the next byte, `op` the number of
bytes already produced, `slen` the input length and `cap` the output capacity.
"LE16" means `b0 | b1 << 8`. A stream has no header and no length field.

## Shared idea

All three formats alternate literal runs and matches, and the decoder keeps
one bit of state:

* **M state** (start of stream, or after a match that had no trailing
  literals): a byte `< 32` starts a **literal run**.
* **L state** (after literals): a byte `< 32` is a **short match**, because
  a literal run never directly follows literals.

Bytes `>= 32` mean the same thing in both states.

Extended lengths ("ext", with base `B`): the length field is 0, followed by
`z` zero bytes and one non-zero byte `n`, giving `B + 255*z + n`.

## LZO1B

| state | byte `t` | meaning |
|---|---|---|
| M | `0x01..0x1f` | literal run of `t` bytes; next state L |
| M | `0x00 n`, `n < 248` | literal run of `32 + n` bytes; next state L |
| M | `0x00 0xf8` | literal run of 280 bytes; **state stays M** |
| M | `0x00 n`, `n >= 249` | literal run of `256 << (n - 248)` bytes (512 to 32768); **state stays M** |
| L | `0x00..0x1f o` | **M1**: match of length 3, offset `1 + t + 32*o` (1..8192), then **exactly one literal byte**; state stays L |
| any | `0x20..0x3f b0 b1` | **M3**: length `(t & 31) + 3` (4..34); if `t == 0x20` the length is ext with base 31, plus 3 (so 35 and up). Offset `LE16(b0,b1)` (1..65535). Offset 0 is the end marker. Next state M |
| any | `0x40..0xff o` | **M2**: length `(t >> 5) + 1` (3..8), offset `1 + (t & 31) + 32*o` (1..8192). Next state M |

End marker: an M3 whose offset is 0. Compressors write `21 00 00`; the length
bits are ignored. Empty input compresses to `21 00 00`.

Matches may overlap their own output (offset < length copies byte by byte).

## LZO1C

Identical to LZO1B except for the M3 operand:

* `off = (b0 & 63) | (b1 << 6)` (1..16383; 0 is the end marker);
* `b0 >> 6` = number of **trailing literals** (0..3) copied right after the
  match. With 1..3 trailing literals the next state is L, otherwise M.

So LZO1C trades M3 range (16 KiB instead of 64 KiB) for the ability to put
up to three literals after an M3 without a separate literal-run byte.

## LZO1F

LZO1F is closer to LZO1X: every match carries a 2-bit trailing literal count.

| state | byte `t` | meaning |
|---|---|---|
| M | `0x01..0x1f` | literal run of `t` bytes; next state L |
| M | `0x00 ...` | literal run, ext length with base 31 (32 and up); next state L |
| L | `0x00..0x1f o` | **short far match**: length 3, offset `2049 + (t >> 2) + 8*o` (2049..4096), `t & 3` trailing literals |
| any | `0x20..0xdf o` | **M2**: length `(t >> 5) + 2` (3..8), offset `1 + ((t >> 2) & 7) + 8*o` (1..2048), `t & 3` trailing literals |
| any | `0xe0..0xff b0 b1` | **M3**: length `(t & 31) + 2` (3..33); if `t == 0xe0` the length is ext with base 31, plus 2 (34 and up). `v = LE16(b0,b1)`; offset `v >> 2` (1..16383), `v & 3` trailing literals. Offset 0 is the end marker |

After a match, the trailing literals (0..3) are copied. If there were any, the
next state is L, otherwise M. Unlike LZO1B/1C, every literal run, of any
length, leads to state L.

End marker: M3 with `v >> 2 == 0`. Compressors write `e1 00 00`. The length and
the literal bits are ignored. Empty input compresses to `e1 00 00`.

## Format differences at a glance

| | 1B | 1C | 1F |
|---|---|---|---|
| long literal run | `00 n`: 32+n, or 256<<(n-248) | same as 1B | ext, base 31 |
| state after long run (n >= 248) | M | M | L |
| short match in L state | len 3, off 1..8192, +1 literal | same | len 3, off 2049..4096, +0..3 literals |
| M2 | len 3..8, off 1..8192 | same | len 3..8, off 1..2048, +0..3 literals |
| M3 | len 4.., off 1..65535 | len 4.., off 1..16383, +0..3 literals | len 3.., off 1..16383, +0..3 literals |
| end marker | `21 00 00` | `21 00 00` | `e1 00 00` |

## How the reference reports errors

`*dlen` always returns the number of bytes written before the failing check.
No partial copies happen: each copy is checked as a whole before it is done.
Return codes: `-4` input overrun, `-5` output overrun, `-6` lookbehind
(offset > `op`), `-7` EOF not found, `-8` end marker before the end of input.

### LZO1B / LZO1C (in order)

1. Top of loop: if the input is used up, return `-7`.
2. Literal run: read the `00 n` byte if present (`-4` if missing), then check
   input (`-4`) **before** output (`-5`) for the run length.
3. M1: check that 2 input bytes remain (operand and literal, `-4`), then that 4
   output bytes are free (`-5`, before any copy), then the offset (`-6`).
4. M2: operand present (`-4`), then offset (`-6`), then output (`-5`).
5. M3: ext bytes and the 2 operand bytes must be present (`-4`). Offset 0: if
   input ends exactly here, return OK (0); if input remains, `-8`. Otherwise
   check the offset (`-6`), then output for the match (`-5`), copy, then (1C)
   input for the trailing literals (`-4`) before output (`-5`).

### LZO1F (in order)

1. Top of loop (M state): if the input is used up, `-7`.
2. Literal run: ext bytes must be present (`-4`). Then output (`-5`) is
   checked **before** input, and the input check asks for `t + 1` bytes (the
   run plus the next instruction byte), `-4`.
3. After any literals (state L) the next instruction byte is read and then **at
   least one more input byte must follow**, otherwise `-7` (not `-4`). So a
   stream that ends with a single opcode byte after literals is reported as
   "EOF not found".
4. M3: ext and 2 operand bytes present (`-4`). Offset 0 behaves as for 1B.
5. M2 and the short far match: the operand byte is **not** bounds-checked.
   Then offset (`-6`), output for the match (`-5`), copy.
6. Trailing literals `k > 0`: output (`-5`) then input for `k + 1` bytes
   (`-4`), copy, then step 3.

An oddity in 1F: in M state, an M2 that is the last byte of the input reads
its operand from past the end, and the "remaining input" checks that follow
pass because the position is already beyond the end. The reference can then
copy up to 3 trailing "literals" from past the end and read one more opcode
byte before it returns `-7` at the next check. plzo never reads past
`src + slen`. It treats those bytes as zero, which gives exactly the
reference's result whenever the bytes after the input are zero. If they are
not zero, results can differ, but only on that error path: the return code is
an error in both decoders, with different garbage bytes, and sometimes `-5`
or `-6` in place of `-7` because the offset comes from the garbage.

## Compressor observations (for future byte-exact work)

* `lzo1b_N` and `lzo1c_N` give identical output on small inputs (for example
  the sample string, and 1000-byte low-entropy inputs at every level). On
  real files they differ (only 5 of 160 file×level pairs were identical),
  probably because 1C folds 1–3 literals into the preceding M3 and has a
  smaller M3 window. Not investigated further.
* Long literal runs (1B/1C) are split by decreasing powers: each
  `256 << k` code (32768 down to 512) is used at most once while it still
  fits, then `00 f8` (280) if 280 or more remain, then the rest as `00 n`
  (32..279) or a short byte (1..31).
* lzo1b/1c levels 1–9 and 99/999 all emit M1. lzo1c levels emit M3 with 1–3
  trailing literals.
* `lzo1f_1` never emits the short far match (2049..4096); `lzo1f_999` does.
  Both use trailing-literal counts on M2/M3 heavily.
* On "hello hello hello world, hello world!!", levels 1 (1B, 1C, 1F) take the
  greedy first match ("hello h" + 11-byte match), while 9/99/999 (and
  `lzo1f_999`) find the longer 12-byte match at "hello ".
