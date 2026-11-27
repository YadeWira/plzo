/* plzo - LZO1C-999 compatible compressor.
 * Written from black-box observation only: the behaviour was reconstructed by
 * comparing outputs of the reference library with crafted and real inputs
 * (see doc/COMPRESSOR-1C-2A.md and doc/PROVENANCE.md).
 * SPDX-License-Identifier: MIT
 */
#include <stdlib.h>
#include "plzo_int.h"

#define C_MAX_OFF   16383u
#define C_MAX_LEN   2048u
#define C_M2_OFF    8192u
#define C_CHAIN     2048u
#define C_WSIZE     16384u
#define C_H3BITS    14

/* shared-chain 3-byte bucket index (colliding keys share one chain) */
static uint32_t c_h3(const uint8_t *p)
{
    uint32_t a = p[0], b = p[1], c = p[2];
    return ((0x9f5fu * (((a << 5 ^ b) << 5) ^ c)) >> 5) & ((1u << C_H3BITS) - 1);
}

typedef struct {
    const uint8_t *in; size_t n, inserted;
    int32_t *head, *prev;
} c_mf;

static void c_insert_upto(c_mf *m, size_t upto)
{
    while (m->inserted < upto) {
        size_t p = m->inserted++;
        if (p + 3 <= m->n) {
            uint32_t h = c_h3(m->in + p);
            m->prev[p & (C_WSIZE - 1)] = m->head[h];
            m->head[h] = (int32_t)p;
        }
    }
}

/* longest match at p (ties: most recent); every visited chain entry costs 1 */
static size_t c_find(c_mf *m, size_t p, size_t *off)
{
    const uint8_t *in = m->in, *cur = in + p;
    size_t lim = m->n - p, best = 0;
    unsigned chain = C_CHAIN;
    int32_t q;
    *off = 0;
    if (lim > C_MAX_LEN) lim = C_MAX_LEN;
    if (lim < 3) return 0;
    q = m->head[c_h3(cur)];
    while (q >= 0 && p - (size_t)q <= C_MAX_OFF && chain--) {
        const uint8_t *s = in + q;
        if (s[0] == cur[0] && s[1] == cur[1] && s[2] == cur[2]) {
            size_t l = 3;
            while (l < lim && s[l] == cur[l]) l++;
            if (l > best) { best = l; *off = p - (size_t)q; if (l == lim) break; }
        }
        q = m->prev[q & (C_WSIZE - 1)];
    }
    return best;
}

static int c_codable(size_t L, size_t off)
{
    return L >= 4 || (L == 3 && off <= C_M2_OFF);
}
static int c_is_m2(size_t L, size_t off) { return L <= 8 && off <= C_M2_OFF; }

/* ---- encoder: parse items are buffered, then emitted ---- */
typedef struct { uint32_t pos, len, off; } c_item;  /* len==0: none */

static uint8_t *c_lits(uint8_t *op, const uint8_t *s, size_t n)
{
    while (n) {
        size_t c;
        if (n < 32) { *op++ = (uint8_t)n; c = n; }
        else {
            int k;
            for (k = 7; k >= 1; k--) if (n >= (size_t)256 << k) break;
            if (k >= 1) { *op++ = 0; *op++ = (uint8_t)(248 + k); c = (size_t)256 << k; }
            else if (n >= 280) { *op++ = 0; *op++ = 248; c = 280; }
            else { *op++ = 0; *op++ = (uint8_t)(n - 32); c = n; }
        }
        memcpy(op, s, c); op += c; s += c; n -= c;
    }
    return op;
}

