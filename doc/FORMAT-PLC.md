# The `.plc` file (EXPERIMENTAL, version 0)

`plzo rr FILE.lzo` writes `FILE.lzo.plc`: the lzop file's `.plpc` (its LZO
blocks undone, [FORMAT-PLPC.md](FORMAT-PLPC.md)), compressed by lz6. It is
plzo's second way to make a `.lzo` smaller (precompression and an
algorithm); `plzo x FILE.lzo.plc` rebuilds `FILE.lzo` byte for byte.
Implementation: `pas/plzoplc.pas` (the container), `pas/plzolz6.pas` (lz6's
binding), `vendor/lz6/` (lz6 itself, [VENDOR.md](../vendor/lz6/VENDOR.md)).

**This format is not frozen.** It may change until a 0.9.x; a `.plc` that a
release has written keeps being read by every later one
([STABILITY.md](STABILITY.md)).

## The golden rule

`rr` is `pc` with a compressor after it, and keeps `pc`'s rule: a block is
undone only when plzo recompresses its data to exactly the same bytes, and
everything else is kept as it is. `rr` writes the `.plc` only after a second
thread has decompressed the lz6 frame as it was written, rebuilt the `.lzo`
from the `.plpc` inside it and compared it with the input (unless
`--no-verify`). `x` checks the lz6 frame's checksum, then the rebuilt
file's size and BLAKE3 against the `.plpc`'s trailer, before the output
takes its name.

## Layout

```
89 50 4C 43 0D 0A 1A 0A      magic: "\x89PLC\r\n\x1a\n"
u8   version                 0
u8   method                  1: lz6
u8   level                   what it was written at (1 .. 15); information only
u8   reserved                0
...  one lz6 frame           its content: the .plpc, from its magic to its trailer
```

Nothing follows the frame: bytes after it are damage. The magic follows the
`.plpc`'s (and lzop's and PNG's).

### The lz6 frame

An lz6 frame ([lz6](https://github.com/YadeWira/lz6), MIT) as lz6 2.x
writes it, with:

| field | value | why |
|---|---|---|
| block codec | sequence (`LZ6F_blockCodec_seq`) | lz6's entropy-coded codec, its smaller one |
| block size | 64 MiB (`LZ6F_max64MB`) | the codec's matches reach 32 MiB back; 16 MiB blocks lose 5 % (text) to 19 % (binaries) on the tars below, 256 MiB ones gain nothing |
| blocks | independent | no state crosses a block: they can be coded and decoded on several threads, and the frame is the same |
| content checksum | on (XXH32) | the `.plpc` checked before it is rebuilt |
| content size | not written | `rr` streams |

The decoder takes any frame lz6 2.x reads; the encoder's bytes may change
with lz6's version (its levels are not frozen), the format does not.

## Levels

`rr -1` .. `rr -15` are lz6's levels (default `-9`). Two 48 MB tars (text,
and Linux binaries), compressed by lzop `-3`: `inc.tar.lzo` 14,005,619 B and
`bin.tar.lzo` 18,481,455 B. `plzo rr` (all of it: `pc`'s work, lz6 2.5.0 and
the check on its second thread), one file, on a Xeon E5-2697A v4 under a load
of about 60: the sizes are exact, the times only a rough guide.

| | text `.plc` | time | binaries `.plc` | time | memory |
|---|---|---|---|---|---|
| `rr -1` | 6,895,693 | 3 s | 10,473,620 | 4 s | 190-250 MB |
| `rr -3` | 6,565,284 | 8 s | 9,402,512 | 15 s | 190-250 MB |
| `rr -5` | 6,402,862 | 6 s | 9,306,362 | 5 s | 230-290 MB |
| `rr -7` | 6,260,524 | 14 s | 8,577,909 | 59 s | 640-690 MB |
| `rr -9` | 5,795,877 | 25 s | 8,395,534 | 20 s | 640-690 MB |
| `rr -11` | 5,664,744 | 117 s | 8,348,248 | 127 s | 640-690 MB |
| `rr -13` | 5,655,816 | 66 s | 8,293,149 | 64 s | 660-730 MB |
| `rr -14` | 5,391,655 | 45 s | 7,357,784 | 80 s | 480-560 MB |
| `rr -15` | 5,367,948 | 61 s | 7,345,085 | 118 s | 480-560 MB |
| for comparison: `xz -9` on the `.lzo` | 10,794,472 | | 11,102,896 | | |
| `xz -9` on the `.plpc` | 5,447,768 | | 7,407,208 | | |

Levels 14 and 15 write a kind of lz6 block that lz6 2.1.0 does not read: a
plzo built with it calls such a `.plc` damaged. `x` is slower on them (2 to 8 s
here).

`x` on a `.plc` of levels 1 to 13 takes under 1 s and ~70 MB here (lz6's block and tables, and
the LZO recompression of the `.plpc`, which is what costs time on a
LZO1X-999 file). lz6's matches reach 32 MiB back and xz's 64 MiB: on a tar
whose repeats are farther apart than that, xz on the `.plpc` keeps the edge.
