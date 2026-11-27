/* plzo - MIT-licensed reimplementation of the LZO1 and LZO1A decoders.
 * Written from black-box observation only (see doc/PROVENANCE.md and
 * doc/FORMAT-1-1A-2A.md).
 * SPDX-License-Identifier: MIT
 */
#include "plzo_int.h"

/* LZO1 and LZO1A share one decoder; LZO1A adds one instruction form.
   Byte-oriented, no end marker: the stream ends where the input ends.
     t < 32    literal run: t = 1..31 bytes; t == 0: next byte n gives
               n + 32 bytes (n <= 248) or 256 << (n - 248) bytes (n >= 249).
               LZO1A only: if the previous instruction was a literal run of
               fewer than 280 bytes or the M3+literal form, t < 32 instead
               means a 3-byte match at off = 1 + t + (B << 5) followed by
               exactly one literal byte.
     t >= 32   match: off = 1 + (t & 31) + (B << 5) with B the next byte;
               len = (t >> 5) + 2, or 9 + next byte if t >> 5 == 7.
   The reference decoders for these formats do no bounds checking; this
   one always checks (input/output/look-behind), so `safe` is accepted for
   API symmetry only. On valid streams both behave identically. */
static int decode(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen,
                  int variant_a)
{
    const uint8_t *ip = src, *const ie = src + slen;
    uint8_t *op = dst, *const oe = dst + *dlen;
    size_t t, len, off;
    int after_lit = 0, rc = PLZO_OK;

#define NEED_IP(n) do { if ((size_t)(ie - ip) < (size_t)(n)) { rc = PLZO_E_INPUT_OVERRUN; goto done; } } while (0)
#define NEED_OP(n) do { if ((size_t)(oe - op) < (size_t)(n)) { rc = PLZO_E_OUTPUT_OVERRUN; goto done; } } while (0)

    while (ip < ie) {
        t = *ip++;
        if (t < 32) {
            if (variant_a && after_lit) {       /* LZO1A: M3 + 1 literal */
                NEED_IP(1);
                off = 1 + t + ((size_t)*ip++ << 5);
                len = 3;
            } else {                            /* literal run */
                after_lit = 1;
                if (t == 0) {
                    NEED_IP(1);
                    t = *ip++;
                    /* runs of 280+ bytes leave LZO1A in the "after match"
                       state, so another literal run may follow directly */
                    if (t >= 248) after_lit = 0;
                    t = t >= 249 ? (size_t)256 << (t - 248) : t + 32;
                }
                NEED_IP(t);
                NEED_OP(t);
                memcpy(op, ip, t); op += t; ip += t;
                continue;
            }
        } else {                                /* match */
            NEED_IP(1);
            off = 1 + (t & 31) + ((size_t)*ip++ << 5);
            len = t >> 5;
            if (len == 7) { NEED_IP(1); len = 9 + (size_t)*ip++; }
            else len += 2;
        }
        if (off > (size_t)(op - dst)) { rc = PLZO_E_LOOKBEHIND_OVERRUN; goto done; }
        NEED_OP(len);
        {
            const uint8_t *m = op - off;
            while (len--) *op++ = *m++;
        }
        after_lit = 0;
        if (t < 32) {                           /* trailing literal of LZO1A form */
            NEED_IP(1);
            NEED_OP(1);
            *op++ = *ip++;
            after_lit = 1;
        }
    }
done:
    *dlen = (size_t)(op - dst);
    return rc;
#undef NEED_IP
#undef NEED_OP
}

int plzo_1_decode(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen,
                  int safe)
{
    (void)safe;
    return decode(src, slen, dst, dlen, 0);
}

int plzo_1a_decode(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen,
                   int safe)
{
    (void)safe;
    return decode(src, slen, dst, dlen, 1);
}
