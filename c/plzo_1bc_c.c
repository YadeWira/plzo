/* plzo - LZO1B / LZO1C compatible compressors (levels 1..9, 99, 999).
 * Written from black-box observation only: the behaviour was reconstructed by
 * comparing outputs of the reference library with crafted and real inputs
 * (see doc/COMPRESSOR-1B-1C.md and doc/PROVENANCE.md).
 * Byte-exact: 1B/1C levels 1-9 and 99, and lzo1b_999.
 * SPDX-License-Identifier: MIT
 */
#include <stdlib.h>
#include "plzo_int.h"

#define M2_MAX_OFF 8192u

/* ------------------------------------------------------------------ */
/* encoder: matches are emitted one step late so that the number of
   literals that follow each match is known (needed for M1 and, in LZO1C,
   for the literals folded into an M3). */
typedef struct {
    const uint8_t *in; size_t n;
    uint8_t *op;
    int c;              /* 1 = LZO1C */
    size_t ip;          /* first byte not yet emitted */
    int stL;            /* decoder is in literal state */
    int has; size_t mp, L, off;   /* pending match */
} enc_t;

static uint8_t *put_lits(uint8_t *op, const uint8_t *s, size_t n)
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

/* emit the pending match; next = position of the following match, or
   SIZE_MAX at the end of the input */
static void enc_flush(enc_t *e, size_t next)
{
    size_t mp = e->mp, L = e->L, off = e->off, nl, k;
    const uint8_t *in = e->in;
    uint8_t *op = e->op;
    int more = next != (size_t)-1;
    if (!e->has) return;
    e->has = 0;
    if (mp > e->ip) { op = put_lits(op, in + e->ip, mp - e->ip); e->stL = mp - e->ip < 280; }
    nl = (more ? next : e->n) - (mp + L);
    if (L == 3 && e->stL && off <= M2_MAX_OFF && nl == 1 && more) {   /* M1 */
        off -= 1;
        *op++ = (uint8_t)(off & 31); *op++ = (uint8_t)(off >> 5); *op++ = in[mp + 3];
        e->ip = mp + 4; e->op = op; return;                            /* stays L */
    }
    if (L <= 8 && off <= M2_MAX_OFF) {                                    /* M2 */
        off -= 1;
        *op++ = (uint8_t)(((L - 1) << 5) | (off & 31)); *op++ = (uint8_t)(off >> 5);
        e->ip = mp + L; e->stL = 0; e->op = op; return;
    }
    k = (e->c && nl >= 1 && nl <= 3 && more) ? nl : 0;                    /* M3 */
    if (L - 3 <= 31) *op++ = (uint8_t)(32 | (L - 3));
    else {
        size_t t = L - 34;
        *op++ = 32;
        while (t > 255) { *op++ = 0; t -= 255; }
        *op++ = (uint8_t)t;
    }
    if (e->c) { *op++ = (uint8_t)((off & 63) | (k << 6)); *op++ = (uint8_t)(off >> 6); }
    else { *op++ = (uint8_t)off; *op++ = (uint8_t)(off >> 8); }
    memcpy(op, in + mp + L, k); op += k;
    e->ip = mp + L + k; e->stL = k != 0; e->op = op;
}

static void enc_match(enc_t *e, size_t mp, size_t L, size_t off)
{
    enc_flush(e, mp);
    e->has = 1; e->mp = mp; e->L = L; e->off = off;
}

static size_t enc_finish(enc_t *e, uint8_t *dst)
{
    enc_flush(e, (size_t)-1);
    if (e->ip < e->n) e->op = put_lits(e->op, e->in + e->ip, e->n - e->ip);
    *e->op++ = 0x21; *e->op++ = 0; *e->op++ = 0;
    return (size_t)(e->op - dst);
}

