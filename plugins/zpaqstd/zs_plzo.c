/* SPDX-License-Identifier: MIT
 *
 * zs_plzo.c - plzo's LZO1X as a zpaq-std -ma codec plugin (-mae / -mat).
 *
 *   zpaq-std a out.zpaq files -mae:plzo:lzo1x:<level>      (level 1..9)
 *
 * One codec, "lzo1x", in codecs/plzo.so (plzo.dll on Windows). A block is
 * compressed as one LZO1X stream, exactly what lzo1x_1_compress or
 * lzo1x_999_compress write (no framing of its own); zpaq-std puts the
 * original size (u32) in front. The levels are lzop's:
 *   1      LZO1X-1(15)              (lzop -1)
 *   2..6   LZO1X-1                  (lzop -2 .. -6, and -3 its default)
 *   7..9   LZO1X-999 at that level, then lzo1x_optimize (lzop -7 .. -9)
 * Every block carries lzo1x.zpaql (below, generated into zs_plzo_zpaql.h by
 * build.sh), so any zpaq extracts it without this plugin.
 *
 * Built against plzo's C library (build.sh). The LZO1X decoder is the
 * bounds-checked one (on x86-64 the assembly decoder): a damaged block gives
 * an error, never a read or write outside the buffers.
 */
#include <stdlib.h>
#include <string.h>
#include "zs_codec.h"
#include "plzo_int.h"
#include "zs_plzo_zpaql.h"   /* static const char plzo_zpaql[]: lzo1x.zpaql */

#define LZO1X_BOUND(n) ((n) + (n) / 16 + 64 + 3)

static size_t pz_bound(size_t n, int level)
{
	(void)level;
	if (n > 0x7fffffffu) return 0;
	return LZO1X_BOUND(n);
}

static int lzo_compress(const unsigned char* src, size_t n, unsigned char* dst, size_t* dlen, int level)
{
	int r;
	if (level <= 6) {
		void* wrk = malloc((size_t)2 << 14);	/* 2^14 16-bit entries */
		if (!wrk) return PLZO_E_OUT_OF_MEMORY;
		r = plzo_1x_1_compress_bits(src, n, dst, dlen, wrk, level <= 1 ? 13 : 14);
		free(wrk);
		return r;
	}
	r = plzo_1x_999_compress_level(src, n, dst, dlen, level > 9 ? 9 : level);
	if (r == PLZO_OK && *dlen < n) r = plzo_1x_optimize(dst, *dlen, src, n);
	return r;
}

static long long pz_compress(const void* src, size_t n, void* dst, size_t cap, int level)
{
	size_t bound = pz_bound(n, level), clen = bound;
	unsigned char* out = (unsigned char*)dst;
	int r;
	if (!bound) return ZS_ERR_DATA;
	if (cap < bound) {	/* the compressors need room for the worst case */
		out = (unsigned char*)malloc(bound);
		if (!out) return ZS_ERR_MEMORY;
	}
	r = lzo_compress((const unsigned char*)src, n, out, &clen, level);
	if (r == PLZO_OK && out != dst) {
		if (clen <= cap) memcpy(dst, out, clen);
		else r = PLZO_E_OUTPUT_OVERRUN;
	}
	if (out != dst) free(out);
	if (r == PLZO_E_OUT_OF_MEMORY) return ZS_ERR_MEMORY;
	return r == PLZO_OK ? (long long)clen : ZS_ERR_DATA;
}

static long long pz_decompress(const void* src, size_t n, void* dst, size_t cap, int param)
{
	size_t dlen = cap;
	int r;
	(void)param;
#ifdef PLZO_ASM_X64
	{
		int plzo_1x_decode_x64(const unsigned char* s, size_t slen, unsigned char* d, size_t* dl);
		r = plzo_1x_decode_x64((const unsigned char*)src, n, (unsigned char*)dst, &dlen);
	}
#else
	r = plzo_1x_decode((const unsigned char*)src, n, (unsigned char*)dst, &dlen, NULL, 0, 1);
#endif
	return r == PLZO_OK ? (long long)dlen : ZS_ERR_DATA;
}

static const char pz_info[] =
	"name=lzo1x\n"
	"version=0.1\n"
	"author=plzo\n"
	"repo=https://github.com/YadeWira/plzo (plugins/zpaqstd)\n"
	"license=MIT\n"
	"format=one LZO1X stream per block (as lzo1x_1_compress / lzo1x_999_compress write it)\n"
	"notes=levels as lzop: 1 LZO1X-1(15), 2-6 LZO1X-1, 7-9 LZO1X-999 + optimize; "
	"a clean-room LZO (plzo), no liblzo code; ZPAQL decoder: plugins/zpaqstd/lzo1x.zpaql\n";

static const void* pz_data(int what, size_t* size)
{
	if (what == ZS_DATA_INFO) { *size = sizeof(pz_info); return pz_info; }
	if (what == ZS_DATA_ZPAQL) { *size = sizeof(plzo_zpaql); return plzo_zpaql; }
	return NULL;
}

static const zs_codec pz_lzo1x = {
	ZS_CODEC_ABI, "lzo1x", "plzo 0.1 (LZO1X, clean-room)", 1, 9,
	pz_bound, pz_compress, pz_decompress, NULL, pz_data
};

ZS_CODEC_EXPORT const zs_codec* zpaqstd_codec_v1(void) { return &pz_lzo1x; }
ZS_CODEC_EXPORT const zs_codec* zpaqstd_codecs_v1(int i) { return i == 0 ? &pz_lzo1x : NULL; }
