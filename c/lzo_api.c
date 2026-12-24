/* plzo - LZO 2.10 compatible API (same symbol names and signatures).
 * Thin wrappers over the plzo_* implementation.
 * SPDX-License-Identifier: MIT
 */
#include <string.h>
#include "plzo_int.h"
#include "../include/lzo/lzoconf.h"
#include "../include/lzo/lzo1.h"
#include "../include/lzo/lzo1a.h"
#include "../include/lzo/lzo1b.h"
#include "../include/lzo/lzo1c.h"
#include "../include/lzo/lzo1f.h"
#include "../include/lzo/lzo1x.h"
#include "../include/lzo/lzo1y.h"
#include "../include/lzo/lzo1z.h"
#include "../include/lzo/lzo2a.h"

#define SRC const lzo_bytep src, lzo_uint src_len, lzo_bytep dst, lzo_uintp dst_len
#define NYI(name) int name(SRC, lzo_voidp wrkmem) \
    { (void)src; (void)src_len; (void)dst; (void)dst_len; (void)wrkmem; return LZO_E_NOT_YET_IMPLEMENTED; }

/* ---- library information ---- */
unsigned lzo_version(void) { return LZO_VERSION; }
const char *lzo_version_string(void) { return LZO_VERSION_STRING; }
const char *lzo_version_date(void) { return LZO_VERSION_DATE; }
const char *_lzo_version_string(void) { return LZO_VERSION_STRING; }
const char *_lzo_version_date(void) { return LZO_VERSION_DATE; }
const lzo_byte *lzo_copyright(void)
{
    return (const lzo_byte *)"plzo " PLZO_VERSION_STRING
        " - MIT-licensed LZO-compatible library. Copyright (c) 2026 Yade Bravo (YadeWira)";
}

int __lzo_init_v2(unsigned v, int s1, int s2, int s3, int s4, int s5, int s6, int s7, int s8, int s9)
{
    if (v == 0) return LZO_E_ERROR;
    if ((s1 != -1 && s1 != (int)sizeof(short)) || (s2 != -1 && s2 != (int)sizeof(int)) ||
        (s3 != -1 && s3 != (int)sizeof(long)) || (s4 != -1 && s4 != (int)sizeof(lzo_uint32_t)) ||
        (s5 != -1 && s5 != (int)sizeof(lzo_uint)) || (s7 != -1 && s7 != (int)sizeof(char *)) ||
        (s8 != -1 && s8 != (int)sizeof(lzo_voidp)) || (s9 != -1 && s9 != (int)sizeof(lzo_callback_t)))
        return LZO_E_ERROR;
    (void)s6;
    return LZO_E_OK;
}

/* ---- checksums and helpers ---- */
lzo_uint32_t lzo_adler32(lzo_uint32_t c, const lzo_bytep buf, lzo_uint len) { return plzo_adler32(c, buf, len); }
lzo_uint32_t lzo_crc32(lzo_uint32_t c, const lzo_bytep buf, lzo_uint len) { return plzo_crc32(c, buf, len); }
const lzo_uint32_t *lzo_get_crc32_table(void) { return plzo_crc32_table(); }
int lzo_memcmp(lzo_cvoidp a, lzo_cvoidp b, lzo_uint len) { return memcmp(a, b, len); }
lzo_voidp lzo_memcpy(lzo_voidp d, lzo_cvoidp s, lzo_uint len) { return memcpy(d, s, len); }
lzo_voidp lzo_memmove(lzo_voidp d, lzo_cvoidp s, lzo_uint len) { return memmove(d, s, len); }
lzo_voidp lzo_memset(lzo_voidp b, int c, lzo_uint len) { return memset(b, c, len); }

