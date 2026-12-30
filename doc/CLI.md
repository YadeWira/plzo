# The `plzo` command

plzo follows the command-line rules of the pack-algorithm family (PJA's
`doc/CLI.md`): the same commands, switches, exit codes and guarantees, with
`.lzo` for `.pja`. Its files are lzop's: `plzo a` writes, byte for byte, what
lzop 1.04 writes for the same level, options, name, mode and time, and
`plzo x` reads every lzop variant ([FORMAT-LZOP.md](FORMAT-LZOP.md)). As
a precompressor, `plzo pc` turns a `.lzo` into a `.plpc`, its LZO blocks
undone for an archiver to compress, and `plzo x` rebuilds the `.lzo` byte
for byte ([FORMAT-PLPC.md](FORMAT-PLPC.md)). `plzo rr` goes one step further:
the `.plpc` compressed by lz6, a `.plc` that is smaller than the `.lzo`
([FORMAT-PLC.md](FORMAT-PLC.md)). `plzo r` compresses the `.lzo` as it is
with lzocm, plzo's context-mixing recompressor of lzop files: a `.plr`,
smaller still, slow both ways ([FORMAT-PLR.md](FORMAT-PLR.md)).

```
plzo a [options] FILE...     compress:  notes.txt -> notes.txt.lzo
plzo pc [options] FILE...    precompress: notes.txt.lzo -> notes.txt.lzo.plpc (its blocks undone);
                             a squashfs image compressed with LZO too
plzo rr [options] FILE...    precompress + compress: notes.txt.lzo -> notes.txt.lzo.plc (its .plpc, by lz6)
plzo r [options] FILE...     recompress: notes.txt.lzo -> notes.txt.lzo.plr (the .lzo as it is, by lzocm)
plzo x [options] FILE...     extract:   notes.txt.lzo -> notes.txt, pack.tzo -> pack.tar,
                                        notes.txt.lzo.plpc, .plc and .plr -> notes.txt.lzo
plzo list FILE...            what each .lzo, .plpc, .plc or .plr holds: original size, method, checks, stored name
plzo t FILE...               test each .lzo, .plpc, .plc or .plr: extract and verify in memory, write nothing
plzo info FILE...            the structure of each file, and what plzo does with it
plzo report [FILE]           a bug report (none of the file's contents) and a link to open an issue
plzo bench FILE...           how fast this machine runs a, a --no-verify and x on them
plzo selftest                every LZO method of the library, and the container
plzo --version, plzo -V      the build, the compiler, the system
```