int plzo_1c_999_compress(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen)
{
    c_mf m;
    c_item *it;
    size_t nit = 0, p = 0, lits = 0;
    size_t *mL, *mO;
    uint8_t *done, *op = dst;
    size_t fold = 0;   /* literals that can be folded into the previous match:
                          3 after an M3, 1 after a 3-byte match that may become M1 */

    m.in = src; m.n = slen; m.inserted = 0;
    m.head = malloc(sizeof(int32_t) << C_H3BITS);
    m.prev = malloc(sizeof(int32_t) * C_WSIZE);
    mL = malloc(sizeof(size_t) * (slen + 1)); mO = malloc(sizeof(size_t) * (slen + 1));
    done = calloc(slen + 1, 1);
    it = malloc(sizeof(c_item) * (slen / 3 + 2));
    if (!m.head || !m.prev || !mL || !mO || !done || !it) {
        free(m.head); free(m.prev); free(mL); free(mO); free(done); free(it);
        return PLZO_E_OUT_OF_MEMORY;
    }
    memset(m.head, 0xff, sizeof(int32_t) << C_H3BITS);
#define C_SEARCH(q) do { if (!done[q]) { done[q] = 1; c_insert_upto(&m, q); \
        mL[q] = c_find(&m, q, &mO[q]); } } while (0)

    while (p < slen) {
        size_t L, off;
        C_SEARCH(p);
        L = mL[p]; off = mO[p];
        if (!c_codable(L, off)) { p++; lits++; continue; }
        if (p + 1 < slen) {
            /* one position of lookahead; base cost depends on how the extra
               literal would be coded */
            long base;
            if (lits < fold) base = 0;              /* folds into the previous match */
            else if (lits == 0 || lits == fold) base = -1;  /* would open a new run */
            else base = 1;                          /* extends the current run */
            if (base >= 0) {
                size_t L1, off1;
                C_SEARCH(p + 1);
                L1 = mL[p + 1]; off1 = mO[p + 1];
                if (c_codable(L1, off1)) {
                    long gain = base + ((c_is_m2(L, off) && off1 > C_M2_OFF) ? 1 : 0);
                    if ((long)L1 >= (long)L + gain) { p++; lits++; continue; }
                }
            }
        }
        it[nit].pos = (uint32_t)p; it[nit].len = (uint32_t)L; it[nit].off = (uint32_t)off; nit++;
        fold = !c_is_m2(L, off) ? 3 : (L == 3 && lits && lits < 280) ? 1 : 0;
        p += L; lits = 0;
    }

    /* emit */
    {
        size_t i, ip = 0;
        int stL = 0;  /* decoder state: 1 = after literals */
        for (i = 0; i < nit; i++) {
            size_t L = it[i].len, off = it[i].off, mp = it[i].pos;
            size_t nl, k;
            if (mp > ip) { op = c_lits(op, src + ip, mp - ip); stL = mp - ip < 280; }
            ip = mp;
            nl = (i + 1 < nit ? it[i + 1].pos : slen) - (mp + L);
            if (L == 3 && stL && off <= C_M2_OFF && nl == 1 && i + 1 < nit) {
                off -= 1;
                *op++ = (uint8_t)(off & 31); *op++ = (uint8_t)(off >> 5);
                *op++ = src[mp + 3];
                ip = mp + 4; continue;          /* state stays L */
            }
            if (c_is_m2(L, off)) {
                off -= 1;
                *op++ = (uint8_t)(((L - 1) << 5) | (off & 31)); *op++ = (uint8_t)(off >> 5);
                ip = mp + L; stL = 0; continue;
            }
            k = (nl >= 1 && nl <= 3 && i + 1 < nit) ? nl : 0;
            if (L - 3 <= 31) *op++ = (uint8_t)(32 | (L - 3));
            else {
                size_t t = L - 3 - 31;
                *op++ = 32;
                while (t > 255) { *op++ = 0; t -= 255; }
                *op++ = (uint8_t)t;
            }
            *op++ = (uint8_t)((off & 63) | (k << 6)); *op++ = (uint8_t)(off >> 6);
            memcpy(op, src + mp + L, k); op += k;
            ip = mp + L + k; stL = k != 0;
        }
        if (ip < slen) op = c_lits(op, src + ip, slen - ip);
    }
    *op++ = 0x21; *op++ = 0; *op++ = 0;
    *dlen = (size_t)(op - dst);
    free(m.head); free(m.prev); free(mL); free(mO); free(done); free(it);
    return PLZO_OK;
}
