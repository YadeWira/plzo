/* plzo - LZO-compatible API for LZO2A.
 * Independent MIT-licensed header. SPDX-License-Identifier: MIT
 */
#ifndef PLZO_LZO2A_H
#define PLZO_LZO2A_H 1
#include "lzoconf.h"
#ifdef __cplusplus
extern "C" {
#endif
#define LZO2A_999_MEM_COMPRESS ((lzo_uint32_t)262144L)
#define LZO2A_MEM_DECOMPRESS   0
LZO_EXTERN(int) lzo2a_999_compress(const lzo_bytep src, lzo_uint src_len, lzo_bytep dst, lzo_uintp dst_len, lzo_voidp wrkmem);
LZO_EXTERN(int) lzo2a_decompress(const lzo_bytep src, lzo_uint src_len, lzo_bytep dst, lzo_uintp dst_len, lzo_voidp wrkmem);
LZO_EXTERN(int) lzo2a_decompress_safe(const lzo_bytep src, lzo_uint src_len, lzo_bytep dst, lzo_uintp dst_len, lzo_voidp wrkmem);
#ifdef __cplusplus
}
#endif
#endif
