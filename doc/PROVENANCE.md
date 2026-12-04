# Provenance (clean-room method)

plzo is an independent, MIT-licensed implementation of the LZO family of
compressed formats. It contains no code from LZO, miniLZO or lzop (all GPL),
and their sources were not consulted while writing it.

## How the formats and behaviour were obtained

1. **Black-box probing.** A test-only harness (`tools/oracle.py`,
   `tests/*.c`) loads the system `liblzo2.so.2` at run time and treats it as an
   oracle: crafted streams are fed to its decoders, and inputs are fed to its
   compressors, and only the observable results (return codes, output bytes,
   output lengths) are recorded. For the dictionary compressors one more
   observable was used: the work memory that the caller itself allocates and
   passes to `lzoXX_compress` holds the compressor's dictionary when the call
   returns, so the harness reads, after the call, which input positions the
   library left in which slots (`tests/wrkdump.c`). That is the caller's own
   buffer, read after the call; the library's code was neither read nor
   disassembled.
2. **Hypothesis and test.** Each rule in `doc/FORMAT.md` and each compressor
   decision was written as a hypothesis in plzo's own code and kept only after
   differential tests showed identical observable behaviour.
3. **The oracle is never shipped or linked.** Release builds of plzo do not
   reference liblzo in any way; only the test programs use `dlopen`.

## Code that is not plzo's

`vendor/lz6/` is lz6 2.1.0 (MIT, same author), unchanged, which the
command's `pc` links ([vendor/lz6/VENDOR.md](../vendor/lz6/VENDOR.md)). It
is a compressor of its own, unrelated to LZO, and contains no LZO code.

## Verification status

| component | method | status |
|---|---|---|
| LZO1X/1Y/1Z safe decoders | differential fuzz (valid + corrupted streams, rc + bytes) | identical |
| LZO1X assembly decoders, x86-64 and AArch64 (`asm/`; written from plzo's own C decoder, `c/plzo_1x_d.inc`) | against the C decoder (`tests/asm_diff.c`, `make test-asm`): 438 corpus files as LZO1X-1 and 999 streams plus 100000 random inputs, each whole, cut short and damaged, with exact, short and random output room (1424509 cases per decoder; AArch64 under qemu-user and on an AArch64 VM; the Win64 entry: the command's selftest and a round trip on Windows 10) | identical |
| lzo1x_1, 1_11, 1_12, 1_15 compressors | byte-exact on fuzz + corpus | identical |
| lzo1x/1y/1z_999 compressors, levels 1-9, with and without a preset dictionary ([COMPRESSOR-1X-999.md](COMPRESSOR-1X-999.md)) | byte-exact on corpus (438 + 1500 files) and whole files up to 3 MB | identical |
| LZO1X-999 post-pass as used by lzop (`plzo_1x_optimize`) | byte-exact vs liblzo2 post-pass on liblzo2 999 output, corpus + small blocks | identical |
| the same post-pass on LZO1Y (`plzo_1y_optimize`; only M2's length field differs) | byte-exact vs liblzo2's `lzo1y_optimize` on liblzo2 LZO1Y-999 output, levels 7-9: corpus at 256 KB (1902 blocks) and 4 KB (56010), 300 synthetic files (`Y=1 tests/cmp_opt`) | identical |
| lzo1b/lzo1c levels 1-9 and 99, lzo1b_999 ([COMPRESSOR-1B-1C.md](COMPRESSOR-1B-1C.md)), lzo1c_999, lzo2a_999 ([COMPRESSOR-1C-2A.md](COMPRESSOR-1C-2A.md)) | byte-exact on the corpus (438 whole files) and fuzz (`tests/cmp_1bc.c`); levels 6, 8, 9 and 99 found by reading the work memory after each call (`tests/wrkdump.c`) | identical |
| lzo1, lzo1_99, lzo1a, lzo1a_99, lzo1f_1, lzo1f_999 ([COMPRESSOR-1-1A-1F.md](COMPRESSOR-1-1A-1F.md)) | byte-exact on the corpus (438 whole files) and fuzz (`tests/cmp_1_1f.c`) | identical |
| lzop `.lzo` container (`plzo_lzop.c`) | lzop 1.04 binary as oracle: byte-exact output, cross-reading, crafted/corrupt headers (`tests/test_lzop.sh`) | identical for -1..-9 |
