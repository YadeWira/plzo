/* plzo - LZO-compatible API for LZO1X.
 * Independent MIT-licensed header. SPDX-License-Identifier: MIT
 */
#ifndef PLZO_LZO1X_H
#define PLZO_LZO1X_H 1
#include "lzoconf.h"
#ifdef __cplusplus
extern "C" {
#endif
#define LZO1X_MEM_DECOMPRESS 0
#define LZO1X_MEM_OPTIMIZE   0
#define LZO1X_1_MEM_COMPRESS    ((lzo_uint32_t)(16384L * lzo_sizeof_dict_t))
#define LZO1X_1_11_MEM_COMPRESS ((lzo_uint32_t)(2048L * lzo_sizeof_dict_t))
#define LZO1X_1_12_MEM_COMPRESS ((lzo_uint32_t)(4096L * lzo_sizeof_dict_t))
#define LZO1X_1_15_MEM_COMPRESS ((lzo_uint32_t)(32768L * lzo_sizeof_dict_t))
#define LZO1X_999_MEM_COMPRESS  ((lzo_uint32_t)(14 * 16384L * sizeof(short)))
LZO_EXTERN(int) lzo1x_1_compress(const lzo_bytep src, lzo_uint src_len, lzo_bytep dst, lzo_uintp dst_len, lzo_voidp wrkmem);
LZO_EXTERN(int) lzo1x_1_11_compress(const lzo_bytep src, lzo_uint src_len, lzo_bytep dst, lzo_uintp dst_len, lzo_voidp wrkmem);
LZO_EXTERN(int) lzo1x_1_12_compress(const lzo_bytep src, lzo_uint src_len, lzo_bytep dst, lzo_uintp dst_len, lzo_voidp wrkmem);
LZO_EXTERN(int) lzo1x_1_15_compress(const lzo_bytep src, lzo_uint src_len, lzo_bytep dst, lzo_uintp dst_len, lzo_voidp wrkmem);
LZO_EXTERN(int) lzo1x_999_compress(const lzo_bytep src, lzo_uint src_len, lzo_bytep dst, lzo_uintp dst_len, lzo_voidp wrkmem);
LZO_EXTERN(int) lzo1x_decompress(const lzo_bytep src, lzo_uint src_len, lzo_bytep dst, lzo_uintp dst_len, lzo_voidp wrkmem);
LZO_EXTERN(int) lzo1x_decompress_safe(const lzo_bytep src, lzo_uint src_len, lzo_bytep dst, lzo_uintp dst_len, lzo_voidp wrkmem);
LZO_EXTERN(int) lzo1x_999_compress_dict(const lzo_bytep in, lzo_uint in_len, lzo_bytep out, lzo_uintp out_len,
    lzo_voidp wrkmem, const lzo_bytep dict, lzo_uint dict_len);
LZO_EXTERN(int) lzo1x_999_compress_level(const lzo_bytep in, lzo_uint in_len, lzo_bytep out, lzo_uintp out_len,
    lzo_voidp wrkmem, const lzo_bytep dict, lzo_uint dict_len, lzo_callback_p cb, int compression_level);
LZO_EXTERN(int) lzo1x_decompress_dict_safe(const lzo_bytep in, lzo_uint in_len, lzo_bytep out, lzo_uintp out_len,
    lzo_voidp wrkmem, const lzo_bytep dict, lzo_uint dict_len);
LZO_EXTERN(int) lzo1x_optimize(lzo_bytep in, lzo_uint in_len, lzo_bytep out, lzo_uintp out_len, lzo_voidp wrkmem);
#ifdef __cplusplus
}
#endif
#endif
