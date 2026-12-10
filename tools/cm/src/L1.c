/* SPDX-License-Identifier: MIT (plzo; lzocm, our own code: see tools/cm/README.md) */
/* lzocm L1 - the fast level: an lzop file compressed as it is, byte for byte.
 * Same symbol transform as v6: each LZO1X match is coded as its first bytes
 * (until one candidate source is left) plus the rank of its source; blocks
 * that do not re-serialize exactly, and everything outside lzop blocks, are
 * coded as raw bytes.
 * The coder is light: one adaptive probability per context (16-bit, no bit
 * histories), at most a 2-input mixer; a byte that a model predicts is coded
 * as a hit flag first; match content at depth >= 2 is coded as a choice among
 * the candidates' next bytes.
 * Defaults (L1): literal tree = avg(o1,o2), q0 tree = avg(o1,o2), other trees o1,
 * flags/candidate choices = 2-input mixer, tokens = avg of 2 hashed contexts,
 * match model order 4, unary literal count.
 * usage: lzocm c|d in out   |   lzocm s in   (compress to nowhere)
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#ifndef NOMBFIRST
#define MBFIRST
#endif
#ifndef NOLITSU
#define LITSU
#endif
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;

#ifdef STATS
#define STAT(x) x
#else
#define STAT(x)
#endif

/* ================= coding engine ================= */
/* (library) the read-only tables: computed once by this code (CM_TABGEN, tools/cm/gen.py tables),
 * used as constants (tab1.h): no libm, nothing written at run time */
#ifdef CM_TABGEN
static int squash_f(int d) { double x = d / 256.0; int p = (int)(4096.0 / (1.0 + exp(-x))); return p > 4095 ? 4095 : p < 1 ? 1 : p; }
static short stretch_t[4096], squash_t[4096], stretch_u[4096];
static void init_tables(void) {
    for (int i = 0; i < 4096; i++) squash_t[i] = (short)squash_f(i - 2048);
    int pi = 0;
    for (int x = -2047; x <= 2047; x++) { int v = squash_f(x); for (int j = pi; j <= v; j++) stretch_t[j] = (short)x; pi = v + 1; }
    for (int j = pi; j < 4096; j++) stretch_t[j] = 2047;
    for (int j = 0; j < 4096; j++) stretch_u[j] = stretch_t[j ^ 0x800];   /* indexed by the raw counter >> 4 */
}
static u32 lp_tab[256][8] __attribute__((aligned(32)));   /* (merged) left-pack permutations for a lane mask (AVX2) */
static void init_lp(void) { for (int k = 0; k < 256; k++) { int m = 0; for (int i = 0; i < 8; i++) if (k >> i & 1) lp_tab[k][m++] = (u32)i; while (m < 8) lp_tab[k][m++] = 0; } }
#define CM_TABGEN_INIT() do { init_tables(); init_lp(); } while (0)
#define CM_TABGEN_LIST(X, X1) \
    X(short, stretch_t, "static const short stretch_t[4096] __attribute__((unused))"); \
    X(short, squash_t, "static const short squash_t[4096] __attribute__((unused))"); \
    X(short, stretch_u, "static const short stretch_u[4096] __attribute__((unused))"); \
    X(u32, lp_tab, "static const u32 lp_tab[256][8] __attribute__((aligned(32), unused))")
#else
#include "tab1.h"
#endif
static inline int sq(int d) { if (d > 2047) d = 2047; if (d < -2047) d = -2047; return squash_t[d + 2048]; }

#ifndef CTR
#define CTR 0
#endif
#if CTR == 0
/* a probability: int16, 0 = 1/2 (tables start zeroed) */
typedef short prob;
#ifndef RATE
#define RATE 4
#endif
static inline int P(const prob *p) { return stretch_u[(u16)*p >> 4]; }
static inline int P12(const prob *p) { return ((*p + 32768) >> 4) | 1; }
static inline void UPD(prob *p, int y) { int v = *p; v += (((y << 16) - y - 32768) - v) >> RATE; *p = (short)v; }
#else
#error "CTR != 0 (counts with a reciprocal table) is not part of the library"

/* a probability with a count: int32 = (p - 1/2) in 22 bits << 10 | count; 0 = 1/2, no count */
typedef int prob;
#ifndef LIM
#define LIM 30
#endif
static int rt[1024];
static void init_rt(void) { for (int i = 0; i < 1024; i++) rt[i] = (int)(65536.0 / (i + 1.6)); }
static inline int P(const prob *p) { return stretch_t[(*p >> 20) + 2048]; }
static inline int P12(const prob *p) { return ((*p >> 20) + 2048) | 1; }
static inline void UPD(prob *p, int y) {
    int v = *p, n = v & 1023, q = v >> 10;
    q += (int)(((long long)((y << 22) - y - (1 << 21) - q) * rt[n]) >> 16);
    *p = q << 10 | (n + (n < LIM));
}
#endif
/* binary range coder (carry propagation through a cached byte), 12-bit
 * probabilities of a 1; the coded bytes in memory */
/* (hardening) damaged or hostile compressed input: a clean error, never an out-of-bounds access
 * (library: the call returns PLZO_CM_E_CORRUPT; s is in scope wherever it is used) */
#define corrupt(why) cm_fail(s->ac.f, PLZO_CM_E_CORRUPT)
/* (library) f: the call's context. Decoding, buf[0..n) is the coded data (its first byte, always 0,
 * is not stored: positions here are one less than lzocm's), read as if cap - n zeros followed */
typedef struct { u64 low; u32 range, code; u8 *buf; size_t pos, cap, n; u64 csize; u8 cache; int dec; cm_ctx *f; } coder;
/* decoder: the coded data is followed by AC_PAD zero bytes (main). A valid stream reads at most
 * a few bytes past its end; reaching the end of the padding means a damaged stream (or a forged
 * size) that would otherwise decode zeros for ever. Checked once per raw byte and per LZO instruction */