/* ------------------------------------------------------------------ */
/* fast levels: one dictionary of 16384 positions.  The primary slot is a
   hash of the next 4 (levels 1-3) or 3 bytes.  If the primary entry is
   farther than 8192 and its 4th byte differs, a secondary slot shared by
   all hashes with the same low 11 bits is used instead. */

#define NIL 0xffffffffu

static uint32_t hash4(const uint8_t *p)
{
    uint32_t x = (uint32_t)p[0] ^ ((uint32_t)p[1] << 5) ^ ((uint32_t)p[2] << 10) ^ ((uint32_t)p[3] << 16);
    return ((x * 33u) >> 5) & 0x3fff;
}

static uint32_t sec_slot(uint32_t h) { return (h & 0x7ff) ^ 0x201f; }

typedef struct {
    int c;               /* LZO1C */
    unsigned nins;       /* positions inserted inside a match (after its start) */
} fast_par;

static size_t match_len(const uint8_t *a, const uint8_t *b, size_t lim)
{
    size_t l = 0;
    while (l < lim && a[l] == b[l]) l++;
    return l;
}

static int compress_fast(const uint8_t *in, size_t n, uint8_t *dst, size_t *dlen,
                         uint32_t *dict, const fast_par *P)
{
    enc_t e;
    size_t ip = 1, maxoff = P->c ? 16383 : 65535;
    memset(&e, 0, sizeof e);
    e.in = in; e.n = n; e.op = dst; e.c = P->c;
    for (size_t i = 0; i < 16384; i++) dict[i] = NIL;

    while (ip + 10 <= n) {
        uint32_t h = hash4(in + ip), slot = h, c = dict[h];
        size_t L = 0, off = 0;
        if (c != NIL && ip - c <= maxoff) {
            off = ip - c;
            if (off <= M2_MAX_OFF || in[c + 3] == in[ip + 3]) {
                if (in[c] == in[ip] && in[c + 1] == in[ip + 1] && in[c + 2] == in[ip + 2])
                    L = 3 + match_len(in + c + 3, in + ip + 3, n - ip - 3);
            } else {
                uint32_t c2;
                slot = sec_slot(h); c2 = dict[slot];
                if (c2 != NIL && ip - c2 <= maxoff) {
                    off = ip - c2;
                    if ((off <= M2_MAX_OFF || in[c2 + 3] == in[ip + 3]) &&
                        in[c2] == in[ip] && in[c2 + 1] == in[ip + 1] && in[c2 + 2] == in[ip + 2])
                        L = 3 + match_len(in + c2 + 3, in + ip + 3, n - ip - 3);
                }
            }
            if (L == 3 && off > M2_MAX_OFF) L = 0;
        }
        dict[slot] = (uint32_t)ip;
        if (L) {
            unsigned k;
            enc_match(&e, ip, L, off);
            for (k = 1; k <= P->nins && k < L; k++)
                dict[hash4(in + ip + k)] = (uint32_t)(ip + k);
            ip += L;
        } else ip++;
    }
    *dlen = enc_finish(&e, dst);
    return PLZO_OK;
}



/* ------------------------------------------------------------------ */
/* levels 4..9 / 99: a 3-byte hash selects a bucket of DD positions.  One
   write counter g is shared by all buckets; a write "through the counter"
   goes to entry g mod DD and advances g.  Three families (see
   doc/COMPRESSOR-1B-1C.md):

   DD_PLAIN (4, 5, 7)  each searched position through the counter; after a
                       match, ip+k for k in ins[] (k < L) through the counter.
   DD_SHORT (6, 8)     searched positions as above; after a match of L <= 8
                       every ip+k (0 < k < L) goes to entry 0 of its bucket
                       without the counter; after a longer match ip+1..ip+K
                       go through the counter.
   DD_FILL  (9, 99)    a searched position (but position 0) first takes every
                       entry of its bucket that is empty or out of the window,
                       then one through the counter; after a match every ip+k
                       (0 < k < L) goes to entry 0, without the counter.

   Search: the bucket is scanned in entry order.  PLAIN and SHORT keep the
   longest match (first one on ties) and stop at the first one of `nice`
   bytes.  Level 99 keeps the longest (first on ties) and never stops.
   Level 9 keeps the longest (first on ties) while the best is shorter than
   9 bytes; from 9 bytes on, a later candidate replaces it only if it is
   nearer and, with lengths counted up to 10, longer or also at 10.  A 3-byte
   result farther than 8192 is dropped after the scan. */

