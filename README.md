# plzo

**plzo**: an MIT-licensed reimplementation of **LZO**, in FreePascal and C,
with some x86-64 assembly; no libraries. It reads and writes every LZO
format (LZO1, 1A, 1B, 1C, 1F, 1X, 1Y, 1Z and 2A). Its goal is for each
compressor to produce **the same bytes as LZO 2.10**. That way, programs
that store LZO streams and rebuild them by recompressing (precompressors such
as [ytool](https://github.com/YadeWira/ytool)) can drop the GPL library.

> Status: work in progress, not released. The table below says what is
> already identical to LZO 2.10 and how that was measured.

LZO 2.10 (2017) is GPL-2.0. plzo contains none of its code: every format rule
and every compressor decision was obtained black-box, by observing the system
`liblzo2` and checking each hypothesis with differential tests. The method is
in [doc/PROVENANCE.md](doc/PROVENANCE.md).

## What is done

| Part | Status (against liblzo 2.10, x86-64) |
|---|---|
| Decoders, all 9 formats, C | same return code, same bytes, also on damaged and truncated streams (10^5–10^6 fuzz cases each) |
| `lzo1x_1`, `_1_11`, `_1_12`, `_1_15`, `lzo1y_1` | byte-identical: 438/438 corpus files, 60 000 fuzz inputs |
| `lzo1x_999_compress_level` 1–4 | byte-identical: 438/438 corpus files |
| `lzo1x_999_compress_level` 5–9 (`lzo1x_999_compress` = 8) | 64–84 % of files identical, the rest valid but different |
| `lzo1c_999`, `lzo2a_999` | byte-identical: 375/375 files + fuzz |
| LZO1X decoder, x86-64 assembly | identical results; ~1.4x the speed of liblzo's decoder |
| FreePascal: LZO1X/1Y/1Z decoders, `lzo1x_1*`, `lzo1y_1` | byte-identical to liblzo |
| LZO 2.10 C API (`lzo/lzo1x.h`, …) and `liblzo2.so.2` drop-in | done for the parts above; the others return `LZO_E_NOT_YET_IMPLEMENTED` |
| Other compressors, lzop `.lzo` files, CLI, 7-Zip and zpaq-std plugins | in progress |

The corpus is 438 files (up to 200 KB each) taken from all 11 categories of a
93 GB format-sample collection: text, images, audio, video, executables,
documents, fonts, archives and others.

## Speed

LZO1X-1 on 30 MB of text and executables, one thread, x86-64:

| | compress | decompress (safe) |
|---|---|---|
| liblzo 2.10 | 464 MB/s | 626 MB/s |
| plzo, C | 388 MB/s | 639 MB/s |
| plzo, assembly | | 913 MB/s |

The output is the same, so the ratio is the same (0.648 on this set).

## Using it from C

The headers in `include/lzo/` have the names, types and constants of the
LZO 2.10 API. A program that uses LZO builds against plzo unchanged:

```c
#include <lzo/lzo1x.h>
lzo_init();
lzo1x_1_compress(in, in_len, out, &out_len, wrkmem);
lzo1x_decompress_safe(out, out_len, back, &back_len, NULL);
```

`make` builds `build/libplzo.a`, `build/libplzo.so` and
`build/liblzo2.so.2`. The last one has the same soname and symbols as the
system library, so existing binaries can use it without being rebuilt.

## Using it from FreePascal

`pas/plzo1x.pas` is a native unit, so nothing has to be linked:

```pascal
uses plzo1x;
Lzo1x1Compress(src, n, dst, dlen, wrk);          // = lzo1x_1_compress
Lzo1xDecode(lvX, src, n, dst, dlen);             // = lzo1x_decompress_safe
```

## Building

```sh
make                          # C library, Linux/macOS/MinGW
fpc -Fupas tests/pas_test1x.pas
python3 tests/test_compat.py  # needs the system liblzo2 as the reference
```

The tests compare plzo with the system `liblzo2.so.2`, which is loaded at run
time. Nothing in the library itself depends on it.

## License

MIT, see [LICENSE](LICENSE). The name LZO is used only to say which format
plzo is compatible with; plzo is not affiliated with the LZO project or its
author.