#define AC_PAD 64
#define AC_CHECK_END(s) do { if ((s)->ac.pos >= (s)->ac.cap) corrupt("coded data ends early"); } while (0)
static void ac_put(coder *c, int b) {
    if (c->pos >= c->cap) {
        size_t nc = c->cap * 2 + 4096;
        if (nc < c->cap) cm_fail(c->f, PLZO_CM_E_NOMEM);
        c->buf = cm_realloc(c->f, c->buf, nc); c->cap = nc;
    }
    c->buf[c->pos++] = (u8)b;
}
/* (library) decoding: the next byte; 0 past the end of the data, and no further than cap */
static inline u32 ac_byte(coder *c) { if (c->pos >= c->cap) return 0; u32 b = c->pos < c->n ? c->buf[c->pos] : 0; c->pos++; return b; }
/* encoding: buf[0..n) a buffer to grow; decoding: buf[0..n) the coded data, followed by pad zeros */
static void ac_init(coder *c, cm_ctx *f, u8 *buf, size_t n, size_t pad, int dec) {
    c->low = 0; c->range = 0xffffffff; c->code = 0; c->buf = buf; c->pos = 0; c->cap = n; c->n = n; c->dec = dec; c->cache = 0; c->csize = 1; c->f = f;
    if (dec) { c->cap = n + pad; for (int i = 0; i < 4; i++) c->code = (c->code << 8) | ac_byte(c); }   /* lzocm read 5: the first, 0, shifts out */
}
static __attribute__((noinline)) void ac_shift(coder *c) {
    if ((u32)c->low < 0xFF000000u || (c->low >> 32) != 0) {
        u8 carry = (u8)(c->low >> 32), t = c->cache;
        do { ac_put(c, (u8)(t + carry)); t = 0xFF; } while (--c->csize);
        c->cache = (u8)(c->low >> 24);
    }
    c->csize++;
    c->low = (c->low & 0x00FFFFFFu) << 8;
}
static inline __attribute__((always_inline)) int ac_code(coder *c, int y, int p) {
    u32 bound = (c->range >> 12) * (u32)p;
    if (c->dec) {
        y = c->code < bound;
        if (y) c->range = bound; else { c->code -= bound; c->range -= bound; }
        while (c->range < (1u << 24)) { c->range <<= 8; c->code = (c->code << 8) | ac_byte(c); }
    } else {
        if (y) c->range = bound; else { c->low += bound; c->range -= bound; }
        while (c->range < (1u << 24)) { c->range <<= 8; ac_shift(c); }
    }
    return y;
}
static void ac_flush(coder *c) { for (int i = 0; i < 5; i++) ac_shift(c); }

/* ================= fields ================= */
enum { F_HDR, F_BLK, F_STORED, F_LIT, F_MC, F_FIRST, F_TOK0, F_TOK13, F_TOK4, F_EXT, F_LITS, F_EOS, F_RANK, F_OESC, F_MODE, F_RAW, F_CLASS, F_LRUN, F_RANK0, F_LITS0, NF };
#ifdef STATS
static const char *fname[NF] = { "header", "blockhdr", "stored", "literal", "matchbyte", "first", "tok st0", "tok st1-3", "tok st4",
                                 "extlen", "lits", "eos", "rank", "off esc", "mode", "raw", "class", "litrun", "rank0", "lits0" };
#endif

/* LZO1X instruction types */
enum { T_FIRSTLIT, T_LITRUN, T_SHORT, T_M2, T_M3, T_M4, T_EOS };

/* ================= state ================= */
#define DBITS 24
#define DSIZE (1u << DBITS)
#define DMASK (DSIZE - 1)
#ifndef MMORD
#define MMORD 4
#endif
#ifndef MTBITS
#define MTBITS 22
#endif
#define MAXBLOCK (8u << 20)
#define NCAND 63
#ifndef CBUF
#define CBUF 256
#endif
#ifndef WALK
#define WALK 4096
#endif
#define HB 16
#ifndef O2BITS
#define O2BITS 21
#endif
#ifndef TBITS
#define TBITS 20
#endif
#ifndef FBITS
#define FBITS 21
#endif
#ifndef ND
#define ND 8
#endif
#ifndef LR
#define LR 6
#endif
#define NG 32
#ifndef LITX
#define LITX 0
#endif
#ifndef Q0T
#define Q0T 0
#endif

typedef struct {
    coder ac;
    prob *o1, *o2, *ft, *fa, *ca, *tt;
    int *wtree, *wflag, *wcand, *wtok;
    u32 c4;
    u64 cnt[NF];
    u32 seen_st[256], seen_stamp; u8 seen_ix[256];   /* (library) code_cbyte's, were static */
    /* decoded history: a ring; a block never wraps it, bb = its start */
    u8 *d, *bb; u64 dpos, bstart;
    u32 *mt; u64 mptr, mseen, w64; u32 mlen;
    /* lzo state, for contexts */
    int lst, method, allmode; u32 prevtok, q, L, K, ncand, mtype;
    int exclv; u8 excl;
    /* block chains */
    u8 *vis; u16 *lenat; u32 *head[4], *prev[4]; u32 ins[4]; u32 *pend; u32 npend, pq[4]; int dirty[4];
    u32 sf1, sf2, prevL;
    u32 ocap;   /* decoder: room for the block's bytes at out (code_block never writes past it) */
} ST;

static inline u8 dback(ST *s, u32 k) { return k <= s->dpos ? s->d[(s->dpos - k) & DMASK] : 0; }
static inline u32 bget(ST *s, u32 p) { return s->bb[p]; }

static inline void mm_update(ST *s) {   /* decoded match model, order 6 */
    u64 ms = s->mseen, dp = s->dpos;
    if (ms == dp) return;
    const u8 *d = s->d; u64 w = s->w64, mp = s->mptr; u32 ml = s->mlen; u32 *mt = s->mt;
    while (ms < dp) {
        u8 c = d[ms & DMASK]; ms++;
        w = w << 8 | c;
        if (ml && d[mp & DMASK] == c) { ml++; mp++; } else ml = 0;
        u32 h = (u32)(((w << (64 - 8 * MMORD)) * 0x9E3779B97F4A7C15ull) >> (64 - MTBITS));
        if (!ml) { u32 c2 = mt[h]; if (c2) { mp = c2; ml = 1; } }
        mt[h] = (u32)ms;
    }
    s->mseen = ms; s->w64 = w; s->mptr = mp; s->mlen = ml;
}
static inline void d_put(ST *s, u8 c) { s->d[s->dpos & DMASK] = c; s->dpos++; }

/* ================= binary decisions ================= */
static inline __attribute__((always_inline)) int bit1(ST *s, int y, prob *p, int field) {
    int pr = P12(p);
    y = ac_code(&s->ac, y, pr);
    STAT(s->cost[field] += costtab[y ? pr : 4096 - pr]);
    UPD(p, y);
    (void)field;
    return y;
}
/* two inputs and a bias, mixed by w[3] (1.0 = 65536) */
static inline __attribute__((always_inline)) int bit2(ST *s, int y, prob *p0, prob *p1, int *w, int field) {
    int x0 = P(p0), x1 = P(p1);
    int d = (int)(((long long)x0 * w[0] + (long long)x1 * w[1] + 256LL * w[2]) >> 16);
    int pr = sq(d);
    y = ac_code(&s->ac, y, pr);
    STAT(s->cost[field] += costtab[y ? pr : 4096 - pr]);
    int err = ((y << 12) - pr) * LR;
    w[0] += (x0 * err) >> 16; w[1] += (x1 * err) >> 16; w[2] += (256 * err) >> 16;
    UPD(p0, y); UPD(p1, y);
    (void)field;
    return y;
}
/* two inputs averaged in the stretch domain (fixed weights) */
static inline __attribute__((always_inline)) int bitav(ST *s, int y, prob *p0, prob *p1, int field) {
    int pr = squash_t[((P(p0) + P(p1)) >> 1) + 2048];
    y = ac_code(&s->ac, y, pr);
    STAT(s->cost[field] += costtab[y ? pr : 4096 - pr]);
    UPD(p0, y); UPD(p1, y);
    (void)field;
    return y;
}
#ifndef TREEN
#define TREEN 1
#endif
#ifndef FLAGN
#define FLAGN 2
#endif
#ifndef CANDN
#define CANDN 2
#endif
#ifndef TOKN
#define TOKN 3
#endif
#define BITX(n, y, pa, pb, w, f) ((n) == 1 ? bit1(s, y, pa, f) : (n) == 4 ? bit1(s, y, pb, f) : (n) == 3 ? bitav(s, y, pa, pb, f) : bit2(s, y, pa, pb, w, f))

