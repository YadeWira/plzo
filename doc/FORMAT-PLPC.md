# The `.plpc` file (EXPERIMENTAL, version 0)

`plzo pc FILE.lzo` writes `FILE.lzo.plpc`: the lzop file with its LZO blocks
undone, so that an archiver (7-Zip, zpaq, xz, zstd...) compresses the data
itself instead of LZO's output. `plzo x FILE.lzo.plpc` rebuilds `FILE.lzo`
byte for byte. Implementation: `pas/plzoplpc.pas`.

**This format is not frozen.** It may change until a 0.9.x; a `.plpc` that a
release has written keeps being read by every later one
([STABILITY.md](STABILITY.md)).

## The golden rule

A block is undone only when plzo recompresses its data to exactly the same
bytes: the member's method, at its level, and lzop's post-pass for
LZO1X-999 (the rules of [FORMAT-SA.md](FORMAT-SA.md)). Everything else is
kept as it is: blocks plzo does not rebuild, stored blocks, end markers,
bytes after the last member. `pc` writes the `.plpc` only after rebuilding the
`.lzo` from it and comparing it with the input (unless `--no-verify`), and
only if at least one block was undone. `x` checks the rebuilt file's size
and its BLAKE3 against the trailer before the output takes its name.

## Layout

```
89 50 4C 50 0D 0A 1A 0A      magic: "\x89PLP\r\n\x1a\n"
u8   version                 0
...  body                    the lzop0 stream of FORMAT-SA.md, from its
                             "PZ" 00 01 to its END record
u64  original size           the .lzo's size, little-endian
16   BLAKE3-128              the first 16 bytes of the .lzo's BLAKE3
```

The magic follows lzop's and PNG's: a non-ASCII first byte, and a CR LF
and a ^Z that a text-mode transfer would damage.

The body is the stream zpaq-std's `-sa` codec `lzop0` stores, record for
record ([FORMAT-SA.md](FORMAT-SA.md)): `MEMBER` (a member's header,
verbatim), `BLOCK` (a block undone: its length, its checksums verbatim and
its data), `RAW` (bytes copied verbatim) and `END`. A writer cuts `RAW`
records at 16 MiB; a reader takes any length. For files whose raw runs are
shorter than that, the body is byte for byte what `plzo_sa_lzop_encode`
(`c/plzo_sa.c`) writes.

## Reading it

Rebuilding needs only the lzop methods: for each `BLOCK`, compress its data
with the method of the last `MEMBER` (1: LZO1X-1; 2: LZO1X-1(15); 3:
LZO1X-999 at the member's level, then `lzo1x_optimize`), which must give
fewer bytes than the data, and write the block header (`ulen`, `clen`,
big-endian), the checksums and the compressed bytes. `x` and `t` first walk
the records without compressing anything: a damaged or cut `.plpc` is
refused, saying where, and `--max-output` is checked against the trailer's
size, before any block is rebuilt.

## Why not inside a `.lzo`

lzop's format has no method for "data as it is, rebuild it": a `.plpc` is
plzo's own file, so its magic is its own and lzop does not mistake it for
one of its files. LZO1X-999 (`-7` to `-9`) is slow to recompress
(about 1.3 MB/s of original data on one core, for `pc`'s check and for `x`);
`-1` to `-6` go at hundreds of MB/s.
