# What does not change

plzo is at 0.3.1. Nothing here is frozen yet in the family's sense (a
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
- **Every compressor writes LZO 2.10's bytes, and keeps writing them**: no
  later release may change the output of any of them. Programs that store
  LZO streams and rebuild them by recompressing (ytool, zpaq-std's `-sa`)
  depend on it. That is `lzo1`, `lzo1_99`, `lzo1a`, `lzo1a_99`, `lzo1b` and
  `lzo1c` at every level (1-9, 99), `lzo1b_999`, `lzo1c_999`, `lzo1f_1`,
  `lzo1f_999`, `lzo1x_1`, `lzo1x_1_11`, `lzo1x_1_12`, `lzo1x_1_15`,
  `lzo1y_1`, `lzo2a_999`, every level (1-9) of `lzo1x_999`, `lzo1y_999` and
  `lzo1z_999` (also with a preset dictionary, `*_999_compress_dict`), and
  `lzo1x_optimize` and `lzo1y_optimize`.
- **The C API** (`include/lzo/*.h`): LZO 2.10's names, types and values.
  `build/liblzo2.so.2` keeps LZO's soname and symbols.

## The `.lzo` file

lzop's format ([FORMAT-LZOP.md](FORMAT-LZOP.md)). `plzo a` writes what
lzop 1.04 writes for the same options and the same name, mode and mtime
(byte for byte: `-1` to `-9`), and `plzo x`
reads every file lzop writes. Not plzo's to change.

## plzo's own formats: not frozen yet

| format | where | status |
|---|---|---|
| the 7-Zip coder's framing (method `03 7F 70`, LZO1X) | [FORMAT-7Z.md](FORMAT-7Z.md) | experimental; frozen in a 0.9.x, after which every release reads it |
| the zpaq-std `-ma` codec `lzo1x` | `plugins/zpaqstd/` | one plain LZO1X stream per block, so any zpaq extracts it with the block's ZPAQL decoder (`lzo1x.zpaql`); the decoder freezes with the 0.9.x |
| the `.plpc` file of `plzo pc` (magic `89 50 4C 50 0D 0A 1A 0A`) | [FORMAT-PLPC.md](FORMAT-PLPC.md) | experimental, version 0; its body is the `lzop0` stream below or, since 0.3.0, a squashfs image's records (0.2.x cannot read those). Frozen in a 0.9.x; a `.plpc` a release wrote is read by every later one |
| the `.plc` file of `plzo rr` (magic `89 50 4C 43 0D 0A 1A 0A`) | [FORMAT-PLC.md](FORMAT-PLC.md) | experimental, version 0: a `.plpc` in one lz6 frame. Frozen in a 0.9.x; a `.plc` a release wrote is read by every later one. Its bytes for a given input may change with lz6's version and level; the format does not |
| the `.plr` file of `plzo r` (magic `89 50 4C 52 0D 0A 1A 0A`) | [FORMAT-PLR.md](FORMAT-PLR.md) | experimental, version 0: a 44-byte header (level, sizes, BLAKE3-128) and lzocm's coded stream of the `.lzo`. Frozen in a 0.9.x, with lzocm's five models; from then on a `.plr` a release wrote is read by every later one. A `.plr` a release wrote is read by every later one. Until the freeze a release may change a level's model: it then raises the version byte and keeps reading the released versions; a version it does not know is refused as such, never as damaged |
| the zpaq-std `-sa` codec `lzop0` | [FORMAT-SA.md](FORMAT-SA.md) | experimental, version 0. The codec's name carries the version: a change makes a new name (`lzop1`, ...), and `lzop0` blocks keep being read by every release and by any zpaq through their own ZPAQL |

What may always change: speed, memory, the CLI's output (not its exit
codes nor the `--json` field names, [CLI.md](CLI.md)), and which files the
`-sa` codec takes (more, never fewer).