/* a byte as 8 binary decisions: order 1 (direct), [order 2 (hashed nibble buckets)] */
static inline __attribute__((always_inline)) int code_tree_n(ST *s, int field, int gg, int v, const int TN) {
    u32 d1 = dback(s, 1), d2 = dback(s, 2);
    prob *r1 = s->o1 + (((u32)gg << 8 | d1) << 8);
    u32 h2 = (((u32)gg << 16 | d1 << 8 | d2) + 1) * 0x9E3779B1u;
    int c0 = 1; prob *b2 = 0; u32 j = 1;
    int *wt = s->wtree + gg * 8 * 3;
    for (int b = 7; b >= 0; b--) {
        if (TN != 1 && (b == 7 || b == 3)) {
            u32 i2 = (h2 + (u32)c0 * 0x2C1B3C6Du); i2 = (i2 ^ i2 >> 15) * 0x9E3779B1u;
            b2 = s->o2 + ((i2 >> (32 - (O2BITS - 4))) << 4);
            j = 1;
        }
        int y = BITX(TN, (v >> b) & 1, r1 + c0, b2 + j, wt + b * 3, field);
        c0 = c0 << 1 | y; j = j << 1 | (u32)y;
    }
    return c0 & 255;
}
#ifndef TREEL
#define TREEL 3
#endif
static __attribute__((noinline)) int code_tree_l(ST *s, int field, int gg, int v) { return code_tree_n(s, field, gg, v, TREEL); }
static __attribute__((noinline)) int code_tree_o(ST *s, int field, int gg, int v) { return code_tree_n(s, field, gg, v, TREEN); }
#ifndef TREEQ0
#define TREEQ0 3
#endif
static __attribute__((noinline)) int code_tree_q0(ST *s, int field, int gg, int v) { return code_tree_n(s, field, gg, v, TREEQ0); }
static inline int code_tree(ST *s, int field, int gg, int v) { return field == F_LIT ? code_tree_l(s, field, gg, v) : ((gg >> 1) == 1 || gg >= 16) ? code_tree_q0(s, field, gg, v) : code_tree_o(s, field, gg, v); }

/* a data byte: when the match model predicts a byte, a hit flag first.
 * groups: 0 raw/stored, 1 match byte 0, 2 match byte 1, 3 literal, 4 header, 5 block header */
/* the match model's byte: a hit flag. returns 1 on a hit; *mbp = the byte or -1 */
static inline int code_mbflag(ST *s, int field, int g, int v, int *mbp) {
    mm_update(s);
    int mb = s->mlen > 0 ? s->d[s->mptr & DMASK] : -1;
    *mbp = mb;
    if (mb < 0) return 0;
    u32 lb = s->mlen > 15 ? 15 : s->mlen;
    u32 ex = field == F_LIT && s->exclv ? 1 + (s->excl == mb) : 0;
    prob *pa = s->fa + (((u32)g * 16 + lb) * 4 + ex), *pb = 0;
    if (FLAGN != 1) { u32 ha = (((u32)g << 16 | (u32)mb << 8 | dback(s, 1)) + 7) * 0x9E3779B1u; ha ^= ha >> 15; ha *= 0x2C1B3C6Du; pb = s->ft + (ha >> (32 - FBITS)); }
    return BITX(FLAGN, mb == v, pa, pb, s->wflag + (g * 16 + (int)lb) * 3, field);
}
static inline __attribute__((always_inline)) int code_data(ST *s, int field, int g, int v) {   /* (merged) inlined */
    int mb;
    if (code_mbflag(s, field, g, v, &mb)) { s->c4 = s->c4 << 8 | (u32)mb; STAT(s->cnt[field]++); return mb; }
    int gg = g * 2 + (mb >= 0);
    if (Q0T && g == 1) gg = 16 + ((int)s->mtype - T_SHORT) * 2 + (mb >= 0);
    v = code_tree(s, field, gg, v);
    s->c4 = s->c4 << 8 | (u32)v;
    STAT(s->cnt[field]++);
    return v;
}

/* match content at depth q >= 2: one of the candidates' next bytes (distinct,
 * most recent first), each a yes/no; else the byte itself */
#ifndef NSCAN
#define NSCAN 256
#endif
static int code_cbyte(ST *s, const u32 *cand, int nc, u32 q, int v, int ex) {
    u8 nb[ND]; u8 cnt[ND + 1]; int nd = 0;
    u32 stamp = ++s->seen_stamp; const u8 *bq = s->bb + q;
    if (ex >= 0) { s->seen_st[ex] = stamp; s->seen_ix[ex] = ND; }   /* known not to be it */
    int ns = nc < NSCAN ? nc : NSCAN;
#ifdef __AVX2__
    u8 cb_[NSCAN + 32] __attribute__((aligned(32)));   /* (merged) the next bytes, gathered 8 at a time */
    for (int i = 0; i < ns; i += 8) {   /* lanes past ns read bq[0] (cand has 8 spare entries) */
        __m256i lm = _mm256_cmpgt_epi32(_mm256_set1_epi32(ns - i), _mm256_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7));
        __m256i g = _mm256_and_si256(_mm256_i32gather_epi32((const int *)bq, _mm256_and_si256(_mm256_loadu_si256((const __m256i *)(cand + i)), lm), 1), _mm256_set1_epi32(255));
        __m128i p16 = _mm_packus_epi32(_mm256_castsi256_si128(g), _mm256_extracti128_si256(g, 1));
        _mm_storel_epi64((__m128i *)(cb_ + i), _mm_packus_epi16(p16, p16));
    }
#define CBYTE_(i) cb_[i]
#else
#define CBYTE_(i) bq[cand[i]]
#endif
    for (int i = 0; i < ns; i++) {
        u8 c = CBYTE_(i);
        if (s->seen_st[c] == stamp) { cnt[s->seen_ix[c]]++; continue; }
        if (nd < ND) { s->seen_st[c] = stamp; s->seen_ix[c] = (u8)nd; nb[nd] = c; cnt[nd] = 1; nd++; }
    }
