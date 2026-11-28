# plzo

**plzo** (Pascal LZO): an MIT-licensed reimplementation of **LZO**, in FreePascal and C,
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

| Part | Status (against liblzo 2.10 / lzop 1.04, x86-64) |
|---|---|
| Decoders, all 9 formats (C and Pascal) | same return code, same bytes, also on damaged and truncated streams (10^5–10^6 fuzz cases each) |
| `lzo1x_1`, `_1_11`, `_1_12`, `_1_15`, `lzo1y_1`, `lzo1`, `lzo1a`, `lzo1f_1`, `lzo1f_999`, `lzo1c_999`, `lzo2a_999`, `lzo1b_999`, `lzo1b`/`lzo1c` levels 1–5 and 7, `lzo1x_optimize` | byte-identical on the whole corpus and on fuzz inputs |
| `lzo1x_999` / `lzo1y_999` levels 1–4 | byte-identical: 438/438 corpus files |
| `lzo1x_999` / `lzo1y_999` levels 5–9 (`lzo1x_999_compress` = 8) | 64–84 % of files identical, the rest valid but different |
| `lzo1b`/`lzo1c` levels 6, 8, 9, 99; `lzo1_99`, `lzo1a_99` | valid streams, mostly different bytes |
| `lzo1z_999` | not yet (decoding works) |
| `.lzo` files (lzop container) | read everything lzop writes; byte-identical files for `-1` … `-6` |
| LZO1X decoder, x86-64 assembly | identical results; ~1.4x the speed of liblzo's decoder |
| FreePascal port of everything above | identical to the C library on corpus and fuzz |
| LZO 2.10 C API (`lzo/lzo1x.h`, …) and `liblzo2.so.2` drop-in | every function; `lzo1z_999` returns `LZO_E_NOT_YET_IMPLEMENTED` |
| `plzo` command (lzop-compatible `a`/`x`/`t`/`l`, `bench`, `selftest`) | done |
| Platforms | CI on Linux x64/x86/arm64, macOS arm64, Windows x64/x86; also run on Windows 10 and XP. Same output everywhere (selftest digest) |
| 7-Zip plugin (`LZO1X`, experimental ID `03 7F 70`) | Linux, Windows x64/x86; round trips in 7-Zip 25.01, damaged archives fail cleanly |
| zpaq-std `-ma` codec (`-mae:plzo:lzo1x`), with a ZPAQL decoder | extracted by zpaq-std and by zpaq 7.15; zpaq-std's `codec_check` passes |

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

## Command line

```sh
plzo a file          # -> file.lzo, the same file lzop -3 writes (-1..-9, --crc32, --filter=N)
plzo x file.lzo      # -> file, every checksum verified before it takes its name
plzo t file.lzo      # test;  plzo list / info: what a file holds
plzo bench file      # a, a --no-verify and x speeds (--methods: every LZO method)
plzo selftest        # every method; digest FCDF3D01
```

The switches, exit codes and guarantees are the pack-algorithm family's
([doc/CLI.md](doc/CLI.md)).

## In 7-Zip and zpaq-std

**7-Zip**: `make 7z` builds `build/plzo7z.so` (`make 7z-win`: the Windows
DLLs), the library and a 7-Zip codec plugin in one file. In the `Codecs`
folder next to 7-Zip:

```sh
7z a -m0=LZO1X -mx=1 out.7z files/     # -mx 1..6: LZO1X-1, 7..9: LZO1X-999
```

The method ID is experimental, and so is the format inside the archive
([doc/FORMAT-7Z.md](doc/FORMAT-7Z.md)).

**zpaq-std**: `plugins/zpaqstd/build.sh` builds `build/zpaqstd/plzo.so`, a
`-ma` codec; in zpaq-std's `codecs` folder,
`zpaq-std a out.zpaq files -mae:plzo:lzo1x:5`. Each block carries a ZPAQL
decoder, so any zpaq extracts it ([plugins/zpaqstd](plugins/zpaqstd/README.md)).

## Building

```sh
make                          # C library, Linux/macOS/MinGW
make cli                      # build/plzo (FreePascal); make test-cli: tests/cli.sh; make cli-win64
make 7z                       # build/plzo7z.so, the 7-Zip plugin (make test-7z: its tests)
plugins/zpaqstd/build.sh      # build/zpaqstd/plzo.so, the zpaq-std codec
fpc -Fupas tests/pas_test1x.pas
python3 tests/test_compat.py  # needs the system liblzo2 as the reference
```

The tests compare plzo with the system `liblzo2.so.2`, which is loaded at run
time. Nothing in the library itself depends on it.

## License

MIT, see [LICENSE](LICENSE). The name LZO is used only to say which format
plzo is compatible with; plzo is not affiliated with the LZO project or its
author.
