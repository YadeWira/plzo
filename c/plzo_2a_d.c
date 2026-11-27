/* plzo - MIT-licensed reimplementation of the LZO2A decoder.
 * Written from black-box observation only (see doc/PROVENANCE.md and
 * doc/FORMAT-1-1A-2A.md).
 * SPDX-License-Identifier: MIT
 */
#include "plzo_int.h"

/* LZO2A: byte-aligned data interleaved with 8-bit flag bytes that are
   consumed LSB first and loaded lazily, at the moment a flag bit is needed.
     0            literal byte
     1 0 l0 l1    short match: len = 2 + l0 + 2*l1, off = 1 + next byte
     1 1          long match: bytes B1 B2; off = (B1 & 31) | B2 << 5;
                  len = (B1 >> 5) + 2, or, if B1 >> 5 == 0, 9 + extended
                  length (zero bytes count 255, then one non-zero byte).
                  A non-extended long match with off == 0 ends the stream.
   The decoder is always bounds-checked; `safe` is accepted for API
   symmetry. Error codes and *dlen on error follow the reference's safe
   decoder. */
int plzo_2a_decode(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen,
                   int safe)
{
    const uint8_t *ip = src, *const ie = src + slen;
    uint8_t *op = dst, *const oe = dst + *dlen;
    unsigned bb = 0, nb = 0;
    size_t len, off;
    int rc;
    (void)safe;

#define NEED_IP(n) do { if ((size_t)(ie - ip) < (size_t)(n)) { rc = PLZO_E_INPUT_OVERRUN; goto done; } } while (0)
#define NEED_OP(n) do { if ((size_t)(oe - op) < (size_t)(n)) { rc = PLZO_E_OUTPUT_OVERRUN; goto done; } } while (0)
#define GETBIT(v) do { if (nb == 0) { NEED_IP(1); bb = *ip++; nb = 8; }      \
        (v) = bb & 1u; bb >>= 1; nb--; } while (0)

    for (;;) {
        unsigned b;
        if (ip >= ie) { rc = PLZO_E_EOF_NOT_FOUND; goto done; }
        GETBIT(b);
        if (!b) {                                   /* literal */
            NEED_IP(1);
            NEED_OP(1);
            *op++ = *ip++;
            continue;
        }
        GETBIT(b);
        if (!b) {                                   /* short match */
            unsigned l0, l1;
            GETBIT(l0);
            GETBIT(l1);
            len = 2 + l0 + 2 * l1;
            NEED_IP(1);
            off = (size_t)*ip++ + 1;
        } else {                                    /* long match */
            NEED_IP(2);
            off = (ip[0] & 31u) | ((size_t)ip[1] << 5);
            len = ip[0] >> 5;
            ip += 2;
            if (len == 0) {
                size_t z = 0;
                for (;;) { NEED_IP(1); if (*ip) break; ip++; z++; }
                len = 9 + z * 255u + *ip++;
            } else {
                if (off == 0) {                     /* end of stream */
                    rc = ip == ie ? PLZO_OK : PLZO_E_INPUT_NOT_CONSUMED;
                    goto done;
                }
                len += 2;
            }
        }
        if (b) {        /* long match: look-behind is checked before output */
            if (off == 0 || off > (size_t)(op - dst)) { rc = PLZO_E_LOOKBEHIND_OVERRUN; goto done; }
            NEED_OP(len);
        } else {        /* short match: output is checked first */
            NEED_OP(len);
            if (off > (size_t)(op - dst)) { rc = PLZO_E_LOOKBEHIND_OVERRUN; goto done; }
        }
        {
            const uint8_t *m = op - off;
            while (len--) *op++ = *m++;
        }
    }
done:
    *dlen = (size_t)(op - dst);
    return rc;
#undef NEED_IP
#undef NEED_OP
#undef GETBIT
}