#undef CBYTE_
    u32 d1 = dback(s, 1);
    mm_update(s);
    int mb = s->mlen > 0 ? s->d[s->mptr & DMASK] : -1;
#ifdef MBFIRST
    if (mb >= 0 && ex < 0 && s->seen_st[mb] == stamp) {   /* the match model's byte first */
        int k = s->seen_ix[mb]; u8 c = cnt[k];
        for (int i = k; i > 0; i--) { nb[i] = nb[i - 1]; cnt[i] = cnt[i - 1]; }
        nb[0] = (u8)mb; cnt[0] = c;
    }
#endif
    u32 qb = q == 1 ? 4 : q == 2 ? 0 : q == 3 ? 1 : q < 6 ? 2 : 3;
    u32 ncb = nc < 4 ? (u32)nc : nc < 8 ? 4 : nc < 16 ? 5 : nc < 32 ? 6 : 7;
    for (int i = 0; i < nd; i++) {
        u32 cb = cnt[i] > 7 ? 7 : cnt[i];
        prob *pa = s->ca + ((((((u32)s->allmode * 5 + qb) * 8 + (u32)i) * 8 + cb) * 8 + ncb) * 2 + (nb[i] == mb)), *pb = 0;
        if (CANDN != 1) { u32 ha = (((u32)nb[i] << 8 | d1 | (u32)s->allmode << 16 | (u32)(i > 0) << 17) + 99) * 0x9E3779B1u; ha ^= ha >> 15; ha *= 0x2C1B3C6Du; pb = s->ft + (ha >> (32 - FBITS)); }
        int y = BITX(CANDN, v == nb[i], pa, pb, s->wcand + (((s->allmode * 5 + (int)qb) * 8 + i) * 3), F_MC);
        if (y) { s->c4 = s->c4 << 8 | nb[i]; STAT(s->cnt[F_MC]++); return nb[i]; }
    }
    v = code_tree(s, F_MC, 12, v);
    s->c4 = s->c4 << 8 | (u32)v;
    STAT(s->cnt[F_MC]++);
    return v;
}

/* token fields: hashed contexts in one table */
static inline __attribute__((always_inline)) int code_tok(ST *s, int field, int v, int nbits) {   /* (merged) inlined */
    u32 F = (u32)field << 24 | s->mtype << 20;
    u32 nc = s->ncand > 15 ? 15 : s->ncand;
#ifndef TOKV
#define TOKV 0
#endif
    u32 mlb = 0, lb = s->L > 15 ? 15 : s->L;
    if (TOKV & 3) { mm_update(s); mlb = s->mlen == 0 ? 0 : s->mlen < 4 ? 1 : s->mlen < 16 ? 2 : 3; }
    u32 x0 = F | s->sf1 << 8 | s->sf2 << 12 | nc << 4 | s->K | (u32)s->lst << 18;
    if (TOKV & 1) x0 ^= mlb << 22;
    if (TOKV & 4) x0 ^= lb << 26;
    u32 h0 = (x0 + 1) * 0x9E3779B1u; h0 ^= h0 >> 15; h0 *= 0x2C1B3C6Du;
    u32 h1 = 0;
    u32 x1 = F | (s->c4 & 0xffff);
    if (TOKV & 2) x1 ^= mlb << 16;
    if (TOKV & 8) x1 = F | s->prevtok << 8 | (u32)s->lst << 16 | mlb << 18 | (s->c4 & 0xff) << 20;
    if (TOKN != 1) { h1 = (x1 + 3) * 0x9E3779B1u; h1 ^= h1 >> 15; h1 *= 0x85EBCA77u; }
    int c0 = 1;
    int *wb = s->wtok + ((field * 8 + (int)s->mtype) * 256) * 3;
    for (int b = nbits - 1; b >= 0; b--) {
        prob *pa = s->tt + ((h0 + (u32)c0 * 0x9E3779B1u) >> (32 - TBITS)), *pb = 0;
        if (TOKN != 1) pb = s->tt + ((h1 + (u32)c0 * 0x9E3779B1u) >> (32 - TBITS));
        int y = BITX(TOKN, (v >> b) & 1, pa, pb, wb + c0 * 3, field);
        c0 = c0 << 1 | y;
    }
    v = c0 & ((1 << nbits) - 1);
    s->c4 = s->c4 << 8 | (u32)v;
    STAT(s->cnt[field]++);
    return v;
}

static prob *newp(cm_ctx *cmx, size_t n) { return calloc(n, sizeof(prob)); }
static int *neww(cm_ctx *cmx, size_t n) { int *t = malloc(n * sizeof(int)); for (size_t i = 0; i + 3 <= n; i += 3) { t[i] = t[i + 1] = 65536 * 6 / 10; t[i + 2] = 0; } return t; }   /* n is a multiple of 3 */
static void st_init(ST *s, cm_ctx *cmx) {
    memset(s, 0, sizeof *s);
    s->o1 = newp(cmx, (size_t)NG << 16); s->o2 = newp(cmx, (size_t)1 << O2BITS);
    s->ft = newp(cmx, (size_t)1 << FBITS); s->fa = newp(cmx, 8 * 16 * 4); s->ca = newp(cmx, 2 * 5 * 8 * 8 * 8 * 2); s->tt = newp(cmx, (size_t)1 << TBITS);
    s->wtree = neww(cmx, NG * 8 * 3); s->wflag = neww(cmx, 8 * 16 * 3); s->wcand = neww(cmx, 2 * 5 * ND * 3); s->wtok = neww(cmx, (size_t)NF * 8 * 256 * 3);
    s->d = calloc(DSIZE + 64, 1); s->mt = calloc(1u << MTBITS, 4);
    s->vis = malloc(MAXBLOCK); s->lenat = calloc(MAXBLOCK, 2); s->pend = malloc(4 * MAXBLOCK);
    for (int i = 0; i < 4; i++) { s->head[i] = malloc(sizeof(u32) << HB); s->prev[i] = malloc(sizeof(u32) * MAXBLOCK); }
}

/* the literal count after a match (0-3) */
static inline int code_lits(ST *s, int v) {
#ifdef LITSU
    if (!code_tok(s, F_LITS0, v != 0, 1)) return 0;
    return 1 + code_tok(s, F_LITS, v - 1, 2);   /* 0..2 */
#else
    return code_tok(s, F_LITS, v, 2);
#endif
}

/* ================= byte I/O for the driver ================= */
/* (library) x: the call's context; encoding, buf is the caller's input and is never written */
typedef struct { u8 *buf; u64 n, pos, cap; int dec; cm_ctx *x; } IO;
static void io_need(IO *io, u64 k) { if (io->pos + k > io->cap) { while (io->pos + k > io->cap) io->cap = io->cap ? io->cap * 2 : 1 << 20; io->buf = cm_realloc(io->x, io->buf, io->cap); } }
/* a raw byte of the file, coded in the given field */
static int RAWB(ST *s, IO *io, int field, int g) {
    if (io->pos >= io->n) return -1;
    if (io->dec) AC_CHECK_END(s);
    io_need(io, 1);
    int v = code_data(s, field, g, io->dec ? 0 : io->buf[io->pos]);
    if (io->dec) io->buf[io->pos] = (u8)v;
    io->pos++;
    return v;
}

