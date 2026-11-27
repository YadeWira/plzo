/* plzo - LZO2A-999 compatible compressor.
 * Written from black-box observation only: the behaviour was reconstructed by
 * comparing outputs of the reference library with crafted and real inputs
 * (see doc/COMPRESSOR-1C-2A.md and doc/PROVENANCE.md).
 * SPDX-License-Identifier: MIT
 */
#include <stdlib.h>
#include "plzo_int.h"

#define A_MAX_OFF   8191u
#define A_MAX_LEN   2048u
#define A_SHORT_OFF 256u
#define A_CHAIN     2048u
#define A_WSIZE     8192u
#define A_H3BITS    14

static uint32_t a_h3(const uint8_t *p)
{
    uint32_t a = p[0], b = p[1], c = p[2];
    return ((0x9f5fu * (((a << 5 ^ b) << 5) ^ c)) >> 5) & ((1u << A_H3BITS) - 1);
}

typedef struct {
    const uint8_t *in; size_t n, inserted;
    int32_t *head, *prev, *head2;
} a_mf;

static void a_insert_upto(a_mf *m, size_t upto)
{
    while (m->inserted < upto) {
        size_t p = m->inserted++;
        if (p + 2 <= m->n) m->head2[m->in[p] | (uint32_t)m->in[p + 1] << 8] = (int32_t)p;
        if (p + 3 <= m->n) {
            uint32_t h = a_h3(m->in + p);
            m->prev[p & (A_WSIZE - 1)] = m->head[h];
            m->head[h] = (int32_t)p;
        }
    }
}

/* longest match at p (ties: most recent); every visited chain entry costs 1;
   length-2 matches come from the most recent occurrence of the byte pair */
static size_t a_find(a_mf *m, size_t p, size_t *off)
{
    const uint8_t *in = m->in, *cur = in + p;
    size_t lim = m->n - p, best = 0;
    *off = 0;
    if (lim > A_MAX_LEN) lim = A_MAX_LEN;
    if (lim < 2) return 0;
    if (lim >= 3) {
        unsigned chain = A_CHAIN;
        int32_t q = m->head[a_h3(cur)];
        while (q >= 0 && p - (size_t)q <= A_MAX_OFF && chain--) {
            const uint8_t *s = in + q;
            if (s[0] == cur[0] && s[1] == cur[1] && s[2] == cur[2]) {
                size_t l = 3;
                while (l < lim && s[l] == cur[l]) l++;
                if (l > best) { best = l; *off = p - (size_t)q; if (l == lim) break; }
            }
            q = m->prev[q & (A_WSIZE - 1)];
        }
    }
    if (best < 2) {
        int32_t q = m->head2[cur[0] | (uint32_t)cur[1] << 8];
        if (q >= 0 && p - (size_t)q <= A_MAX_OFF) { best = 2; *off = p - (size_t)q; }
    }
    return best;
}

static int a_short(size_t L, size_t off) { return L <= 5 && off <= A_SHORT_OFF; }
static int a_codable(size_t L, size_t off) { return L >= 3 || (L == 2 && off <= A_SHORT_OFF); }

typedef struct { uint8_t *op, *flag; unsigned nb; } a_bw;
static void a_bit(a_bw *w, unsigned b)
{
    if (w->nb == 8) { w->flag = w->op++; *w->flag = 0; w->nb = 0; }
    *w->flag |= (uint8_t)(b << w->nb++);
}

int plzo_2a_999_compress(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen)
{
    a_mf m;
    size_t p = 0;
    size_t *mL, *mO;
    uint8_t *done;
    a_bw w;

    m.in = src; m.n = slen; m.inserted = 0;
    m.head = malloc(sizeof(int32_t) << A_H3BITS);
    m.prev = malloc(sizeof(int32_t) * A_WSIZE);
    m.head2 = malloc(sizeof(int32_t) << 16);
    mL = malloc(sizeof(size_t) * (slen + 1)); mO = malloc(sizeof(size_t) * (slen + 1));
    done = calloc(slen + 1, 1);
    if (!m.head || !m.prev || !m.head2 || !mL || !mO || !done) {
        free(m.head); free(m.prev); free(m.head2); free(mL); free(mO); free(done);
        return PLZO_E_OUT_OF_MEMORY;
    }
    memset(m.head, 0xff, sizeof(int32_t) << A_H3BITS);
    memset(m.head2, 0xff, sizeof(int32_t) << 16);
    w.op = dst; w.flag = NULL; w.nb = 8;
#define A_SEARCH(q) do { if (!done[q]) { done[q] = 1; a_insert_upto(&m, q); \
        mL[q] = a_find(&m, q, &mO[q]); } } while (0)

    while (p < slen) {
        size_t L, off;
        A_SEARCH(p);
        L = mL[p]; off = mO[p];
        if (a_codable(L, off) && p + 1 < slen) {
            size_t L1, off1;
            A_SEARCH(p + 1);
            L1 = mL[p + 1]; off1 = mO[p + 1];
            if (a_codable(L1, off1)) {
                size_t gain = 1 + ((a_short(L, off) && !a_short(L1, off1)) ? 3 : 0);
                if (L1 >= L + gain) L = 0;   /* take a literal, match at p+1 */
            }
        }
        if (!a_codable(L, off)) {
            a_bit(&w, 0); *w.op++ = src[p]; p++;
            continue;
        }
        a_bit(&w, 1);
        if (a_short(L, off)) {
            a_bit(&w, 0); a_bit(&w, (unsigned)(L - 2) & 1); a_bit(&w, (unsigned)(L - 2) >> 1);
            *w.op++ = (uint8_t)(off - 1);
        } else {
            a_bit(&w, 1);
            if (L <= 9) {
                *w.op++ = (uint8_t)(((L - 2) << 5) | (off & 31)); *w.op++ = (uint8_t)(off >> 5);
            } else {
                size_t t = L - 9;
                *w.op++ = (uint8_t)(off & 31); *w.op++ = (uint8_t)(off >> 5);
                while (t > 255) { *w.op++ = 0; t -= 255; }
                *w.op++ = (uint8_t)t;
            }
        }
        p += L;
    }
    a_bit(&w, 1); a_bit(&w, 1);
    *w.op++ = 0x20; *w.op++ = 0;
    *dlen = (size_t)(w.op - dst);
    free(m.head); free(m.prev); free(m.head2); free(mL); free(mO); free(done);
    return PLZO_OK;
}