static uint32_t hash3(const uint8_t *p, unsigned bits)
{
    uint32_t x = (((uint32_t)p[0] << 5 ^ p[1]) << 5) ^ p[2];
    return ((0x9f5fu * x) >> 5) & ((1u << bits) - 1);
}

enum { DD_PLAIN, DD_SHORT, DD_FILL };
enum { SEL_NICE, SEL_LONGEST, SEL_NEAR10 };

typedef struct {
    int c;
    unsigned bits, dd;      /* bucket index bits, entries per bucket */
    int mode, sel;
    size_t nice;            /* SEL_NICE: stop at a match this long */
    unsigned nins; unsigned char ins[4];   /* DD_PLAIN: positions after a match */
    unsigned k;             /* DD_SHORT: positions after a long match */
} dd_par;

static int compress_dd(const uint8_t *in, size_t n, uint8_t *dst, size_t *dlen,
                       uint32_t *dict, const dd_par *P)
{
    enc_t e;
    size_t ip = 0, maxoff = P->c ? 16383 : 65535;
    unsigned g = 0, dd = P->dd, msk = P->dd - 1;
    size_t nent = (size_t)dd << P->bits;
    memset(&e, 0, sizeof e);
    e.in = in; e.n = n; e.op = dst; e.c = P->c;
    for (size_t i = 0; i < nent; i++) dict[i] = NIL;

    while (ip + 10 <= n) {
        uint32_t *b = dict + (size_t)hash3(in + ip, P->bits) * dd;
        size_t bestL = 0, bestoff = 0;
        unsigned j;
        for (j = 0; j < dd; j++) {
            uint32_t c = b[j];
            size_t L, off;
            if (c == NIL || ip - c > maxoff) continue;
            if (in[c] != in[ip] || in[c + 1] != in[ip + 1] || in[c + 2] != in[ip + 2]) continue;
            off = ip - c;
            L = 3 + match_len(in + c + 3, in + ip + 3, n - ip - 3);
            if (P->sel == SEL_NEAR10 && bestL >= 9) {
                size_t l10 = L < 10 ? L : 10, b10 = bestL < 10 ? bestL : 10;
                if (off < bestoff && (l10 > b10 || l10 == 10)) { bestL = L; bestoff = off; }
            } else if (L > bestL) {
                bestL = L; bestoff = off;
                if (P->sel == SEL_NICE && L >= P->nice) break;
            }
        }
        /* the codability test comes after the scan: a far 3-byte match that
           was found first hides an equally long near one */
        if (bestL == 3 && bestoff > M2_MAX_OFF) bestL = 0;
        if (P->mode == DD_FILL && ip)
            for (j = 0; j < dd; j++)
                if (b[j] == NIL || ip - b[j] > maxoff) b[j] = (uint32_t)ip;
        b[g++ & msk] = (uint32_t)ip;
        if (bestL) {
            size_t k;
            enc_match(&e, ip, bestL, bestoff);
            /* (positions inside a match that ends within the last 10 bytes
               cannot be searched any more, so whether they are written does
               not change the output) */
            if (P->mode == DD_PLAIN) {
                for (k = 0; k < P->nins; k++) {
                    size_t q = ip + P->ins[k];
                    if (P->ins[k] >= bestL || q + 3 > n) continue;
                    dict[(size_t)hash3(in + q, P->bits) * dd + (g++ & msk)] = (uint32_t)q;
                }
            } else if (P->mode == DD_SHORT && bestL > 8) {
                for (k = 1; k <= P->k && ip + k + 3 <= n; k++)
                    dict[(size_t)hash3(in + ip + k, P->bits) * dd + (g++ & msk)] = (uint32_t)(ip + k);
            } else {
                for (k = 1; k < bestL && ip + k + 3 <= n; k++)
                    dict[(size_t)hash3(in + ip + k, P->bits) * dd] = (uint32_t)(ip + k);
            }
            ip += bestL;
        } else ip++;
    }
    *dlen = enc_finish(&e, dst);
    return PLZO_OK;
}