static u32 be32(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }
static const u8 lzop_magic[9] = { 0x89, 0x4c, 0x5a, 0x4f, 0x00, 0x0d, 0x0a, 0x1a, 0x0a };

/* header length from the bytes so far: total when known, 0 if more needed, -1 invalid */
static int hdr_need(const u8 *b, int n, u32 *flags, int *method) {
    int i = 9;
#define NEED(k) do { if (n < i + (k)) return 0; } while (0)
    NEED(4); int ver = b[i] << 8 | b[i + 1]; i += 4;
    if (ver < 0x0900) return -1;
    if (ver >= 0x0940) { NEED(2); i += 2; }
    NEED(1); int m = b[i]; i += 1;
    if (ver >= 0x0940) { NEED(1); i += 1; }
    NEED(4); u32 fl = be32(b + i); i += 4;
    if (fl & 0x800) { NEED(4); i += 4; }
    i += 8; if (ver >= 0x0940) i += 4;
    NEED(1); int nl = b[i]; i += 1 + nl; NEED(4); i += 4;
    if (fl & 0x40) return -1;
    *flags = fl; *method = m;
    return i;
#undef NEED
}

/* ================= LZO1X blocks as symbols ================= */
typedef struct { u8 type, S, lits, eosv; u32 z, fin, len, off; u32 litpos; } ins_t;   /* litpos: offset of its literal bytes in the block's compressed data */

/* parse a block; returns the number of instructions, or -1 if it is not a
 * well-formed LZO1X stream that ends exactly at clen with ulen bytes.
 * used != NULL (a truncated block, clen = the bytes available): the number of
 * complete instructions, *used = the bytes they take */
static long parse_block(const u8 *src, u32 clen, u32 ulen, ins_t *L, long maxi, u32 *used) {
    const u8 *ip = src, *ie = src + clen; u32 op = 0; int state = 0; long n = 0; u32 good = 0;
#define NEED(k) do { if ((u32)(ie - ip) < (u32)(k)) goto fail; } while (0)
#define EXT(base, out) do { u32 z_ = 0; for (;;) { NEED(1); if (*ip) break; ip++; z_++; if (z_ > (1u << 20)) goto fail; } L[n].z = z_; L[n].fin = *ip; out = (base) + z_ * 255u + *ip++; } while (0)
    NEED(1);
    if (*ip > 17) {
        u32 t = *ip++ - 17u; NEED(t); if (op + t > ulen) goto fail;
        L[n].type = T_FIRSTLIT; L[n].S = (u8)(t + 17); L[n].lits = 0; L[n].len = t; L[n].litpos = (u32)(ip - src);
        ip += t; op += t; state = t < 4 ? (int)t : 4; n++; good = (u32)(ip - src);
    }
    for (;;) {
        if (n >= maxi) goto fail;
        NEED(1);
        u32 t = *ip++, off, len, lits; ins_t *I = &L[n]; memset(I, 0, sizeof *I);
        if (t < 16) {
            if (state == 0) {
                I->type = T_LITRUN; I->S = (u8)t;
                if (t == 0) EXT(15, t);
                t += 3; NEED(t); if (op + t > ulen) goto fail;
                I->len = t; I->litpos = (u32)(ip - src); ip += t; op += t; state = 4; n++; good = (u32)(ip - src); continue;
            }
            NEED(1);
            off = (t >> 2) + ((u32)*ip++ << 2); lits = t & 3;
            if (state == 4) { len = 3; off += 2049; } else { len = 2; off += 1; }
            I->type = T_SHORT; I->S = (u8)(t & 3);
        } else if (t >= 64) {
            NEED(1); len = (t >> 5) + 1; off = 1 + ((t >> 2) & 7) + ((u32)*ip++ << 3); lits = t & 3;
            I->type = T_M2; I->S = (u8)(t & 0xE3);
        } else {
            int m3 = t >= 32; u32 hi = 0;
            if (m3) { len = t & 31; if (!len) EXT(31, len); I->type = T_M3; I->S = (u8)t; }
            else { hi = (t & 8) << 11; len = t & 7; if (!len) EXT(7, len); I->type = T_M4; I->S = (u8)(t & 0xF7); }
            len += 2; NEED(2);
            u32 v = ip[0] | (u32)ip[1] << 8; ip += 2; off = v >> 2; lits = v & 3;
            if (m3) off += 1;
            else { off += hi; if (off == 0) { if (ip[-1] != 0) goto fail; I->type = T_EOS; I->eosv = (u8)v; I->len = len; n++; if (used) { *used = (u32)(ip - src); return n; } return (ip == ie && op == ulen) ? n : -1; } off += 16384; }
        }
        if (off > op || op + len > ulen) goto fail;
        I->len = len; I->off = off; I->lits = (u8)lits;
        op += len;
        NEED(lits); if (op + lits > ulen) goto fail;
        I->litpos = (u32)(ip - src); ip += lits; op += lits; state = (int)lits; n++; good = (u32)(ip - src);
    }
fail:
    if (used) { *used = good; return n; }
    return -1;
#undef NEED
#undef EXT
}

/* chains over the block: [0] 2 bytes (exact), [1] 3 bytes, [2] 4 bytes (hashed) */
static inline u32 keyh(ST *s, u32 p, int ci) {
    if (ci == 3) return bget(s, p);
    u32 k = bget(s, p) | bget(s, p + 1) << 8;
    if (ci >= 1) k |= bget(s, p + 2) << 16;
    if (ci >= 2) k |= bget(s, p + 3) << 24;
    return ci == 0 ? k : (k * 0x9E3779B1u) >> (32 - HB);
}
static void chains_reset(ST *s) { for (int i = 0; i < 4; i++) { s->dirty[i] = 1; s->ins[i] = 0; s->pq[i] = 0; } s->npend = 0; }
/* a visited position (LZO1X-1): queued for the chains */
static inline void visit(ST *s, u32 p) { s->vis[p] = 1; s->pend[s->npend++] = p; }
static void chains_upto(ST *s, u32 op, int ci) {   /* insert positions p with p + K <= op into chain ci */
    u32 K = ci == 3 ? 1 : (u32)ci + 2;
    u32 *hd = s->head[ci], *pv = s->prev[ci];
    if (s->dirty[ci]) { memset(hd, 0xff, ci == 3 ? sizeof(u32) * 256 : sizeof(u32) << HB); s->dirty[ci] = 0; }
    if (s->allmode) {
        while (s->ins[ci] + K <= op) { u32 p = s->ins[ci]++; u32 h = keyh(s, p, ci); pv[p] = hd[h]; hd[h] = p; }
    } else {
        u32 i = s->pq[ci], np = s->npend; const u32 *pe = s->pend;
        while (i < np && pe[i] + K <= op) { u32 p = pe[i++]; u32 h = keyh(s, p, ci); pv[p] = hd[h]; hd[h] = p; }
        s->pq[ci] = i;
    }
}
/* candidates for a match at op whose first K bytes are already at op..op+K-1:
 * positions j in [op-omax, op-omin], content equal, most recent first */
