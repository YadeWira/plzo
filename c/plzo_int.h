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
/* LZO1B / LZO1C / LZO1F (no dictionary support). */
int plzo_1b_decode(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen, int safe);
int plzo_1c_decode(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen, int safe);
int plzo_1f_decode(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen, int safe);
/* LZO1, LZO1A, LZO2A (no dictionary; always bounds-checked) */
int plzo_1_decode(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen, int safe);
int plzo_1a_decode(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen, int safe);
int plzo_2a_decode(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen, int safe);
#endif
