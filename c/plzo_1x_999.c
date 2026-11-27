/* plzo - LZO1X-999 compatible compressor (levels 1..9).
 * Behaviour reconstructed by black-box comparison against LZO 2.10 output;
 * see doc/PROVENANCE.md. SPDX-License-Identifier: MIT
 */
#include <stdlib.h>
#include "plzo_int.h"

#define MAX_OFF  0xbfff
#define MAX_LEN  2048
#define WBITS    16
#define WSIZE    (1u << WBITS)
#define WMASK    (WSIZE - 1)
#define H4BITS   16
#define H3BITS   16

typedef struct {
    unsigned try_lazy, max_lazy, good_length, max_chain, better;
} lvl_t;

/* calibrated against the reference; see tests/cmp_999.c */
lvl_t plzo_999_levels[10] = {
    {0, 0, 0, 0},
    {0, 0, 0, 4}, {0, 0, 0, 8}, {0, 0, 0, 16}, {1, 4, 4096, 16}, {1, 16, 8, 32},
    {1, 16, 8, 128}, {2, 32, 8, 256}, {2, 128, 32, 2048, 1}, {2, 4096, 4096, 4096, 1},
};

typedef struct {
    const uint8_t *in; size_t n;
    int32_t *head4, *head3, *head2;     /* most recent position, -1 none */
    int32_t *prev4, *prev3;             /* ring of previous pos with same key */
    size_t inserted;                    /* positions [0, inserted) are in tables */
} mf_t;

