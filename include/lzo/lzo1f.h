/* plzo - LZO-compatible API for LZO1F.
 * Independent MIT-licensed header. SPDX-License-Identifier: MIT
 */
#ifndef PLZO_LZO1F_H
#define PLZO_LZO1F_H 1
#include "lzoconf.h"
#ifdef __cplusplus
extern "C" {
#endif
#define LZO1F_MEM_COMPRESS     ((lzo_uint32_t)131072L)
#define LZO1F_999_MEM_COMPRESS ((lzo_uint32_t)163840L)
#define LZO1F_MEM_DECOMPRESS   0
LZO_EXTERN(int) lzo1f_1_compress(const lzo_bytep src, lzo_uint src_len, lzo_bytep dst, lzo_uintp dst_len, lzo_voidp wrkmem);
LZO_EXTERN(int) lzo1f_999_compress(const lzo_bytep src, lzo_uint src_len, lzo_bytep dst, lzo_uintp dst_len, lzo_voidp wrkmem);
LZO_EXTERN(int) lzo1f_decompress(const lzo_bytep src, lzo_uint src_len, lzo_bytep dst, lzo_uintp dst_len, lzo_voidp wrkmem);
LZO_EXTERN(int) lzo1f_decompress_safe(const lzo_bytep src, lzo_uint src_len, lzo_bytep dst, lzo_uintp dst_len, lzo_voidp wrkmem);
#ifdef __cplusplus
}
#endif
#endif
