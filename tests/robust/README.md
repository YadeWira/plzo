# Robustness against lzop

The measurements of the wiki's
[Safety and robustness](https://github.com/YadeWira/plzo/wiki/Safety-and-robustness)
page. `ROB` is a folder with `orig/`, the sample files (20 corpus files of
40 KB to 900 KB were used); `PLZO` the command (default `build/plzo`),
`LZOP_BIN` lzop 1.04 (default `lzop`; not `LZOP`, which lzop reads as its default options). Run from the repository's root.

```sh
python3 tests/robust/flips.py flip 4000     # also: trunc 1000, bytes 2000
python3 tests/robust/cfuzz.py               # compressor fuzz, 1000 inputs
bash tests/robust/full.sh                   # disk full: mounts a 4 MB tmpfs (sudo)
bash tests/robust/misc.sh                   # links, fsync (strace), future version, kills
```
