# The `.plc` file (EXPERIMENTAL, version 0)

`plzo pc FILE.lzo` writes `FILE.lzo.plc`: the lzop file's `.plr` (its LZO
blocks undone, [FORMAT-PLR.md](FORMAT-PLR.md)), compressed by lz6. It is
plzo's second way to make a `.lzo` smaller (precompression and an
algorithm); `plzo x FILE.lzo.plc` rebuilds `FILE.lzo` byte for byte.
Implementation: `pas/plzoplc.pas` (the container), `pas/plzolz6.pas` (lz6's
binding), `vendor/lz6/` (lz6 itself, [VENDOR.md](../vendor/lz6/VENDOR.md)).

**This format is not frozen.** It may change until a 0.9.x; a `.plc` that a
release has written keeps being read by every later one
([STABILITY.md](STABILITY.md)).

## The golden rule

`pc` is `r` with a compressor after it, and keeps `r`'s rule: a block is
undone only when plzo recompresses its data to exactly the same bytes, and
everything else is kept as it is. `pc` writes the `.plc` only after a second
thread has decompressed the lz6 frame as it was written, rebuilt the `.lzo`
from the `.plr` inside it and compared it with the input (unless
`--no-verify`). `x` checks the lz6 frame's checksum, then the rebuilt
file's size and BLAKE3 against the `.plr`'s trailer, before the output
takes its name.

## Layout

```
89 50 4C 43 0D 0A 1A 0A      magic: "\x89PLC\r\n\x1a\n"
u8   version                 0
u8   method                  1: lz6
u8   level                   what it was written at (1 .. 13); information only
u8   reserved                0
...  one lz6 frame           its content: the .plr, from its magic to its trailer
```

Nothing follows the frame: bytes after it are damage. The magic follows the
`.plr`'s (and lzop's and PNG's).

### The lz6 frame

An lz6 frame ([lz6](https://github.com/YadeWira/lz6), MIT) as lz6 2.x
writes it, with:

| field | value | why |
|---|---|---|
| block codec | sequence (`LZ6F_blockCodec_seq`) | lz6's entropy-coded codec, its smaller one |
| block size | 64 MiB (`LZ6F_max64MB`) | the codec's matches reach 32 MiB back; 16 MiB blocks lose 5 % (text) to 19 % (binaries) on the tars below, 256 MiB ones gain nothing |
| blocks | independent | no state crosses a block: they can be coded and decoded on several threads, and the frame is the same |
| content checksum | on (XXH32) | the `.plr` checked before it is rebuilt |
| content size | not written | `pc` streams |

The decoder takes any frame lz6 2.x reads; the encoder's bytes may change
with lz6's version (its levels are not frozen), the format does not.

## Levels

`pc -1` .. `pc -13` are lz6's levels (default `-9`). Two 48 MB tars (text,
and Linux binaries), compressed by lzop `-3`: `inc.tar.lzo` 14,005,619 B and
`bin.tar.lzo` 18,481,455 B. `plzo pc` (all of it: `r`'s work, lz6 and the
check on its second thread), one file, on a loaded Xeon E5-2697A v4:

| | text `.plc` | time | binaries `.plc` | time | memory |
|---|---|---|---|---|---|
| `pc -1` | 6,966,246 | 1.7 s | 10,684,358 | 2.1 s | 190-240 MB |
| `pc -3` | 6,595,151 | 2.1 s | 9,522,630 | 2.4 s | 190-250 MB |
| `pc -5` | 6,434,414 | 2.7 s | 9,414,224 | 3.1 s | 230-280 MB |
| `pc -7` | 6,306,252 | 6.5 s | 8,738,230 | 6.6 s | 450-510 MB |
| `pc -9` | 5,924,250 | 14 s | 8,578,990 | 11 s | 450-510 MB |
| `pc -11` | 5,756,501 | 23 s | 8,511,313 | 23 s | 450-510 MB |
| `pc -13` | 5,711,072 | 65 s | 8,488,472 | 60 s | 450-510 MB |
| for comparison: `xz -9` on the `.lzo` | 10,794,472 | | 11,102,896 | | |
| `xz -9` on the `.plr` | 5,447,768 | | 7,407,208 | | |

`x` on a `.plc` takes ~0.5 s and ~70 MB here (lz6's block and tables, and
the LZO recompression of the `.plr`, which is what costs time on a
LZO1X-999 file). lz6's matches reach 32 MiB back and xz's 64 MiB: on a tar
whose repeats are farther apart than that, xz on the `.plr` keeps the edge.