static int cand_walk(ST *s, u32 op, u32 K, u32 omin, u32 omax, u32 *c, int ci) {
    int n = 0;
    u32 lo = op > omax ? op - omax : 0;
    if (op < omin) return 0;
    u32 hi = op - omin;   /* j <= hi */
    const u8 *bb = s->bb;
    /* overlap zone: j > op - K */
    for (u32 j = op; j-- > 0 && j + K > op && n < CBUF;) {
        if (j > hi) continue; if (j < lo) break;
        if (!s->allmode && !s->vis[j]) continue;
        u32 q = 0; while (q < K && bb[j + q] == bb[op + q]) q++;
        if (q == K) c[n++] = j;
    }
    chains_upto(s, op, ci);
    u32 h = keyh(s, op, ci), j = s->head[ci][h];
    const u32 *pv = s->prev[ci];
    if (ci == 0 && K == 2) {   /* exact key: every entry holds the 2 bytes */
        for (int w = 0; j != 0xffffffffu && w < WALK && n < CBUF; w++, j = pv[j]) {
            if (j < lo) break;
            if (j > hi || j + K > op) continue;
            c[n++] = j;
        }
        return n;
    }
    for (int w = 0; j != 0xffffffffu && w < WALK && n < CBUF; w++, j = pv[j]) {
        if (j < lo) break;
        if (j > hi || j + K > op) continue;
        u32 q = 0; while (q < K && bb[j + q] == bb[op + q]) q++;
        if (q == K) c[n++] = j;
    }
    return n;
}
/* sources for a match at op whose first byte is known: positions in the window holding it */
#ifndef Q1MAXOMIN
#define Q1MAXOMIN 99999
#endif
#ifndef WALK1
#define WALK1 32
#endif
#ifndef CB1
#define CB1 16
#endif
static int cand_walk1(ST *s, u32 op, u32 omin, u32 omax, u32 *c) {
    int n = 0;
    u32 lo = op > omax ? op - omax : 0;
    if (op < omin) return 0;
    u32 hi = op - omin;
    chains_upto(s, op, 3);
    u32 j = s->head[3][s->bb[op]];
    const u32 *pv = s->prev[3];
    for (int w = 0; j != 0xffffffffu && w < WALK1 && n < CB1; w++, j = pv[j]) {
        if (j < lo) break;
        if (j > hi) continue;
        c[n++] = j;
    }
    return n;
}
/* the candidates of K-1 bytes that also hold byte K-1 */
static int cand_filter(ST *s, u32 op, u32 K, u32 *c, int n) {
    const u8 *bb = s->bb + K - 1; u8 b = bb[op]; int m = 0, i = 0;
#ifdef __AVX2__
    /* (merged) 8 candidates at a time: gather their bytes, compare, left-pack the survivors (same order) */
    const __m256i bv = _mm256_set1_epi32(b), ff = _mm256_set1_epi32(255);
    for (; i + 8 <= n; i += 8) {
        __m256i jv = _mm256_loadu_si256((const __m256i *)(c + i));
        __m256i g = _mm256_and_si256(_mm256_i32gather_epi32((const int *)bb, jv, 1), ff);
        int msk = _mm256_movemask_ps(_mm256_castsi256_ps(_mm256_cmpeq_epi32(g, bv)));
        _mm256_storeu_si256((__m256i *)(c + m), _mm256_permutevar8x32_epi32(jv, _mm256_load_si256((const __m256i *)lp_tab[msk])));
        m += cm_popcount32((u32)msk);
    }
    if (i < n) {   /* the last 1..7, masked (c has 8 spare entries) */
        __m256i lm = _mm256_cmpgt_epi32(_mm256_set1_epi32(n - i), _mm256_setr_epi32(0, 1, 2, 3, 4, 5, 6, 7));
        __m256i jv = _mm256_and_si256(_mm256_loadu_si256((const __m256i *)(c + i)), lm);
        __m256i g = _mm256_and_si256(_mm256_i32gather_epi32((const int *)bb, jv, 1), ff);
        int msk = _mm256_movemask_ps(_mm256_castsi256_ps(_mm256_and_si256(_mm256_cmpeq_epi32(g, bv), lm)));
        _mm256_storeu_si256((__m256i *)(c + m), _mm256_permutevar8x32_epi32(jv, _mm256_load_si256((const __m256i *)lp_tab[msk])));
        m += cm_popcount32((u32)msk);
    }
    return m;
#endif
    for (; i < n; i++) { u32 j = c[i]; c[m] = j; m += bb[j] == b; }
    return m;
}

/* (hardening) decoder: a byte of the block, never past s->ocap */
#define OUTB(v) do { if (ow >= s->ocap) corrupt("block longer than its size"); out[ow++] = (u8)(v); } while (0)
static int ext_bytes(ST *s, ins_t *J, u8 *out, u32 *ow, int dec) {   /* returns z*255+fin */
    u32 z = 0;
    for (;;) {
        int v = code_tok(s, F_EXT, dec ? 0 : (z < J->z ? 0 : (int)J->fin), 8);
        if (dec) { if (*ow >= s->ocap) corrupt("block longer than its size"); out[(*ow)++] = (u8)v; }   /* bounds z: ocap <= MAXBLOCK */
        if (v) return (int)(z * 255u + (u32)v);
        z++;
    }
}
/* code one LZO block as symbols. enc: Lst/ni from parse_block, src = the
 * block's bytes. dec: writes the block's bytes to out. */