/* ------------------------------------------------------------------ */
/* lzo1b_999: the lzo1c_999 parser (see plzo_1c_999.c and
   doc/COMPRESSOR-1C-2A.md) with a 65535-byte window and LZO1B coding
   (an M3 cannot carry trailing literals, so only M1 absorbs one). */

#define X_MAX_OFF  65535u
#define X_MAX_LEN  2048u
#define X_CHAIN    2048u
#define X_WSIZE    65536u
#define X_H3BITS   14

static uint32_t x_h3(const uint8_t *p)
{
    uint32_t a = p[0], b = p[1], c = p[2];
    return ((0x9f5fu * (((a << 5 ^ b) << 5) ^ c)) >> 5) & ((1u << X_H3BITS) - 1);
}

typedef struct {
    const uint8_t *in; size_t n, inserted;
    int32_t *head, *prev;
} x_mf;

static void x_insert_upto(x_mf *m, size_t upto)
{
    while (m->inserted < upto) {
        size_t p = m->inserted++;
        if (p + 3 <= m->n) {
            uint32_t h = x_h3(m->in + p);
            m->prev[p & (X_WSIZE - 1)] = m->head[h];
            m->head[h] = (int32_t)p;
        }
    }
}

static size_t x_find(x_mf *m, size_t p, size_t *off)
{
    const uint8_t *in = m->in, *cur = in + p;
    size_t lim = m->n - p, best = 0;
    unsigned chain = X_CHAIN;
    int32_t q;
    *off = 0;
    if (lim > X_MAX_LEN) lim = X_MAX_LEN;
    if (lim < 3) return 0;
    q = m->head[x_h3(cur)];
    while (q >= 0 && p - (size_t)q <= X_MAX_OFF && chain--) {
        const uint8_t *s = in + q;
        if (s[0] == cur[0] && s[1] == cur[1] && s[2] == cur[2]) {
            size_t l = 3 + match_len(s + 3, cur + 3, lim - 3);
            if (l > best) { best = l; *off = p - (size_t)q; if (l == lim) break; }
        }
        q = m->prev[q & (X_WSIZE - 1)];
    }
    return best;
}

static int x_codable(size_t L, size_t off) { return L >= 4 || (L == 3 && off <= M2_MAX_OFF); }
static int x_is_m2(size_t L, size_t off) { return L <= 8 && off <= M2_MAX_OFF; }

