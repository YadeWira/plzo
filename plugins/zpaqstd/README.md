# plzo for zpaq-std: the `lzo1x` -ma codec

> **Experimental**: an external codec (`-mae` / `-mat`), not one of
> zpaq-std's own. Its ZPAQL decoder is not frozen yet.

A [zpaq-std](https://github.com/YadeWira/zpaq-std) codec plugin
(`compressors/plug/zs_codec.h`) that compresses each block with plzo's
LZO1X: fast, block to block, like the other `-ma` codecs.

```sh
plugins/zpaqstd/build.sh          # build/zpaqstd/plzo.so
plugins/zpaqstd/build.sh win      # build/zpaqstd/win64/plzo.dll, win32/plzo.dll (MinGW)
```

Put `plzo.so` (`plzo.dll`) in the `codecs` folder next to zpaq-std, then

```sh
zpaq-std a out.zpaq files -mae:plzo:lzo1x:5     # external codec, level 1..9
zpaq-std a out.zpaq files -mat:plzo:lzo1x:5     # the same, checking every block
zpaq-std codecinfoex plzo:lzo1x                 # the codec's card
```

Every block carries the ZPAQL decoder `lzo1x.zpaql`, so any zpaq (7.15
included) extracts the archive without the plugin; with it, zpaq-std decodes
natively.

## Format

A block is one LZO1X stream, exactly as `lzo1x_1_compress` /
`lzo1x_999_compress` write it, with zpaq-std's 4-byte size in front. No
framing of plzo's own. The levels are lzop's:

| level | compressor |
|---|---|
| 1 | LZO1X-1(15) |
| 2 … 6 | LZO1X-1 |
| 7 … 9 | LZO1X-999 at that level, then `lzo1x_optimize` |

LZO1X-999 needs about 16 bytes of memory per byte of the block (and a few
MB more), in each of zpaq-std's threads: on 64 MB blocks, levels 7 to 9
want 1 GB per thread. When memory runs out the codec says so
(`ZS_ERR_MEMORY`) and zpaq-std tries the block again later.

## The ZPAQL decoder

`lzo1x.zpaql` is written by hand, as a state machine fed one byte at a
time, the way zpaq-std's own `-m6` LZ4 decoder is: about 500 bytes of bytecode,
no H, M a 64 KB ring (`comp 0 0 0 16 0`; LZO1X reaches 49151 bytes back at
most). It follows plzo's own decoder (`c/plzo_1x_d.inc`); nothing comes from
LZO's sources. Comments in the file say what each register holds.

It is strict where it costs little: a match that reaches before the first
byte, or anything that would write past the size the segment declares, runs
ZPAQL's `error`, so a damaged block cannot make it run for long or write more
than it should. Bytes after the LZO1X end marker are ignored.

(PJA's `zpaqlc` compiles a Python subset to ZPAQL and suits big decoders.
LZO1X is a simple byte-at-a-time machine; by hand it is a fraction of the
size and keeps no copy of the segment, so M does not grow with the block.)

`build.sh` turns the file into a C string (`build/zpaqstd/zs_plzo_zpaql.h`).
Once the codec is frozen, the file must not change: zpaq-std runs the
plugin only for blocks whose ZPAQL is byte for byte the plugin's.

## Tests

```sh
ZPAQSTD=<zpaq-std repo> plugins/zpaqstd/build.sh check     # tools/codec_check, ASan + UBSan
build/zpaqstd/codec_check file...
ZPAQSTD_BIN=<zpaq-std> plugins/zpaqstd/test.sh <dir> [n]   # in a real zpaq-std (and zpaq 7.15)
ZPAQLVM=<pja>/tools/zpaql python3 plugins/zpaqstd/test_zpaql.py [-fuzz N] file...
```

- `codec_check` (zpaq-std's): round trips from exact-size buffers, block
  sizes 1 byte to 16 MB, determinism, the output cap, damaged blocks.
- `test.sh`: `-mat` at levels 1, 5 and 9 (zpaq-std decodes every block with
  the plugin and with the ZPAQL and compares), extraction by zpaq-std and by
  zpaq 7.15 (ZPAQL only), `-mae`, and `n` damaged or cut archives through
  both, which must end with an error or extract, never crash or hang.
- `test_zpaql.py`: the ZPAQL alone, in PJA's interpreter: round trips, and
  damaged segments that must end with `error` or with no more bytes than
  the declared size.

`zs_codec.h` is zpaq-std's (MIT), copied unchanged; `codec_check_plzo.c` is
the adapter for its `tools/codec_check`.
