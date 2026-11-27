# The lzop `.lzo` file container

Written from black-box observation only: everything here was obtained by
running the lzop 1.04 binary (linked against LZO 2.10), inspecting the files
it writes, feeding it hand-crafted files and recording its answers and exit
codes. No lzop or LZO source or documentation was consulted.
Implementation: `c/plzo_lzop.[ch]`, `c/plzo_1x_opt.c`; test: `tests/test_lzop.sh`.

All multi-byte integers are **big-endian**.

## 1. File layout

```
file    := member+ [padding]
member  := magic header [extra] block* end
end     := u32 0
```

A file normally holds one member. `lzop -c a b > x.lzo` writes one member per
input, back to back (and sets the MULTIPART flag in each); plain `cat` of two
`.lzo` files gives the same layout without the flag. Both work with `lzop -d`,
which joins the outputs and exits with the warning code 2.

## 2. Magic (9 bytes)

`89 4C 5A 4F 00 0D 0A 1A 0A` (`\x89 "LZO" \0 \r \n \x1a \n`). The bytes are
chosen to catch text-mode transfers: when the magic is damaged lzop reports a
guess such as "header corrupted (end of line conversion ?)"; otherwise "not a
lzop file".

## 3. Header

| field | size | notes |
|---|---|---|
| version | u16 | lzop version that wrote the file; 1.04 writes `0x1040`. Must be >= `0x0900`. |
| lib_version | u16 | LZO library version; `0x20a0` (2.10). Not checked. |
| version_needed | u16 | only if version >= `0x0940`. See below. |
| method | u8 | 1, 2 or 3 (section 5) |
| level | u8 | only if version >= `0x0940`. 0..9 accepted, > 9 rejected. |
| flags | u32 | section 4 |
| filter | u32 | only if flag `0x800`. 0 = none, 1..16 = delta filter |
| mode | u32 | `st_mode` of the input (e.g. `0x81a4` = regular file 0644) |
| mtime_low | u32 | modification time, seconds since 1970 (low 32 bits) |
| mtime_high | u32 | only if version >= `0x0940`: high 32 bits |
| name_len | u8 | 0..255 |
| name | name_len bytes | no terminator |
| header checksum | u32 | over every header byte after the magic up to the end of the name; adler32 (start value 1), or crc32 (start 0, the common CRC-32) when flag `0x1000` is set |

Headers with version < `0x0940` (older lzop) have no version_needed, no
level and no mtime_high; lzop 1.04 still reads them.

**version_needed** written by lzop 1.04: `0x1001` if the header uses crc32
(`--crc32`) or stores a path (`-P`); else `0x0950` if a filter is used; else
`0x0940`. On reading, a value > `0x1040` gives "you need a newer version of
lzop", a value < `0x0900` "header corrupted".

**Name, mode, mtime** as lzop fills them:
- regular file: name = basename of the argument; with `-P`, the relative path
  (leading `/`, `./` and `../` components removed) and flag `0x2000`; if that
  path would exceed 255 bytes, just the basename, without the flag.
- stdin: empty name. If stdin is a pipe: mode 0 and mtime = time of
  compression. If stdin is redirected from a regular file, its mode and mtime.
- negative mtimes are stored as 0; mtime beyond 2106 uses mtime_high.

**Extra field** (flag `0x40`, never written by lzop 1.04 but read by it):
`u32 len`, `len` bytes, `u32 checksum` over the length field and the data,
using the header's checksum algorithm. A mismatch is "header corrupted".

## 4. Flags

