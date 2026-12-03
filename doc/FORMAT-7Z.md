# LZO1X in 7-Zip: the plugin's stream format

> **Experimental.** The method ID is in the range 7-Zip leaves for
> experimental methods. Until LZO has an ID of its own the format may still
> change; an archive written now may need this version of the plugin.

This is plzo's own format, not something LZO or lzop defines: LZO has no
streaming API, so the plugin cuts the data into blocks and compresses each
one as an independent LZO1X stream. The plugin is `c/plzo7z.c`.

## Method

| | |
|---|---|
| name | `LZO1X` |
| ID | `03 7F 70` (7-Zip's experimental range, `03 7F xx`) |
| coder | one input stream, one output stream; not a filter |
| class IDs | decoder `{23170F69-40C1-2790-707F-030000000000}`, encoder `...-2791-...` |

`03 7F 71` … `03 7F 7F` are left for other LZO variants, if any is ever added.

## Coder properties

2 bytes, written by the encoder (`ICompressWriteCoderProperties`) and stored
by 7-Zip in the folder's coder record:

| byte | |
|---|---|
| 0 | format version: **0** |
| 1 | log2 of the largest block, 12 … 26 (default 18: 256 KiB, lzop's block size) |

A decoder that gets another version, a block size out of range, or fewer
than 2 bytes refuses the stream (`E_NOTIMPL`, which 7-Zip reports as
"Unsupported Method").

## Stream

A sequence of blocks, then an end marker. All integers are 32-bit little
endian.

```
block:  u32 usize      uncompressed size, 1 .. 2^(byte 1 of the properties)
        u32 csize      size of what follows, 1 .. usize
        csize bytes    csize < usize: an LZO1X stream that decodes to exactly usize bytes
                       csize = usize: the bytes, stored
end:    u32 0
```

- Every block is independent: no match reaches into an earlier block.
- Every block but the last holds exactly the largest block size; the last
  one holds the rest (a stream of empty input is just the end marker).
- A block is stored when LZO1X does not make it smaller.
- The LZO1X stream is the standard one, as `lzo1x_1_compress` and
  `lzo1x_999_compress` write it, end marker included; any LZO1X decoder
  (`lzo1x_decompress_safe`) reads it.
- Nothing follows the end marker. There is no checksum: 7-Zip keeps a CRC-32
  of each file.

The decoder treats as a data error (`S_FALSE`, 7-Zip's "Data Error"): a
stream cut short; `usize` above the largest block; `csize` 0 or above
`usize`; an LZO1X stream that fails, or decodes to another size; more data
than the size 7-Zip expects for the folder, or less at the end marker.

## Levels

`-mx` (7-Zip's `kLevel` property) chooses the compressor, as lzop's levels
do:

| `-mx` | compressor |
|---|---|
| 1 | LZO1X-1(15) (`lzo1x_1_15_compress`) |
| 2 … 6 (default 5) | LZO1X-1 (`lzo1x_1_compress`) |
| 7, 8, 9 | LZO1X-999 at that level, then `lzo1x_optimize` |

`-m0=LZO1X:c=<size>` (`kBlockSize`) sets the largest block, rounded up to a
power of two between 4 KiB and 64 MiB. The level is not stored: the decoder
does not need it.

## Using it

```sh
make 7z                 # build/plzo7z.so
make 7z-win             # build/win64/plzo7z.dll, build/win32/plzo7z.dll (MinGW)
```

Put the file in the `Codecs` folder next to 7-Zip: next to `7z.exe` (and
`7z.dll`) on Windows, the 64-bit DLL for 64-bit 7-Zip; next to `7z.so` on
Linux, where it is the `7z` + `7z.so` build that loads plugins (Debian's
`/usr/lib/7zip/`); the single-file `7zz` does not. A system 7-Zip's folder
is not writable, so copy `7z` and `7z.so` to a folder of your own with a
`Codecs` folder beside them; `tests/test_7z.sh` does that.

```sh
7z a -m0=LZO1X -mx=9 out.7z files/
7z i | grep LZO1X       # " 1  ED     37F70 LZO1X"
```

The plugin file is also the whole C library (every `plzo_*` and `lzo*`
function is exported).

## Tests

- `make test-7z`: the plugin driven as 7-Zip drives it (`tests/test_7z.c`,
  in-memory streams), under AddressSanitizer and UBSan with the C decoder
  and as built (x86-64, AArch64: the assembly decoder): round trips at levels 1, 5,
  9 and with 4 KiB blocks, then damaged streams (flipped bits, overwritten
  bytes, damaged block headers, cut streams, damaged properties), which
  must give `S_OK`, `S_FALSE` or `E_NOTIMPL`.
- `tests/test_7z.sh <dir> [n]`: a real 7-Zip (25.01, Linux): round trips at
  `-mx=1`, `5`, `9`, one folder per file, 64 KiB blocks with `-mmt=8`; then
  `n` damaged and cut archives, each of which must give exit code 0 or 2,
  never a crash.