/* ---- LZO1X ---- */
int lzo1x_1_compress(SRC, lzo_voidp w)    { return plzo_1x_1_compress_bits(src, src_len, dst, dst_len, w, 14); }
int lzo1x_1_11_compress(SRC, lzo_voidp w) { return plzo_1x_1_compress_bits(src, src_len, dst, dst_len, w, 11); }
int lzo1x_1_12_compress(SRC, lzo_voidp w) { return plzo_1x_1_compress_bits(src, src_len, dst, dst_len, w, 12); }
int lzo1x_1_15_compress(SRC, lzo_voidp w) { return plzo_1x_1_compress_bits(src, src_len, dst, dst_len, w, 13); }
int lzo1x_999_compress_level(SRC, lzo_voidp w, const lzo_bytep dict, lzo_uint dict_len,
                             lzo_callback_p cb, int level)
{
    (void)w; (void)cb;
    return plzo_999_compress_dict(0, src, src_len, dict, dict ? dict_len : 0, dst, dst_len, level);
}
int lzo1x_999_compress_dict(SRC, lzo_voidp w, const lzo_bytep dict, lzo_uint dict_len)
{ return lzo1x_999_compress_level(src, src_len, dst, dst_len, w, dict, dict_len, NULL, 8); }
int lzo1x_999_compress(SRC, lzo_voidp w)
{ return lzo1x_999_compress_level(src, src_len, dst, dst_len, w, NULL, 0, NULL, 8); }
#ifdef PLZO_1X_ASM
#  define DEC1X(s, n, d, l) PLZO_1X_ASM(s, n, d, l)
#else
#  define DEC1X(s, n, d, l) plzo_1x_decode(s, n, d, l, NULL, 0, 1)
#endif
int lzo1x_decompress(SRC, lzo_voidp w)      { (void)w; return DEC1X(src, src_len, dst, dst_len); }
int lzo1x_decompress_safe(SRC, lzo_voidp w) { (void)w; return DEC1X(src, src_len, dst, dst_len); }
int lzo1x_decompress_dict_safe(SRC, lzo_voidp w, const lzo_bytep dict, lzo_uint dict_len)
{ (void)w; return plzo_1x_decode(src, src_len, dst, dst_len, dict, dict ? dict_len : 0, 1); }
/* lzo1x_optimize(c, clen, out, &olen, wrk): rewrites c in place. As in liblzo,
   out is an OUTPUT buffer of *olen bytes: the stream is decompressed into it,
   *olen becomes the decompressed length, and a stream that does not decompress
   is left unchanged with the decoder's error. Unlike a plain caller-trusting
   pass, nothing is written beyond *olen. */
int lzo1x_optimize(lzo_bytep src, lzo_uint src_len, lzo_bytep dst, lzo_uintp dst_len, lzo_voidp w)
{
    int r = DEC1X(src, src_len, dst, dst_len);
    (void)w;
    return r ? r : plzo_1x_optimize(src, src_len, dst, *dst_len);
}

/* ---- LZO1Y ---- */
int lzo1y_1_compress(SRC, lzo_voidp w) { return plzo_1y_1_compress(src, src_len, dst, dst_len, w); }
int lzo1y_999_compress_level(SRC, lzo_voidp w, const lzo_bytep dict, lzo_uint dict_len, lzo_callback_p cb, int lv)
{
    (void)w; (void)cb;
    return plzo_999_compress_dict(1, src, src_len, dict, dict ? dict_len : 0, dst, dst_len, lv);
}
int lzo1y_999_compress_dict(SRC, lzo_voidp w, const lzo_bytep d, lzo_uint dl)
{ return lzo1y_999_compress_level(src, src_len, dst, dst_len, w, d, dl, NULL, 8); }
int lzo1y_999_compress(SRC, lzo_voidp w)
{ return lzo1y_999_compress_level(src, src_len, dst, dst_len, w, NULL, 0, NULL, 8); }
int lzo1y_decompress(SRC, lzo_voidp w)      { (void)w; return plzo_1y_decode(src, src_len, dst, dst_len, NULL, 0, 0); }
int lzo1y_decompress_safe(SRC, lzo_voidp w) { (void)w; return plzo_1y_decode(src, src_len, dst, dst_len, NULL, 0, 1); }
int lzo1y_decompress_dict_safe(SRC, lzo_voidp w, const lzo_bytep dict, lzo_uint dict_len)
{ (void)w; return plzo_1y_decode(src, src_len, dst, dst_len, dict, dict ? dict_len : 0, 1); }
int lzo1y_optimize(lzo_bytep src, lzo_uint src_len, lzo_bytep dst, lzo_uintp dst_len, lzo_voidp w)
{
    int r = plzo_1y_decode(src, src_len, dst, dst_len, NULL, 0, 1);
    (void)w;
    return r ? r : plzo_1y_optimize(src, src_len, dst, *dst_len);
}

