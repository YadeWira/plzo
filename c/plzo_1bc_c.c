/* plzo - LZO1B / LZO1C compatible compressors (levels 1..9, 99, 999).
 * Written from black-box observation only: the behaviour was reconstructed by
 * comparing outputs of the reference library with crafted and real inputs
 * (see doc/COMPRESSOR-1B-1C.md and doc/PROVENANCE.md).
 * Byte-exact: 1B/1C levels 1-5 and 7, lzo1b_999.  Levels 6, 8, 9 and 99 give
 * valid streams that are not yet identical to the reference.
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
/* levels 4..9 / 99: a 3-byte hash selects a bucket of DD positions.
   Writes go to entry (counter mod DD), with one counter shared by all
   buckets and advanced by every write.  A search scans the bucket in entry
   order, keeps the longest match (first one on ties) and stops early when a
   match of `nice` bytes is found.  Besides every searched position, the
   positions start+k (k in ins[]) inside each match are written too. */

static uint32_t hash3(const uint8_t *p, unsigned bits)
{
    uint32_t x = (((uint32_t)p[0] << 5 ^ p[1]) << 5) ^ p[2];
    return ((0x9f5fu * x) >> 5) & ((1u << bits) - 1);
}

typedef struct {
    int c;
    unsigned bits, dd;      /* bucket index bits, entries per bucket */
    size_t nice;
    unsigned nins; unsigned char ins[8];
} dd_par;

static int compress_dd(const uint8_t *in, size_t n, uint8_t *dst, size_t *dlen,
                       uint32_t *dict, const dd_par *P)
{
    enc_t e;
    size_t ip = 0, maxoff = P->c ? 16383 : 65535;
    unsigned g = 0, dd = P->dd;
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
            if (L > bestL) { bestL = L; bestoff = off; if (L >= P->nice) break; }
        }
        /* the codability test comes after the scan: a far 3-byte match that
           was found first hides an equally long near one */
        if (bestL == 3 && bestoff > M2_MAX_OFF) bestL = 0;
        b[g++ & (dd - 1)] = (uint32_t)ip;
        if (bestL) {
            unsigned k;
            enc_match(&e, ip, bestL, bestoff);
            for (k = 0; k < P->nins; k++) {
                size_t q = ip + P->ins[k];
                if (P->ins[k] >= bestL || q + 3 > n) continue;
                dict[(size_t)hash3(in + q, P->bits) * dd + (g++ & (dd - 1))] = (uint32_t)q;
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
    /* parameters of the bucket levels; levels 6, 8, 9 and 99 are NOT
       byte-exact yet (see doc/COMPRESSOR-1B-1C.md): they reuse the engine
       with the closest parameters found, which gives valid but slightly
       different streams. */
    static const dd_par T[] = {
        {0, 13, 2, 9, 1, {1}},                       /* 4  exact */
        {0, 13, 2, 9, 2, {1, 2}},                    /* 5  exact */
        {0, 13, 2, 9, 4, {1, 2, 3, 4}},              /* 6  approximate */
        {0, 12, 4, 9, 2, {1, 2}},                    /* 7  exact */
        {0, 12, 4, 9, 4, {1, 2, 3, 4}},              /* 8  approximate */
        {0, 11, 8, 9, 8, {1, 2, 3, 4, 5, 6, 7, 8}},  /* 9  approximate */
        {0, 13, 8, 9, 8, {1, 2, 3, 4, 5, 6, 7, 8}},  /* 99 approximate */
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
