/* plzo - LZO1 / LZO1A compatible compressors (lzo1_compress, lzo1a_compress,
 * lzo1_99_compress, lzo1a_99_compress).
 * Written from black-box observation only: the behaviour was reconstructed by
 * comparing the output of the reference library with crafted and real inputs
 * (see doc/COMPRESSOR-1-1A-1F.md and doc/PROVENANCE.md). No LZO source code
 * was read and the library was not disassembled.
 * SPDX-License-Identifier: MIT
 */
#include <stdlib.h>
#include "plzo_int.h"

/* ------------------------------------------------------------------------ */
/* shared encoder                                                           */
/* ------------------------------------------------------------------------ */

/* literal run: chunks of 256 << k (largest that fits, k = 7..1), then one
   280-byte chunk (`00 f8`) if at least 280 remain, then `00 n-32` (32..279)
   or a single byte (1..31) */
static uint8_t *p1_lits(uint8_t *op, const uint8_t *s, size_t n)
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

/* Streaming encoder. A match is kept pending until the position of the next
   match (or the end of the input) is known, because LZO1A folds a 3-byte
   match and exactly one following literal into one instruction. */
typedef struct {
    const uint8_t *in;
    uint8_t *op;
    size_t ii;          /* first byte not yet emitted */
    size_t mpos, mlen, moff;   /* pending match (mlen == 0: none) */
    int va;             /* LZO1A */
    int st;             /* LZO1A decoder state: 1 = after literals */
} p1_enc;

static void p1_flush(p1_enc *e, size_t next)
{
    size_t p = e->mpos, L = e->mlen, off = e->moff;
    if (!L) return;
    e->mlen = 0;
    if (p > e->ii) {
        size_t n = p - e->ii;
        e->op = p1_lits(e->op, e->in + e->ii, n);
        e->st = n < 280;   /* a run of 280 or more leaves the "after match" state */
    }
    if (e->va && e->st && L == 3 && next - (p + L) == 1) {
        off -= 1;
        *e->op++ = (uint8_t)(off & 31); *e->op++ = (uint8_t)(off >> 5);
        *e->op++ = e->in[p + 3];
        e->ii = p + 4;          /* state stays "after literals" */
        return;
    }
    off -= 1;
    if (L <= 8) {
        *e->op++ = (uint8_t)(((L - 2) << 5) | (off & 31)); *e->op++ = (uint8_t)(off >> 5);
    } else {
        *e->op++ = (uint8_t)(0xe0 | (off & 31)); *e->op++ = (uint8_t)(off >> 5);
        *e->op++ = (uint8_t)(L - 9);
    }
    e->ii = p + L; e->st = 0;
}

static void p1_match(p1_enc *e, size_t p, size_t L, size_t off)
{
    p1_flush(e, p);
    e->mpos = p; e->mlen = L; e->moff = off;
}

static size_t p1_finish(p1_enc *e, size_t n, uint8_t *out)
{
    p1_flush(e, n);
    if (n > e->ii) e->op = p1_lits(e->op, e->in + e->ii, n - e->ii);
    return (size_t)(e->op - out);
}

/* ------------------------------------------------------------------------ */
/* lzo1_compress / lzo1a_compress                                           */
/* ------------------------------------------------------------------------ */
/* 8192 dictionary slots holding input positions. Position p probes slot
   s1 = G(p) and its partner s2 = s1 ^ 0x1fff:
     - s1 empty or out of the window: s1 := p, literal (s2 is not looked at);
     - s1 matches 3 bytes: match, s1 := p;
     - else s2 matches: match, s2 := p;
     - else s2 := p, literal.
   Position 0 is entered before the loop into the slot given by a different
   hash (H below); the loop starts at position 1. A match may start only while
   13 or more input bytes remain and stops 3 bytes before the end. */
#define F1_SLOTS   8192u
#define F1_MASK    (F1_SLOTS - 1)
#define F1_MAXOFF  8192u
#define F1_MAXLEN  264u

static unsigned f1_hash(const uint8_t *p)
{
    uint32_t z = ((uint32_t)p[2] << 10) ^ ((uint32_t)p[1] << 5) ^ p[0];
    return ((33u * z) >> 5) & F1_MASK;
}
static unsigned f1_hash0(const uint8_t *p)
{
    uint32_t z = ((uint32_t)p[0] << 10) ^ ((uint32_t)p[1] << 5) ^ p[2];
    return ((0x9f5fu * z) >> 5) & F1_MASK;
}

