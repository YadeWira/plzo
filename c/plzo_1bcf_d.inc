/* SPDX-License-Identifier: MIT
 * Decoder bodies for LZO1B / LZO1C (shared) and LZO1F, included with VARIANT
 * ('B', 'C' or 'F') and FN set.
 * Written from black-box observation only (see doc/FORMAT-1B-1C-1F.md). */

#if VARIANT != 'F'

/* ---------------------------------------------------------------- 1B / 1C */
int FN(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen, int safe)
{
    const uint8_t *ip = src, *const ie = src + slen;
    uint8_t *op = dst, *const oe = dst + *dlen;
    size_t t, len, off, lits;
    int after_lit = 0;   /* 1: previous item ended with literals (bytes < 32 are M1) */
    int rc = PLZO_OK;
    (void)safe;

#define NEED_IP(n) do { if ((size_t)(ie - ip) < (size_t)(n)) { rc = PLZO_E_INPUT_OVERRUN; goto done; } } while (0)
#define NEED_OP(n) do { if ((size_t)(oe - op) < (size_t)(n)) { rc = PLZO_E_OUTPUT_OVERRUN; goto done; } } while (0)

    for (;;) {
        if (ip >= ie) { rc = PLZO_E_EOF_NOT_FOUND; goto done; }
        t = *ip++;
        if (t < 32 && !after_lit) {                 /* literal run */
            after_lit = 1;
            if (t == 0) {
                NEED_IP(1);
                t = *ip++;
                if (t >= 248) after_lit = 0;        /* long runs leave the "after match" state */
                t = t < 249 ? 32 + t : (size_t)256 << (t - 248);
            }
            NEED_IP(t);
            NEED_OP(t);
            memcpy(op, ip, t); op += t; ip += t;
            continue;
        }
        if (t < 32) {                               /* M1: 3-byte match + 1 literal */
            NEED_IP(2);
            NEED_OP(4);
            len = 3; off = 1 + t + ((size_t)*ip++ << 5); lits = 1;
        } else if (t < 64) {                        /* M3 */
            len = t & 31;
            if (len == 0) {
                size_t z = 0;
                for (;;) { NEED_IP(1); if (*ip) break; ip++; z++; }
                len = 31 + z * 255u + *ip++;
            }
            len += 3;
            NEED_IP(2);
#if VARIANT == 'C'
            off = (ip[0] & 63) | ((size_t)ip[1] << 6); lits = ip[0] >> 6;
#else
            off = ip[0] | ((size_t)ip[1] << 8); lits = 0;
#endif
            ip += 2;
            if (off == 0) {                         /* end of stream */
                rc = ip == ie ? PLZO_OK : (ip < ie ? PLZO_E_INPUT_NOT_CONSUMED : PLZO_E_INPUT_OVERRUN);
                goto done;
            }
        } else {                                    /* M2 */
            NEED_IP(1);
            len = (t >> 5) + 1; off = 1 + (t & 31) + ((size_t)*ip++ << 5); lits = 0;
        }
        if (off > (size_t)(op - dst)) { rc = PLZO_E_LOOKBEHIND_OVERRUN; goto done; }
        NEED_OP(len);
        {
            const uint8_t *m = op - off;
            while (len--) *op++ = *m++;
        }
        after_lit = lits != 0;
        if (lits) {
            NEED_IP(lits);
            NEED_OP(lits);
            memcpy(op, ip, lits); op += lits; ip += lits;
        }
    }
done:
    *dlen = (size_t)(op - dst);
    return rc;
#undef NEED_IP
#undef NEED_OP
}

#else

/* ---------------------------------------------------------------- 1F
 * The reference reads the operand of an M2 without checking that it is
 * inside the input when the M2 follows a match, and its later input checks
 * do not notice a position past the end.  So, on truncated input, it may
 * read up to five bytes past src+slen before reporting EOF_NOT_FOUND.  plzo
 * never touches memory past src+slen: those bytes are taken as zero (IN()),
 * which reproduces the reference exactly when the bytes after the input are
 * zero, and only differs in garbage output on an error path otherwise.
 * Positions are kept as indices because they may pass slen. */
int FN(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen, int safe)
{
    size_t i = 0;                                   /* input position, may exceed slen */
    uint8_t *op = dst, *const oe = dst + *dlen;
    size_t t, len, off, lits;
    int rc = PLZO_OK;
    (void)safe;

#define IN(k) ((k) < slen ? src[k] : 0)
    /* like the reference: a position already past the end passes the test */
#define NEED_IP(n) do { if (i <= slen && slen - i < (size_t)(n)) { rc = PLZO_E_INPUT_OVERRUN; goto done; } } while (0)
#define NEED_OP(n) do { if ((size_t)(oe - op) < (size_t)(n)) { rc = PLZO_E_OUTPUT_OVERRUN; goto done; } } while (0)
#define EXT_LEN(base) do { size_t z_ = 0;                                  \
        for (;;) { NEED_IP(1); if (IN(i)) break; i++; z_++; }              \
        t = (base) + z_ * 255u + IN(i); i++; } while (0)

    for (;;) {
        if (i >= slen) { rc = PLZO_E_EOF_NOT_FOUND; goto done; }
        t = src[i++];
        if (t < 32) {                               /* literal run */
            if (t == 0) EXT_LEN(31);
            NEED_OP(t);
            NEED_IP(t + 1);                         /* must leave the next opcode byte */
            memcpy(op, src + i, t); op += t; i += t;
            goto after_literals;
        }
        for (;;) {                                  /* match chain */
            if (t >= 0xe0) {                        /* M3 */
                size_t v;
                len = t & 31;
                if (len == 0) { EXT_LEN(31); len = t; }
                len += 2;
                NEED_IP(2);
                v = IN(i) | ((size_t)IN(i + 1) << 8); i += 2;
                off = v >> 2; lits = v & 3;
                if (off == 0) {                     /* end of stream */
                    rc = i == slen ? PLZO_OK : (i < slen ? PLZO_E_INPUT_NOT_CONSUMED : PLZO_E_INPUT_OVERRUN);
                    goto done;
                }
            } else if (t >= 32) {                   /* M2 (operand not bounds-checked) */
                len = (t >> 5) + 2; off = 1 + ((t >> 2) & 7) + ((size_t)IN(i) << 3); i++;
                lits = t & 3;
            } else {                                /* short far match, only after literals */
                len = 3; off = 2049 + (t >> 2) + ((size_t)IN(i) << 3); i++;
                lits = t & 3;
            }
            if (off > (size_t)(op - dst)) { rc = PLZO_E_LOOKBEHIND_OVERRUN; goto done; }
            NEED_OP(len);
            {
                const uint8_t *m = op - off;
                while (len--) *op++ = *m++;
            }
            if (lits == 0) break;                   /* back to the top: literal run allowed */
            NEED_OP(lits);
            NEED_IP(lits + 1);
            while (lits--) { *op++ = IN(i); i++; }
after_literals:
            t = IN(i); i++;
            if (i >= slen) { rc = PLZO_E_EOF_NOT_FOUND; goto done; }
        }
    }
done:
    *dlen = (size_t)(op - dst);
    return rc;
#undef IN
#undef NEED_IP
#undef NEED_OP
#undef EXT_LEN
}

#endif
