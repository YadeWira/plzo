/* SPDX-License-Identifier: MIT
 * Adapter for zpaq-std's tools/codec_check: the plugin's three calls, as
 * zpaq-std makes them (build.sh check). */
#include "codec_check.h"
#include "zs_codec.h"

const zs_codec* zpaqstd_codec_v1(void);

const char* cc_name = "plzo lzo1x (1 = LZO1X-1(15), 5 = LZO1X-1, 7 and 9 = LZO1X-999)";
const int cc_levels[] = { 1, 5, 7, 9 };
const int cc_nlevels = sizeof(cc_levels) / sizeof(cc_levels[0]);

size_t cc_bound(size_t n) { return zpaqstd_codec_v1()->bound(n, 1); }

long cc_compress(const void* src, size_t n, void* dst, size_t cap, int level) {
  long long r = zpaqstd_codec_v1()->compress(src, n, dst, cap, level);
  return r >= 0 ? (long)r : -1;
}

long cc_decompress(const void* src, size_t n, void* dst, size_t cap) {
  long long r = zpaqstd_codec_v1()->decompress(src, n, dst, cap, 0);
  return r >= 0 ? (long)r : -1;
}
