# plzo

**plzo** (Pascal LZO): an MIT-licensed reimplementation of **LZO**, in
FreePascal and C, with some x86-64 and AArch64 assembly; no outside
libraries (the command's `rr` builds in [lz6](https://github.com/YadeWira/lz6),
by the same author, from `vendor/`, and its `r` lzocm, plzo's own
context-mixing recompressor of lzop files, `c/plzo_cm.c`). It
reads and writes all nine LZO formats, and its compressors write **the same bytes as
LZO 2.10**: programs that keep LZO streams and rebuild them by recompressing
(precompressors such as [ytool](https://github.com/YadeWira/ytool),
zpaq-std's `-sa`) can drop the GPL library. It is an LZO
compressor, and a recompressor of what is already in LZO.

| Component | Status |
|---|---|
| CI | [![CI][ciBadge]][ciLink] |
| Latest release | [![release][relBadge]][relLink] |

```sh
plzo a file          # -> file.lzo, the very file lzop -3 writes
plzo x file.lzo      # -> file, every checksum verified before it takes its name
plzo pc file.lzo     # -> file.lzo.plpc: its LZO blocks undone, for an archiver
plzo x file.lzo.plpc # -> file.lzo, byte for byte, its BLAKE3 verified
plzo pc root.sqfs    # -> root.sqfs.plpc: a squashfs image (LZO) the same way
plzo rr file.lzo     # -> file.lzo.plc: the .plpc compressed by lz6 (-1 .. -15)
plzo x file.lzo.plc  # -> file.lzo, byte for byte
plzo r file.lzo      # -> file.lzo.plr: the .lzo compressed as it is by lzocm (-1 .. -5)
plzo x file.lzo.plr  # -> file.lzo, byte for byte, its BLAKE3 verified
```

Nothing is written under an output's name unless it verified: `a`
decompresses what it wrote and compares it with the input, `x` checks every
checksum of the `.lzo` before the output takes its name, `pc` rebuilds the
`.lzo` from its `.plpc` and compares it before writing (`rr` through its lz6
frame too, `r` by decoding its stream), and all write to a
temporary that is flushed to the disk and renamed ([doc/CLI.md](doc/CLI.md)).

LZO's formats are LZO's and do not change; a compressor that is byte-exact
stays byte-exact; plzo's own formats (`.plpc`, `.plc`, `.plr`, the 7-Zip coder, the `-sa` codec)
are experimental until a 0.9.x ([doc/STABILITY.md](doc/STABILITY.md)).

LZO 2.10 (2017) is GPL-2.0. plzo contains none of its code: every format
rule and every compressor decision was found black-box, by observing the
system `liblzo2` and checking each hypothesis with differential tests
([doc/PROVENANCE.md](doc/PROVENANCE.md)).

plzo is the cousin of a family of recompressors that share one rule: the original
comes back byte for byte, and nothing is written unless it verified.

| Sibling | Formats | Successor of |
|---|---|---|
| [PJA](https://github.com/YadeWira/PJA) | JPEG, JPEG-LS and JPEG 2000 | [packJPG](https://github.com/YadeWira/packJPG) |
| [PMPA](https://github.com/YadeWira/PMPA) | MPEG audio (MP1, MP2, MP3) | [packMP3](https://github.com/YadeWira/packMP3), [packMP2](https://github.com/YadeWira/packMP2) |
| [PRA](https://github.com/YadeWira/PRA) | raster images (PNM, BMP, TIFF, PSD, HDR, ...) | [packPNM](https://github.com/packjpg/packPNM) |
| [PPA](https://github.com/YadeWira/PPA) | the PNG family (PNG, APNG, MNG, JNG) | [packPNG](https://github.com/YadeWira/packPNG) |
| [PAIA](https://github.com/YadeWira/PAIA) | animated images (GIF, WebP, FLI/FLC, ANI, ...) | (new) |
| [POA](https://github.com/YadeWira/POA) | Ogg (Vorbis, Opus, FLAC, Speex, Theora) | (new) |
| [PDA](https://github.com/YadeWira/PDA) | documents (PDF, Office, OpenDocument, EPUB, CHM, ...) | (new) |
| [PZA](https://github.com/YadeWira/PZA) | deflate streams: zip, gzip, zlib | packZIP |
| [PEA](https://github.com/YadeWira/PEA) | executables (PE, ELF, Mach-O), UPX-packed or not | (new) |
| [PTA](https://github.com/YadeWira/PTA) | GPU block-compressed textures (BC1 to BC5, BC7) | (new) |
| [PM4A](https://github.com/YadeWira/PM4A) | M4A/MP4 audio (ALAC; AAC planned) | (new) |

| Cousin | What it does | Why a cousin |
|---|---|---|
| **PLZO** | LZO: a compressor (LZO1X) and a recompressor of LZO streams (lzop, kernels and initramfs, squashfs, ...) | a clean-room LZO, byte for byte with LZO 2.10; not a pack* successor |

## What it handles

Measured against liblzo 2.10 and lzop 1.04 on x86-64; the corpus is 438
files (up to 200 KB each) from all 11 categories of a 93 GB collection.

| part | against LZO 2.10 |
|---|---|
| decoders, all 9 formats (C, Pascal; LZO1X also in x86-64 and AArch64 assembly) | same return code, same bytes, also on damaged and truncated streams (10^5 to 10^6 fuzz cases each) |
| `lzo1x_1`, `_1_11`, `_1_12`, `_1_15`, `lzo1y_1`, `lzo1`, `lzo1_99`, `lzo1a`, `lzo1a_99`, `lzo1b`/`lzo1c` at every level (1-9, 99), `lzo1b_999`, `lzo1c_999`, `lzo1f_1`, `lzo1f_999`, `lzo2a_999`, `lzo1x_optimize`, `lzo1y_optimize` | byte-identical on the whole corpus and on fuzz inputs |
| `lzo1x_999`, `lzo1y_999`, `lzo1z_999`, levels 1-9 (`lzo1x_999_compress` is 8), also with a preset dictionary | byte-identical (438/438 files, and 1500 more at 256 KB; [doc/COMPRESSOR-1X-999.md](doc/COMPRESSOR-1X-999.md)) |
| `.lzo` files (lzop) | every file lzop writes is read; `plzo a` writes lzop's file byte for byte for `-1` to `-9` |
| the LZO 2.10 C API and a `liblzo2.so.2` drop-in | every function, same names, types and values |

Each part, since when, and how it is checked: [What plzo handles][wHandles].

## Install

Download the archive for your platform from the [releases page][relLink]
(`SHA256SUMS` beside it), or build it (below). The command comes for Linux
(x86-64, arm64, and 32-bit x86, which needs the 32-bit glibc) and Windows
(x64, and 32-bit, XP included).
**macOS (Apple silicon) support is theoretical: untested.**
Its build may be missing from a release. After installing:

```sh
plzo selftest            # ends with: 0 failures, digest 555F67FB
```

Every build writes the same bytes: [installing][wInstall],
[platforms][wPlat]. The command: [doc/CLI.md](doc/CLI.md), and
[using plzo][wUsing] on the wiki.

## Against other compressors

plzo writes LZO 2.10's bytes, so its ratio is LZO's; what differs is speed.
LZO1X-1 on 30 MB of text and executables, one thread, x86-64:

| | compress | decompress (safe) |
|---|---|---|
| liblzo 2.10 | 464 MB/s | 626 MB/s |
| plzo, C | 388 MB/s | 639 MB/s |
| plzo, x86-64 assembly | | 913 MB/s |

Decoding is 1.4 times liblzo's speed with the assembly decoder; compression
is 16 % slower. Both give the same output (ratio 0.648 on this set). The
command decodes LZO1X with the assembly decoder too, on x86-64 and AArch64
(`--cpu=asm`, the default there): `plzo x` goes from 575 to 863 MB/s on
x86-64 against its Pascal code ([doc/CLI.md](doc/CLI.md#--cpupath)).
Machine, dates and method: [benchmarks][wComp].

## Safe by design

| | plzo |
|---|---|
| a damaged stream | an error code, never a read or write outside the buffers (fuzzed against liblzo, also under AddressSanitizer) |
| `a` | decompresses its output and compares it with the input before writing |
| `x` | every lzop checksum checked, the declared size refused above `--max-output` before decoding |
| a full disk, Ctrl-C, a kill | a temporary that takes the name only once complete and flushed; temporaries deleted on signals; `--clean-temps` |
| an output that is its own input | refused, also through a link |

It does not repair a damaged file nor authenticate one: lzop's checksums
catch accidents, not tampering ([safety and robustness][wSafe]).

## Against archivers

`plzo pc` undoes the LZO blocks of an lzop file that plzo rebuilds byte for
byte, so that an archiver compresses the data instead of LZO's output
([doc/FORMAT-PLPC.md](doc/FORMAT-PLPC.md)). `/usr/share/doc` of a Debian 13
system as a tar (717 MB), compressed by `lzop -3` (337 MB), then by an
archiver:

| | `.lzo` | `.plpc` | |
|---|---|---|---|
| `xz -9` | 247,437,604 B | 215,505,124 B | 12.9 % smaller |
| `zstd -19` | 280,313,725 B | 234,792,837 B | 16.2 % smaller |

`pc` took 3.9 s and `x` 3.2 s on it (`-1` to `-6`); LZO1X-999 files (`-7`
to `-9`) recompress at about 1.3 MB/s.

`plzo rr` does both steps itself: the `.plpc` compressed by lz6, in a `.plc`
([doc/FORMAT-PLC.md](doc/FORMAT-PLC.md)). A 48 MB tar of text compressed
by `lzop -3` (14,005,619 B) gives 6,402,862 B at `rr -5` and
5,367,948 B at `rr -15` (about a minute); one of binaries (18,481,455 B),
9,306,362 and 7,345,085 B. At `-15` it is a little smaller than `xz -9` on
their `.plpc` (5,447,768 and 7,407,208 B).

`plzo r` compresses the `.lzo` as it is, with lzocm: a context-mixing model
of the LZO1X stream itself (a match's offset coded as its first bytes and
the rank of its source), 5 levels, symmetric (`x` takes as long as `r
--no-verify`), in a `.plr` ([doc/FORMAT-PLR.md](doc/FORMAT-PLR.md)). The
same two tars, one file, the encode alone (`r` checks by decoding after it,
which doubles its time unless `--no-verify`):

| | what it does | text `.lzo` 14,005,619 B | binaries `.lzo` 18,481,455 B | `x` | memory |
|---|---|---|---|---|---|
| `pc` | LZO blocks undone, for an archiver | `.plpc` 48,001,937 B, 0.5 s | `.plpc` 48,001,937 B, 0.6 s | 0.4 s | ~25 MB |
| `rr -9` | the `.plpc` by lz6 | 5,795,877 B, 25 s | 8,395,534 B, 20 s | ~1 s | 640-690 MB |
| `r -1` | the `.lzo` by lzocm | 7,034,431 B, 6 s | 10,929,683 B, 9 s | as `r` | 80-85 MB |
| `r -3` (default) | | 5,535,491 B, 40 s | 7,829,339 B, 48 s | as `r` | 170-175 MB |
| `r -5` | | 4,204,254 B, 179 s | 6,411,639 B, 210 s | as `r` | 600 MB |

`r -4` and `-5` give the smallest files; `r` is slow both ways (0.1 to
2 MB/s), and `rr -14` is already smaller than the default `r -3` here
(5,391,655 and 7,357,784 B); `rr` is the fast one to decompress; `pc` leaves the compression to an archiver.

In zpaq-std, `-sa` with plzo's `lzop0` codec stores lzop files with their
LZO blocks undone, modelled by zpaq's context mixing and rebuilt byte for
byte at extraction. A mixed folder of 60 files (40 `.lzo` made by lzop
`-1`/`-3`, 12 MB):

| | zpaq-std alone | with `-sa` plzo | |
|---|---|---|---|
| `-m5` | 8,299,574 B | 8,043,695 B | 3.1 % smaller |
| `-m1` | 9,881,220 B | 8,837,234 B | 10.6 % smaller |

lzop files made with `-7` to `-9` (LZO1X-999) are taken too: the block's
ZPAQL decoder has LZO1X-999 and `lzo1x_optimize`, so any zpaq rebuilds them
(zpaq 7.15 included). 9 files of `lzop -1`, `-7` and `-9` (2 MB) with
`-sat:plzo:lzop0 -m5`: 1,385,583 B against 1,478,027 B for `-m5` alone
(6.3 % smaller). Versions and commands: [benchmarks][wComp].

## In 7-Zip and zpaq-std

**7-Zip**: `make 7z` (`make 7z-win` for the Windows DLLs) builds
`plzo7z.so`/`.dll`, the library and a codec plugin in one file. In the
`Codecs` folder next to 7-Zip: `7z a -m0=LZO1X -mx=1 out.7z files` (`-mx`
1-6 LZO1X-1, 7-9 LZO1X-999; experimental ID `03 7F 70`,
[doc/FORMAT-7Z.md](doc/FORMAT-7Z.md)).

**zpaq-std** (2.19.0 or later): `plugins/zpaqstd/build.sh` builds
`plzo.so`/`.dll`; in zpaq-std's `codecs` folder,
`-mae:plzo:lzo1x:5` (LZO1X as a `-ma` codec) and `-sat:plzo:lzop0`
(recompression of lzop files). Every block carries its ZPAQL decoder, so any
zpaq extracts it ([the zpaq-std plugin][wPlugin],
[plugins/zpaqstd](plugins/zpaqstd/README.md)). Both checked on Linux and on
Windows 10, x64 and x86 ([the library and 7-Zip][wLib]).

## Reporting a bug

`plzo report FILE -o report.txt` writes the build, the system and what plzo
does with the file (no content, only sizes; a stored name only by its
length) and a link that opens an issue with it ([details][wBugs],
[doc/CLI.md](doc/CLI.md#checking-and-reporting)).

## More

The [wiki][wiki] has the rest: [benchmarks][wComp], the [zpaq-std
plugin][wPlugin], [the library and 7-Zip][wLib], [building and
testing][wBuild], [how it works][wHow] (how a compressor was matched without
its source), the [source layout][wLayout], [FreePascal pitfalls][wFpc], the
[release history][wRel] and the [FAQ][wFaq].

Formats: [FORMAT-1-1A-2A.md](doc/FORMAT-1-1A-2A.md),
[FORMAT-1B-1C-1F.md](doc/FORMAT-1B-1C-1F.md),
[FORMAT-LZOP.md](doc/FORMAT-LZOP.md), [FORMAT-7Z.md](doc/FORMAT-7Z.md),
[FORMAT-SA.md](doc/FORMAT-SA.md), [FORMAT-PLPC.md](doc/FORMAT-PLPC.md),
[FORMAT-PLC.md](doc/FORMAT-PLC.md), [FORMAT-PLR.md](doc/FORMAT-PLR.md). Compressors:
[COMPRESSOR-1X-999.md](doc/COMPRESSOR-1X-999.md),
[COMPRESSOR-1C-2A.md](doc/COMPRESSOR-1C-2A.md),
[COMPRESSOR-1B-1C.md](doc/COMPRESSOR-1B-1C.md),
[COMPRESSOR-1-1A-1F.md](doc/COMPRESSOR-1-1A-1F.md). How it was made:
[PROVENANCE.md](doc/PROVENANCE.md).

## Building

```sh
make                          # the C library: build/libplzo.a, libplzo.so, liblzo2.so.2
make cli                      # build/plzo (FreePascal 3.2.2, and a C compiler for lz6
                              # and lzocm: NOLZ6=1 builds it without rr, NOCM=1 without r);
                              # make test-cli
make cli-win64 cli-win32      # the Windows commands, cross-compiled (FPC's Windows units)
make cli-linux32              # build/plzo32, for 32-bit Linux (FPC's i386 units, gcc -m32)
make 7z                       # build/plzo7z.so; make test-7z
plugins/zpaqstd/build.sh      # build/zpaqstd/plzo.so
python3 tests/test_compat.py  # against the system liblzo2, loaded at run time only
```

Every target and test suite: [building][wBuild].

From C, `#include <lzo/lzo1x.h>` (`include/`) and link `libplzo`; a program
built against LZO builds unchanged. From FreePascal, `uses plzo;`
(`pas/plzo.pas`), nothing to link.

## License

MIT, see [LICENSE](LICENSE). The name LZO only says which format plzo is
compatible with; plzo is not affiliated with the LZO project or its author.

[ciBadge]: https://github.com/YadeWira/plzo/actions/workflows/ci.yml/badge.svg
[ciLink]: https://github.com/YadeWira/plzo/actions/workflows/ci.yml
[relBadge]: https://img.shields.io/github/v/release/YadeWira/plzo
[relLink]: https://github.com/YadeWira/plzo/releases/latest
[wiki]: https://github.com/YadeWira/plzo/wiki
[wHandles]: https://github.com/YadeWira/plzo/wiki/What-plzo-handles
[wInstall]: https://github.com/YadeWira/plzo/wiki/Installing
[wPlat]: https://github.com/YadeWira/plzo/wiki/Platforms
[wUsing]: https://github.com/YadeWira/plzo/wiki/Using-plzo
[wComp]: https://github.com/YadeWira/plzo/wiki/Benchmarks
[wSafe]: https://github.com/YadeWira/plzo/wiki/Safety-and-robustness
[wPlugin]: https://github.com/YadeWira/plzo/wiki/The-zpaq-std-plugin
[wLib]: https://github.com/YadeWira/plzo/wiki/Library-and-7-Zip
[wBugs]: https://github.com/YadeWira/plzo/wiki/Reporting-bugs
[wBuild]: https://github.com/YadeWira/plzo/wiki/Building
[wHow]: https://github.com/YadeWira/plzo/wiki/How-it-works
[wLayout]: https://github.com/YadeWira/plzo/wiki/Source-layout
[wFpc]: https://github.com/YadeWira/plzo/wiki/FreePascal-pitfalls
[wRel]: https://github.com/YadeWira/plzo/wiki/Releases
[wFaq]: https://github.com/YadeWira/plzo/wiki/FAQ