static inline uint32_t k4(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static inline uint32_t h4(uint32_t k) { return (k * 2654435761u) >> (32 - H4BITS); }
static inline uint32_t h3(uint32_t k) { return ((k & 0xffffff) * 2654435761u) >> (32 - H3BITS); }

static void mf_insert_upto(mf_t *m, size_t upto)
{
    while (m->inserted < upto) {
        size_t p = m->inserted++;
        if (p + 2 <= m->n) {
            uint32_t k2 = m->in[p] | (uint32_t)m->in[p + 1] << 8;
            m->head2[k2] = (int32_t)p;
        }
        if (p + 3 <= m->n) {
            uint32_t k = m->in[p] | (uint32_t)m->in[p+1] << 8 | (uint32_t)m->in[p+2] << 16;
            uint32_t h = h3(k);
            m->prev3[p & WMASK] = m->head3[h]; m->head3[h] = (int32_t)p;
        }
        if (p + 4 <= m->n) {
            uint32_t h = h4(k4(m->in + p));
            m->prev4[p & WMASK] = m->head4[h]; m->head4[h] = (int32_t)p;
        }
    }
}

static inline size_t mlen(const uint8_t *a, const uint8_t *b, size_t lim)
{
    size_t l = 0;
    while (l < lim && a[l] == b[l]) l++;
    return l;
}

#define BOFF_MAX 34
/* longest match at p (smallest offset among longest); positions < p must be inserted.
   bo[len] receives the smallest offset seen that reaches len (2..BOFF_MAX), 0 if none. */
static size_t mf_find(mf_t *m, size_t p, unsigned max_chain, size_t *off_out, size_t *bo)
{
    const uint8_t *in = m->in, *cur = in + p;
    size_t lim = m->n - p, best = 0, boff = 0;
    for (int i = 0; i <= BOFF_MAX; i++) bo[i] = 0;
    if (lim > MAX_LEN) lim = MAX_LEN;
    if (lim < 2) return 0;
    if (lim >= 3) {
        uint32_t key = cur[0] | (uint32_t)cur[1] << 8 | (uint32_t)cur[2] << 16;
        int32_t q = m->head3[h3(key)];
        unsigned chain = max_chain;
        while (q >= 0 && p - (size_t)q <= MAX_OFF) {
            if ((in[q] | (uint32_t)in[q+1] << 8 | (uint32_t)in[q+2] << 16) == key) {
                size_t l;
                if (chain-- == 0) break;
                l = 3 + mlen(in + q + 3, cur + 3, lim - 3);
                for (size_t k = best + 1; k <= l && k <= BOFF_MAX; k++) if (!bo[k]) bo[k] = p - (size_t)q;
                if (l > best) { best = l; boff = p - (size_t)q; if (l == lim) break; }
            }
            q = m->prev3[q & WMASK];
        }
    }
    {
        int32_t q = m->head2[cur[0] | (uint32_t)cur[1] << 8];
        if (q >= 0 && p - (size_t)q <= MAX_OFF) {
            bo[2] = p - (size_t)q;
            if (best < 2) { best = 2; boff = bo[2]; }
        }
    }
    *off_out = boff;
    return best;
}

static int codable(size_t L, size_t off, size_t lits)
{
    if (L < 2) return 0;
    if (L == 2) return lits >= 1 && lits <= 3 && off <= 1024;
    if (L == 3 && off > 3072 && lits >= 4) return 0;
    return 1;
}
static size_t extlen(size_t L, size_t lim) { return L <= lim ? 1 : 2 + (L - lim - 1) / 255; }
static size_t clen(size_t L, size_t off, size_t lits)
{
    if (L == 2) return 2;
    if (L <= 8 && off <= 2048) return 2;
    if (L == 3 && lits >= 4 && off <= 3072) return 2;
    if (off <= 16384) return 2 + extlen(L - 2, 31);
    return 2 + extlen(L - 2, 7);
}
static size_t litpen(size_t a, size_t b)
{
    if (a <= 3) return b <= 3 ? 0 : 2;
    if (a <= 18) return b <= 18 ? 0 : 1;
    return 0;
}

/* ---- encoder ---- */
static uint8_t *emit_lits(uint8_t *op, uint8_t *out, const uint8_t *ii, size_t t)
{
    if (op == out && t <= 238) *op++ = (uint8_t)(17 + t);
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
static uint8_t *emit_match(uint8_t *op, size_t L, size_t off, size_t lits)
{
    if (L == 2) {
        off -= 1;
        *op++ = (uint8_t)((off & 3) << 2); *op++ = (uint8_t)(off >> 2);
    } else if (L <= 8 && off <= 2048) {
        off -= 1;
        *op++ = (uint8_t)(((L - 1) << 5) | ((off & 7) << 2)); *op++ = (uint8_t)(off >> 3);
    } else if (L == 3 && lits >= 4 && off <= 3072) {
        off -= 1 + 2048;
        *op++ = (uint8_t)((off & 3) << 2); *op++ = (uint8_t)(off >> 2);
    } else if (off <= 16384) {
        off -= 1;
        if (L - 2 <= 31) *op++ = (uint8_t)(32 | (L - 2));
        else { size_t t = L - 2 - 31; *op++ = 32; while (t > 255) { t -= 255; *op++ = 0; } *op++ = (uint8_t)t; }
        *op++ = (uint8_t)(off << 2); *op++ = (uint8_t)(off >> 6);
    } else {
        off -= 16384;
        uint8_t hi = (uint8_t)((off >> 11) & 8);
        if (L - 2 <= 7) *op++ = (uint8_t)(16 | hi | (L - 2));
        else { size_t t = L - 2 - 7; *op++ = (uint8_t)(16 | hi); while (t > 255) { t -= 255; *op++ = 0; } *op++ = (uint8_t)t; }
        *op++ = (uint8_t)(off << 2); *op++ = (uint8_t)(off >> 6);
    }
    return op;
}

int plzo_1x_999_compress_level(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen, int level)
{
    lvl_t lv;
    mf_t m;
    size_t p = 0, lits = 0;
    uint8_t *op = dst;
    size_t *mL, *mO;

    if (level < 1 || level > 9) return PLZO_E_INVALID_ARGUMENT;
    lv = plzo_999_levels[level];
    m.in = src; m.n = slen; m.inserted = 0;
    m.head4 = malloc(sizeof(int32_t) << H4BITS); m.head3 = malloc(sizeof(int32_t) << H3BITS);
    m.head2 = malloc(sizeof(int32_t) << 16);
    m.prev4 = malloc(sizeof(int32_t) * WSIZE); m.prev3 = malloc(sizeof(int32_t) * WSIZE);
    mL = malloc(sizeof(size_t) * (slen + 1)); mO = malloc(sizeof(size_t) * (slen + 1));
    if (!m.head4 || !m.head3 || !m.head2 || !m.prev4 || !m.prev3 || !mL || !mO) return PLZO_E_OUT_OF_MEMORY;
    memset(m.head4, 0xff, sizeof(int32_t) << H4BITS); memset(m.head3, 0xff, sizeof(int32_t) << H3BITS);
    memset(m.head2, 0xff, sizeof(int32_t) << 16);

    size_t searched = 0;   /* positions [0, searched) have a cached result */
#define SEARCH(q, chain) do { while (searched <= (q)) {                                  \
        size_t bo[BOFF_MAX + 1], s_ = searched++;                                          \
        mf_insert_upto(&m, s_);                                                            \
        mL[s_] = mf_find(&m, s_, s_ == (q) ? (chain) : lv.max_chain, &mO[s_], bo);         \
        if (!lv.better) ;                                                                  \
        else if (mL[s_] >= 4 && mL[s_] <= 9 && mO[s_] > 2048 && bo[mL[s_] - 1] && bo[mL[s_] - 1] <= 2048) { \
            mL[s_]--; mO[s_] = bo[mL[s_]]; }                                               \
        else if (mL[s_] >= 10 && mL[s_] <= BOFF_MAX && mO[s_] > 16384 && bo[mL[s_] - 1] && bo[mL[s_] - 1] <= 16384) { \
            mL[s_]--; mO[s_] = bo[mL[s_]]; }                                               \
    } } while (0)

    while (p < slen) {
        size_t L, off, lazy = 0;
        SEARCH(p, lv.max_chain);
        L = mL[p]; off = mO[p];
        if (!codable(L, off, lits)) { p++; lits++; continue; }
        for (size_t ahead = 1; ahead <= lv.try_lazy && L < lv.max_lazy; ahead++) {
            size_t L1, off1; long gain;
            if (p + ahead >= slen) break;
            if (ahead >= 2 && clen(L, off, lits) < 3) break;
            SEARCH(p + ahead, L >= lv.good_length ? lv.max_chain / 4 : lv.max_chain);
            L1 = mL[p + ahead]; off1 = mO[p + ahead];
            if (L1 < 2) continue;
            gain = (long)ahead + (long)litpen(lits, lits + ahead)
                 + 2 * ((long)clen(L1, off1, lits + ahead) - (long)clen(L, off, lits));
            if (gain < 0) gain = 0;
            if ((long)L1 >= (long)L + gain) { lazy = ahead; break; }
        }
        if (lazy >= 2 && codable(lazy, off, lits) && clen(lazy, off, lits) <= lazy) L = lazy;
        else if (lazy) { p += lazy; lits += lazy; continue; }
        if (lits) op = emit_lits(op, dst, src + p - lits, lits);
        op = emit_match(op, L, off, lits);
        p += L; lits = 0;
    }
    if (lits) op = emit_lits(op, dst, src + p - lits, lits);
    *op++ = 0x11; *op++ = 0; *op++ = 0;
    *dlen = (size_t)(op - dst);
    free(m.head4); free(m.head3); free(m.head2); free(m.prev4); free(m.prev3); free(mL); free(mO);
    return PLZO_OK;
}

/* test hook: override level parameters */
void plzo_999_set_better(int level, unsigned b) { plzo_999_levels[level].better = b; }
void plzo_999_set_level(int level, unsigned try_lazy, unsigned max_lazy, unsigned good, unsigned chain)
{
    plzo_999_levels[level].try_lazy = try_lazy; plzo_999_levels[level].max_lazy = max_lazy;
    plzo_999_levels[level].good_length = good; plzo_999_levels[level].max_chain = chain;
}
