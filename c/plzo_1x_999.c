/* plzo - LZO1X-999 compatible compressor (levels 1..9).
 * Behaviour reconstructed by black-box comparison against LZO 2.10 output;
 * see doc/PROVENANCE.md. SPDX-License-Identifier: MIT
 */
#include <stdlib.h>
#include "plzo_int.h"

#if defined(_MSC_VER)
#  define PLZO_TLS __declspec(thread)
#else
#  define PLZO_TLS __thread
#endif

#define MAX_OFF  0xbfff
#define MAX_LEN  2048
#define WBITS    16
#define WSIZE    (1u << WBITS)
#define WMASK    (WSIZE - 1)
#define H4BITS   16
#define H3BITS   14

unsigned plzo_999_DG[10] = {0,0,0,0,0,0,0,0,0,0};
unsigned plzo_999_DMODE = 1, plzo_999_LOOKCUT = 1, plzo_999_REG = 0;
unsigned plzo_999_T2[10] = {9999,9999,9999,9999,9999,8,8,8,32,9999};
typedef struct {
    unsigned try_lazy, max_lazy, good_length, max_chain, better;
} lvl_t;

/* calibrated against the reference; see tests/cmp_999.c */
lvl_t plzo_999_levels[10] = {
    {0, 0, 0, 0, 0},
    {0, 0, 4096, 4, 0}, {0, 0, 4096, 8, 0}, {0, 0, 4096, 16, 0}, {1, 4, 4096, 16, 0}, {1, 16, 8, 32, 0},
    {1, 16, 8, 128, 0}, {2, 32, 8, 256, 0}, {2, 128, 32, 2048, 1}, {2, 4096, 4096, 4096, 1},
};

typedef struct {
    const uint8_t *in; size_t n;
    int32_t *head4, *head3, *head2;     /* most recent position, -1 none */
    int32_t *prev4, *prev3;             /* ring of previous pos with same key */
    size_t inserted;                    /* positions [0, inserted) are in tables */
} mf_t;

