# lz6, vendored

The library `plzo pc` compresses a `.plr` with ([FORMAT-PLC.md](../../doc/FORMAT-PLC.md)).

| | |
|---|---|
| project | lz6, https://github.com/YadeWira/lz6 (same author as plzo) |
| version | 2.1.0 (tag `v2.1.0`) |
| licence | MIT ([LICENSE](LICENSE)) |
| files | `lib/`: the block coders (`lz6.c`, `lz6hc.c`), the frame (`lz6frame.c`), XXH32 (`xxhash.c`), the sequence codec (`entropy/`), and their headers. Nothing else: no programs, tests or build files |
| changes | none: the files are as `git archive v2.1.0` gives them |

## How plzo builds it

`make cli` compiles these files with the C compiler (`-O2
-DXXH_NAMESPACE=LZ6_`) into `build/lz6/`, and the Pascal command links the
objects (`pas/plzolz6.pas`, `PLZO_LZ6`). On Linux and macOS they use the
system's C library. On Windows (`make cli-win64`) FPC links none, and the
few C functions lz6 calls (allocation, `mem*`, `qsort`, `log2`, the stack
probe) are given by `pas/plzolz6.pas`; lz6 is built there with
`-DLZ6SEQ_NO_DYNAMIC_BMI2` (no run-time CPU dispatch).

`make cli NOLZ6=1` leaves it out: the command then has no `pc`, and says so
for a `.plc`. `plzo --version` says which (`lz6:`).

## Updating

1. `git -C <lz6> archive v<X.Y.Z> LICENSE lib/lz6.c lib/lz6.h lib/lz6hc.c
   lib/lz6hc.h lib/lz6frame.c lib/lz6frame.h lib/lz6frame_static.h
   lib/lz6common.h lib/mem.h lib/xxhash.c lib/xxhash.h lib/entropy | tar x -C vendor/lz6`
2. `LZ6_VENDORED` in `pas/plzolz6.pas`, and `LZ6_LEVEL_MAX` if the levels
   changed (lz6 2.2.0: 1 .. 15).
3. `make cli test-cli`, and `make cli-win64` (a new C function lz6 calls
   shows up there as an undefined symbol: give it in `pas/plzolz6.pas`).
4. A `.plc` written by the previous version still has to be read (lz6
   keeps every 2.x frame readable): `tests/cli.sh` rebuilds its own, so try
   an old one too.