static u32 code_block(ST *s, ins_t *Lst, long ni, const u8 *src, u8 *out, u32 ulen, int partial) {
    int dec = s->ac.dec; u32 op = 0, ow = 0; int state = 0; long k = 0;
    if (partial) {   /* a truncated block: the number of complete instructions first */
        u32 n = 0;
        for (int i = 0; i < 3; i++) n |= (u32)code_tok(s, F_OESC, dec ? 0 : (int)((u32)ni >> (8 * i) & 255), 8) << (8 * i);
        ni = (long)n;
    }
    ins_t dummy; memset(&dummy, 0, sizeof dummy);
    if ((s->dpos & DMASK) + ulen + 16 > DSIZE) { s->dpos += DSIZE - (s->dpos & DMASK); s->mseen = s->dpos; s->mlen = 0; }   /* a block never wraps the ring */
    s->bstart = s->dpos; s->bb = s->d + (s->dpos & DMASK); chains_reset(s);
    s->lst = 0; s->prevtok = 0; s->exclv = 0; s->mtype = 0; s->sf1 = s->sf2 = 0;
#define LITS_OUT(cnt, pos) do { if (dec && (u64)op + (cnt) > ulen) corrupt("literals past the block"); for (u32 q_ = 0; q_ < (cnt); q_++) { int v_ = code_data(s, F_LIT, LITX && s->exclv ? 6 : 3, dec ? 0 : src[(pos) + q_]); visit(s, op); d_put(s, (u8)v_); op++; s->exclv = 0; if (dec) OUTB(v_); } } while (0)
    {
        ins_t *I = dec ? &dummy : &Lst[0];
        int b = code_tok(s, F_FIRST, dec ? 0 : (I->type == T_FIRSTLIT ? I->S : 0), 8);
        if (b > 17) {
            if (dec) OUTB(b);
            u32 t = (u32)b - 17; LITS_OUT(t, I->litpos);
            state = t < 4 ? (int)t : 4; s->lst = state; k = 1;
        }
    }
    for (;;) {
        if ((!dec || partial) && k >= ni) return ow;
        if (dec) AC_CHECK_END(s);
        ins_t *J = dec ? &dummy : &Lst[k];
        /* the class: literal run (state 0) or short match (other states), M2, M3, M4 (or the end) */
        int cls = 0;
        if (!dec) cls = J->type == T_LITRUN ? 0 : J->type == T_SHORT ? 1 : J->type == T_M2 ? 2 : J->type == T_M3 ? 3 : 4;
        s->mtype = 0;
        cls = code_tok(s, F_CLASS, cls <= 1 ? 0 : cls - 1, 2);
        cls = cls ? cls + 1 : state == 0 ? 0 : 1;
        if (cls == 0) {   /* literal run (only in state 0) */
            int S = code_tok(s, F_LRUN, dec ? 0 : J->S, 4);
            u32 n0 = (u32)S;
            if (dec) OUTB(S);
            if (S == 0) n0 = 15 + (u32)ext_bytes(s, J, out, &ow, dec);
            if (dec && (u64)op + n0 + 3 > ulen) corrupt("literals past the block");
            s->lenat[op] = 0;
            LITS_OUT(n0 + 3, J->litpos);
            state = 4; s->lst = 4; k++;
            continue;
        }
        u32 type = cls == 1 ? T_SHORT : cls == 2 ? T_M2 : cls == 3 ? T_M3 : T_M4;
        s->mtype = type;
        u32 tokpos = ow;
        if (dec) OUTB(0);   /* the token, filled in at the end */
        if (type == T_M4) {
            int e = code_tok(s, F_EOS, dec ? 0 : J->type == T_EOS, 1);
            if (e) {
                int S = code_tok(s, F_TOK0, dec ? 0 : J->S, 8);
                if (dec) out[tokpos] = (u8)S;
                if ((S & 7) == 0) ext_bytes(s, J, out, &ow, dec);
                int v = code_tok(s, F_LITS, dec ? 0 : J->eosv, 2);
                if (dec) { OUTB(v); OUTB(0); if (!partial && op != ulen) corrupt("block shorter than its size"); }
                return ow;
            }
        }
        u32 omin, omax, K;
        if (type == T_SHORT) { omin = state == 4 ? 2049 : 1; omax = omin + 1023; K = state == 4 ? 3 : 2; }
        else if (type == T_M2) { omin = 1; omax = 2048; K = 3; }
        else if (type == T_M3) { omin = 1; omax = 16384; K = 3; }
        else { omin = 16385; omax = 49151; K = 3; }
        int fS = state == 0 ? F_TOK0 : state == 4 ? F_TOK4 : F_TOK13;
        int S = 0; u32 len = 0, lits = 0;
        s->L = 0; s->sf1 = s->sf2 = 0;
        /* the length and the literal count; the token's free bits only */
#define CODE_LEN() do { \
            if (type == T_SHORT) { lits = (u32)code_lits(s, dec ? 0 : J->lits); S = (int)lits; len = K; } \
            else if (type == T_M2) { u32 a = (u32)code_tok(s, fS, dec ? 0 : (J->S >> 5) - 2, 3); lits = (u32)code_lits(s, dec ? 0 : J->lits); S = (int)((a + 2) << 5 | lits); len = a + 3; } \
            else if (type == T_M3) { u32 a = (u32)code_tok(s, fS, dec ? 0 : J->S & 31, 5); S = (int)(32 | a); len = a; if (!len) len = 31 + (u32)ext_bytes(s, J, out, &ow, dec); len += 2; } \
            else { u32 a = (u32)code_tok(s, fS, dec ? 0 : J->S & 7, 3); S = (int)(16 | a); len = a; if (!len) len = 7 + (u32)ext_bytes(s, J, out, &ow, dec); len += 2; } \
            s->L = len; \
            if (type == T_M3 || type == T_M4) lits = (u32)code_lits(s, dec ? 0 : J->lits); \
        } while (0)
        /* LZO1X-999 does not take the most recent source: the length first, then up to 8 bytes */
        if (s->allmode) { CODE_LEN(); K = len < 8 ? len : 8; }
        /* the match's first bytes, until one source is left, then the rank of its source */
        u32 src_j = dec ? 0 : op - J->off;
        u32 cand[CBUF + 8]; int nc = 0, nf = 0, trunc = 0; u32 q = 0;   /* (merged) +8: room for vector stores */
        while (q < K) {
            s->q = q; int tv = dec ? 0 : (int)bget(s, src_j + q);
            int v;
            if (q >= 2) v = code_cbyte(s, cand, nc, q, tv, -1);
#ifndef NOQ1
            else if (q == 1) {   /* the match model's byte, else the next bytes of the window's positions holding byte 0 */
                int mb;
                if (code_mbflag(s, F_MC, 2, tv, &mb)) { v = mb; s->c4 = s->c4 << 8 | (u32)mb; STAT(s->cnt[F_MC]++); }
                else if (omin <= Q1MAXOMIN && (nc = cand_walk1(s, op, omin, omax, cand)) > 0) v = code_cbyte(s, cand, nc, 1, tv, mb);
                else { v = code_tree(s, F_MC, 2 * 2 + (mb >= 0), tv); s->c4 = s->c4 << 8 | (u32)v; STAT(s->cnt[F_MC]++); }
            }
#endif
            else v = code_data(s, F_MC, 1 + (int)q, tv);
            d_put(s, (u8)v); q++;
            if (q >= 2) {
                if (q == 2) { nf = cand_walk(s, op, 2, omin, omax, cand, 0); trunc = nf == CBUF; }
                else if (!trunc) nf = cand_filter(s, op, q, cand, nf);
#ifdef NOFALLBACK
                else nf = cand_filter(s, op, q, cand, nf);
#else
                else { nf = cand_walk(s, op, q, omin, omax, cand, q >= 4 ? 2 : 1); trunc = nf == CBUF; }
#endif
                nc = nf < NCAND ? nf : NCAND;
                if (nc <= 1) break;
            }
        }
        s->K = q; s->ncand = (u32)nc;
        int r = NCAND;
        if (!dec) for (int i = 0; i < nc; i++) if (cand[i] == src_j) { r = i; break; }
        { int r0 = code_tok(s, F_RANK0, r == 0, 1); r = r0 ? 0 : 1 + code_tok(s, F_RANK, r - 1, 6); }
        u32 off;
        if (r < nc) off = op - cand[r];
        else {
            u32 e = dec ? 0 : J->off - omin;
            u32 elo = (u32)code_tok(s, F_OESC, (int)(e & 255), 8), ehi = (u32)code_tok(s, F_OESC, (int)(e >> 8), 8);
            off = omin + (elo | ehi << 8);
        }
        if (dec && (off == 0 || off > op)) corrupt("match before the block");
        if (!s->allmode) {
            /* what the source looked like: the next boundary after src+q, and the match that started there */
            u32 sj = op - off, f1 = 15;
            for (u32 i = 0; i < 15; i++) { u32 p = sj + q + i; if (p >= op) break; if (s->vis[p]) { f1 = i; break; } }
            u32 la = s->vis[sj] ? s->lenat[sj] : 0;
            s->sf1 = f1; s->sf2 = la == 0 ? (s->vis[sj] ? 1u : 0u) : la < 30 ? la : 30 + (la > 64);
            CODE_LEN();
        }
#undef CODE_LEN
        if (dec && ((u64)op + len > ulen || len < q)) corrupt("match past the block");
        visit(s, op); s->lenat[op] = (u16)(len > 65535 ? 65535 : len);
        {   /* the rest of the match, copied */
            u8 *dst = s->bb + op; const u8 *from = dst - off;
            for (u32 qq = q; qq < len; qq++) dst[qq] = from[qq];
            s->dpos += len - q;
            s->exclv = 1; s->excl = from[len];
        }
        op += len;
        if (dec) {
            if (type == T_SHORT) { u32 o = off - omin; out[tokpos] = (u8)(lits | (o & 3) << 2); OUTB(o >> 2); }
            else if (type == T_M2) { u32 o = off - 1; out[tokpos] = (u8)((u32)S | (o & 7) << 2); OUTB(o >> 3); }
            else if (type == T_M3) { u32 v = (off - 1) << 2 | lits; out[tokpos] = (u8)S; OUTB(v); OUTB(v >> 8); }
            else { u32 o = off - 16384; u32 v = (o & 16383) << 2 | lits; out[tokpos] = (u8)((u32)S | (o >> 14) << 3); OUTB(v); OUTB(v >> 8); }
        }
        s->prevtok = (u32)S; s->prevL = len;
        k++;
        if (lits) LITS_OUT(lits, J->litpos);
        state = (int)lits; s->lst = state;
    }