static inline uint32_t k4(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static inline uint32_t h4(uint32_t k) { return (k * 2654435761u) >> (32 - H4BITS); }
/* 3-byte bucket index; observed: colliding keys share one chain and each entry
   visited costs one unit of the chain budget */
static inline uint32_t h3(uint32_t k)
{
    uint32_t a = k & 0xff, b = (k >> 8) & 0xff, c = (k >> 16) & 0xff;
    return ((0x9f5fu * (((a << 5 ^ b) << 5) ^ c)) >> 5) & ((1u << H3BITS) - 1);
}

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
static PLZO_TLS unsigned cur_dg, in_look;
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
        unsigned chain = max_chain, cut = 0, used = 0;
        while (q >= 0 && p - (size_t)q <= MAX_OFF) {
            if (chain-- == 0) break;
            used++;
            if ((in[q] | (uint32_t)in[q+1] << 8 | (uint32_t)in[q+2] << 16) == key) {
                size_t l;
                l = 3 + mlen(in + q + 3, cur + 3, lim - 3);
                for (size_t k = best + 1; k <= l && k <= BOFF_MAX; k++) if (!bo[k]) bo[k] = p - (size_t)q;
                if (l > best) { best = l; boff = p - (size_t)q; if (l == lim) break; }
                if (!cut && cur_dg && in_look && best >= cur_dg) {
                    cut = 1;
                    if (plzo_999_DMODE == 1) chain /= 4;
                    else { unsigned tot = max_chain / 4; chain = tot > used ? tot - used : 0; }
                }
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

/* format parameters: LZO1X (default), LZO1Y (vy) or LZO1Z (vz) */
static PLZO_TLS int vy, vz;
static PLZO_TLS size_t last_off;   /* LZO1Z: offset of the previous match */
unsigned REUSE_COST = 0, REUSE_MODE = 3, ALIM = 49151; void plzo_999_set_alim(unsigned a) { ALIM = a; } void plzo_999_set_rmode(unsigned m) { REUSE_MODE = m; }
 void plzo_999_set_reuse(unsigned c) { REUSE_COST = c; }
#define M2_LEN (vy ? 14u : 8u)
#define M2_OFF (vy ? 1024u : vz ? 1792u : 2048u)
#define M1L_OFF (M2_OFF + 1024u)

static int codable(size_t L, size_t off, size_t lits)
{
    if (L < 2) return 0;
    if (L == 2) return lits >= 1 && lits <= 3 && off <= 1024;
    if (L == 3 && off > M1L_OFF && lits >= 4) return 0;
    return 1;
}
static size_t extlen(size_t L, size_t lim) { return L <= lim ? 1 : 2 + (L - lim - 1) / 255; }
static size_t clen(size_t L, size_t off, size_t lits)
{
    if (L == 2) return 2;
    if (L <= M2_LEN && off <= M2_OFF) return 2;
    if (L == 3 && lits >= 4 && off <= M1L_OFF) return 2;
    if (off <= 16384) return 2 + extlen(L - 2, 31);
    return 2 + extlen(L - 2, 7);
}
/* LZO1Z: the current match may be the previous offset again (a 1-byte code);
   the reference counts that only for the current match, not for the one ahead */
static size_t clen_cur(size_t L, size_t off, size_t lits)
{
    if (vz && L >= 3 && L <= 8 && off == last_off) return REUSE_COST;
    return clen(L, off, lits);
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
    else if (t <= 3) op[vz ? -1 : -2] |= (uint8_t)t;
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
static uint8_t *emit_match_z(uint8_t *op, size_t L, size_t off, size_t lits)
{
    size_t o = off;
    if (L >= 3 && L <= 8 && off == last_off) {          /* the previous offset again */
        *op++ = (uint8_t)(((L - 1) << 5) | 0x1c);
    } else if (L == 2) {
        o -= 1; *op++ = (uint8_t)(o >> 6); *op++ = (uint8_t)((o & 63) << 2);
    } else if (L <= 8 && off <= 1792) {
        o -= 1; *op++ = (uint8_t)(((L - 1) << 5) | (o >> 6)); *op++ = (uint8_t)((o & 63) << 2);
    } else if (L == 3 && lits >= 4 && off <= 1792 + 1024) {
        o -= 1793; *op++ = (uint8_t)(o >> 6); *op++ = (uint8_t)((o & 63) << 2);
    } else if (off <= 16384) {
        o -= 1;
        if (L - 2 <= 31) *op++ = (uint8_t)(32 | (L - 2));
        else { size_t t = L - 2 - 31; *op++ = 32; while (t > 255) { t -= 255; *op++ = 0; } *op++ = (uint8_t)t; }
        *op++ = (uint8_t)(o >> 6); *op++ = (uint8_t)((o << 2) & 255);
    } else {
        o -= 16384;
        uint8_t hi = (uint8_t)((o >> 11) & 8);
        if (L - 2 <= 7) *op++ = (uint8_t)(16 | hi | (L - 2));
        else { size_t t = L - 2 - 7; *op++ = (uint8_t)(16 | hi); while (t > 255) { t -= 255; *op++ = 0; } *op++ = (uint8_t)t; }
        *op++ = (uint8_t)((o >> 6) & 255); *op++ = (uint8_t)((o << 2) & 255);
    }
    last_off = off;
    return op;
}
static uint8_t *emit_match(uint8_t *op, size_t L, size_t off, size_t lits)
{
    if (vz) return emit_match_z(op, L, off, lits);
    if (L == 2) {
        off -= 1;
        *op++ = (uint8_t)((off & 3) << 2); *op++ = (uint8_t)(off >> 2);
    } else if (L <= M2_LEN && off <= M2_OFF) {
        off -= 1;
        if (vy) { *op++ = (uint8_t)(((L + 1) << 4) | ((off & 3) << 2)); *op++ = (uint8_t)(off >> 2); }
        else { *op++ = (uint8_t)(((L - 1) << 5) | ((off & 7) << 2)); *op++ = (uint8_t)(off >> 3); }
    } else if (L == 3 && lits >= 4 && off <= M1L_OFF) {
        off -= 1 + M2_OFF;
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

/* src[0 .. base) is a preset dictionary: indexed, never written out */
static int c999(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen, int level, size_t base)
{
    lvl_t lv;
    mf_t m;
    size_t p = base, lits = 0;
    uint8_t *op = dst;
    size_t *mL, *mO, *mB;   /* mB: smallest offset reaching mL-1 (LZO1Z rule) */

    if (level < 1 || level > 9) return PLZO_E_INVALID_ARGUMENT;
    lv = plzo_999_levels[level];
    cur_dg = plzo_999_DG[level];
    m.in = src; m.n = slen; m.inserted = 0;
    m.head4 = malloc(sizeof(int32_t) << H4BITS); m.head3 = malloc(sizeof(int32_t) << H3BITS);
    m.head2 = malloc(sizeof(int32_t) << 16);
    m.prev4 = malloc(sizeof(int32_t) * WSIZE); m.prev3 = malloc(sizeof(int32_t) * WSIZE);
    mL = malloc(sizeof(size_t) * (slen + 1)); mO = malloc(sizeof(size_t) * (slen + 1)); mB = malloc(sizeof(size_t) * (slen + 1));
    if (!m.head4 || !m.head3 || !m.head2 || !m.prev4 || !m.prev3 || !mL || !mO) return PLZO_E_OUT_OF_MEMORY;
    memset(m.head4, 0xff, sizeof(int32_t) << H4BITS); memset(m.head3, 0xff, sizeof(int32_t) << H3BITS);
    memset(m.head2, 0xff, sizeof(int32_t) << 16);

    uint8_t *done = calloc(slen + 1, 1);
    size_t last_len = 0;   /* match length found by the most recent search */
    size_t prev_mlen = 0;  /* length of the match just emitted (0 after a literal) */
    unsigned cur_chain = lv.max_chain;
    int cut_next = 0;      /* next regular search uses a quarter chain */
#define SEARCH(q, chain) do { if (!done[(q)]) {                                          \
        size_t bo[BOFF_MAX + 1], s_ = (q);                                                  \
        done[s_] = 1;                                                                       \
        mf_insert_upto(&m, s_);                                                             \
        mL[s_] = mf_find(&m, s_, (chain), &mO[s_], bo);                                     \
        mB[s_] = (mL[s_] >= 4 && mL[s_] <= BOFF_MAX) ? bo[mL[s_] - 1] : 0;                 \
        last_len = mL[s_];                                                                  \
        if (lv.better && mL[s_] >= 10 && mL[s_] <= BOFF_MAX && mO[s_] > 16384 && bo[mL[s_] - 1] && bo[mL[s_] - 1] <= 16384) { \
            mL[s_]--; mO[s_] = bo[mL[s_]]; }                                                \
        if (lv.better && mL[s_] >= 4 && mL[s_] <= M2_LEN + 1 && mO[s_] > M2_OFF && bo[mL[s_] - 1] && bo[mL[s_] - 1] <= M2_OFF) { \
            mL[s_]--; mO[s_] = bo[mL[s_]]; }                                                \
    } } while (0)

    while (p < slen) {
        size_t L, off, lazy = 0;
        SEARCH(p, plzo_999_REG && cut_next ? lv.max_chain / 4 : lv.max_chain); (void)prev_mlen; (void)cur_chain;
        cut_next = 0;
        L = mL[p]; off = mO[p];
        if (vz && lv.better && (REUSE_MODE & 1) && last_off && last_off <= p && last_off <= MAX_OFF) {
            /* LZO1Z at the "better match" levels: the previous offset (a 1-byte
               code) when it reaches L-1 as the nearest such match, or more than L */
            size_t lim = slen - p, l2 = 0;
            if (lim > 9) lim = 9;
            while (l2 < lim && src[p + l2] == src[p + l2 - last_off]) l2++;
            if (l2 > L && l2 >= 3 && l2 <= 8 && last_off <= ALIM) { L = l2; off = last_off; }
            else if (off != last_off && L >= 4 && L <= 9 && mB[p] == last_off) { L--; off = last_off; }
        }
        if (!codable(L, off, lits) || (L == 2 && op == dst) || (op == dst && lits == 0)) { if (plzo_999_REG == 2 && lv.try_lazy && L >= lv.good_length) cut_next = 1; p++; lits++; prev_mlen = 0; continue; }
        for (size_t ahead = 1; ahead <= lv.try_lazy && L < lv.max_lazy &&
             !((REUSE_MODE & 2) && vz && L >= 3 && L <= 8 && off == last_off); ahead++) {
            size_t L1, off1; long gain;
            if (p + ahead >= slen) break;
            if (ahead >= 2 && clen_cur(L, off, lits) < 3) break;
            in_look = 1;
            SEARCH(p + ahead, (plzo_999_LOOKCUT == 1 ? L : last_len) >= lv.good_length ? lv.max_chain / 4 : lv.max_chain);
            in_look = 0;
            L1 = mL[p + ahead]; off1 = mO[p + ahead];
            if (L1 < 2) continue;
            gain = (long)ahead + (long)litpen(lits, lits + ahead)
                 + 2 * ((long)clen(L1, off1, lits + ahead) - (long)clen_cur(L, off, lits));
            if (gain < 0) gain = 0;
            if ((long)L1 >= (long)L + gain) { lazy = ahead; break; }
        }
        if (lazy >= 2 && codable(lazy, off, lits) && !(lazy == 2 && op == dst) && clen(lazy, off, lits) <= lazy) L = lazy;
        else if (lazy) { p += lazy; lits += lazy; prev_mlen = 0; continue; }
        if (lits) op = emit_lits(op, dst, src + p - lits, lits);
        op = emit_match(op, L, off, lits);
        if (lv.try_lazy && L >= lv.max_lazy && L >= lv.good_length) cut_next = 1;
        p += L; lits = 0; prev_mlen = L;
    }
    if (lits) op = emit_lits(op, dst, src + p - lits, lits);
    *op++ = 0x11; *op++ = 0; *op++ = 0;
    *dlen = (size_t)(op - dst);
    free(m.head4); free(m.head3); free(m.head2); free(m.prev4); free(m.prev3); free(mL); free(mO); free(mB); free(done);
    return PLZO_OK;
}

/* test hook: override level parameters */
void plzo_999_set_dg(int level, unsigned g, unsigned mode, unsigned lc) { plzo_999_DG[level] = g; plzo_999_DMODE = mode; plzo_999_LOOKCUT = lc; }
void plzo_999_set_T2(int level, unsigned t) { plzo_999_T2[level] = t; }
void plzo_999_set_mode(unsigned lc, unsigned reg) { plzo_999_LOOKCUT = lc; plzo_999_REG = reg; }
void plzo_999_set_better(int level, unsigned b) { plzo_999_levels[level].better = b; }
void plzo_999_set_level(int level, unsigned try_lazy, unsigned max_lazy, unsigned good, unsigned chain)
{
    plzo_999_levels[level].try_lazy = try_lazy; plzo_999_levels[level].max_lazy = max_lazy;
    plzo_999_levels[level].good_length = good; plzo_999_levels[level].max_chain = chain;
}

int plzo_1x_999_compress_level(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen, int level)
{
    vy = 0; vz = 0;
    return c999(src, slen, dst, dlen, level, 0);
}

int plzo_1y_999_compress_level(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen, int level)
{
    vy = 1; vz = 0;
    return c999(src, slen, dst, dlen, level, 0);
}

int plzo_1z_999_compress_level(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen, int level)
{
    vy = 0; vz = 1; last_off = 0;
    return c999(src, slen, dst, dlen, level, 0);
}

/* with a preset dictionary (lzo1x/1y/1z_999_compress_level's dict): the
   dictionary's last 0xbfff bytes precede the input */
int plzo_999_compress_dict(int variant, const uint8_t *src, size_t slen, const uint8_t *dict,
                           size_t dlen_, uint8_t *dst, size_t *dlen, int level)
{
    uint8_t *buf; int r;
    if (dlen_ > MAX_OFF) { dict += dlen_ - MAX_OFF; dlen_ = MAX_OFF; }
    if (!dict || !dlen_) {
        vy = variant == 1; vz = variant == 2; last_off = 0;
        return c999(src, slen, dst, dlen, level, 0);
    }
    buf = malloc(dlen_ + slen + 1);
    if (!buf) return PLZO_E_OUT_OF_MEMORY;
    memcpy(buf, dict, dlen_); memcpy(buf + dlen_, src, slen);
    vy = variant == 1; vz = variant == 2; last_off = 0;
    r = c999(buf, dlen_ + slen, dst, dlen, level, dlen_);
    free(buf);
    return r;
}
