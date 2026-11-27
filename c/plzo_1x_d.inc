/* SPDX-License-Identifier: MIT
 * Decoder body shared by LZO1X/1Y/1Z (included with VARIANT and FN set). */


int FN(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen,
       const uint8_t *dict, size_t dictlen, int safe)
{
    const uint8_t *ip = src, *const ie = src + slen;
    uint8_t *op = dst, *const oe = dst + *dlen;
    size_t t, len, off, lits, last = 0;
    unsigned state = 0;  /* 0: expect literal run; 1..3: after short tail; 4: after run */
    int rc = PLZO_OK;
    (void)safe; (void)last;

#define NEED_IP(n) do { if ((size_t)(ie - ip) < (size_t)(n)) { rc = PLZO_E_INPUT_OVERRUN; goto done; } } while (0)
#define NEED_OP(n) do { if ((size_t)(oe - op) < (size_t)(n)) { rc = PLZO_E_OUTPUT_OVERRUN; goto done; } } while (0)
#define EXT_LEN(base) do { size_t z_ = 0;                                  \
        for (;;) { NEED_IP(1); if (*ip) break; ip++; z_++; }               \
        t = (base) + z_ * 255u + *ip++; } while (0)

    NEED_IP(1);
    if (*ip > 17) {
        t = (size_t)*ip++ - 17;
        NEED_OP(t);
        NEED_IP(t + 3);
        memcpy(op, ip, t); op += t; ip += t;
        state = t < 4 ? (unsigned)t : 4;
    }

    for (;;) {
        /* in state 0 the reference requires 3 input bytes before an
           instruction; other states were covered by the preceding copy */
        NEED_IP(state == 0 ? 3 : 1);
        t = *ip++;
        if (t < 16) {
            if (state == 0) {                       /* literal run */
                if (t == 0) EXT_LEN(15);
                t += 3;
                NEED_OP(t);
                NEED_IP(t + 3);
                memcpy(op, ip, t); op += t; ip += t;
                state = 4;
                continue;
            }
            NEED_IP(1);
#if VARIANT == 'Z'
            off = (t << 6) + (*ip >> 2); lits = *ip++ & 3;
#else
            off = (t >> 2) + ((size_t)*ip++ << 2); lits = t & 3;
#endif
            if (state == 4) {
                len = 3;
#if VARIANT == 'X'
                off += 2049;
#elif VARIANT == 'Y'
                off += 1025;
#else
                off += 1793;
#endif
            } else {
                len = 2; off += 1;
            }
        } else if (t >= 64) {                       /* M2 */
#if VARIANT == 'Y'
            len = (t >> 4) - 1;
            NEED_IP(1);
            off = 1 + ((t >> 2) & 3) + ((size_t)*ip++ << 2); lits = t & 3;
#elif VARIANT == 'Z'
            len = (t >> 5) + 1;
            if ((t & 0x1c) == 0x1c) { off = last; lits = t & 3; }
            else { NEED_IP(1); off = 1 + ((t & 0x1f) << 6) + (*ip >> 2); lits = *ip++ & 3; }
#else
            len = (t >> 5) + 1;
            NEED_IP(1);
            off = 1 + ((t >> 2) & 7) + ((size_t)*ip++ << 3); lits = t & 3;
#endif
        } else {
            size_t v, hi = 0; int m3 = t >= 32;
            if (m3) {                          /* M3 */
                len = t & 31;
                if (len == 0) { EXT_LEN(31); len = t; }
            } else {                                /* M4 */
                hi = (t & 8) << 11;
                len = t & 7;
                if (len == 0) { EXT_LEN(7); len = t; }
            }
            len += 2;
            NEED_IP(2);
#if VARIANT == 'Z'
            v = ((size_t)ip[0] << 8) | ip[1];
#else
            v = ip[0] | ((size_t)ip[1] << 8);
#endif
            ip += 2;
            off = v >> 2; lits = v & 3;
            if (m3) off += 1;
            else {
                off += hi;
                if (off == 0) {                     /* end of stream */
                    rc = ip == ie ? PLZO_OK : (ip < ie ? PLZO_E_INPUT_NOT_CONSUMED : PLZO_E_INPUT_OVERRUN);
                    goto done;
                }
                off += 16384;
            }
        }
        /* copy match */
        if (off == 0 || off > (size_t)(op - dst) + dictlen) { rc = PLZO_E_LOOKBEHIND_OVERRUN; goto done; }
        NEED_OP(len);
        last = off;
        if (off <= (size_t)(op - dst)) {
            const uint8_t *m = op - off;
            while (len--) *op++ = *m++;
        } else {
            size_t back = off - (size_t)(op - dst);     /* bytes taken from dict */
            const uint8_t *m = dict + dictlen - back;
            while (len && back) { *op++ = *m++; len--; back--; }
            m = dst;
            while (len--) *op++ = *m++;
        }
        state = (unsigned)lits;
        if (lits) {
            NEED_OP(lits);
            NEED_IP(lits + 3);
            memcpy(op, ip, lits); op += lits; ip += lits;
        }
    }
done:
    *dlen = (size_t)(op - dst);
    return rc;
#undef NEED_IP
#undef NEED_OP
#undef EXT_LEN
}