static int compress_1b_999(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen)
{
    x_mf m;
    size_t p = 0, lits = 0, fold = 0;
    size_t *mL, *mO;
    uint8_t *done;
    enc_t e;

    m.in = src; m.n = slen; m.inserted = 0;
    m.head = malloc(sizeof(int32_t) << X_H3BITS);
    m.prev = malloc(sizeof(int32_t) * X_WSIZE);
    mL = malloc(sizeof(size_t) * (slen + 1)); mO = malloc(sizeof(size_t) * (slen + 1));
    done = calloc(slen + 1, 1);
    if (!m.head || !m.prev || !mL || !mO || !done) {
        free(m.head); free(m.prev); free(mL); free(mO); free(done);
        return PLZO_E_OUT_OF_MEMORY;
    }
    memset(m.head, 0xff, sizeof(int32_t) << X_H3BITS);
    memset(&e, 0, sizeof e);
    e.in = src; e.n = slen; e.op = dst; e.c = 0;
#define X_SEARCH(q) do { if (!done[q]) { done[q] = 1; x_insert_upto(&m, q); \
        mL[q] = x_find(&m, q, &mO[q]); } } while (0)

    while (p < slen) {
        size_t L, off;
        X_SEARCH(p);
        L = mL[p]; off = mO[p];
        if (!x_codable(L, off)) { p++; lits++; continue; }
        if (p + 1 < slen) {
            long base;
            if (lits < fold) base = 0;
            else if (lits == 0 || lits == fold) base = -1;
            else base = 1;
            if (base >= 0) {
                size_t L1, off1;
                X_SEARCH(p + 1);
                L1 = mL[p + 1]; off1 = mO[p + 1];
                if (x_codable(L1, off1)) {
                    long gain = base + ((x_is_m2(L, off) && off1 > M2_MAX_OFF) ? 1 : 0);
                    if ((long)L1 >= (long)L + gain) { p++; lits++; continue; }
                }
            }
        }
        enc_match(&e, p, L, off);
        fold = (x_is_m2(L, off) && L == 3 && lits && lits < 280) ? 1 : 0;
        p += L; lits = 0;
    }
#undef X_SEARCH
    *dlen = enc_finish(&e, dst);
    free(m.head); free(m.prev); free(mL); free(mO); free(done);
    return PLZO_OK;
}

/* ------------------------------------------------------------------ */

static int run_level(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen,
                     void *wrk, int level, int c)
{
    /* the bucket levels (doc/COMPRESSOR-1B-1C.md) */
    static const dd_par T[] = {
        /* c bits dd mode       sel          nice  ins       k */
        {0, 13, 2, DD_PLAIN, SEL_NICE,    9, 1, {1},    0},   /* 4 */
        {0, 13, 2, DD_PLAIN, SEL_NICE,    9, 2, {1, 2}, 0},   /* 5 */
        {0, 13, 2, DD_SHORT, SEL_NICE,    9, 0, {0},    4},   /* 6 */
        {0, 12, 4, DD_PLAIN, SEL_NICE,    9, 2, {1, 2}, 0},   /* 7 */
        {0, 12, 4, DD_SHORT, SEL_NICE,    9, 0, {0},    8},   /* 8 */
        {0, 12, 4, DD_FILL,  SEL_NEAR10,  0, 0, {0},    0},   /* 9 */
        {0, 13, 8, DD_FILL,  SEL_LONGEST, 0, 0, {0},    0},   /* 99 */
    };
    dd_par P;
    uint32_t *dict = (uint32_t *)wrk, *own = NULL;
    int r;
    if (level == 999) {
        if (c) return PLZO_E_INVALID_ARGUMENT;
        return compress_1b_999(src, slen, dst, dlen);
    }
    if (!((level >= 1 && level <= 9) || level == 99)) return PLZO_E_INVALID_ARGUMENT;
    if (!dict) {
        own = malloc(sizeof(uint32_t) * (level == 99 ? 65536 : 16384));
        if (!own) return PLZO_E_OUT_OF_MEMORY;
        dict = own;
    }
    if (level <= 3) {
        fast_par F; F.c = c; F.nins = (unsigned)(level - 1);
        r = compress_fast(src, slen, dst, dlen, dict, &F);
    } else {
        P = T[level == 99 ? 6 : level - 4]; P.c = c;
        r = compress_dd(src, slen, dst, dlen, dict, &P);
    }
    free(own);
    return r;
}

int plzo_1b_compress(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen,
                     void *wrk, int level)
{
    return run_level(src, slen, dst, dlen, wrk, level, 0);
}

int plzo_1c_compress(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen,
                     void *wrk, int level)
{
    return run_level(src, slen, dst, dlen, wrk, level, 1);
}
