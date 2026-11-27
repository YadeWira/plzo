/* plzo - LZO1F compatible compressors (lzo1f_1_compress, lzo1f_999_compress).
 * Written from black-box observation only: the behaviour was reconstructed by
 * comparing the output of the reference library with crafted and real inputs
 * (see doc/COMPRESSOR-1-1A-1F.md and doc/PROVENANCE.md). No LZO source code
 * was read and the library was not disassembled.
 * SPDX-License-Identifier: MIT
 */
#include <stdlib.h>
#include "plzo_int.h"

/* ------------------------------------------------------------------------ */
/* shared LZO1F encoder                                                     */
/* ------------------------------------------------------------------------ */
/* A match is kept pending until the next match (or the end) is known: 1..3
   literals that follow a match are folded into its low two bits, also at the
   end of the input. Four or more literals form a literal run. */
typedef struct {
    const uint8_t *in;
    uint8_t *op;
    size_t ii;                  /* first byte not yet emitted */
    size_t mpos, mlen, moff;    /* pending match (mlen == 0: none) */
    int st;                     /* decoder state: 1 = after literals */
    int use_short;              /* allow the 3-byte 2049..4096 form */
} f_enc;

static void f_lits(f_enc *e, size_t n)
{
    uint8_t *op = e->op;
    if (n <= 31) *op++ = (uint8_t)n;
    else {
        size_t t = n - 31;
        *op++ = 0;
        while (t > 255) { *op++ = 0; t -= 255; }
        *op++ = (uint8_t)t;
    }
    memcpy(op, e->in + e->ii, n);
    e->op = op + n; e->ii += n; e->st = 1;
}

static void f_flush(f_enc *e, size_t next)
{
    size_t p = e->mpos, L = e->mlen, off = e->moff, nl, k;
    uint8_t *op;
    if (!L) return;
    e->mlen = 0;
    if (p > e->ii) f_lits(e, p - e->ii);
    nl = next - (p + L);
    k = nl <= 3 ? nl : 0;
    op = e->op;
    if (e->use_short && e->st && L == 3 && off > 2048 && off <= 4096) {
        size_t o = off - 2049;
        *op++ = (uint8_t)(((o & 7) << 2) | k); *op++ = (uint8_t)(o >> 3);
    } else if (L <= 8 && off <= 2048) {
        size_t o = off - 1;
        *op++ = (uint8_t)(((L - 2) << 5) | ((o & 7) << 2) | k); *op++ = (uint8_t)(o >> 3);
    } else {
        if (L <= 33) *op++ = (uint8_t)(0xe0 | (L - 2));
        else {
            size_t t = L - 33;
            *op++ = 0xe0;
            while (t > 255) { *op++ = 0; t -= 255; }
            *op++ = (uint8_t)t;
        }
        *op++ = (uint8_t)((off << 2) | k); *op++ = (uint8_t)(off >> 6);
    }
    memcpy(op, e->in + p + L, k);
    e->op = op + k; e->ii = p + L + k; e->st = k != 0;
}

static void f_match(f_enc *e, size_t p, size_t L, size_t off)
{
    f_flush(e, p);
    e->mpos = p; e->mlen = L; e->moff = off;
}

static size_t f_finish(f_enc *e, size_t n, uint8_t *out)
{
    f_flush(e, n);
    if (n > e->ii) f_lits(e, n - e->ii);
    *e->op++ = 0xe1; *e->op++ = 0; *e->op++ = 0;
    return (size_t)(e->op - out);
}

/* ------------------------------------------------------------------------ */
/* lzo1f_1_compress                                                         */
/* ------------------------------------------------------------------------ */
/* One table of 16384 input positions, keyed by a hash of FOUR bytes; only
   the low 3 bits of the fourth byte reach the 14-bit index. A position p
   first probes slot h; the candidate there is examined when its offset is at
   most 2048 or its fourth byte equals p's fourth byte. Otherwise the second
   slot h2 = (h & 0x7ff) ^ 0x201f is probed under the same rule. An empty
   slot, or one more than 16383 bytes back, ends the search. The current
   position always replaces the entry of the last slot probed. A 3-byte
   compare decides the match, which is then extended without limit (it may
   run to the end of the input). Matches start only while 10 or more bytes
   remain; position 0 is never entered. Positions covered by a match are not
   entered.
   The reference does not initialise its table, so its output depends on the
   previous contents of the work memory; plzo reproduces the output obtained
   with zero-filled work memory (an empty table). */
#define F1_SLOTS 16384u

static unsigned f1f_hash(const uint8_t *p)
{
    uint32_t z = ((uint32_t)p[3] << 16) ^ ((uint32_t)p[2] << 10) ^ ((uint32_t)p[1] << 5) ^ p[0];
    return ((33u * z) >> 5) & (F1_SLOTS - 1);
}

