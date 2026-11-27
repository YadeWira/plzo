/* plzo - LZO-compatible API for LZO1.
 * Independent MIT-licensed header. SPDX-License-Identifier: MIT
 */
#ifndef PLZO_LZO1_H
#define PLZO_LZO1_H 1
#include "lzoconf.h"
#ifdef __cplusplus
extern "C" {
#endif
#define LZO1_MEM_COMPRESS    ((lzo_uint32_t)65536L)
#define LZO1_99_MEM_COMPRESS ((lzo_uint32_t)524288L)
#define LZO1_MEM_DECOMPRESS  0
LZO_EXTERN(int) lzo1_compress(const lzo_bytep src, lzo_uint src_len, lzo_bytep dst, lzo_uintp dst_len, lzo_voidp wrkmem);
LZO_EXTERN(int) lzo1_99_compress(const lzo_bytep src, lzo_uint src_len, lzo_bytep dst, lzo_uintp dst_len, lzo_voidp wrkmem);
LZO_EXTERN(int) lzo1_decompress(const lzo_bytep src, lzo_uint src_len, lzo_bytep dst, lzo_uintp dst_len, lzo_voidp wrkmem);
#ifdef __cplusplus
}
#endif
#endif