#undef LITS_OUT
}
#undef OUTB

/* ================= driver ================= */
static void driver(ST *s, IO *io, ins_t *Lst, u8 *tmp) {
    while (io->pos < io->n) {
        /* a member: magic */
        u64 mstart = io->pos; int ok = 1;
        for (int i = 0; i < 9; i++) { int v = RAWB(s, io, F_HDR, 4); if (v < 0) return; if (v != lzop_magic[i]) { ok = 0; break; } }
        if (!ok) goto trail;
        u32 flags = 0; int method = 0, hl;
        for (;;) {
            int v = RAWB(s, io, F_HDR, 4); if (v < 0) return;
            hl = hdr_need(io->buf + mstart, (int)(io->pos - mstart), &flags, &method);
            if (hl < 0 || io->pos - mstart > 400) goto trail;
            if (hl > 0 && (u64)hl == io->pos - mstart) break;
        }
        s->method = method; s->allmode = method == 3;
        for (;;) {
            u8 bh[24];
            for (int i = 0; i < 4; i++) { int v = RAWB(s, io, F_BLK, 5); if (v < 0) return; bh[i] = (u8)v; }
            u32 ulen = be32(bh);
            if (!ulen) break;
            for (int i = 4; i < 8; i++) { int v = RAWB(s, io, F_BLK, 5); if (v < 0) return; bh[i] = (u8)v; }
            u32 clen = be32(bh + 4);
            int k = 0; if (flags & 1) k++; if (flags & 0x100) k++; if (clen < ulen) { if (flags & 2) k++; if (flags & 0x200) k++; }
            for (int i = 0; i < 4 * k; i++) { int v = RAWB(s, io, F_BLK, 5); if (v < 0) return; }
            if (clen == 0 || clen > ulen || ulen > MAXBLOCK) goto trail;
            if (clen > io->n - io->pos) {   /* a truncated block: its complete instructions as symbols, the rest raw */
                u32 avail = (u32)(io->n - io->pos), used = 0; long ni = 0;
                if (clen == ulen) goto trail;
                if (!io->dec) ni = parse_block(io->buf + io->pos, avail, ulen, Lst, (long)MAXBLOCK, &used);
                int mode = code_tok(s, F_MODE, io->dec ? 0 : ni > 0, 1);
                if (!mode) goto trail;
                io_need(io, avail); memset(s->vis, 0, ulen); s->ocap = avail;
                if (io->dec) used = code_block(s, NULL, 0, NULL, io->buf + io->pos, ulen, 1);
                else code_block(s, Lst, ni, io->buf + io->pos, tmp, ulen, 1);
                io->pos += used;
                goto trail;
            }
            if (clen == ulen) {
                for (u32 i = 0; i < clen; i++) { int v = RAWB(s, io, F_STORED, 0); d_put(s, (u8)v); }
                continue;
            }
            /* LZO block: symbols if it parses and re-serializes exactly */
            long ni = -1;
            if (!io->dec) ni = parse_block(io->buf + io->pos, clen, ulen, Lst, (long)MAXBLOCK, NULL);
            int mode = code_tok(s, F_MODE, io->dec ? 0 : ni > 0, 1);
            if (!mode) { for (u32 i = 0; i < clen; i++) RAWB(s, io, F_RAW, 0); continue; }
            io_need(io, clen); memset(s->vis, 0, ulen); s->ocap = clen;
            if (io->dec) { if (code_block(s, NULL, 0, NULL, io->buf + io->pos, ulen, 0) != clen) corrupt("block shorter than its size"); }
            else code_block(s, Lst, ni, io->buf + io->pos, tmp, ulen, 0);
            io->pos += clen;
        }
        continue;
    trail:
        while (io->pos < io->n) RAWB(s, io, F_RAW, 0);
    }
}

/* ---- standalone program: none (the library's entry points are written by tools/cm/gen.py) */