| switch | what it does |
|---|---|
| `-1` .. `-9` | `a`: the level, as lzop's: `-1` LZO1X-1(15), `-2`..`-6` LZO1X-1, `-7`..`-9` LZO1X-999 at that level (default `-3`). `--fast` is `-1`, `--best` `-9`, as in lzop (in PJA `--fast` changes nothing) |
| `-1` .. `-15` | `rr`: lz6's level (default `-9`). `-1`..`-5` take 190-290 MB and seconds; `-7`..`-15` 480-730 MB, and from `-11` on a minute or more for 50 MB ([FORMAT-PLC.md](FORMAT-PLC.md#levels)) |
| `-1` .. `-5` | `r`: lzocm's level (default `-3`). `-1` ~2 MB/s, `-3` ~0.35 MB/s, `-5` ~0.1 MB/s, each way; 80 to 600 MB resident ([FORMAT-PLR.md](FORMAT-PLR.md#levels)) |
| `--crc32` | `a`: CRC-32 instead of Adler-32, for the blocks and the header, as `lzop --crc32` |
| `--filter=N` | `a`: lzop's byte delta filter of stride N (1..16) |
| `-o PATH` | output name with one input; a directory if it exists or ends in `/` |
| `--output-dir=DIR` | output directory, and nothing else |
| `-f`, `--force` | replace an existing output, only with something that verified |
| `-th N`, `--threads=N` (or `--threads N`) | threads (1..64); by default the processors, up to 8 (`rr`: up to 2, for its memory; `r`: as many files as fit in half the physical memory, at lzocm's `plzo_cm_memory` and four times the largest input each; `x`, `t`, `info` given `.plr` files: as many as fit at the level's `plzo_cm_memory`, the stream and the original each). They go to files, several at once, the largest first; each file's lines still come out in the order of the inputs. A squashfs image (`pc`, `rr`, `x`, `t`) also has its blocks recompressed on several threads: the threads left by the files at once, half of them for the check when `pc` or `rr` make one. The bytes written do not depend on the threads. A file of `a` also has its check on a thread of its own (below) |
| `--max-output=SIZE` | `x`, `t`: refuse an original above SIZE (`4G` by default, `K`/`M`/`G`, `0` = no limit). The size is the sum of the blocks' lengths, read from the block headers before anything is decoded (for a `.plpc`, the size in its trailer, after its records are walked; for a `.plr`, the size in its header) |
| `--keep-corrupt` | `x`: an output that does not verify stays as `NAME.corrupt` (`.corrupt.1`... if taken; `plzo.corrupt` beside it if the name would be too long): what was decoded before the block that failed. A `.plr` is decoded whole and written only once its BLAKE3 matched: there is nothing to keep |
| `--no-verify` | `a`, `pc`, `rr`, `r`: do not read the output back. It is the same byte for byte; its check costs a second thread, not time (see `--stats`), except at `-7`..`-9`, where `pc`'s check recompresses as `x` does, and in `r`, whose check decodes the whole written `.plr` after the write: it doubles `r`'s time |
| `--no-sync` | `a`, `pc`, `rr`, `r`, `x`, `report`, `bench`: do not wait for each output to reach the disk before it takes its name: faster on a real disk, but after a power cut an output may be empty or missing |
| `--clean-temps` | `a`, `pc`, `rr`, `r`, `x`: delete the temporaries an interrupted run left in the directories this run writes to: only plzo's (`.plzo-tmp-PID-N`), only regular files, only older than an hour, never one whose process is alive |
| `-n`, `--dry-run` | do everything but write: an output that exists, or that two inputs share, or (`x`) a `.lzo` that does not verify fails as it would for real |
| `-q`, `--quiet` | only errors (`--stats` lines still come out, under each file's name) |
| `--stats` | `a`, `pc`, `rr`, `r`, `x`, `t`: after each file where its time went, its threads and its blocks; then a line for the run |
| `--json` | `a`, `pc`, `rr`, `r`, `x`, `t`, `info`, `list`: one JSON object a line for each file, in the order of the inputs, then `{"summary": ...}`; errors still go to stderr |
| `--cpu=PATH` | the LZO1X decoder's path, before or after the command: `asm` (the assembly decoder, in x86-64 and AArch64 builds; the default there) or `plain` (the Pascal code; `PLZO_NOASM=1` makes it the default). Both give the same results; only the speed changes. A path this build lacks is refused (exit 2) naming those it has; `--cpu asm` with a space is refused naming `--cpu=asm` |
| `-o REPORT` | `report`: the file the report goes to (never over an existing one) |
| `--with-file` | `report`: also copy the file beside the report as `plzo-report-NAME` |
| `-r N` | `bench`: runs of each measure, the best counts (3 by default) |
| `--methods` | `bench`: instead, every LZO method of the library on each file (size, ratio, compression and decompression speed) |
| `--estimate` | `info`: accepted, changes nothing (`info` always does `a`'s dry run, which is fast) |
| `--` | everything after it is a file, even if it starts with a dash |

lzop's own `-c` (to standard output), `-d`, `-k`, `-U`, `-P`, `-N` and
`-F` are not there: the family has no mode that writes to standard output,
and `plzo a` never deletes its input.

| exit status | when |
|---|---|
| 0 | every file went through (`t`: every `.lzo` verified; `selftest`: every check passed; `info`: every file read and described, one that plzo does not take or a damaged `.lzo` included: that is its answer). Warnings (several members, trailing bytes) do not change it |
| 1 | a file failed: not what the command takes, damaged, could not be read or written; the command's own output could not be written (`plzo: could not write the output: ...`); `selftest`: a check failed |
| 2 | usage error: an unknown command or option, a value out of range, an option for another command, `--cpu` with a path this build lacks |
| 3 | a bug in plzo (an exception that is not about the file or the system, or `a`'s check that fails). The run ends with `This is a bug in plzo. Please run: plzo report FILE and open an issue at https://github.com/YadeWira/plzo/issues` |
| 130, 143, 129, 141 | ended by SIGINT, SIGTERM, SIGHUP or SIGPIPE, after deleting the temporaries it was writing; `STATUS_CONTROL_C_EXIT` on Windows |

## Names

- **`a`**: `FILE` gives `FILE.lzo` (lzop appends; `x.tar` gives
  `x.tar.lzo`). The `.lzo` stores what lzop stores: the input's name (its
  last component), its `st_mode` and its time. On Windows the mode stored is
  `0100644`.
- **`x`**: `NAME.lzo` gives `NAME` and `NAME.tzo` gives `NAME.tar` (the
  suffix in any case). Another name gives the name stored in the `.lzo`
  (its last component); without one, `-o NAME` is needed. As `lzop -d`,
  the output gets the stored time and permission bits (less the umask) when
  the `.lzo` has them. Several members are joined, with a warning.
- **`pc`**: `FILE.lzo` gives `FILE.lzo.plpc` (any lzop file: `x.tzo` gives
  `x.tzo.plpc`). **`x`** on `NAME.plpc` gives `NAME`; without the suffix,
  `-o NAME` is needed. A `.plpc` keeps no time or mode: the rebuilt `.lzo`
  gets the time of its extraction.
- **`rr`**: `FILE.lzo` gives `FILE.lzo.plc`; **`x`** on `NAME.plc` gives
  `NAME`, as for a `.plpc`.
- **`r`**: `FILE.lzo` gives `FILE.lzo.plr`; **`x`** on `NAME.plr` gives
  `NAME`, as for a `.plpc`.
- **`a`, `pc` and `x` are filters**: `a` refuses a `.lzo` (by its magic, not
  its name); `pc` takes only lzop files, and refuses one whose blocks are
  all stored (nothing to undo) or of which plzo rebuilds no block (another
  program's LZO1X, or damage), saying so, rc 1, nothing written; `rr` as
  `pc` (and refuses a `.plpc`, a `.plc` or a `.plr`); `r` takes only lzop
  files and refuses a `.plpc`, a `.plc` or a `.plr` (it takes an lzop file
  whatever its blocks: lzocm codes what it does not parse as raw bytes, so
  stored blocks and damage come back too); `x` takes a `.lzo`, a `.plpc`, a
  `.plc` or a `.plr` (by their magic), nothing else.

## Checking and reporting

### `plzo t FILE...`

What `x` does, without writing: the header, the blocks' sizes against
`--max-output`, then every block decoded and every checksum the file has
checked (lzop's Adler-32 or CRC-32 of the data, and of the compressed data
when present). `NAME: OK  5.4 KB, adler32 verified` for each one that
verifies; a file written by `lzop -F` has no checksum, and says so
(`no checksum to verify`). `plzo: NAME: FAILED: why` on stderr for each that
does not (exit 1). A `.plpc` is rebuilt in memory and its BLAKE3 checked:
`NAME: OK  70.3 KB (the .lzo), BLAKE3 verified`; a `.plc` too, through its
lz6 frame (whose own checksum is checked first); a `.plr` decoded by lzocm
(as long as `r` took to encode it), its size and BLAKE3 checked. Takes `-th`, `-q`,
`--max-output`, `--stats` and `--json`.

### `plzo info FILE...`

Any file. A file plzo does not take, or a damaged `.lzo`, is an answer, not a
failure (exit 0); only a file that cannot be read gives exit 1. For a `.lzo` (`pas/plzotool.pas`, from the headers alone): the
header (version, library version, version needed, method and level and the
lzop option that writes them, the flags by name and the system byte, the
checksums, the filter, the mode, the time, the stored name), the members,
the blocks and how many are stored as they are, the original's size, the
bytes after the end, and anything that does not hold (`problems`). Then
`plzo:` whether it extracts and verifies. For any other file, what `a` would
write (`a --no-verify`'s dry run at the level given): `takes it: LZO1X-1
(-3), 5501 B -> 3713 B (67.50%)`. Exit 1 only for a file that cannot be
read. A `.plr`: its header (level, sizes, BLAKE3), then whether it decodes
(which takes as long as `r` took; `report` does not decode it). `--json`
gives the same tree.

### `plzo report [FILE] [-o REPORT.txt] [--with-file]`

A plain-text bug report, to stdout or to `-o`'s file: the version, commit,
build date, FPC, the target, the system, the processor, the path, the
threads; the command line with each path cut to its name; for FILE its size,
CRC-32 and what `info` says of it (with `a`'s dry run up to 64 MB). **Not in
it**: none of the file's contents, not the name stored in a `.lzo` (only its
length), no folder names. Then a link that opens a new issue with the report
(`https://github.com/YadeWira/plzo/issues/new?template=bug_report.yml&...`),
cut to about 6000 characters as PJA's. `--with-file` copies FILE beside the
report as `plzo-report-NAME` (zip it before attaching).

### `plzo bench FILE... [-r N] [-1..-9] [--methods]`

The system part of the report, then for each file the best of N runs of
`a` (with the check), `a --no-verify` and `x`, in memory, in milliseconds
and MB/s (2^20 bytes) of the original, and the write of the `.lzo` alone (to
a folder of its own in the system's temporary folder, deleted). A `.lzo` is
only extracted. Files up to 2 GiB (it works in memory). `--methods`: every
compressor of the library (`lzo1x_1` ... `lzo2a_999`), the table of plzo 0.1.

### `plzo selftest`

Every method of the library compressed and decoded back on generated data
(the generator, sizes and order of `tests/selftest.c`), with a digest of
every compressed byte: `selftest: 1599 runs, 0 failures, digest 555F67FB` on
every platform (CI checks it); then the container: `a`'s writer, its check
and `x`'s reader at five levels, with `--crc32` and with a filter, and
each of those `.lzo` through `pc` and back through `x` (`ok, and its .plpc`). Every
decode is done on each path of the build (`3198 runs` with the assembly
decoder: the digest, of the compressed bytes, is the same), and on `asm` a
truncated stream must give what `plain` gives; `selftest --cpu=PATH` checks
that path alone.

### `plzo --version`

```
plzo 0.3.0
commit: 6026203
built: 2026/11/28
fpc: 3.2.2
c_compiler: lz6 2.5.0 (vendor/lz6, for rr) and lzocm (c/plzo_cm.c, for r) only
target: x86_64-linux
system: Linux 6.12.118+deb13-amd64 x86_64
cpu: Intel(R) Xeon(R) CPU E5-2697A v4 @ 2.60GHz
cpu_features: sse2 sse4.1 avx2
cpu_path: asm
cpu_paths_supported: plain asm
asm_decoder: LZO1X, x86-64
lz6: 2.5.0 (rr, levels 1 .. 15)
cm: lzocm (r, levels 1 .. 5; path avx2)
processors: 64
default_threads: 8
```

The commit comes from `PLZO_COMMIT` at build time; `make cli` sets it from
git when it is not set. `cm:` says whether lzocm is in the build (`none
(built with NOCM=1: no r)` otherwise) and which copy runs: on x86-64 Linux
`make cli` builds it twice, plain and for AVX2 with BMI2 and POPCNT, and
uses the second when the processor has them (`path avx2`); every other
build has the plain one (`path plain`). Both write the same bytes.

### `--cpu=PATH`

LZO1X, what lzop writes, is decoded by the Pascal code (`plain`) or, in an
x86-64 or AArch64 build, by a hand-written assembly decoder (`asm`:
`asm/plzo_1x_d_x64.S`, `asm/plzo_1x_d_a64.S`), which is the default there.
`make cli` links the one of the machine from the object the C library
builds (`NOASM=1`: none), and `make cli-win64` the x86-64 one when MinGW's
assembler is there. Both paths give the same return code, the same output
length and the same bytes on any stream, damaged ones included
(`make test-asm`: the assembly decoder against the C one, which the
Pascal one matches); `asm` decodes about 1.5 times as fast (`x` on
x86-64: 863 MB/s against 575, `plzo bench`). `PLZO_NOASM=1` makes
`plain` the default; `--cpu` chooses either, to compare speeds or to rule
a path out when chasing a bug. `--version` and `report` say which is in
use (`cpu_path`) and which the build has (`cpu_paths_supported`,
`asm_decoder`). The other formats have the Pascal decoders only.

### `--stats`

```
all.bin -> all.bin.lzo  72.0 MB -> 54.1 MB  75.13%
  stats: read 20.34 ms, encode 344.99 ms, write 35.19 ms; verify 350.26 ms beside it; total 400.52 ms; 2 thread(s), 288 block(s)
```

`read` the input, `encode` the compression, `write` the `.lzo` to its
temporary and the flush and rename, `decode` (`x`, `t`), `other` what falls
between. `a`'s check runs on its own thread while the file is compressed,
reading the `.lzo` through a pipe as `x` reads it and comparing it with a
second read of the input: its time is shown apart (`verify ... beside it`,
`verify_ms`) and not in the total. `r`'s check reads back the `.plr`'s
bytes as they were written, header included, and decodes them as `x`
does, once the write is done: `check` (`check_ms`), in the total. `blocks`
are lzop's blocks of 256 KiB.

### `--json`

```
{"file":"r.md","output":"r.md.lzo","original_size":5501,"lzo_size":3713,"ratio_percent":67.50,"level":3,"ok":true}
{"summary":{"command":"a","files":1,"failed":0,"bugs":0,"bytes_in":5501,"bytes_out":3713,"seconds":0.002528,"threads":8}}
```

| command | fields of each file (after `"file"`) |
|---|---|
| every one | `ok`; `error` when it failed; `internal_error` when it met a bug |
| `a` | `output`, `original_size`, `lzo_size`, `ratio_percent`, `level` |
| `pc` | `output`, `lzo_size`, `plpc_size`, `blocks` (compressed blocks in the `.lzo`), `blocks_undone` |
| `rr` | `output`, `lzo_size`, `plc_size`, `ratio_percent` (of the `.lzo`), `level`, `blocks`, `blocks_undone` |
| `r` | `output`, `lzo_size`, `plr_size`, `level`, `ratio_percent` (of the `.lzo`) |
| `x` | `output`, `original_size`, `lzo_size` (of a `.plpc`: `original_size` is the `.lzo`'s, `lzo_size` the `.plpc`'s) |
| `t` | `original_size`, `lzo_size`, `checksums`; of a `.plpc`: `original_size`, `plpc_size`, `checksums` (`blake3`); of a `.plc`: `plc_size` for `plpc_size`; of a `.plr`: `plr_size` for `plpc_size` |
| `list` | `original_size`, `lzo_size`, `ratio_percent`, `method`, `level`, `checksums`, `filter`, `stored_name`, `mtime`, `mode`, `members`, `blocks`; of a `.plpc`: `original_size`, `plpc_size`, `ratio_percent`, `members`, `blocks_undone`, `raw_size`, `blake3_128`, `method`, `level`; of a `.plc`: those, with `plc_size`, `plpc_size` (inside it) and `lz6_level`; of a `.plr` (its header alone, nothing decoded): `original_size`, `plr_size`, `ratio_percent`, `method` (`lzocm`), `level`, `stream_size`, `blake3_128` |
| `info` | `format` (`lzop`, `plpc ...`, `plc ...`, `plr ...` or `not lzop`), `size`, `header`, `members`, `blocks`, `stored_blocks`, `original_size`, `trailing_bytes`, `problems`; then `plzo`: `command`, `ok`, `summary`, and for `a` `takes`, `method`, `level`, `lzo_size`, `ratio_percent`; for `x` `original_size` or `error` |
| `--stats` | `stats`: each stage's `NAME_ms`, `verify_ms`, `check_ms` (`r`), `total_ms`, `threads`, `blocks` |

## Nothing written that did not verify

- `a` writes the `.lzo` while a second thread reads it back with x's reader
  and compares what comes out with the input, read again; only if all of it
  matched does it take its name (unless `--no-verify`). Nothing is held in
  memory: a file of any size goes through.
- `pc` writes the `.plpc` while a second thread rebuilds the `.lzo` from it
  and compares it with the input, read again, as `a` does; the name is
  taken only if every byte matched and at least one block was undone.
- `rr` the same, through everything it wrote: the second thread
  decompresses the lz6 frame as it comes, rebuilds the `.lzo` from the
  `.plpc` inside it and compares it with the input.
- `r` works in memory (lzocm does not stream): the whole `.lzo` is read,
  its BLAKE3 taken and the stream coded; the `.plr` is written, and its
  bytes as they were written, header included, are read back and decoded
  as `x` does (header, size, BLAKE3) and compared with the input byte for
  byte; the name is taken only if they matched.
- `x` on a `.plr`: its header checked against the file (cut short, bytes
  after it) and its size against `--max-output` before anything is
  decoded; then the stream decoded in memory, its size and BLAKE3-128
  compared with the header's, and only then written.
- `x` on a `.plpc` (or a `.plc`, through its lz6 frame, checksum included): its records walked and its size checked against
  `--max-output` before anything is rebuilt; then the `.lzo` rebuilt, and
  its size and BLAKE3-128 compared with the trailer's before the output
  takes its name.
- `x`, in order: the magic; the header and every block header walked, and
  the original's size refused above `--max-output` **before** decoding;
  decoding with that size as the cap, every checksum checked; only then
  does the output take its name.
- Every output is written as a temporary in its own directory
  (`.plzo-tmp-PID-N`), created without following links, flushed to the disk
  (`fsync`; `FlushFileBuffers` on Windows) and only then given its name;
  on Unix the directory is flushed after. Without `-f` the name is taken
  only if it is still free (`renameat2(RENAME_NOREPLACE)`, or `link`); with
  `-f` the temporary is renamed on top. On a file system with neither (FAT)
  the name is checked free just before a plain rename. If only the
  directory's flush fails the run fails (rc 1) with `written, but its
  directory could not be flushed to the disk`.

## Interrupted runs

As PJA's: SIGINT, SIGTERM, SIGHUP and SIGPIPE (on Windows Ctrl-C, Ctrl-Break
and closing the console) delete the temporaries being written and end as the
signal would (130, 143, 129, 141). A signal ignored by whoever started plzo
stays ignored. What a `kill -9`, a crash or a power cut leaves is named by
the next run that writes in that directory (`found 1 leftover temporary of
an interrupted run: ...; --clean-temps deletes it`), once per directory.
The flush and rename of each output run on a thread of their own (the
committer, from PJA 0.9.7) while the next file is worked on; not with
`--no-sync`, `-n` or `--stats`; `PLZO_SYNC_INLINE=1` turns it off.

## Choices, and why

The family's: an existing output is refused without `-f`; `-o` is like
`cp`'s destination, and with several inputs it has to be a directory; two
inputs with the same output in one run: the second fails; an output that is
its own input is refused with or without `-f` (on Unix also through a link:
the same device and inode); values go after `=` or a space, never glued
(`-th4` is refused naming `-th 4`); there is no bare `-t`; on Unix a
backslash is part of a name; on Windows `plzo` expands `*` and `?` itself,
reads its arguments in UTF-16 and prints UTF-8 (every character on a
console, through `WriteConsoleW`: `pas/plzoconsole.pas`, from PJA).

Where plzo differs from PJA, and why:

- **`--max-output` is 4G by default**, not 256M: `.lzo` files are often
  whole archives, and lzop has no limit; the size is known from the block
  headers before anything is decoded, so the refusal is immediate.
- **Streams, not memory**: PJA reads each file whole (up to 2 GiB); plzo
  streams both ways, so `a`'s check is a second thread reading through a
  pipe instead of a decode after the encode.
- **`-1`..`-9`, `--crc32`, `--filter`, `--fast`, `--best`** are lzop's.
- **No bands**: a file is one stream on one thread (and its check); the
  threads go to files.
- **`--cpu`**: the LZO1X decoder's paths, `plain` and `asm`, not SIMD
  copies of the models (plzo has no models).

Tested by `tests/cli.sh` (175 cells with lzop and the samples, in an x86-64
build with the assembly decoder, lz6 and lzocm; fewer without lzop or in a
build without them, whose cells are skipped:
round trips at every level and option (`pc`, `rr` and `r` too, and their
files' damage, refusals and limits), byte-identity with lzop 1.04 and
lzop's acceptance of every file plzo writes, every lzop variant read back as
lzop reads it, names and `.tzo`, existing outputs, links, an output that is
its own input, shared outputs, damage, `--keep-corrupt`, `--max-output`,
trailing bytes and members, threads, a write cut short by SIGINT, SIGTERM
and SIGHUP, SIGPIPE, leftovers and `--clean-temps`, every usage error; `t`,
`list`, `info`, `report` and its privacy, `bench`, `selftest`, `--version`,
`--stats`, `--json`, and the end of a run that meets a bug). `make test-cli`
runs it.
