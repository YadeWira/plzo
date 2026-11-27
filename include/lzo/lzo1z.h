/* plzo - LZO-compatible API for LZO1Z.
 * Independent MIT-licensed header. SPDX-License-Identifier: MIT
 */
#ifndef PLZO_LZO1Z_H
#define PLZO_LZO1Z_H 1
#include "lzoconf.h"
#ifdef __cplusplus
extern "C" {
#endif
#define LZO1Z_MEM_DECOMPRESS 0
#define LZO1Z_999_MEM_COMPRESS ((lzo_uint32_t)(14 * 16384L * sizeof(short)))
LZO_EXTERN(int) lzo1z_999_compress(const lzo_bytep src, lzo_uint src_len, lzo_bytep dst, lzo_uintp dst_len, lzo_voidp wrkmem);
LZO_EXTERN(int) lzo1z_decompress(const lzo_bytep src, lzo_uint src_len, lzo_bytep dst, lzo_uintp dst_len, lzo_voidp wrkmem);
LZO_EXTERN(int) lzo1z_decompress_safe(const lzo_bytep src, lzo_uint src_len, lzo_bytep dst, lzo_uintp dst_len, lzo_voidp wrkmem);
LZO_EXTERN(int) lzo1z_999_compress_dict(const lzo_bytep in, lzo_uint in_len, lzo_bytep out, lzo_uintp out_len,
    lzo_voidp wrkmem, const lzo_bytep dict, lzo_uint dict_len);
LZO_EXTERN(int) lzo1z_999_compress_level(const lzo_bytep in, lzo_uint in_len, lzo_bytep out, lzo_uintp out_len,
    lzo_voidp wrkmem, const lzo_bytep dict, lzo_uint dict_len, lzo_callback_p cb, int compression_level);
LZO_EXTERN(int) lzo1z_decompress_dict_safe(const lzo_bytep in, lzo_uint in_len, lzo_bytep out, lzo_uintp out_len,
    lzo_voidp wrkmem, const lzo_bytep dict, lzo_uint dict_len);
#ifdef __cplusplus
}
#endif
#endif
