# tools/cm: lzocm as a C library (c/plzo_cm.c)

lzocm is plzo's context-mixing recompressor of lzop files (our own code, MIT):
it compresses a `.lzo` as it is, coding each LZO1X block as symbols (a
match's offset becomes its first bytes and the rank of its source) with a
binary context-mixing coder, and everything that does not parse as raw bytes,
so that any input comes back byte for byte. It has 5 levels, each a separate
model. This directory makes the library `c/plzo_cm.c` (API: `c/plzo_cm.h`) from
the levels' sources.

```
tools/cm/src/L1.c .. L5.c    the 5 levels (lzocm's sources, edited for the library: see below)
tools/cm/src/tab1.h .. tab5.h  their read-only tables, as constants (made by gen.py tables)
tools/cm/gen.py              writes c/plzo_cm.c
```

## Making and checking c/plzo_cm.c

```
python3 tools/cm/gen.py           # writes c/plzo_cm.c (needs clang, for the levels' ASTs)
python3 tools/cm/gen.py check     # recomputes the tables and plzo_cm.c in memory: exit 1 on any difference
python3 tools/cm/gen.py tables    # recomputes src/tab1.h .. tab5.h (needs gcc and libm)
```

`gen.py` reads only the files in this directory and writes the same
`plzo_cm.c` every time (no date, no path, no environment). `plzo_cm.c` is
committed: building plzo needs neither Python nor clang. Never edit
`plzo_cm.c`: edit `src/L*.c` (or `gen.py`) and regenerate.

How the levels are put together (as in lzocm's merged program): each level's
code is kept as it is in its own section, its file-scope names renamed
`lN_*` by `#define`s (C has no namespaces; the names come from clang's AST),
and emitted twice: an encoder copy, where the decoder's branches are
constants and fold away (`LZDEC(x)`), and a decoder copy. A level's tables
are emitted once, renamed `lN_t_*`. `gen.py` also trims the coders' final
flush (the same decoding, 1 to 2 bytes less per stream, as lzocm does) and
writes the runtime and the API around the levels.

### The tables

Some of the levels' tables came from `exp()` and `log()` (the logistic
function and its inverse; state maps' initial probabilities with doubles).
The library must not depend on the platform's floating point, so every table
a level computed at start-up is now a constant in `src/tabN.h`: `gen.py tables`
compiles each level with `-DCM_TABGEN` (its original initialisation code, under
`#ifdef CM_TABGEN` in `src/L*.c`) and prints the tables. They were made on
x86-64 with glibc (the platform of lzocm's measurements), and `gen.py check`
recomputes and compares them. The library itself has no floating point at all.

## What changed in the levels' sources (src/L*.c), and why

Nothing that changes a coded byte: every level writes exactly the bytes of
lzocm's merged program (its stream after the 13- or 14-byte LZCM header).

- **Memory to memory.** The coders of levels 2-5 wrote with `putc` and read
  with `getc`; they now use the call's buffers (`cm_putc`, `cm_getc`). Level
  1's decoder reads the caller's input in place (its 64 bytes of zero padding
  are virtual). The encoder never writes the caller's input (lzocm wrote each
  raw byte back where it was read).
- **Errors unwind.** `exit(1)` on damaged input (`corrupt`, `dfail`,
  `lz_corrupt`, `DCHK`) and on a failed allocation became `cm_fail()`: a
  `longjmp` (GCC's `__builtin_longjmp`, which needs no C library; `<setjmp.h>`
  where that builtin is missing) back to the API call, which frees every block
  the call allocated (they are on the call's list) and returns
  `PLZO_CM_E_CORRUPT` or `PLZO_CM_E_NOMEM`.
- **Reentrant.** No static or global variable is written: the tables are
  `const`; level 1's `seen_*` (code_cbyte's stamps) and levels 4-5's
  `ac_eofs` moved into the level's state; statistics (`cost[]`, `costtab`,
  the exclusion counters) are gone. `nm` on `plzo_cm.o` shows no writable
  data but two `const` tables of function pointers.
- **Portable, the same bytes everywhere.** Every AVX2 path has a C fallback
  with the same integer arithmetic (int32 products and sums that wrap,
  arithmetic shifts, lane order), chosen at compile time by `__AVX2__`:
  levels 2-5's mixers (`cm_dotn`, `cm_updn`), levels 4-5's gathered state
  maps, whose AVX2 code puts context `perm[i]`'s prediction in input `i` and
  updates the slots in lane order from the values read before coding (the
  fallback does the same: it is not their scalar path). Level 3's SSE4.1 and
  level 1's gathers already had exact fallbacks. `__builtin_popcount` (a
  libgcc call without POPCNT) became `cm_popcount32/64`.
- **Allocations**: `calloc` only (zeroed blocks, 64-byte aligned: the
  levels' own alignment tricks and `aligned_alloc` are gone), plus `realloc`
  and `free`. From the C library the code uses `calloc`, `realloc`, `free`,
  `memcpy`, `memmove` and `memset`, nothing else (no stdio, no libm, no
  libgcc helpers, also with mingw and on 32-bit x86).
- The standalone programs (`main`, file I/O, the LZCM container and its CRC)
  are gone: plzo's `.plr` keeps the size and a BLAKE3.

## Verification (2026-12-04)

Scripts in `/mnt/IA_LAB/agentes/plzo/r-int/port/t/` (cmtool.c, cmfuzz.c,
build.sh, matrix.sh); they include `plzo_cm.c` directly.

- API output == lzocm's body, all 5 levels, on data/tiny.lzo, inc3m.lzo,
  s3-bin48-9.lzo; round trip exact. Builds: gcc -O3 -march=native (AVX2),
  -march=native -mno-avx2, plain x86-64 (SSE2), -m32 (i386), clang AVX2 and
  plain, aarch64 (static, qemu-user): the same bytes in every build.
- 4 threads compressing and decompressing different files at once: the same
  streams as one at a time (also under ThreadSanitizer: no report).
- Fuzz (cmfuzz.c, ASan + UBSan, detect_leaks=1, AVX2 and plain x86-64): 9
  seeds, 225 damaged streams per level (bit flips, overwritten runs, cuts,
  junk after, wrong size, another level's decoder): each returned
  PLZO_CM_E_CORRUPT or an output of the declared size, no report, no leak,
  no hang; every allocation of a compression and a decompression made to fail
  in turn (52 to 618 per level) returned PLZO_CM_E_NOMEM.
- Speed, gcc -O3 -march=native, compressing s3-bin48-9.lzo (3 MB), best of 3:
  level 3 10.87 s (lzocm 11.19 s), level 4 20.88 s (21.24 s); instructions
  (callgrind, tiny.lzo): level 3 1.947e9 (1.980e9), level 4 4.593e9
  (4.645e9). Without AVX2 (plain x86-64): level 3 12.24 s, level 4 27.21 s,
  13% and 30% slower.

## Limits

- Input at most `PLZO_CM_MAX_INPUT` (2^32 - 1 bytes): the levels keep
  positions as 32-bit numbers.
- Every level works on whole buffers (no streaming).
- Memory (`plzo_cm_memory`): what a level allocates for itself, the same for
  any input: 432, 462, 520, 521 and 917 MiB for levels 1-5 compressing
  (199 MiB less decompressing), plus the input and the output. It is
  measured (`MEM_MB` in gen.py: remeasure after changing a level's buffers).
  The blocks come zeroed from calloc and most pages are never written with
  lzop's usual 256 KiB blocks: resident on an 18.5 MB file it was about 85,
  110, 166, 200 and 600 MB.
