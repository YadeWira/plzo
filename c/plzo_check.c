/* plzo - Adler-32 and CRC-32 (independent implementations).
 * SPDX-License-Identifier: MIT
 */
#include "plzo_int.h"

uint32_t plzo_adler32(uint32_t adler, const void *vbuf, size_t len)
{
    const uint8_t *buf = (const uint8_t *)vbuf;
    uint32_t a = adler & 0xffff, b = adler >> 16;
    if (!buf) return 1;
    while (len) {
        size_t n = len < 5552 ? len : 5552;     /* keeps b below 2^32 */
        len -= n;
        while (n--) { a += *buf++; b += a; }
        a %= 65521; b %= 65521;
    }
    return b << 16 | a;
}

static uint32_t crc_table[256];
static int crc_ready;

const uint32_t *plzo_crc32_table(void)
{
    if (!crc_ready) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1;
            crc_table[i] = c;
        }
        crc_ready = 1;
    }
    return crc_table;
}

uint32_t plzo_crc32(uint32_t crc, const void *vbuf, size_t len)
{
    const uint8_t *buf = (const uint8_t *)vbuf;
    const uint32_t *t = plzo_crc32_table();
    if (!buf) return 0;
    crc = ~crc;
    while (len--) crc = t[(crc ^ *buf++) & 0xff] ^ (crc >> 8);
    return ~crc;
}