| bit | meaning | written by lzop when |
|---|---|---|
| `0x00000001` | adler32 of each block's uncompressed data | default |
| `0x00000002` | adler32 of each block's compressed data | never (readable) |
| `0x00000004` | input was stdin | reading stdin |
| `0x00000008` | output was stdout | `-c` / writing to stdout |
| `0x00000040` | extra field follows the header | never (readable) |
| `0x00000100` | crc32 of uncompressed data | `--crc32` (replaces `0x1`) |
| `0x00000200` | crc32 of compressed data | never (readable) |
| `0x00000400` | multipart: one of several members on stdout | `-c` with several files |
| `0x00000800` | filter field present | `--filter=N`, N in 1..16 |
| `0x00001000` | header (and extra field) checksum is crc32 | `--crc32` |
| `0x00002000` | name is a path | `-P` |
| `0x000fc000` | unknown | reading fails: "unknown header flags" |
| `0x00f00000` | (character set?) | ignored |
| `0xff000000` | operating system | `0x03` = Unix |

`0x4`, `0x8`, `0x10`, `0x20`, `0x80` and the top 12 bits do not affect
reading. `-F` / `--no-checksum` clears `0x1`/`0x100` but keeps `0x1000` with
`--crc32`. A compressed-data checksum flag without the matching
uncompressed-data flag makes lzop 1.04 abort (assertion failure), so plzo's
writer refuses that combination.

## 5. Methods and levels

| option | method | level byte | compressor |
|---|---|---|---|
| `-1`, `--fast` | 2 "LZO1X-1(15)" | 1 | lzo1x_1_15 (= plzo hash bits 13) |
| `-2` .. `-6` (default `-3`) | 1 "LZO1X-1" | 5 | lzo1x_1 (= plzo hash bits 14) |
| `-7`, `-8`, `-9`, `--best` | 3 "LZO1X-999" | 7, 8, 9 | lzo1x_999 at that level, then the post-pass of section 9 |

Every method's data is an LZO1X stream, read with the LZO1X decoder. Method
values other than 1..3 give "unknown compression method"; the level byte is
informative only (0..9 accepted for every method).

## 6. Blocks

The input is cut into blocks of **262144 bytes** (256 KiB); the last block
is shorter. Each block is compressed independently (no history from earlier
blocks) and written as:

```
u32 ulen                      uncompressed length (1..262144)
u32 clen                      stored length
[u32 adler32(uncompressed)]   if flag 0x001
[u32 crc32(uncompressed)]     if flag 0x100
[u32 adler32(compressed)]     if flag 0x002 and clen < ulen
[u32 crc32(compressed)]       if flag 0x200 and clen < ulen
clen bytes
```

- `clen < ulen`: the bytes are an LZO1X stream that must decode to exactly
  `ulen` bytes.
- `clen == ulen`: the bytes are stored as-is. lzop stores a block whenever the
  compressed form is **not smaller** (clen >= ulen, also when equal).
