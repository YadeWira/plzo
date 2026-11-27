/* plzo - LZO-compatible API for LZO1Y.
 * Independent MIT-licensed header. SPDX-License-Identifier: MIT
 */
#ifndef PLZO_LZO1Y_H
#define PLZO_LZO1Y_H 1
#include "lzoconf.h"
#ifdef __cplusplus
extern "C" {
#endif
#define LZO1Y_MEM_DECOMPRESS 0
#define LZO1Y_MEM_OPTIMIZE   0
#define LZO1Y_MEM_COMPRESS     ((lzo_uint32_t)(16384L * lzo_sizeof_dict_t))
#define LZO1Y_999_MEM_COMPRESS ((lzo_uint32_t)(14 * 16384L * sizeof(short)))
LZO_EXTERN(int) lzo1y_1_compress(const lzo_bytep src, lzo_uint src_len, lzo_bytep dst, lzo_uintp dst_len, lzo_voidp wrkmem);
LZO_EXTERN(int) lzo1y_999_compress(const lzo_bytep src, lzo_uint src_len, lzo_bytep dst, lzo_uintp dst_len, lzo_voidp wrkmem);
LZO_EXTERN(int) lzo1y_decompress(const lzo_bytep src, lzo_uint src_len, lzo_bytep dst, lzo_uintp dst_len, lzo_voidp wrkmem);
LZO_EXTERN(int) lzo1y_decompress_safe(const lzo_bytep src, lzo_uint src_len, lzo_bytep dst, lzo_uintp dst_len, lzo_voidp wrkmem);
LZO_EXTERN(int) lzo1y_999_compress_dict(const lzo_bytep in, lzo_uint in_len, lzo_bytep out, lzo_uintp out_len,
    lzo_voidp wrkmem, const lzo_bytep dict, lzo_uint dict_len);
LZO_EXTERN(int) lzo1y_999_compress_level(const lzo_bytep in, lzo_uint in_len, lzo_bytep out, lzo_uintp out_len,
    lzo_voidp wrkmem, const lzo_bytep dict, lzo_uint dict_len, lzo_callback_p cb, int compression_level);
LZO_EXTERN(int) lzo1y_decompress_dict_safe(const lzo_bytep in, lzo_uint in_len, lzo_bytep out, lzo_uintp out_len,
    lzo_voidp wrkmem, const lzo_bytep dict, lzo_uint dict_len);
LZO_EXTERN(int) lzo1y_optimize(lzo_bytep in, lzo_uint in_len, lzo_bytep out, lzo_uintp out_len, lzo_voidp wrkmem);
#ifdef __cplusplus
}
#endif
#endif
