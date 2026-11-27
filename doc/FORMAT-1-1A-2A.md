# LZO1, LZO1A and LZO2A bitstreams

Written from black-box observation only: every rule below was inferred by
feeding inputs to the system `liblzo2.so.2` (compressors and decoders) and
then confirmed by differential fuzzing (`tests/fuzz_1_2a.c`). Decoders:
`c/plzo_1_d.c` (LZO1 and LZO1A share one routine), `c/plzo_2a_d.c`.

Notation: `off` is the distance back from the current output position
(1 = previous byte). Matches may overlap their own output (byte-by-byte copy
semantics, so `off = 1` repeats one byte). None of these formats has a
header, a checksum or a preset dictionary.

## LZO1

A sequence of byte-aligned instructions. **There is no end marker**: decoding
stops when the input is exhausted. Empty input decodes to empty output.

Let `t` be the instruction byte.

| `t` | meaning |
|---|---|
| `1..31` | literal run: copy the next `t` input bytes |
| `0` | long literal run: read byte `n`; count = `n + 32` if `n <= 248` (32..280), else `256 << (n - 248)` (512, 1024, ..., 32768 for `n = 249..255`); copy that many input bytes |
| `32..255` | match: read byte `B`; `off = 1 + (t & 31) + B * 32` (1..8192); `L = t >> 5`; length = `L + 2` (3..8) if `L < 7`, else `9 + E` where `E` is one more byte (9..264) |

Byte order for a long match: `t`, `B`, `E`.

Any instruction may follow any other (a literal run may follow a literal
run, a match may follow a match).

Reference decoder behaviour (no bounds checking): it loops while input
remains; at the end it returns OK when exactly all input was consumed and
"input overrun" (-4) when the last instruction read past the end. It never
checks the output capacity nor the look-behind distance. plzo's decoder is
always bounds-checked: -4 for truncated input, -5 for output capacity, -6
for an offset reaching before the start of the output. On every valid
stream both decoders give identical results.

## LZO1A

Same as LZO1, plus one context-dependent instruction. The decoder keeps one
bit of state, "previous instruction emitted literals":

* set by a literal run of `1..31` bytes or a `0, n` run with `n <= 247`
  (32..279 bytes), and by the combined form below;
* cleared by a match, and by a `0, n` run with `n >= 248` (280 bytes or
  more) - so a huge run may be followed directly by another literal run;
* initially clear (a stream starts like "after a match").

When the state is set, an instruction byte `t < 32` is **not** a literal
run but: read `B`, copy a 3-byte match from `off = 1 + t + B * 32`
(1..8192), then copy exactly **one** literal byte from the input. The state
stays set. Bytes `t >= 32` mean the same match as in LZO1 in both states.

LZO1 streams that never place a short literal run directly after another
literal run are also valid LZO1A streams with the same meaning; the LZO1A
compressor output differs from LZO1 only by using the combined form
(e.g. LZO1 `39 00 01 62` becomes LZO1A `19 00 62`).

## LZO2A

Byte-aligned operands interleaved with **flag bytes**. Flags are consumed
one bit at a time, least significant bit first. A new flag byte is read
from the input stream at the moment a bit is needed and the current flag
byte is used up (lazily; it is read *after* any operand bytes of the
previous instruction, and in the middle of an instruction if that
instruction needs more bits).

Instructions (bits in reading order):

| bits | meaning |
|---|---|
| `0` | literal: copy one input byte |
| `1 0 a b` | short match: length = `2 + a + 2*b` (2..5); then read byte `D`, `off = D + 1` (1..256) |
| `1 1` | long match: read bytes `B1`, `B2`; `off = (B1 & 31) | B2 << 5` (0..8191); `L = B1 >> 5` |

Long match with `L != 0`: length = `L + 2` (3..9). If `off == 0` this is
the **end of stream** marker (the compressor always writes `L = 1`, i.e.
bytes `20 00`).

Long match with `L == 0`: extended length follows: a run of `z` zero bytes
then one non-zero byte `x`; length = `9 + 255*z + x` (10 and up). Here
`off == 0` is **not** an end marker but a look-behind error.

Unused bits of the last flag byte are ignored (compressor writes zeros).
Examples: empty input = `03 20 00`; `"a"` = `06 61 20 00`.

### Error behaviour of the reference safe decoder (matched exactly)

* Before every instruction: if no input bytes remain (even if flag bits
  remain), result -7 (EOF not found). Empty input therefore gives -7.
* Any read of a flag byte, literal or operand past the end: -4.
* Literal: input checked before output capacity (-4, then -5).
* Short match: output capacity checked first (-5), then `off` against the
  bytes already produced (-6).
* Long match: `off` checked first (-6; includes `off == 0` with extended
  length), then output capacity (-5).
* End marker: OK if it is exactly the last input byte, else -8 (input not
  consumed).
* On error, `*dlen` = bytes produced by the instructions completed before
  the failing one (a failing literal or match writes nothing).

## Observations about the reference compressors (not needed to decode)

* `lzo1_compress` / `lzo1a_compress` and their `_99` versions produce the
  same literal-run layout on incompressible data: a run is split greedily
  into the largest power of two from 512 up to 4096 (`0, 249..252`), then
  a 280 chunk (`0, 248`), then the remainder (`0, n` or `1..31`). 4096 is
  the largest chunk seen even though the decoder accepts up to 32768.
* Matches are capped at 264 bytes. On a long run of one byte the fast
  compressor emits `L2 M264@1 M264@264 ...` (it matches against the start
  of the previous chunk) and ends with 3 trailing literals; `_99` emits
  `L1 M264@1 M264@1 ...` and matches to the very end. The fast compressor
  does not start matches in the last few bytes (3-byte tail kept literal);
  `_99` finds longer/earlier matches (e.g. for "hello hello hello world,
  hello world!!" it starts the first match one byte earlier).
* Minimum match length is 3 in LZO1/LZO1A; LZO1A uses the combined
  `M3 + 1 literal` form whenever a 3-byte match lies between literals.
* `lzo2a_999_compress`: minimum match 2; short form for lengths 2..5 with
  `off <= 256`, long form otherwise; always terminates with `20 00`.
