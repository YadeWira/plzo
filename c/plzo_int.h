/* SPDX-License-Identifier: MIT */
#ifndef PLZO_INT_H
#define PLZO_INT_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define PLZO_OK                 0
#define PLZO_E_ERROR          (-1)
#define PLZO_E_OUT_OF_MEMORY  (-2)
#define PLZO_E_NOT_COMPRESSIBLE (-3)
#define PLZO_E_INPUT_OVERRUN  (-4)
#define PLZO_E_OUTPUT_OVERRUN (-5)
#define PLZO_E_LOOKBEHIND_OVERRUN (-6)
#define PLZO_E_EOF_NOT_FOUND  (-7)
#define PLZO_E_INPUT_NOT_CONSUMED (-8)
#define PLZO_E_NOT_YET_IMPLEMENTED (-9)
#define PLZO_E_INVALID_ARGUMENT (-10)

/* dict: optional preset dictionary (bytes that logically precede dst). */
int plzo_1x_decode(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen,
                   const uint8_t *dict, size_t dictlen, int safe);
int plzo_1y_decode(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen,
                   const uint8_t *dict, size_t dictlen, int safe);
int plzo_1z_decode(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen,
                   const uint8_t *dict, size_t dictlen, int safe);

/* The hand-written LZO1X decoders (asm/): the same results as
   plzo_1x_decode without a dictionary. PLZO_1X_ASM names the one this build
   has (the Makefile defines PLZO_ASM_X64 or PLZO_ASM_A64; NOASM=1: none). */
#if defined(PLZO_ASM_X64)
int plzo_1x_decode_x64(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen);
#  define PLZO_1X_ASM plzo_1x_decode_x64
#elif defined(PLZO_ASM_A64)
int plzo_1x_decode_a64(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen);
#  define PLZO_1X_ASM plzo_1x_decode_a64
#endif
/* LZO1B / LZO1C / LZO1F (no dictionary support). */
int plzo_1b_decode(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen, int safe);
int plzo_1c_decode(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen, int safe);
int plzo_1f_decode(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen, int safe);
/* LZO1, LZO1A, LZO2A (no dictionary; always bounds-checked) */
int plzo_1_decode(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen, int safe);
int plzo_1a_decode(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen, int safe);
int plzo_2a_decode(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen, int safe);
/* Length-preserving post-pass applied by lzop to LZO1X-999 output (in place).
   orig/olen: the uncompressed data of the block. Returns PLZO_OK or an error
   (stream left unchanged). */
int plzo_1x_optimize(uint8_t *c, size_t clen, const uint8_t *orig, size_t olen);
int plzo_1y_optimize(uint8_t *c, size_t clen, const uint8_t *orig, size_t olen);
/* Compressors (see plzo_1x_c1.c / plzo_1x_999.c). */
int plzo_1x_1_compress_bits(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen,
                            void *wrk, unsigned dbits);
int plzo_1x_999_compress_level(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen, int level);
int plzo_1y_999_compress_level(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen, int level);
int plzo_1z_999_compress_level(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen, int level);
/* variant 0 LZO1X, 1 LZO1Y, 2 LZO1Z; dict: preset dictionary (its last 0xbfff bytes) */
int plzo_999_compress_dict(int variant, const uint8_t *src, size_t slen, const uint8_t *dict,
                           size_t dictlen, uint8_t *dst, size_t *dlen, int level);
/* byte-exact equivalents of lzo1c_999_compress / lzo2a_999_compress
   (no work memory argument; return PLZO_OK or PLZO_E_OUT_OF_MEMORY).
   dst needs room for slen + slen/8 + 64 bytes in the worst case. */
int plzo_1c_999_compress(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen);
int plzo_2a_999_compress(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen);
/* checksums (plzo_check.c) */
uint32_t plzo_adler32(uint32_t adler, const void *buf, size_t len);
uint32_t plzo_crc32(uint32_t crc, const void *buf, size_t len);
const uint32_t *plzo_crc32_table(void);
int plzo_1y_1_compress(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen, void *wrk);
/* LZO1B / LZO1C compressors, byte-exact with lzo1b_N / lzo1c_N_compress
   (plzo_1bc_c.c).  level: 1..9, 99 (both) and 999 (1B only).  wrk: optional
   work memory (at most 131072 bytes are used for levels 1..9; NULL = stack or
   heap).  dst needs room for slen + slen/16 + 64 bytes in the worst case. */
int plzo_1b_compress(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen, void *wrk, int level);
int plzo_1c_compress(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen, void *wrk, int level);
/* LZO1 / LZO1A / LZO1F compressors (plzo_1_c.c, plzo_1f_c.c). wrk is not
   used (may be NULL); internal tables are allocated (at most 256 KiB).
   lzo1, lzo1a, lzo1f_1 and lzo1f_999 are byte-exact with liblzo2 (lzo1f_1:
   as called with zero-filled work memory); lzo1_99 and lzo1a_99 write valid
   streams that are often, but not always, identical. dst needs room for
   slen + slen/16 + 64 bytes in the worst case.
   Return PLZO_OK or PLZO_E_OUT_OF_MEMORY. */
int plzo_1_compress(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen, void *wrk);
int plzo_1a_compress(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen, void *wrk);
int plzo_1_99_compress(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen, void *wrk);
int plzo_1a_99_compress(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen, void *wrk);
int plzo_1f_1_compress(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen, void *wrk);
int plzo_1f_999_compress(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen, void *wrk);
/* -sa transform (plzo_sa.c) */
int plzo_sa_method_covered(uint8_t method, uint8_t level, unsigned covered_mask);
int plzo_sa_lzop_encode(const uint8_t *in, size_t n, uint8_t **out, size_t *outlen,
                        size_t *rebuilt, size_t *blocks, unsigned covered_mask);
int plzo_sa_lzop_decode(const uint8_t *t, size_t tn, uint8_t *dst, size_t cap, size_t *dlen);
int plzo_sa_lzop_detect(const uint8_t *in, size_t n, unsigned covered_mask);
#endif