- `clen > ulen` or `clen == 0` is "lzop file corrupted".
- `ulen > 262144` is rejected by lzop 1.04 ("block size too small --
  recompile lzop"); plzo's reader applies the same limit.
- Uncompressed-data checksums cover the original (unfiltered) bytes.
  Compressed-data checksums cover the stored `clen` bytes and exist only for
  compressed blocks. Checksum start values: adler32 1, crc32 0.

An empty input gives a member with no blocks (header followed by `end`).

## 7. Filter

`--filter=N` (N = 1..16) applies a byte delta with stride N to each block
before compression: `out[i] = in[i] - in[i-N]` (mod 256), with
`in[i-N] = 0` for `i < N`. It restarts at every block. A stored block holds
the filtered bytes. Decoding: `x[i] = y[i] + x[i-N]`. A stored filter value
> 16 gives "Invalid filter" at the first block; 0 means no filter.

## 8. End of member, trailing data

After `u32 0`, lzop looks at what follows: nothing - done; another magic -
next member (warning "multipart archive", exit 2); only zero bytes (any
number) - ignored silently; anything else - "ignoring trailing garbage",
exit 2. A file that ends inside a member is "unexpected end of file".

## 9. LZO1X-999 post-pass (method 3 only)

After `lzo1x_999` compression, lzop rewrites the stream without changing its
length: some short matches are replaced by the literal bytes they produce when
that costs exactly the same number of bytes, giving fewer and longer literal
runs. Notation: a stream is a sequence of literal runs and matches;
`p` = the literal run just before the match (none if the previous item is a
match), `q` = the literal run just after it (0 if a match follows). Items are
processed left to right, and a run produced by a merge is the `p` of the next
match. The very first literal run of the stream never takes part as `p`.

| match | previous item | converted when |
|---|---|---|
| 2-byte M1 (after 1..3 literals) | run p (1..3) | `q >= 4` and `p+2+q <= 18`, or `p == 1` and `q == 0` |
| M3/M4 of length 3 | run p (1..3) | `q >= 4` and `p+3+q <= 18` |
| M2 of length 3 | run p (>= 4) | `q >= 4` and `p+3+q <= 18` |
| M3/M4 of length 3 | a match | `q == 0`, or `q >= 4` and `3+q <= 18` |

The merged run is re-encoded canonically: 1..3 literals in the low bits of
the preceding match, else a run header. `plzo_1x_optimize()` implements this
and is byte-identical to the reference post-pass on every block of the test
corpus (1902 corpus blocks of 256 KiB at levels 7..9, plus 126,537 small blocks of
300 and 4000 bytes).

## 10. Decompress / test behaviour of lzop 1.04

| condition | message | exit |
|---|---|---|
| ok | `testing x.lzo OK` (`-t`) | 0 |
| magic wrong | "not a lzop file" / "header corrupted (... conversion ?)" | 1 |
| version < 0x0900, version_needed < 0x0900 | "header corrupted" | 1 |
| version_needed > 0x1040 | "you need a newer version of lzop" | 1 |
| header checksum | "header corrupted (checksum error)" | 1 |
| extra field checksum | "header corrupted" | 1 |
| method not 1..3 | "unknown compression method" | 1 |
| level > 9 | "unknown compression level" | 1 |
| flag in `0x000fc000` | "unknown header flags" | 1 |
| filter > 16 | "Invalid filter" | 1 |
| ulen > 262144 | "block size too small -- recompile lzop" | 1 |
| clen > ulen, LZO data does not decode to ulen | "lzop file corrupted" | 1 |
| compressed-data checksum | "Checksum error (lzop file corrupted)" | 1 |
| uncompressed-data checksum | "Checksum error" | 1 (`-d -F`: ignored, exit 0) |
| file truncated | "unexpected end of file" | 1 |
| several members / MULTIPART flag | warning "multipart archive" | 2 |
| non-zero trailing bytes | warning "ignoring trailing garbage" | 2 |

`-t` checks every checksum present; `-d -F` skips only the uncompressed-data
check. With no checksum, corrupted literal bytes go unnoticed. On a C-checksum
flag without its D flag lzop aborts with an assertion (signal 6).

## 11. plzo API summary (`c/plzo_lzop.h`)

- `plzo_lzop_header_init(&h, level)` - lzop defaults for `-<level>`; then set
  `name` (`plzo_lzop_header_set_name`), `mode`, `mtime`, `flags`, `filter`.
- `plzo_lzop_compress(&h, read_cb, rctx, write_cb, wctx)` - one member.
- `plzo_lzop_decompress(read_cb, rctx, write_cb|NULL, wctx, opts, &first,
  &members, &warnings)` - all members (or one with `PLZO_LZOP_O_SINGLE`),
  all checksums verified (`PLZO_LZOP_O_NO_DCHECK` = lzop `-d -F`).
- `FILE*` wrappers, `plzo_adler32`, `plzo_crc32`, `plzo_lzop_strerror`.

To reproduce `lzop -c FILE` byte for byte: `header_init(level)`, flags `|=
PLZO_LZOP_F_STDOUT`, name = basename, mode = `st_mode`, mtime = `st_mtime`.
