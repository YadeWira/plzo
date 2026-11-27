/* plzo - LZO1X-1 compatible fast compressor (levels 1, 1_11, 1_12, 1_15).
 * Behaviour reconstructed by black-box comparison against LZO 2.10 output.
 * SPDX-License-Identifier: MIT
 */
#include "plzo_int.h"

#define BLOCK 49152u

static inline uint32_t le32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }

static uint8_t *put_lits(uint8_t *op, const uint8_t *out, const uint8_t *ii, size_t t)
{
    if (out && op == out && t <= 238) *op++ = (uint8_t)(17 + t);
    else if (t <= 3) op[-2] |= (uint8_t)t;
    else if (t <= 18) *op++ = (uint8_t)(t - 3);
    else {
        size_t tt = t - 18;
        *op++ = 0;
        while (tt > 255) { tt -= 255; *op++ = 0; }
        *op++ = (uint8_t)tt;
    }
    memcpy(op, ii, t);
    return op + t;
}

/* compress one block; ti = literals pending from previous block (they
   precede `in`). Returns number of literals left pending at the end. */
static size_t do_block(const uint8_t *in, size_t in_len, uint8_t **pop, const uint8_t *out,
                       size_t ti, uint16_t *dict, unsigned dbits, int y)
{
    const uint8_t *ip = in, *ii = in;
    const uint8_t *const in_end = in + in_len, *const ip_end = in + in_len - 20;
    uint8_t *op = *pop;
    (void)out;
    const unsigned shift = 32 - dbits; const uint32_t mask = (1u << dbits) - 1;

    ip += ti < 4 ? 4 - ti : 0;
    for (;;) {
        const uint8_t *m_pos; size_t m_off, m_len; uint32_t dv, di;
    literal:
        ip += 1 + ((size_t)(ip - ii) >> 5);
    next:
        if (ip >= ip_end) break;
        dv = le32(ip);
        di = ((0x1824429du * dv) >> shift) & mask;
        m_pos = in + dict[di];
        dict[di] = (uint16_t)(ip - in);
        if (dv != le32(m_pos)) goto literal;

        ii -= ti; ti = 0;
        {
            size_t t = (size_t)(ip - ii);
            if (t) op = put_lits(op, NULL, ii, t);
        }
        /* the reference extends matches 8 bytes at a time and only checks
           the ip_end bound between steps, so a match may run past ip_end */
        m_len = 4;
        for (;;) {
            uint64_t a, b;
            memcpy(&a, ip + m_len, 8); memcpy(&b, m_pos + m_len, 8);
            if (a != b) { m_len += (size_t)__builtin_ctzll(a ^ b) >> 3; break; }
            m_len += 8;
            if (ip + m_len >= ip_end) break;
        }
        m_off = (size_t)(ip - m_pos);
        ip += m_len; ii = ip;
        if (y && m_len <= 14 && m_off <= 0x0400) {           /* LZO1Y M2 */
            m_off -= 1;
            *op++ = (uint8_t)(((m_len + 1) << 4) | ((m_off & 3) << 2));
            *op++ = (uint8_t)(m_off >> 2);
        } else if (!y && m_len <= 8 && m_off <= 0x0800) {
            m_off -= 1;
            *op++ = (uint8_t)(((m_len - 1) << 5) | ((m_off & 7) << 2));
            *op++ = (uint8_t)(m_off >> 3);
        } else if (m_off <= 0x4000) {
            m_off -= 1;
            if (m_len <= 33) *op++ = (uint8_t)(32 | (m_len - 2));
            else {
                m_len -= 33; *op++ = 32;
                while (m_len > 255) { m_len -= 255; *op++ = 0; }
                *op++ = (uint8_t)m_len;
            }
            *op++ = (uint8_t)(m_off << 2); *op++ = (uint8_t)(m_off >> 6);
        } else {
            m_off -= 0x4000;
            if (m_len <= 9) *op++ = (uint8_t)(16 | ((m_off >> 11) & 8) | (m_len - 2));
            else {
                m_len -= 9; *op++ = (uint8_t)(16 | ((m_off >> 11) & 8));
                while (m_len > 255) { m_len -= 255; *op++ = 0; }
                *op++ = (uint8_t)m_len;
            }
            *op++ = (uint8_t)(m_off << 2); *op++ = (uint8_t)(m_off >> 6);
        }
        goto next;
    }
    *pop = op;
    return (size_t)(in_end - (ii - ti));
}

/* hbits: number of significant hash bits. Observed: lzo1x_1 = 14,
   lzo1x_1_11 = 11, lzo1x_1_12 = 12, lzo1x_1_15 = 13 (sic: the "15" level
   only distinguishes 13 bits of the hash). */
static int c1(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen,
              void *wrk, unsigned dbits, int y)
{
    const uint8_t *ip = src;
    uint8_t *op = dst;
    size_t l = slen, t = 0;
    uint16_t *dict = (uint16_t *)wrk;

    while (l > 20) {
        size_t ll = l <= BLOCK ? l : BLOCK;
        /* observed: no block is searched unless pending + block >= 32 */
        if (((t + ll) >> 5) == 0) break;
        memset(dict, 0, ((size_t)1 << dbits) * sizeof *dict);
        t = do_block(ip, ll, &op, dst, t, dict, dbits, y);
        ip += ll; l -= ll;
    }
    t += l;
    if (t > 0) op = put_lits(op, dst, src + slen - t, t);
    *op++ = 16 | 1; *op++ = 0; *op++ = 0;
    *dlen = (size_t)(op - dst);
    return PLZO_OK;
}

int plzo_1x_1_compress_bits(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen,
                            void *wrk, unsigned dbits)
{
    return c1(src, slen, dst, dlen, wrk, dbits, 0);
}

/* LZO1Y-1: same parser as LZO1X-1, LZO1Y match codes */
int plzo_1y_1_compress(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen, void *wrk)
{
    return c1(src, slen, dst, dlen, wrk, 14, 1);
}