/* ---- LZO1Z ---- */
int lzo1z_999_compress_level(SRC, lzo_voidp w, const lzo_bytep dict, lzo_uint dict_len, lzo_callback_p cb, int lv)
{
    (void)w; (void)cb;
    return plzo_999_compress_dict(2, src, src_len, dict, dict ? dict_len : 0, dst, dst_len, lv);
}
int lzo1z_999_compress_dict(SRC, lzo_voidp w, const lzo_bytep d, lzo_uint dl)
{ return lzo1z_999_compress_level(src, src_len, dst, dst_len, w, d, dl, NULL, 8); }
int lzo1z_999_compress(SRC, lzo_voidp w)
{ return lzo1z_999_compress_level(src, src_len, dst, dst_len, w, NULL, 0, NULL, 8); }
int lzo1z_decompress(SRC, lzo_voidp w)      { (void)w; return plzo_1z_decode(src, src_len, dst, dst_len, NULL, 0, 0); }
int lzo1z_decompress_safe(SRC, lzo_voidp w) { (void)w; return plzo_1z_decode(src, src_len, dst, dst_len, NULL, 0, 1); }
int lzo1z_decompress_dict_safe(SRC, lzo_voidp w, const lzo_bytep dict, lzo_uint dict_len)
{ (void)w; return plzo_1z_decode(src, src_len, dst, dst_len, dict, dict ? dict_len : 0, 1); }

/* ---- LZO1, LZO1A ---- */
int lzo1_compress(SRC, lzo_voidp w) { return plzo_1_compress(src, src_len, dst, dst_len, w); }
int lzo1_99_compress(SRC, lzo_voidp w) { return plzo_1_99_compress(src, src_len, dst, dst_len, w); }
int lzo1_decompress(SRC, lzo_voidp w) { (void)w; return plzo_1_decode(src, src_len, dst, dst_len, 0); }
int lzo1a_compress(SRC, lzo_voidp w) { return plzo_1a_compress(src, src_len, dst, dst_len, w); }
int lzo1a_99_compress(SRC, lzo_voidp w) { return plzo_1a_99_compress(src, src_len, dst, dst_len, w); }
int lzo1a_decompress(SRC, lzo_voidp w) { (void)w; return plzo_1a_decode(src, src_len, dst, dst_len, 0); }

/* ---- LZO1B, LZO1C ---- */
int lzo1b_1_compress(SRC, lzo_voidp w) { return plzo_1b_compress(src, src_len, dst, dst_len, w, 1); }
 int lzo1b_2_compress(SRC, lzo_voidp w) { return plzo_1b_compress(src, src_len, dst, dst_len, w, 2); }
 int lzo1b_3_compress(SRC, lzo_voidp w) { return plzo_1b_compress(src, src_len, dst, dst_len, w, 3); }
 int lzo1b_4_compress(SRC, lzo_voidp w) { return plzo_1b_compress(src, src_len, dst, dst_len, w, 4); }

int lzo1b_5_compress(SRC, lzo_voidp w) { return plzo_1b_compress(src, src_len, dst, dst_len, w, 5); }
 int lzo1b_6_compress(SRC, lzo_voidp w) { return plzo_1b_compress(src, src_len, dst, dst_len, w, 6); }
 int lzo1b_7_compress(SRC, lzo_voidp w) { return plzo_1b_compress(src, src_len, dst, dst_len, w, 7); }
 int lzo1b_8_compress(SRC, lzo_voidp w) { return plzo_1b_compress(src, src_len, dst, dst_len, w, 8); }

int lzo1b_9_compress(SRC, lzo_voidp w) { return plzo_1b_compress(src, src_len, dst, dst_len, w, 9); }
 int lzo1b_99_compress(SRC, lzo_voidp w) { return plzo_1b_compress(src, src_len, dst, dst_len, w, 99); }
 int lzo1b_999_compress(SRC, lzo_voidp w) { return plzo_1b_compress(src, src_len, dst, dst_len, w, 999); }

