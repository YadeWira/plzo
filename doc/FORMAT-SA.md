# plzo -sa: the transformed stream (EXPERIMENTAL, version 0)

The zpaq-std codec `lzop0` (`plugins/zpaqstd/zs_plzo.c`) takes lzop files
(`.lzo`, `.tzo`, initramfs images compressed with lzop) and stores them with
their LZO blocks undone, so that a context-mixing model sees the data itself.
Extraction rebuilds the file byte for byte: either plzo's native code
(`plzo_sa_lzop_decode`) or, in any zpaq without the plugin, the block's ZPAQL
PCOMP (`plugins/zpaqstd/sa/plzo_sa.zl`).

The same stream, between a magic and a trailer with the original's size and
BLAKE3, is the body of the `.plpc` file of `plzo pc` ([FORMAT-PLPC.md](FORMAT-PLPC.md)).

**This format is not frozen.** The codec name carries its version (`lzop0`);
a change makes a new name, and what has been written keeps being read.

## The golden rule

A block is undone only when plzo recompresses its data to exactly the same
bytes (same method, same level, `lzo1x_optimize` for LZO1X-999); everything
else (blocks plzo does not rebuild, stored blocks, end markers, padding, bytes
after the last member, zpaq-std's fragment list) is copied verbatim. zpaq-std
then decodes the whole block and compares it with the file before writing.
`zpaqstd_detect_v1` answers 1 when at least one block is undone, 2 for an
lzop file with nothing to undo, 0 for anything else.

## Layout

All integers little-endian.

```
"PZ" u8 version (0) u8 kind (1 = lzop)
record*
```

| tag | record | content |
|---|---|---|
| 0 | END | the end; nothing may follow |
| 1 | MEMBER | `u16 hlen`, then `hlen` bytes: the member's magic, header and extra field, verbatim. The blocks that follow use its method and level. |
| 2 | BLOCK | `u32 ulen`, `u8 nck`, `nck` x 4 bytes (the block's checksums, verbatim), `ulen` bytes: what the block's LZO1X stream decodes to (filtered bytes when the member has a filter). Rebuilt as: `ulen` and `clen` (big-endian), the checksums, the recompressed stream of `clen` bytes, which must be shorter than `ulen`. |
| 3 | RAW | `u32 n`, then `n` bytes copied verbatim |

## Methods

| lzop method | compressor | in the ZPAQL decoder |
|---|---|---|
| 1, LZO1X-1 | `lzo1x_1` | yes |
| 2, LZO1X-1(15) | `lzo1x_1_15` | yes |
| 3, LZO1X-999 | `lzo1x_999` at the header's level (1-9), then `lzo1x_optimize` (exact) | yes |

## The block's ZPAQL

`comp 9 16 20 $1+2 8` with a context-mixing model (an order-0 ICM, ISSEs of
orders 1 to 5, a match model and a mixer: `sa/model_m4.cfg`), and the PCOMP
compiled from `sa/plzo_sa.zl` by `tools/zpaql/zpaqlc.py` (from PJA). The PCOMP
has the three compressors: LZO1X-1, LZO1X-1(15) and LZO1X-999 (levels 1-9,
the model of [COMPRESSOR-1X-999.md](COMPRESSOR-1X-999.md)) followed by
`lzo1x_optimize`. H is 2^20 words (4 MB: LZO1X-999's hash chains and one
entry per position of an lzop block); M holds the segment, a work area for one
compressed block and its optimized copy (`$1+2`).
