# What does not change

plzo is at 0.2.0. Nothing here is frozen yet in the family's sense (a
format is frozen in a 0.9.x, and 1.0.0 comes with 7-Zip method IDs of
plzo's own). This page says what already cannot change, because it is
somebody else's format, and what will be frozen and when.

## LZO itself: fixed by definition

- **The nine LZO bitstreams** (LZO1, 1A, 1B, 1C, 1F, 1X, 1Y, 1Z, 2A) are
  LZO 2.10's. plzo reads and writes them as LZO 2.10 does
  ([FORMAT-1-1A-2A.md](FORMAT-1-1A-2A.md),
  [FORMAT-1B-1C-1F.md](FORMAT-1B-1C-1F.md)); no release changes them.
- **The decoders** give the same return code, the same output length and
  the same bytes as LZO 2.10's safe decoders on any input, damaged ones
  included. A release may only fix a case where they differ.
- **The compressors that are byte-exact stay byte-exact**: once a function
  writes what LZO 2.10 writes for every input tested, no later release may
  change its output. Programs that store LZO streams and rebuild them by
  recompressing (ytool, zpaq-std's `-sa`) depend on it. Today that is
  `lzo1x_1`, `lzo1x_1_11`, `lzo1x_1_12`, `lzo1x_1_15`, `lzo1y_1`, `lzo1`,
  `lzo1a`, `lzo1f_1`, `lzo1f_999`, `lzo1c_999`, `lzo2a_999`, `lzo1b_999`,
  `lzo1b`/`lzo1c` levels 1-5 and 7, `lzo1x_optimize`, and the levels 1-4
  of `lzo1x_999`, `lzo1y_999` and `lzo1z_999` (also with a preset
  dictionary, `*_999_compress_dict`).
- **The other compressors** (`lzo1x_999` and `lzo1y_999` levels 5-9,
  `lzo1z_999` 5-9, `lzo1b`/`lzo1c` 6, 8, 9, 99, `lzo1_99`, `lzo1a_99`)
  always write valid streams; their bytes may change between releases,
  each time closer to LZO 2.10's, until they match.
- **The C API** (`include/lzo/*.h`): LZO 2.10's names, types and values.
  `build/liblzo2.so.2` keeps LZO's soname and symbols.

## The `.lzo` file

lzop's format ([FORMAT-LZOP.md](FORMAT-LZOP.md)). `plzo a` writes what
lzop 1.04 writes for the same options and the same name, mode and mtime
(byte for byte where the compressor is exact: `-1` to `-6`), and `plzo x`
reads every file lzop writes. Not plzo's to change.

## plzo's own formats: not frozen yet

| format | where | status |
|---|---|---|
| the 7-Zip coder's framing (method `03 7F 70`, LZO1X) | [FORMAT-7Z.md](FORMAT-7Z.md) | experimental; frozen in a 0.9.x, after which every release reads it |
| the zpaq-std `-ma` codec `lzo1x` | `plugins/zpaqstd/` | one plain LZO1X stream per block, so any zpaq extracts it with the block's ZPAQL decoder (`lzo1x.zpaql`); the decoder freezes with the 0.9.x |
| the zpaq-std `-sa` codec `lzop0` | [FORMAT-SA.md](FORMAT-SA.md) | experimental, version 0. The codec's name carries the version: a change makes a new name (`lzop1`, ...), and `lzop0` blocks keep being read by every release and by any zpaq through their own ZPAQL |

What may always change: speed, memory, the CLI's output (not its exit
codes nor the `--json` field names, [CLI.md](CLI.md)), and which files the
`-sa` codec takes (more, never fewer).