static int p1_fast(const uint8_t *in, size_t n, uint8_t *out, size_t *olen, int va)
{
    int32_t *d = malloc(sizeof(int32_t) * F1_SLOTS);
    p1_enc e;
    size_t p = 1;
    unsigned i;
    if (!d) return PLZO_E_OUT_OF_MEMORY;
    for (i = 0; i < F1_SLOTS; i++) d[i] = -1;
    memset(&e, 0, sizeof e); e.in = in; e.op = out; e.va = va;
    if (n >= 13) {
        d[f1_hash0(in)] = 0;
        while (p <= n - 13) {
            unsigned s1 = f1_hash(in + p), s2 = s1 ^ F1_MASK;
            int32_t e1 = d[s1], e2 = d[s2];
            size_t q, L, lim;
            if (e1 < 0 || p - (size_t)e1 > F1_MAXOFF) { d[s1] = (int32_t)p; p++; continue; }
            if (!memcmp(in + e1, in + p, 3)) { q = (size_t)e1; d[s1] = (int32_t)p; }
            else if (e2 >= 0 && p - (size_t)e2 <= F1_MAXOFF && !memcmp(in + e2, in + p, 3)) {
                q = (size_t)e2; d[s2] = (int32_t)p;
            } else { d[s2] = (int32_t)p; p++; continue; }
            lim = n - 3 - p; if (lim > F1_MAXLEN) lim = F1_MAXLEN;
            L = 3;
            while (L < lim && in[q + L] == in[p + L]) L++;
            p1_match(&e, p, L, p - q);
            p += L;
        }
    }
    *olen = p1_finish(&e, n, out);
    free(d);
    return PLZO_OK;
}

int plzo_1_compress(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen, void *wrk)
{
    (void)wrk;
    return p1_fast(src, slen, dst, dlen, 0);
}

int plzo_1a_compress(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen, void *wrk)
{
    (void)wrk;
    return p1_fast(src, slen, dst, dlen, 1);
}

/* ------------------------------------------------------------------------ */
/* lzo1_99_compress / lzo1a_99_compress                                    */
/* ------------------------------------------------------------------------ */
/* 8192 buckets of 8 entries, bucket hash
   ((0x9f5f * (p0 << 10 ^ p1 << 5 ^ p2)) >> 5) & 8191; one write counter c,
   advanced once per searched position (a match counts once), selects the
   entry written for a searched position (c & 7); empty or out-of-window
   entries met by the scan take the position too; positions inside a match
   are written to entry 0 of their bucket; position 0 goes to entry 0.
   The scan visits the 8 entries in order and keeps the longest match (first
   one on ties) while the best is shorter than 9 bytes; from 9 bytes on, a
   later candidate replaces it only if it is nearer and, with lengths counted
   up to 10, longer or also at 10 (the rule of lzo1b_9/lzo1c_9).  Maximum
   length 264, window 8192; matches start only while 10 or more bytes
   remain and may run to the end of the input. */
#define F99_BUCKETS 8192u

static unsigned f99_hash(const uint8_t *p)
{
    uint32_t z = ((uint32_t)p[0] << 10) ^ ((uint32_t)p[1] << 5) ^ p[2];
    return ((0x9f5fu * z) >> 5) & (F99_BUCKETS - 1);
}

static int p1_99(const uint8_t *in, size_t n, uint8_t *out, size_t *olen, int va)
{
    int32_t *bk = malloc(sizeof(int32_t) * F99_BUCKETS * 8);
    p1_enc e;
    size_t p = 0, i;
    unsigned c = 0;
    if (!bk) return PLZO_E_OUT_OF_MEMORY;
    for (i = 0; i < (size_t)F99_BUCKETS * 8; i++) bk[i] = -1;
    memset(&e, 0, sizeof e); e.in = in; e.op = out; e.va = va;
    if (n >= 10) {
        bk[f99_hash(in) * 8] = 0;
        p = 1; c = 1;
        while (p <= n - 10) {
            int32_t *b = bk + f99_hash(in + p) * 8;
            size_t best = 0, boff = 0, q;
            int k;
            for (k = 0; k < 8; k++) {
                int32_t en = b[k];
                size_t L = 0, lim = n - p;
                if (en < 0 || p - (size_t)en > F1_MAXOFF) { b[k] = (int32_t)p; continue; }
                if (lim > F1_MAXLEN) lim = F1_MAXLEN;
                while (L < lim && in[(size_t)en + L] == in[p + L]) L++;
                if (best >= 9) {
                    /* from 9 bytes on, only a nearer candidate replaces the
                       best one, and only if it is longer or also reaches 10
                       (lengths counted up to 10) */
                    size_t l10 = L < 10 ? L : 10, b10 = best < 10 ? best : 10;
                    if (p - (size_t)en < boff && (l10 > b10 || l10 == 10)) { best = L; boff = p - (size_t)en; }
                } else if (L > best) { best = L; boff = p - (size_t)en; }
            }
            b[c & 7] = (int32_t)p; c++;
            if (best >= 3) {
                p1_match(&e, p, best, boff);
                for (q = p + 1; q < p + best; q++)
                    if (q + 3 <= n) bk[f99_hash(in + q) * 8] = (int32_t)q;
                p += best;
            } else p++;
        }
    }
    *olen = p1_finish(&e, n, out);
    free(bk);
    return PLZO_OK;
}

int plzo_1_99_compress(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen, void *wrk)
{
    (void)wrk;
    return p1_99(src, slen, dst, dlen, 0);
}

int plzo_1a_99_compress(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen, void *wrk)
{
    (void)wrk;
    return p1_99(src, slen, dst, dlen, 1);
}