int plzo_1f_1_compress(const uint8_t *in, size_t n, uint8_t *out, size_t *olen, void *wrk)
{
    int32_t *d = malloc(sizeof(int32_t) * F1_SLOTS);
    f_enc e;
    size_t p = 1;
    unsigned i;
    (void)wrk;
    if (!d) return PLZO_E_OUT_OF_MEMORY;
    for (i = 0; i < F1_SLOTS; i++) d[i] = -1;
    memset(&e, 0, sizeof e); e.in = in; e.op = out;
    if (n >= 10) while (p <= n - 10) {
        unsigned h = f1f_hash(in + p);
        int32_t c = d[h];
        size_t off;
        int cand = 1;
        if (c < 0 || (off = p - (size_t)c) > 16383) { d[h] = (int32_t)p; p++; continue; }
        if (off > 2048 && in[c + 3] != in[p + 3]) {
            h = (h & 0x7ff) ^ 0x201f;
            c = d[h];
            if (c < 0 || (off = p - (size_t)c) > 16383) { d[h] = (int32_t)p; p++; continue; }
            cand = off <= 2048 || in[c + 3] == in[p + 3];
        }
        d[h] = (int32_t)p;
        if (cand && !memcmp(in + c, in + p, 3)) {
            size_t L = 3, lim = n - p;
            while (L < lim && in[(size_t)c + L] == in[p + L]) L++;
            f_match(&e, p, L, off);
            p += L;
        } else p++;
    }
    *olen = f_finish(&e, n, out);
    free(d);
    return PLZO_OK;
}

/* ------------------------------------------------------------------------ */
/* lzo1f_999_compress                                                       */
/* ------------------------------------------------------------------------ */
/* Match finder: the one of lzo1c_999 (see COMPRESSOR-1C-2A.md): 3-byte hash
   chains (14-bit bucket, colliding keys share a chain, every visited entry
   costs one unit of a 2048 budget), newest first, longest wins, first found
   wins ties, maximum length 2048, window 16383. Every position is inserted.
   Parse: one position of lazy evaluation. A match (L, off) at p is dropped
   for a literal when the match (L1, off1) at p + 1 satisfies
       L1 >= L + base + pen
   base = 3 when that literal would be the 4th after a match (it can no
   longer be folded into the match) or the 32nd of a run (the run header
   grows), else 1;
   pen  = +1 if the current match is "short" (L <= 8, off <= 2048) and
          off1 > 2048;
          -1 if the current match is not short and the next one would be
          2 bytes (L1 <= 8 and off1 <= 2048, or L1 == 3 and off1 <= 4096);
           0 otherwise. */
#define F9_WSIZE  16384u
#define F9_MAXOFF 16383u
#define F9_MAXLEN 2048u
#define F9_CHAIN  2048u
#define F9_HBITS  14

typedef struct {
    const uint8_t *in;
    size_t n, inserted;
    int32_t *head, *prev;
} f9_mf;

static uint32_t f9_hash(const uint8_t *p)
{
    uint32_t a = p[0], b = p[1], c = p[2];
    return ((0x9f5fu * (((a << 5 ^ b) << 5) ^ c)) >> 5) & ((1u << F9_HBITS) - 1);
}

static size_t f9_find(f9_mf *m, size_t p, size_t *off)
{
    const uint8_t *in = m->in, *cur = in + p;
    size_t lim = m->n - p, best = 0;
    unsigned chain = F9_CHAIN;
    int32_t q;
    while (m->inserted < p) {
        size_t i = m->inserted++;
        if (i + 3 <= m->n) {
            uint32_t h = f9_hash(in + i);
            m->prev[i & (F9_WSIZE - 1)] = m->head[h];
            m->head[h] = (int32_t)i;
        }
    }
    *off = 0;
    if (lim > F9_MAXLEN) lim = F9_MAXLEN;
    if (lim < 3) return 0;
    q = m->head[f9_hash(cur)];
    while (q >= 0 && p - (size_t)q <= F9_MAXOFF && chain--) {
        const uint8_t *s = in + q;
        if (s[0] == cur[0] && s[1] == cur[1] && s[2] == cur[2]) {
            size_t l = 3;
            while (l < lim && s[l] == cur[l]) l++;
            if (l > best) { best = l; *off = p - (size_t)q; if (l == lim) break; }
        }
        q = m->prev[q & (F9_WSIZE - 1)];
    }
    return best;
}

int plzo_1f_999_compress(const uint8_t *in, size_t n, uint8_t *out, size_t *olen, void *wrk)
{
    f9_mf m;
    f_enc e;
    size_t p = 0, lits = 0, cp = (size_t)-1, cL = 0, cO = 0;
    int have_match = 0;
    (void)wrk;
    m.in = in; m.n = n; m.inserted = 0;
    m.head = malloc(sizeof(int32_t) << F9_HBITS);
    m.prev = malloc(sizeof(int32_t) * F9_WSIZE);
    if (!m.head || !m.prev) { free(m.head); free(m.prev); return PLZO_E_OUT_OF_MEMORY; }
    memset(m.head, 0xff, sizeof(int32_t) << F9_HBITS);
    memset(&e, 0, sizeof e); e.in = in; e.op = out; e.use_short = 1;
    while (p < n) {
        size_t L, off;
        if (cp == p) { L = cL; off = cO; } else L = f9_find(&m, p, &off);
        if (L < 3) { p++; lits++; continue; }
        if (p + 1 < n) {
            size_t off1, L1 = f9_find(&m, p + 1, &off1);
            cp = p + 1; cL = L1; cO = off1;
            if (L1 >= 3) {
                long base = ((have_match && lits == 3) || lits == 31) ? 3 : 1;
                int cur2 = L <= 8 && off <= 2048;
                int nxt2 = (L1 <= 8 && off1 <= 2048) || (L1 == 3 && off1 <= 4096);
                long pen = (cur2 && off1 > 2048) ? 1 : (!cur2 && nxt2) ? -1 : 0;
                if ((long)L1 >= (long)L + base + pen) { p++; lits++; continue; }
            }
        }
        f_match(&e, p, L, off);
        have_match = 1;
        p += L; lits = 0;
    }
    *olen = f_finish(&e, n, out);
    free(m.head); free(m.prev);
    return PLZO_OK;
}
