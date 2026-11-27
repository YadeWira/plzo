/* plzo - LZO-compatible API, common definitions.
 * Independent MIT-licensed header: same names, types and values as the
 * LZO 2.10 API so existing programs can be rebuilt against plzo.
 * SPDX-License-Identifier: MIT
 */
#ifndef PLZO_LZOCONF_H
#define PLZO_LZOCONF_H 1

#include <stddef.h>
#include <limits.h>

#define LZO_VERSION         0x20a0
#define LZO_VERSION_STRING  "2.10"
#define LZO_VERSION_DATE    "Mar 01 2017"
#define PLZO_VERSION_STRING "0.1.0"

#ifdef __cplusplus
extern "C" {
#endif

#ifndef LZO_EXTERN
#  if defined(_WIN32) && defined(PLZO_BUILD_DLL)
#    define LZO_EXTERN(t) __declspec(dllexport) t
#  else
#    define LZO_EXTERN(t) t
#  endif
#endif
#define LZO_PUBLIC(t) t
#define LZO_EXTERN_CDECL(t) LZO_EXTERN(t)

/* lzo_uint is pointer-sized, like size_t */
typedef size_t        lzo_uint;
typedef ptrdiff_t     lzo_int;
typedef unsigned int  lzo_uint32_t;
typedef int           lzo_int32_t;
typedef lzo_uint     *lzo_uintp;
typedef void         *lzo_voidp;
typedef unsigned char lzo_byte;
typedef lzo_byte     *lzo_bytep;
typedef char         *lzo_charp;
typedef const void   *lzo_cvoidp;
typedef lzo_bytep    *lzo_bytepp;
typedef lzo_uint32_t  lzo_xint;
#define lzo_sizeof_dict_t ((unsigned) sizeof(lzo_bytep))

#define LZO_UINT_MAX  ((lzo_uint)-1)

/* error codes */
#define LZO_E_OK                    0
#define LZO_E_ERROR               (-1)
#define LZO_E_OUT_OF_MEMORY       (-2)
#define LZO_E_NOT_COMPRESSIBLE    (-3)
#define LZO_E_INPUT_OVERRUN       (-4)
#define LZO_E_OUTPUT_OVERRUN      (-5)
#define LZO_E_LOOKBEHIND_OVERRUN  (-6)
#define LZO_E_EOF_NOT_FOUND       (-7)
#define LZO_E_INPUT_NOT_CONSUMED  (-8)
#define LZO_E_NOT_YET_IMPLEMENTED (-9)
#define LZO_E_INVALID_ARGUMENT    (-10)
#define LZO_E_INVALID_ALIGNMENT   (-11)
#define LZO_E_OUTPUT_NOT_CONSUMED (-12)
#define LZO_E_INTERNAL_ERROR      (-99)

/* function types */
typedef int (*lzo_compress_t)(const lzo_bytep src, lzo_uint src_len,
                              lzo_bytep dst, lzo_uintp dst_len, lzo_voidp wrkmem);
typedef int (*lzo_decompress_t)(const lzo_bytep src, lzo_uint src_len,
                                lzo_bytep dst, lzo_uintp dst_len, lzo_voidp wrkmem);
typedef int (*lzo_optimize_t)(lzo_bytep src, lzo_uint src_len,
                              lzo_bytep dst, lzo_uintp dst_len, lzo_voidp wrkmem);
typedef int (*lzo_compress_dict_t)(const lzo_bytep src, lzo_uint src_len,
                                   lzo_bytep dst, lzo_uintp dst_len, lzo_voidp wrkmem,
                                   const lzo_bytep dict, lzo_uint dict_len);
typedef int (*lzo_decompress_dict_t)(const lzo_bytep src, lzo_uint src_len,
                                     lzo_bytep dst, lzo_uintp dst_len, lzo_voidp wrkmem,
                                     const lzo_bytep dict, lzo_uint dict_len);

/* progress callback (accepted, the plzo compressors do not call it) */
struct lzo_callback_t;
typedef struct lzo_callback_t lzo_callback_t;
typedef lzo_callback_t *lzo_callback_p;
typedef lzo_voidp (*lzo_alloc_func_t)(lzo_callback_p self, lzo_uint items, lzo_uint size);
typedef void (*lzo_free_func_t)(lzo_callback_p self, lzo_voidp ptr);
typedef void (*lzo_progress_func_t)(lzo_callback_p, lzo_uint, lzo_uint, int);
struct lzo_callback_t {
    lzo_alloc_func_t nalloc;
    lzo_free_func_t nfree;
    lzo_progress_func_t nprogress;
    lzo_voidp user1;
    lzo_xint user2;
    lzo_xint user3;
};

/* library information */
LZO_EXTERN(unsigned) lzo_version(void);
LZO_EXTERN(const char *) lzo_version_string(void);
LZO_EXTERN(const char *) lzo_version_date(void);
LZO_EXTERN(const char *) _lzo_version_string(void);
LZO_EXTERN(const char *) _lzo_version_date(void);
LZO_EXTERN(const lzo_byte *) lzo_copyright(void);

/* checksums */
LZO_EXTERN(lzo_uint32_t) lzo_adler32(lzo_uint32_t c, const lzo_bytep buf, lzo_uint len);
LZO_EXTERN(lzo_uint32_t) lzo_crc32(lzo_uint32_t c, const lzo_bytep buf, lzo_uint len);
LZO_EXTERN(const lzo_uint32_t *) lzo_get_crc32_table(void);

/* misc */
LZO_EXTERN(int) lzo_memcmp(lzo_cvoidp a, lzo_cvoidp b, lzo_uint len);
LZO_EXTERN(lzo_voidp) lzo_memcpy(lzo_voidp dst, lzo_cvoidp src, lzo_uint len);
LZO_EXTERN(lzo_voidp) lzo_memmove(lzo_voidp dst, lzo_cvoidp src, lzo_uint len);
LZO_EXTERN(lzo_voidp) lzo_memset(lzo_voidp buf, int c, lzo_uint len);

/* initialisation: programs call lzo_init() once; it checks type sizes */
LZO_EXTERN(int) __lzo_init_v2(unsigned, int, int, int, int, int, int, int, int, int);
#define lzo_init() __lzo_init_v2(LZO_VERSION, (int)sizeof(short), (int)sizeof(int), \
    (int)sizeof(long), (int)sizeof(lzo_uint32_t), (int)sizeof(lzo_uint), \
    (int)lzo_sizeof_dict_t, (int)sizeof(char *), (int)sizeof(lzo_voidp), \
    (int)sizeof(lzo_callback_t))

#define LZO_SIZEOF_DICT_T lzo_sizeof_dict_t

#ifdef __cplusplus
}
#endif
#endif
