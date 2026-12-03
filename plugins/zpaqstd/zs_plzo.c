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
#include "zs_plzo_sa_zpaql.h" /* static const char plzo_sa_zpaql[]: the -sa codec's config */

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

/* ------------------------------------------------------------------------
 * "lzop0": a -sa codec (-sae / -sat) for lzop files (.lzo, .tzo, initramfs).
 * compress() undoes the LZO1X-1 / LZO1X-1(15) / LZO1X-999 blocks that plzo rebuilds byte
 * for byte (c/plzo_sa.c; the rest stays verbatim); the block's ZPAQL models
 * the result with a context-mixing model (sa/model.cfg) and its PCOMP
 * (sa/plzo_sa.zl) compresses those blocks again. EXPERIMENTAL format, version 0
 * (doc/FORMAT-SA.md): the name carries the version while the format may change.
 * ------------------------------------------------------------------------ */
#define SA_COVERED 0x7ffu   /* methods the ZPAQL decoder rebuilds: lzop 1, 2 and 3 (LZO1X-999 levels 1-9) */

static size_t sa_bound(size_t n, int level)
{
	(void)level;
	/* an LZO block expands at most ~256 times (runs of one byte) */
	if (n > ((size_t)1 << 28)) return 0;
	return n * 256 + 65536;
}

static long long sa_compress(const void* src, size_t n, void* dst, size_t cap, int level)
{
	unsigned char* t; size_t tl, rb, bl;
	int r;
	(void)level;
	r = plzo_sa_lzop_encode((const unsigned char*)src, n, &t, &tl, &rb, &bl, SA_COVERED);
	if (r == PLZO_E_OUT_OF_MEMORY) return ZS_ERR_MEMORY;
	if (r != PLZO_OK || tl > cap) { free(t); return ZS_ERR_DATA; }
	memcpy(dst, t, tl);
	free(t);
	return (long long)tl;
}

static long long sa_decompress(const void* src, size_t n, void* dst, size_t cap, int param)
{
	size_t dl = 0;
	int r;
	(void)param;
	r = plzo_sa_lzop_decode((const unsigned char*)src, n, (unsigned char*)dst, cap, &dl);
	if (r == PLZO_E_OUT_OF_MEMORY) return ZS_ERR_MEMORY;
	return r == PLZO_OK ? (long long)dl : ZS_ERR_DATA;
}

static long long sa_query(int what, const void* src, size_t n)
{
	(void)src; (void)n;
	if (what == ZS_QUERY_SEGMENTS) return 1;   /* the PCOMP starts afresh after each segment */
	return -1;
}

static const char sa_info[] =
	"name=lzop0\n"
	"version=0.1\n"
	"author=plzo\n"
	"repo=https://github.com/YadeWira/plzo (plugins/zpaqstd)\n"
	"license=MIT\n"
	"format=EXPERIMENTAL v0: lzop file with its LZO1X-1 / LZO1X-1(15) / LZO1X-999 blocks decompressed (doc/FORMAT-SA.md)\n"
	"notes=takes lzop files (.lzo, .tzo, initramfs) whose blocks plzo rebuilds byte for byte; "
	"context-mixing model + ZPAQL PCOMP that recompresses the blocks (sa/plzo_sa.zl)\n"
	"fallback_m=2,1\n";

static const void* sa_data(int what, size_t* size)
{
	if (what == ZS_DATA_INFO) { *size = sizeof(sa_info); return sa_info; }
	if (what == ZS_DATA_ZPAQL) { *size = sizeof(plzo_sa_zpaql); return plzo_sa_zpaql; }
	return NULL;
}

static const zs_codec pz_lzop0 = {
	ZS_CODEC_ABI, "lzop0", "plzo 0.1 (lzop recompression, format v0)", 1, 1,
	sa_bound, sa_compress, sa_decompress, sa_query, sa_data
};

ZS_CODEC_EXPORT const zs_codec* zpaqstd_codec_v1(void) { return &pz_lzo1x; }
ZS_CODEC_EXPORT const zs_codec* zpaqstd_codecs_v1(int i)
{
	return i == 0 ? &pz_lzo1x : i == 1 ? &pz_lzop0 : NULL;
}

/* 1: the codec takes the file; 2: an lzop file it does not take; 0: not lzop */
ZS_CODEC_EXPORT int zpaqstd_detect_v1(const char* codec, const void* src, size_t n)
{
	if (!codec || strcmp(codec, "lzop0")) return 0;
	return plzo_sa_lzop_detect((const unsigned char*)src, n, SA_COVERED);
}