int lzo1b_compress(SRC, lzo_voidp w, int lv)
{
    if (lv == -1) lv = 1;
    if (lv < 1 || lv > 9) return LZO_E_ERROR;
    return plzo_1b_compress(src, src_len, dst, dst_len, w, lv);
}
int lzo1b_decompress(SRC, lzo_voidp w)      { (void)w; return plzo_1b_decode(src, src_len, dst, dst_len, 0); }
int lzo1b_decompress_safe(SRC, lzo_voidp w) { (void)w; return plzo_1b_decode(src, src_len, dst, dst_len, 1); }
int lzo1c_1_compress(SRC, lzo_voidp w) { return plzo_1c_compress(src, src_len, dst, dst_len, w, 1); }
 int lzo1c_2_compress(SRC, lzo_voidp w) { return plzo_1c_compress(src, src_len, dst, dst_len, w, 2); }
 int lzo1c_3_compress(SRC, lzo_voidp w) { return plzo_1c_compress(src, src_len, dst, dst_len, w, 3); }
 int lzo1c_4_compress(SRC, lzo_voidp w) { return plzo_1c_compress(src, src_len, dst, dst_len, w, 4); }

int lzo1c_5_compress(SRC, lzo_voidp w) { return plzo_1c_compress(src, src_len, dst, dst_len, w, 5); }
 int lzo1c_6_compress(SRC, lzo_voidp w) { return plzo_1c_compress(src, src_len, dst, dst_len, w, 6); }
 int lzo1c_7_compress(SRC, lzo_voidp w) { return plzo_1c_compress(src, src_len, dst, dst_len, w, 7); }
 int lzo1c_8_compress(SRC, lzo_voidp w) { return plzo_1c_compress(src, src_len, dst, dst_len, w, 8); }

int lzo1c_9_compress(SRC, lzo_voidp w) { return plzo_1c_compress(src, src_len, dst, dst_len, w, 9); }
 int lzo1c_99_compress(SRC, lzo_voidp w) { return plzo_1c_compress(src, src_len, dst, dst_len, w, 99); }

int lzo1c_999_compress(SRC, lzo_voidp w) { (void)w; return plzo_1c_999_compress(src, src_len, dst, dst_len); }
int lzo1c_compress(SRC, lzo_voidp w, int lv)
{
    if (lv == -1) lv = 1;
    if (lv < 1 || lv > 9) return LZO_E_ERROR;
    return plzo_1c_compress(src, src_len, dst, dst_len, w, lv);
}
int lzo1c_decompress(SRC, lzo_voidp w)      { (void)w; return plzo_1c_decode(src, src_len, dst, dst_len, 0); }
int lzo1c_decompress_safe(SRC, lzo_voidp w) { (void)w; return plzo_1c_decode(src, src_len, dst, dst_len, 1); }

/* ---- LZO1F ---- */
int lzo1f_1_compress(SRC, lzo_voidp w) { return plzo_1f_1_compress(src, src_len, dst, dst_len, w); }
int lzo1f_999_compress(SRC, lzo_voidp w) { return plzo_1f_999_compress(src, src_len, dst, dst_len, w); }
int lzo1f_decompress(SRC, lzo_voidp w)      { (void)w; return plzo_1f_decode(src, src_len, dst, dst_len, 0); }
int lzo1f_decompress_safe(SRC, lzo_voidp w) { (void)w; return plzo_1f_decode(src, src_len, dst, dst_len, 1); }

/* ---- LZO2A ---- */
int lzo2a_999_compress(SRC, lzo_voidp w) { (void)w; return plzo_2a_999_compress(src, src_len, dst, dst_len); }
int lzo2a_decompress(SRC, lzo_voidp w)      { (void)w; return plzo_2a_decode(src, src_len, dst, dst_len, 0); }
int lzo2a_decompress_safe(SRC, lzo_voidp w) { (void)w; return plzo_2a_decode(src, src_len, dst, dst_len, 1); }
