# lz6, vendored

The library `plzo rr` compresses a `.plpc` with ([FORMAT-PLC.md](../../doc/FORMAT-PLC.md)).

| | |
|---|---|
| project | lz6, https://github.com/YadeWira/lz6 (same author as plzo) |
| version | 2.5.0 (tag `v2.5.0`) |
| licence | MIT ([LICENSE](LICENSE)) |
| files | `lib/`: the block coders (`lz6.c`, `lz6hc.c`), the frame (`lz6frame.c`), XXH32 (`xxhash.c`), the sequence codec (`entropy/`), the hc v2 block codec (`hc2/`, which the frame needs; `rr` does not write it), and their headers. Nothing else: no programs, tests or build files |
| changes | none: the files are as `git archive v2.5.0` gives them (plzo's glue is outside, in `vendor/lz6-glue/`) |

## How plzo builds it

`make cli` compiles these files with the C compiler (`-O2
-DXXH_NAMESPACE=LZ6_`) into `build/lz6/`, and the Pascal command links the
objects (`pas/plzolz6.pas`, `PLZO_LZ6`). Every source gets
`vendor/lz6-glue/plzo_lz6_glue.h` forced in (`-include`), plzo's own file:
lz6's `malloc`, `calloc`, `realloc`, `free` and `getenv` go to
`pas/plzolz6.pas`, which notes a failed allocation (lz6 reports it as it
reports damage: plzo says "out of memory" instead) and answers every
`getenv` with nothing (lz6's debugging switches never change a `.plc`). On
Linux and macOS the rest is the system's C library (and libgcc on Linux). On Windows (`make cli-win64`) FPC links none, and the
few C functions lz6 calls (allocation, `mem*`, `qsort`, `log2`, the stack
probe) are given by `pas/plzolz6.pas`; lz6 is built there with
`-DLZ6SEQ_NO_DYNAMIC_BMI2` (no run-time CPU dispatch).

`make cli NOLZ6=1` leaves it out: the command then has no `rr`, and says so
for a `.plc`. `plzo --version` says which (`lz6:`).

## Updating

1. `git -C <lz6> archive v<X.Y.Z> LICENSE lib/lz6.c lib/lz6.h lib/lz6hc.c
   lib/lz6hc.h lib/lz6hc2.h lib/lz6frame.c lib/lz6frame.h
   lib/lz6frame_static.h lib/lz6common.h lib/mem.h lib/xxhash.c lib/xxhash.h
   lib/entropy lib/hc2 | tar x -C vendor/lz6`, then delete
   `lib/hc2/lz6hc2_gentab.c` (the generator of `lz6hc2_tab.h`). A new source
   file goes in the `Makefile` (`LZ6SRC`) and in `pas/plzolz6.pas`.
2. `LZ6_VENDORED` in `pas/plzolz6.pas`, and `LZ6_LEVEL_MAX` if the levels
   changed. A frame written at levels 14 and 15 has version '11' in its FLG
   byte, which lz6 2.1.0 refuses: a plzo with 2.1.0 says the `.plc` is
   damaged. An allocation lz6 makes outside `malloc`/`calloc`/`realloc` would
   escape the glue: `nm -u` on the objects shows it.
3. `make cli test-cli`, and `make cli-win64` (a new C function lz6 calls
   shows up there as an undefined symbol: give it in `pas/plzolz6.pas`).
4. A `.plc` written by the previous version still has to be read (lz6
   keeps every 2.x frame readable): `tests/cli.sh` rebuilds its own, so try
   an old one too.
