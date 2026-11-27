/* plzo - LZO-compatible API for LZO1C.
 * Independent MIT-licensed header. SPDX-License-Identifier: MIT
 */
#ifndef PLZO_LZO1C_H
#define PLZO_LZO1C_H 1
#include "lzoconf.h"
#ifdef __cplusplus
extern "C" {
#endif
#define LZO1C_MEM_COMPRESS     ((lzo_uint32_t)131072L)
#define LZO1C_99_MEM_COMPRESS  ((lzo_uint32_t)524288L)
#define LZO1C_999_MEM_COMPRESS ((lzo_uint32_t)163840L)
#define LZO1C_MEM_DECOMPRESS   0
#define LZO1C_BEST_SPEED          1
#define LZO1C_BEST_COMPRESSION    9
#define LZO1C_DEFAULT_COMPRESSION (-1)
LZO_EXTERN(int) lzo1c_compress(const lzo_bytep src, lzo_uint src_len, lzo_bytep dst, lzo_uintp dst_len, lzo_voidp wrkmem, int clevel);
LZO_EXTERN(int) lzo1c_1_compress(const lzo_bytep src, lzo_uint src_len, lzo_bytep dst, lzo_uintp dst_len, lzo_voidp wrkmem);
LZO_EXTERN(int) lzo1c_2_compress(const lzo_bytep src, lzo_uint src_len, lzo_bytep dst, lzo_uintp dst_len, lzo_voidp wrkmem);
LZO_EXTERN(int) lzo1c_3_compress(const lzo_bytep src, lzo_uint src_len, lzo_bytep dst, lzo_uintp dst_len, lzo_voidp wrkmem);
LZO_EXTERN(int) lzo1c_4_compress(const lzo_bytep src, lzo_uint src_len, lzo_bytep dst, lzo_uintp dst_len, lzo_voidp wrkmem);
LZO_EXTERN(int) lzo1c_5_compress(const lzo_bytep src, lzo_uint src_len, lzo_bytep dst, lzo_uintp dst_len, lzo_voidp wrkmem);
LZO_EXTERN(int) lzo1c_6_compress(const lzo_bytep src, lzo_uint src_len, lzo_bytep dst, lzo_uintp dst_len, lzo_voidp wrkmem);
LZO_EXTERN(int) lzo1c_7_compress(const lzo_bytep src, lzo_uint src_len, lzo_bytep dst, lzo_uintp dst_len, lzo_voidp wrkmem);
LZO_EXTERN(int) lzo1c_8_compress(const lzo_bytep src, lzo_uint src_len, lzo_bytep dst, lzo_uintp dst_len, lzo_voidp wrkmem);
LZO_EXTERN(int) lzo1c_9_compress(const lzo_bytep src, lzo_uint src_len, lzo_bytep dst, lzo_uintp dst_len, lzo_voidp wrkmem);
LZO_EXTERN(int) lzo1c_99_compress(const lzo_bytep src, lzo_uint src_len, lzo_bytep dst, lzo_uintp dst_len, lzo_voidp wrkmem);
LZO_EXTERN(int) lzo1c_999_compress(const lzo_bytep src, lzo_uint src_len, lzo_bytep dst, lzo_uintp dst_len, lzo_voidp wrkmem);
LZO_EXTERN(int) lzo1c_decompress(const lzo_bytep src, lzo_uint src_len, lzo_bytep dst, lzo_uintp dst_len, lzo_voidp wrkmem);
LZO_EXTERN(int) lzo1c_decompress_safe(const lzo_bytep src, lzo_uint src_len, lzo_bytep dst, lzo_uintp dst_len, lzo_voidp wrkmem);
#ifdef __cplusplus
}
#endif
#endif
