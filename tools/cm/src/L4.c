/* SPDX-License-Identifier: MIT (plzo; lzocm, our own code: see tools/cm/README.md) */
/* lzocm level 4 (b-l5lite, 2026-12-04): level 5's model made lighter.
 * Compared with L5: 16 context hashes for data instead of 32 (chosen by ablation: DSEL), 8 for the
 * match-continue flags (LCMASK), the is-match flags (ISMMASK) and the other flags (OMSK); a 100 MB
 * hash table (TBMB) instead of 500 MB; a fast path that codes the bits a small model is sure about
 * without the context mixing (FASTF, fkey, FN/FT); candidate lists for long matches kept between
 * calls (candidates_pc); a CRC-32C of the original after the length, checked by the decoder.
 * Compressed format: 8 bytes length (LE), 4 bytes CRC-32C (LE), the arithmetic-coded stream.
 *
 * lzocm v2 - prototype: an lzop file compressed as it is, byte for byte.
 * LZO1X blocks are coded as symbols: each match's offset is replaced by the
 * first bytes the match produces plus the rank of its source among earlier
 * positions holding those bytes. Blocks that do not re-serialize to their
 * exact bytes, and everything outside lzop blocks, are coded as raw bytes.
 * usage: lzocm c|d in out   |   lzocm s in   (costs per field)
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <immintrin.h>
/* ---- level 4 defaults (each can still be overridden with -D) ---- */
#ifndef NM
#define NM 16
#endif
#ifndef DSEL
#define DSEL 7, 24, 0, 2, 14, 8, 23, 19, 15, 9, 6, 13, 11, 18, 3, 5   /* the 16 of L5's 32 data contexts kept */
#endif
#ifndef DUSEM
#define DUSEM 0x18CEBEDu   /* the same set as a mask: only these hashes are computed */
#endif
#ifndef OMSK
#define OMSK 0xFF
#endif
#ifndef LCMASK
#define LCMASK 0x87AC
#endif
#ifndef ISMMASK
#define ISMMASK 0x7D14
#endif
#ifndef TBMB
#define TBMB 100
#endif
#ifndef FT
#define FT 1024
#endif
#ifndef FN
#define FN 16
#endif
#ifndef EXCTX
#define EXCTX 1
#endif
#ifndef EXAPM
#define EXAPM 1
#endif

typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;

/* ================= coding engine ================= */
/* (library) the read-only tables: computed once by this code (CM_TABGEN, tools/cm/gen.py tables),
 * used as constants (tab4.h): no libm, nothing written at run time */
#ifdef CM_TABGEN
static int squash_f(int d) { double x = d / 256.0; int p = (int)(4096.0 / (1.0 + exp(-x))); return p > 4095 ? 4095 : p < 1 ? 1 : p; }
static short stretch_t[4096 + 16], squash_t[4096];
static void init_tables(void) {
    for (int i = 0; i < 4096; i++) squash_t[i] = (short)squash_f(i - 2048);
    int pi = 0;
    for (int x = -2047; x <= 2047; x++) { int v = squash_f(x); for (int j = pi; j <= v; j++) stretch_t[j] = (short)x; pi = v + 1; }
    for (int j = pi; j < 4096; j++) stretch_t[j] = 2047;
}
#else
#include "tab4.h"
#endif
static inline int sq(int d) { if (d > 2047) d = 2047; if (d < -2047) d = -2047; return squash_t[d + 2048]; }
static inline int st(int p) { return stretch_t[p]; }

#ifdef CM_TABGEN
static int rectab[1024];
#endif
static inline void slot_upd(u32 *s, int y, int limit) {
    u32 v = *s; int n = v & 1023; int p = (int)(v >> 10);
    int d = (y ? (1 << 22) - 1 : 0) - p;
    p += (int)(((long long)d * rectab[n]) >> 16);
    if (n < limit) n++;
    *s = ((u32)p << 10) | (u32)n;
}
/* bit histories: a state is a pair (n0, n1) of recent counts, at most 30;
 * the opposite count is halved (+1) when above 2. 216 states, 0 = (0, 0). */
#define SLIM 30
#ifdef CM_TABGEN
static u8 nex[256 + 8][2], sdet[256], sprio[256]; static int sdet32[256]; static int sn0[256], sn1[256], nstates;
static int st_find(int a, int b) { for (int i = 0; i < nstates; i++) if (sn0[i] == a && sn1[i] == b) return i; return -1; }
static void init_states(void) {
    nstates = 1; sn0[0] = sn1[0] = 0;
    for (int i = 0; i < nstates; i++) {
        for (int y = 0; y < 2; y++) {
            int n0 = sn0[i], n1 = sn1[i];
            if (y) { n1 = n1 < SLIM ? n1 + 1 : SLIM; if (n0 > 2) n0 = n0 / 2 + 1; }
            else { n0 = n0 < SLIM ? n0 + 1 : SLIM; if (n1 > 2) n1 = n1 / 2 + 1; }
            int k = st_find(n0, n1);
            if (k < 0) { k = nstates++; sn0[k] = n0; sn1[k] = n1; }
            nex[i][y] = (u8)k;
        }
    }
    for (int i = 0; i < 256; i++) sprio[i] = (u8)(sn0[i] + sn1[i]);
    for (int i = 0; i < 256; i++) { sdet[i] = i < nstates && i && (sn0[i] == 0 || sn1[i] == 0); sdet32[i] = sdet[i] ? -1 : 0; }
}
static u32 sminit_t[256];   /* (library) a state map's initial slots (were computed in st_init, with doubles) */
static void init_lib(void) {   /* (library) what st_init computed */
    for (int k = 0; k < 256; k++) { double pp = (sn1[k] * 2 + 1.0) / (2.0 * (sn0[k] + sn1[k]) + 2); sminit_t[k] = (u32)(pp * ((1u << 22) - 1)) << 10; }
    for (int i = 0; i < 1024; i++) rectab[i] = 65536 / (i + 2);
}
#endif
static inline u32 hash2(u32 a, u32 b) { u32 h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u) * 0x85EBCA77u; h ^= h >> 15; h *= 0xC2B2AE3Du; return h ^ (h >> 13); }

#ifndef NM
#define NM 32
#endif
#ifndef ALLCTX
#define ALLCTX 1
#endif
#ifndef SBITS
#define SBITS 28
#endif
#ifndef CMBITS
#define CMBITS 22
#endif
#ifndef NMT
#define NMT 16
#endif
#ifndef SMLIM
#define SMLIM 1023
#endif
#ifndef MXLR
#define MXLR 8
#endif
#ifndef MFLR
#define MFLR 2
#endif
#ifndef APR
#define APR 7
#endif
#ifndef SKIPM
#define SKIPM 2
#endif
#ifndef M4F
#define M4F 1
#endif
#ifndef LAG
#define LAG 1
#endif
#ifndef VEC
#define VEC 1
#endif
#ifndef TBMB
#define TBMB 500
#endif
#ifndef ISMX
#define ISMX 1
#endif
#ifndef LCX
#define LCX 1
#endif
#ifndef IND46
#define IND46 1
#endif
#ifndef IPM
#define IPM 1
#endif
#ifndef HV
#define HV 2
#endif
#ifndef H13
#define H13 2
#endif
#ifndef H19
#define H19 2
#endif
#ifndef WAY4
#define WAY4 1
#endif
#ifndef ALW
#define ALW 1
#endif
#ifndef LF
#define LF 1
#endif
#ifndef N9
#define N9 1
#endif
#ifndef K4
#define K4 1
#endif
#ifndef NEWLEN
#define NEWLEN 1
#endif
#ifndef M5
#define M5 0
#endif
#ifndef MFSEL
#define MFSEL 1
#endif
#ifndef A2B
#define A2B 0
#endif
#ifndef A4
#define A4 0
#endif
#ifndef IN2
#define IN2 4
#endif
#ifndef SMF
#define SMF 1
#endif
#ifndef IPR
#define IPR 5
#endif
#ifndef IPMN
#define IPMN 1
#endif
#ifndef IPMC
#define IPMC 1
#endif
#if IPMC
#define XB (NM + 8)
#else
#define XB (NM + 16)
#endif
#define XD (XB + NM)
#ifndef NOXB
#define NOXB 0
#endif
#if NOXB   /* only the stretched predictions and the extras go to the mixers; the other inputs are written past XN */
#define XN ((NM + 8 + 7) & ~7)
#elif IN2 == 4
#define XN (((XD + NM) + 7) & ~7)
#else
#define XN (((XB + NM) + 7) & ~7)
#endif
typedef struct { int n; int *w; int x[8]; int sel; int pr; } mixer;
static void mx_init(cm_ctx *cmx, mixer *m, int n, int nsel) { m->n = n; m->w = malloc(sizeof(int) * (size_t)n * nsel + 64); for (int i = 0; i < n * nsel; i++) m->w[i] = (1 << 16) / 4; }
static inline int mx_dot(mixer *m) { int *w = m->w + m->sel * m->n; int d = 0; for (int i = 0; i < m->n; i++) d += m->x[i] * (w[i] >> 8); int dd = d >> 8; m->pr = sq(dd); return dd; }
static inline int dotx(const int *__restrict w, const int *__restrict x) { int d = 0; for (int i = 0; i < XN; i++) d += x[i] * (w[i] >> 8); return d >> 8; }
static inline void updx(int *__restrict w, const int *__restrict x, int err) { for (int i = 0; i < XN; i++) w[i] += (x[i] * err + 0x8000) >> 16; }
static inline int mxx_dot(mixer *m, const int *x) { int dd = dotx(m->w + m->sel * XN, x); m->pr = sq(dd); return dd; }
static inline void mxx_upd(mixer *m, const int *x, int y, int lr) { updx(m->w + m->sel * XN, x, ((y << 12) - m->pr) * lr); }
static inline void mx_upd(mixer *m, int y, int lr) { int err = ((y << 12) - m->pr) * lr; int *w = m->w + m->sel * m->n; for (int i = 0; i < m->n; i++) w[i] += (m->x[i] * err + 0x8000) >> 16; }


#ifdef __AVX2__
static inline int hsum8(__m256i v) { __m128i a = _mm_add_epi32(_mm256_castsi256_si128(v), _mm256_extracti128_si256(v, 1)); a = _mm_add_epi32(a, _mm_shuffle_epi32(a, 0x4E)); a = _mm_add_epi32(a, _mm_shuffle_epi32(a, 0xB1)); return _mm_cvtsi128_si32(a); }
static inline void dot4(const int *x, const int *w1, const int *w2, const int *w3, const int *w4, int *d) {
    __m256i a1 = _mm256_setzero_si256(), a2 = a1, a3 = a1, a4 = a1;
    for (int i = 0; i < XN; i += 8) {
        __m256i xv = _mm256_load_si256((const __m256i *)(x + i));
        a1 = _mm256_add_epi32(a1, _mm256_mullo_epi32(xv, _mm256_srai_epi32(_mm256_loadu_si256((const __m256i *)(w1 + i)), 8)));
        a2 = _mm256_add_epi32(a2, _mm256_mullo_epi32(xv, _mm256_srai_epi32(_mm256_loadu_si256((const __m256i *)(w2 + i)), 8)));
        a3 = _mm256_add_epi32(a3, _mm256_mullo_epi32(xv, _mm256_srai_epi32(_mm256_loadu_si256((const __m256i *)(w3 + i)), 8)));
        a4 = _mm256_add_epi32(a4, _mm256_mullo_epi32(xv, _mm256_srai_epi32(_mm256_loadu_si256((const __m256i *)(w4 + i)), 8)));
    }
    d[0] = hsum8(a1) >> 8; d[1] = hsum8(a2) >> 8; d[2] = hsum8(a3) >> 8; d[3] = hsum8(a4) >> 8;
}
static inline void upd4(const int *x, int *w1, int *w2, int *w3, int *w4, int e1, int e2, int e3, int e4) {
    __m256i E1 = _mm256_set1_epi32(e1), E2 = _mm256_set1_epi32(e2), E3 = _mm256_set1_epi32(e3), E4 = _mm256_set1_epi32(e4), R = _mm256_set1_epi32(0x8000);
    for (int i = 0; i < XN; i += 8) {
        __m256i xv = _mm256_load_si256((const __m256i *)(x + i));
#define U_(W, E) { __m256i wv = _mm256_loadu_si256((const __m256i *)(W + i)); wv = _mm256_add_epi32(wv, _mm256_srai_epi32(_mm256_add_epi32(_mm256_mullo_epi32(xv, E), R), 16)); _mm256_storeu_si256((__m256i *)(W + i), wv); }
        U_(w1, E1) U_(w2, E2) U_(w3, E3) U_(w4, E4)
#undef U_
    }
}
#else
/* (library) the portable fallbacks: the same int32 arithmetic as the AVX2 code (see cm_dotn) */
static inline void dot4(const int *x, const int *w1, const int *w2, const int *w3, const int *w4, int *d) {
    d[0] = cm_dotn(x, w1, XN); d[1] = cm_dotn(x, w2, XN); d[2] = cm_dotn(x, w3, XN); d[3] = cm_dotn(x, w4, XN);
}
static inline void upd4(const int *x, int *w1, int *w2, int *w3, int *w4, int e1, int e2, int e3, int e4) {
    cm_updn(x, w1, e1, XN); cm_updn(x, w2, e2, XN); cm_updn(x, w3, e3, XN); cm_updn(x, w4, e4, XN);
}
#endif
typedef struct { u16 *t; int idx; } apm;
static void apm_init(cm_ctx *cmx, apm *a, int n) { a->t = malloc(sizeof(u16) * n * 33); for (int i = 0; i < n; i++) for (int j = 0; j < 33; j++) a->t[i * 33 + j] = (u16)(sq((j - 16) * 128) * 16); }
static inline int apm_p(apm *a, int pr, int cx) { int s = st(pr) + 2048; int lo = s >> 7, w = s & 127; a->idx = cx * 33 + lo + (w >> 6);
    return (a->t[cx * 33 + lo] * (128 - w) + a->t[cx * 33 + lo + 1] * w) >> 11; }
static inline void apm_upd(apm *a, int y, int rate) { int g = (y << 16) + (y << rate) - y - y; a->t[a->idx] += (g - a->t[a->idx]) >> rate; }

/* (library) f: the call's context, whose output (encoding) or input (decoding) is the coded stream;
 * eofs: bytes the decoder read past the end of its input (was a static) */
typedef struct { u32 x1, x2, x; cm_ctx *f; int dec; u32 eofs; } coder;
/* damaged or hostile compressed input: the decoder stops here (never reads or writes out of bounds)
 * (library: the call returns PLZO_CM_E_CORRUPT; s is in scope wherever it is used) */
#define lz_corrupt(what) cm_fail(s->ac.f, PLZO_CM_E_CORRUPT)
/* bytes the decoder read past the end of its input: a valid stream needs at most 4 */
static __attribute__((noinline)) u32 ac_getc(coder *c) { int ch = cm_getc(c->f); if (ch != CM_EOF) return (u32)ch; if (++c->eofs > 64) cm_fail(c->f, PLZO_CM_E_CORRUPT); return 0; }
static void ac_init(coder *c, cm_ctx *f, int dec) { c->x1 = 0; c->x2 = 0xffffffff; c->x = 0; c->f = f; c->dec = dec; c->eofs = 0;
    if (dec) for (int i = 0; i < 4; i++) c->x = (c->x << 8) | ac_getc(c); }
static inline int ac_code(coder *c, int y, int p) {
    u32 xm = c->x1 + (u32)(((u64)(c->x2 - c->x1) * (u32)p) >> 12);
    if (c->dec) y = c->x <= xm;
    if (y) c->x2 = xm; else c->x1 = xm + 1;
    while (((c->x1 ^ c->x2) & 0xff000000) == 0) {
        if (!c->dec) cm_putc(c->f, (int)(c->x2 >> 24));
        else c->x = (c->x << 8) | ac_getc(c);
        c->x1 <<= 8; c->x2 = (c->x2 << 8) | 255;
    }
    return y;
}
static void ac_flush(coder *c) { cm_putc(c->f, (int)(c->x1 >> 24)); cm_putc(c->f, 255); cm_putc(c->f, 255); cm_putc(c->f, 255); }

/* ================= fields ================= */
enum { F_HDR, F_BLK, F_STORED, F_LIT, F_MC, F_FIRST, F_TOK0, F_TOK13, F_TOK4, F_EXT, F_LITS, F_EOS, F_RANK, F_OESC, F_MODE, F_RAW, F_CLASS, F_LRUN, F_RANK0, F_TSTOP, F_LCONT, F_TYPEX, F_L4, F_ISM, NF };
static const char *fname[NF] = { "header", "blockhdr", "stored", "literal", "matchbyte", "first", "tok st0", "tok st1-3", "tok st4",
                                 "extlen", "lits", "eos", "rank", "off esc", "mode", "raw", "class", "litrun", "rank0", "tstop", "lcont", "typex", "len>=4", "ismatch" };
static int isdata(int f) { return f == F_STORED || f == F_LIT || f == F_MC; }

/* ================= shared state ================= */
#define DBITS 24
#define DSIZE (1u << DBITS)
#define DMASK (DSIZE - 1)
#ifndef MTBITS
#define MTBITS 22
#endif
#ifndef MT2B
#define MT2B 20
#endif
#ifndef I3B
#define I3B 20
#endif
#ifndef I46B
#define I46B 22
#endif
#define MAXBLOCK (8u << 20)
#define NCAND 63
#ifndef WALK
#define WALK 4096
#endif
#ifndef PCACHE
#define PCACHE 1
#endif
#ifndef EXWALK
#define EXWALK 64
#endif
#define HB 16

typedef struct {
    /* coder */
    coder ac; int dec;
    u32 cmbits; int mb2v; u32 *small; u8 *tt, *tt2; u64 nbk2; u64 smask, nbk; u8 *t[NM]; u32 *sm[NM]; u32 tmask; u32 h[NM]; u32 idx[NM];
    mixer mx1, mx2, mx3, mx4, mx5, mf; apm a1, a2, a3, a4, a5;
    int x[XD + NM + 16] __attribute__((aligned(64)));
    int field, c0, pr, mb, cb; u32 c4, cn;
    u64 cnt[NF];
    /* decoded history */
    u8 *d; u64 dpos, bstart;
    u32 *mt; u64 mptr, mseen; u32 mlen;
    u32 *mt2; u64 mptr2; u32 mlen2; int mb2;
    /* lzo state, for contexts */
    int lst, method, allmode; u32 prevtok, prevtok2, lastoff, lastlits, tk, q, L, K, ncand, mtype;
    int exclv; u8 excl; u32 mend; int exn, exm; u8 exs[32]; u8 exl[32]; u32 exw; u32 *vcnt; u32 nvis; u16 exsm[2][16 * 8 * 4]; int exc[2]; u8 ipb[6]; u16 ipm[6][8 * 64 * 2]; int ipc[6];
    /* block chains */
    u8 *vis; u16 *lenat; u32 *head[3], *prev[3]; u32 ins[3];
    u32 sf1, sf2, prevL, pclass, srcok, word; u32 lx, lsj, lop, lulen, loff, lun, gn, gchk, gnext, m4f; u8 *lbuf;
    u64 f1[256][4]; u8 ind1[256]; u8 ind2[65536]; u32 wprev; u64 nlp; u16 ind1b[256]; u16 ind2b[65536]; u8 ind3[1 << I3B]; u8 *ind4, *ind6; u32 f1ins; u32 *pcl; u8 *pcv; u32 pcn, pcop, pck, pcw, pcj, ovn; u8 ovv[64]; int pcok, pcfull, pcend; int alon, alc, aln, alq; u8 alb[NCAND + 1]; u16 alw[NCAND + 1]; u32 altr[512]; u32 algen, alstamp[256]; u8 alpos[256]; struct fent *fst; u64 nfast, nfull; u8 *fct; u32 fcb;
} ST;

static inline u8 dback(ST *s, u32 k) { return k <= s->dpos ? s->d[(s->dpos - k) & DMASK] : 0; }

static void mm_update(ST *s) {   /* decoded match model */
    while (s->mseen < s->dpos) {
        u8 c = s->d[s->mseen & DMASK]; s->mseen++;
        if (s->mlen > 0 && s->d[s->mptr & DMASK] == c) { s->mlen++; s->mptr++; } else s->mlen = 0;
        if (s->mseen >= 6) {
            u32 h = 0; for (u32 k = 1; k <= 6; k++) h = h * 0x2F0B3D1 + s->d[(s->mseen - k) & DMASK];
            h = (h * 0x9E3779B1u) >> (32 - MTBITS);
            if (s->mlen == 0) { u32 c2 = s->mt[h]; if (c2 && s->mseen - c2 < DSIZE - 64) { s->mptr = c2; s->mlen = 1; } }
            s->mt[h] = (u32)s->mseen;
        }
        if (s->mlen2 > 0 && s->d[s->mptr2 & DMASK] == c) { s->mlen2++; s->mptr2++; } else s->mlen2 = 0;
        if (s->mseen >= 4) {
            u32 h = (u32)s->d[(s->mseen - 1) & DMASK] | (u32)s->d[(s->mseen - 2) & DMASK] << 8 | (u32)s->d[(s->mseen - 3) & DMASK] << 16 | (u32)s->d[(s->mseen - 4) & DMASK] << 24;
            h = (h * 0x9E3779B1u) >> (32 - MT2B);
            if (s->mlen2 == 0) { u32 c2 = s->mt2[h]; if (c2 && s->mseen - c2 < DSIZE - 64) { s->mptr2 = c2; s->mlen2 = 1; } }
            s->mt2[h] = (u32)s->mseen;
        }
    }
}
static inline void d_put(ST *s, u8 c) { u32 d1 = s->dpos ? s->d[(s->dpos - 1) & DMASK] : 0, d2 = s->dpos > 1 ? s->d[(s->dpos - 2) & DMASK] : 0; s->ind1[d1] = c; s->ind2[d2 << 8 | d1] = c; s->ind1b[d1] = (u16)(s->ind1b[d1] << 8 | c); s->ind2b[d2 << 8 | d1] = (u16)(s->ind2b[d2 << 8 | d1] << 8 | c); { u32 d3 = s->dpos > 2 ? s->d[(s->dpos - 3) & DMASK] : 0; s->ind3[((d3 << 16 | d2 << 8 | d1) * 0x9E3779B1u) >> (32 - I3B)] = c; if (s->dpos >= 6) { u32 d4 = s->d[(s->dpos - 4) & DMASK], d5 = s->d[(s->dpos - 5) & DMASK], d6 = s->d[(s->dpos - 6) & DMASK]; u32 k4 = d1 | d2 << 8 | d3 << 16 | d4 << 24; s->ind4[(k4 * 0x9E3779B1u) >> (32 - I46B)] = c; s->ind6[(hash2(k4, d5 | d6 << 8)) >> (32 - I46B)] = c; } } s->d[s->dpos & DMASK] = c; s->dpos++; if (c == 10) s->nlp = s->dpos; u32 l = c | 32u; if (l >= 'a' && l <= 'z') s->word = s->word * 0x2C9277B5u + l; else { if (s->word) s->wprev = s->word; s->word = 0; } 
}

#ifndef ISMMASK
#define ISMMASK 0xffff
#endif
#ifndef LCMASK
#define LCMASK 0xffff
#endif
#ifndef DUSEM
#define DUSEM 0xffffffffu
#endif
#ifndef DSEL
#define DSEL 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31
#endif
#ifndef MSEL
#define MSEL DSEL
#endif
#ifndef NMC
#define NMC NM
#endif
static const int dsel[] = { DSEL }, msel[] = { MSEL };
static void set_ctx(ST *s) {
    int f = s->field; u32 F = (u32)f << 24;
    mm_update(s);
    if (isdata(f)) {
        u32 hh[32];
        u32 d1 = dback(s, 1), d2 = dback(s, 2), d3 = dback(s, 3), d4 = dback(s, 4), d5 = dback(s, 5), d6 = dback(s, 6);
        u32 o2 = d1 | d2 << 8, o3 = o2 | d3 << 16, o4 = o3 | d4 << 24;
        int mb = s->mlen > 0 ? s->d[s->mptr & DMASK] : -1; s->mb2v = s->mlen2 > 0 ? s->d[s->mptr2 & DMASK] : -1;
        u32 g = f == F_MC ? 1u + (s->q > 3 ? 3 : s->q) : f == F_LIT ? 5u : 0u;     /* data group */
#if HV
        if (DUSEM >> 0 & 1) hh[0] = hash2(0, d3 | d4 << 8 | g << 16);
        if (DUSEM >> 1 & 1) hh[1] = hash2(1, d2 | d3 << 8 | d4 << 16 | (u32)g << 24);
#else
        if (DUSEM >> 0 & 1) hh[0] = hash2(0, g);
        if (DUSEM >> 1 & 1) hh[1] = hash2(1, d1 | g << 8);
#endif
        if (DUSEM >> 2 & 1) hh[2] = hash2(2, o2);
        if (DUSEM >> 3 & 1) hh[3] = hash2(3, o3);
        if (DUSEM >> 4 & 1) hh[4] = hash2(4, o4);
        if (DUSEM >> 5 & 1) hh[5] = hash2(5, hash2(o4, d5 | d6 << 8));
        u32 h7 = 0; for (u32 k = 1; k <= 8; k++) h7 = h7 * 0x2F0B3D + dback(s, k);
        if (DUSEM >> 6 & 1) hh[6] = hash2(6, h7);
        if (DUSEM >> 7 & 1) hh[7] = hash2(7, s->word);
        u32 e0 = s->exn ? 256u + s->exs[0] : 0u, el0 = s->exn ? s->exl[0] : 0u;
#if EXCTX
        if (DUSEM >> 8 & 1) hh[8] = hash2(8, g << 16 | e0 | el0 << 9 | (u32)(s->exn > 3 ? 3 : s->exn) << 13);
        if (DUSEM >> 9 & 1) hh[9] = hash2(9, e0 | d1 << 9 | g << 17);
#else
        u32 ev = s->exm ? 256u + s->excl : 0u; (void)el0; (void)e0;
        if (DUSEM >> 8 & 1) hh[8] = hash2(8, g << 16 | ev);
        if (DUSEM >> 9 & 1) hh[9] = hash2(9, ev | d1 << 9 | g << 17);
#endif
        if (DUSEM >> 10 & 1) hh[10] = hash2(10, (mb < 0 ? 0u : 256u + (u32)mb) | (s->mlen > 15 ? 15u : s->mlen) << 9 | (f == F_LIT ? s->m4f : 0) << 13);
#if HV == 1
        { u32 col = s->dpos - s->nlp; col = col > 63 ? 63 : col; if (DUSEM >> 11 & 1) hh[11] = hash2(11, g << 16 | col << 8 | d1); }
#elif HV == 2
        if (DUSEM >> 11 & 1) hh[11] = hash2(11, hash2(dback(s, 5) | dback(s, 6) << 8 | dback(s, 7) << 16 | (u32)dback(s, 8) << 24, g));
#elif HV == 3
        { u32 col = s->dpos - s->nlp; col = col > 63 ? 63 : col; if (DUSEM >> 11 & 1) hh[11] = hash2(11, g << 16 | col << 8 | (u32)s->d[(s->nlp + col - 0) & DMASK] * 0 | d1); }
#else
        if (DUSEM >> 11 & 1) hh[11] = hash2(11, g << 16 | (u32)(f == F_MC ? (s->L > 15 ? 15 : s->L) << 4 | s->mtype : 0) << 8 | d1);
#endif
        if (DUSEM >> 12 & 1) { if (f == F_MC) hh[12] = hash2(12, (s->cb < 0 ? 0u : 256u + (u32)s->cb) | (s->cn > 3 ? 3 : s->cn) << 9 | s->q << 11 | (u32)s->allmode << 15);
        else hh[12] = hash2(12, (mb < 0 ? 0u : 256u + (u32)mb) | d1 << 9 | g << 17); }
#if H13 == 1
        if (DUSEM >> 13 & 1) hh[13] = hash2(13, d4 | dback(s, 8) << 8 | g << 16);
#elif H13 == 2
        if (DUSEM >> 13 & 1) hh[13] = hash2(13, (o4 & 0xF0F0F0F0u) ^ g);
#elif H13 == 3
        if (DUSEM >> 13 & 1) hh[13] = hash2(13, d5 | d6 << 8 | g << 16);
#elif H13 == 4
        { u32 col = s->dpos - s->nlp; col = col > 63 ? 63 : col; if (DUSEM >> 13 & 1) hh[13] = hash2(13, g << 16 | col << 8 | d1); }
#else
        if (DUSEM >> 13 & 1) hh[13] = hash2(13, o2 | g << 16 | (u32)s->lst << 20);
#endif
        if (DUSEM >> 14 & 1) hh[14] = hash2(14, d2 | d3 << 8 | g << 16);
        if (DUSEM >> 15 & 1) hh[15] = hash2(15, d1 | d3 << 8 | d4 << 16);
#if 1
        if (DUSEM >> 16 & 1) hh[16] = hash2(16, d2 | d4 << 8 | g << 16);
        if (DUSEM >> 17 & 1) hh[17] = hash2(17, hash2(s->word, s->wprev) + g);
        if (DUSEM >> 18 & 1) hh[18] = hash2(18, d1 | (u32)s->ind1[d1] << 8 | (u32)s->ind2[o2 & 0xffff] << 16 | (u32)g << 24);
#if H19 == 0
        { u32 h12 = h7; for (u32 k = 9; k <= 12; k++) h12 = h12 * 0x2F0B3D + dback(s, k); if (DUSEM >> 19 & 1) hh[19] = hash2(19, h12 + g); }
#elif H19 == 1
        if (DUSEM >> 19 & 1) hh[19] = hash2(19, hash2(o3, (u32)s->ind3[((o3) * 0x9E3779B1u) >> (32 - I3B)] | (u32)s->ind2[o2 & 0xffff] << 8 | g << 16));
#elif H19 == 2
        if (DUSEM >> 19 & 1) hh[19] = hash2(19, d1 | (u32)s->ind1b[d1] << 8 | (u32)g << 24);
#elif H19 == 3
        if (DUSEM >> 19 & 1) hh[19] = hash2(19, hash2(o2, (u32)s->ind2b[o2 & 0xffff] | g << 16));
#endif
#endif
#if 1
        if (DUSEM >> 20 & 1) hh[20] = hash2(20, hash2(o2, (u32)s->ind2b[o2 & 0xffff] | g << 16));
        if (DUSEM >> 21 & 1) hh[21] = hash2(21, hash2(o3, (u32)s->ind3[((o3) * 0x9E3779B1u) >> (32 - I3B)] | (u32)s->ind2[o2 & 0xffff] << 8 | g << 16));
        { u32 col = s->dpos - s->nlp; col = col > 63 ? 63 : col; if (DUSEM >> 22 & 1) hh[22] = hash2(22, g << 16 | col << 8 | d1); }
#if IND46
        if (DUSEM >> 23 & 1) hh[23] = hash2(23, d1 | (u32)s->ind4[(o4 * 0x9E3779B1u) >> (32 - I46B)] << 8 | (u32)s->ind6[hash2(o4, d5 | d6 << 8) >> (32 - I46B)] << 16 | (u32)g << 24);
#else
        if (DUSEM >> 23 & 1) hh[23] = hash2(23, hash2(o4, d5 | g << 8));
#endif
#endif
#if 1
        if (DUSEM >> 24 & 1) hh[24] = hash2(24, (u32)(s->dpos & 3) | d1 << 2 | d2 << 10 | g << 18);
        if (DUSEM >> 25 & 1) hh[25] = hash2(25, (mb < 0 ? 0u : 256u + (u32)mb) | (u32)(s->mb2v + 1) << 9 | (s->mlen > 7 ? 7u : s->mlen) << 18 | g << 21);
        if (DUSEM >> 26 & 1) hh[26] = hash2(26, (o3 & 0xFCFCFFu) | (u32)g << 24);
        if (DUSEM >> 27 & 1) hh[27] = hash2(27, dback(s, 6) | dback(s, 7) << 8 | dback(s, 8) << 16 | (u32)g << 24);
#endif
#if 1
        if (DUSEM >> 28 & 1) hh[28] = hash2(28, d1 | d4 << 8 | g << 16);
        if (DUSEM >> 29 & 1) hh[29] = hash2(29, d1 | d3 << 8 | g << 16);
        { u32 col = s->dpos - s->nlp; col = col > 255 ? 255 : col; if (DUSEM >> 30 & 1) hh[30] = hash2(30, hash2(s->word, col | g << 8)); }
        if (DUSEM >> 31 & 1) hh[31] = hash2(31, d2 | d3 << 8 | d5 << 16 | (u32)g << 24);
#endif
        { const int *sel = f == F_MC ? msel : dsel; int n = f == F_MC ? NMC : NM; for (int i = 0; i < n; i++) s->h[i] = hh[sel[i]]; }
        s->ipb[0] = s->ind1[d1]; s->ipb[1] = s->ind2[o2 & 0xffff]; s->ipb[2] = s->ind3[(o3 * 0x9E3779B1u) >> (32 - I3B)];
        s->ipb[3] = s->ind4[(o4 * 0x9E3779B1u) >> (32 - I46B)]; s->ipb[4] = s->ind6[hash2(o4, d5 | d6 << 8) >> (32 - I46B)]; s->ipb[5] = (u8)(s->ind1b[d1] >> 8);
        s->mb = mb; s->mb2 = s->mlen2 > 0 ? s->d[s->mptr2 & DMASK] : -1;
        return;
    }
    if (f == F_ISM) {
        u32 n = s->gn, nb = n < 4 ? n : n < 8 ? 4 : n < 16 ? 5 : n < 64 ? 6 : 7, n3 = n > 3 ? 3 : n;
        u32 d1 = dback(s, 1), d2 = dback(s, 2), d3 = dback(s, 3), d4 = dback(s, 4);
        u32 o2 = d1 | d2 << 8, o3 = o2 | d3 << 16, o4 = o3 | d4 << 24;
        u32 ml = s->mlen > 15 ? 15 : s->mlen, ml2 = s->mlen2 > 15 ? 15 : s->mlen2;
        u32 pl = s->prevL > 15 ? 15 : s->prevL, lo = 0; while (lo < 16 && (1u << lo) < s->lastoff) lo++;
        u32 h7 = 0; for (u32 k = 1; k <= 8; k++) h7 = h7 * 0x2F0B3D + dback(s, k);
        u32 ll = s->lastlits > 15 ? 15 : s->lastlits;
        if (ISMMASK >> 0 & 1) s->h[0] = hash2(60, F | nb | (u32)s->allmode << 3 | pl << 4);
        if (ISMMASK >> 1 & 1) s->h[1] = hash2(61, F | d1 | nb << 8);
        if (ISMMASK >> 2 & 1) s->h[2] = hash2(62, F | o2 | n3 << 16);
        if (ISMMASK >> 3 & 1) s->h[3] = hash2(63, hash2(o3, n3 | (u32)s->allmode << 2));
        if (ISMMASK >> 4 & 1) s->h[4] = hash2(64, hash2(o4, (u32)s->allmode));
        if (ISMMASK >> 5 & 1) s->h[5] = hash2(65, hash2(o4 ^ 0x5bd1e995u, dback(s, 5) | dback(s, 6) << 8));
        if (ISMMASK >> 6 & 1) s->h[6] = hash2(66, hash2(s->word, n3));
        if (ISMMASK >> 7 & 1) s->h[7] = hash2(67, F | ml | ml2 << 4 | nb << 8 | s->m4f << 12);
        s->h[13] ^= hash2(76, s->m4f);
        if (ISMMASK >> 8 & 1) s->h[8] = hash2(68, F | lo | pl << 5 | nb << 9);
        if (ISMMASK >> 9 & 1) s->h[9] = hash2(69, F | (s->sf2 > 31 ? 31 : s->sf2) | s->pclass << 6 | nb << 8 | (u32)s->allmode << 11);
        if (ISMMASK >> 10 & 1) s->h[10] = hash2(70, F | d1 | d2 << 8 | pl << 16);
        if (ISMMASK >> 11 & 1) s->h[11] = hash2(71, hash2(h7, n3));
        if (ISMMASK >> 12 & 1) s->h[12] = hash2(72, F | ll | nb << 4 | pl << 8);
        if (ISMMASK >> 13 & 1) s->h[13] = hash2(73, F | (u32)(s->dpos & 15) | d1 << 4 | n3 << 12);
        if (ISMMASK >> 14 & 1) s->h[14] = hash2(74, F | nb | d1 << 3 | s->mtype << 11);
        if (ISMMASK >> 15 & 1) s->h[15] = hash2(75, F | nb | pl << 3 | (s->prevtok2 & 0xff) << 8);
#if ISMX
        { u32 m4 = s->m4f, mbv = s->mlen > 0 ? 256u + s->d[s->mptr & DMASK] : s->mlen2 > 0 ? 512u + s->d[s->mptr2 & DMASK] : 0u;
          if (ISMMASK >> 0 & 1) s->h[0] = hash2(80, F | m4 | d1 << 3 | n3 << 11);
          if (ISMMASK >> 1 & 1) s->h[1] = hash2(81, hash2(o2, m4 | n3 << 3));
          if (ISMMASK >> 9 & 1) s->h[9] = hash2(82, F | m4 | ml << 3 | ml2 << 7 | lo << 11);
          if (ISMMASK >> 14 & 1) s->h[14] = hash2(83, F | mbv | m4 << 10 | n3 << 13);
          if (ISMMASK >> 15 & 1) s->h[15] = hash2(84, hash2(s->word, m4 | (u32)s->allmode << 3)); }
#endif
        if ((SKIPM & 2) && !s->gchk) for (int i = 0; i < 16; i++) s->h[i] ^= 0x5bd1e995u * (u32)(i + 1);
        s->mb = -1;
        return;
    }
    if (f == F_LCONT) {
        u32 X = s->lx, i = s->L, ib = i < 12 ? i : i < 16 ? 12 : i < 32 ? 13 : i < 64 ? 14 : 15;
        u32 d1 = dback(s, 1), d2 = dback(s, 2), d3 = dback(s, 3), d4 = dback(s, 4);
        u32 o2 = d1 | d2 << 8, o3 = o2 | d3 << 16, o4 = o3 | d4 << 24;
        u32 sj = s->lsj, sv = s->vis[sj], nb = 15;
        for (u32 t = 1; t < 15; t++) { if (sj + t >= s->lop + i) break; if (s->vis[sj + t]) { nb = t; break; } }
        u32 la = sv ? s->lenat[sj] : 0; la = la > 15 ? 15 : la;
        int mbx = s->mlen > 0 ? (s->d[s->mptr & DMASK] == X ? 1 : 2) : 0, mbx2 = s->mlen2 > 0 ? (s->d[s->mptr2 & DMASK] == X ? 1 : 2) : 0;
        u32 ml = s->mlen > 15 ? 15 : s->mlen, ml2 = s->mlen2 > 15 ? 15 : s->mlen2;
        u32 ob = 0; while (ob < 16 && (1u << ob) < s->loff) ob++;
        u32 nearend = s->lulen - (s->lop + i) < 16 ? s->lulen - (s->lop + i) : 16;
        u32 h7 = 0; for (u32 k = 1; k <= 8; k++) h7 = h7 * 0x2F0B3D + dback(s, k);
        u32 un = s->lun | (u32)s->allmode << 2 | (s->ncand > 7 ? 7 : s->ncand) << 3;
        if (LCMASK >> 0 & 1) s->h[0] = hash2(40, F | ib | sv << 4 | nb << 6 | (u32)(s->sf2 > 15 ? 15 : s->sf2) << 10 | un << 16);
        if (LCMASK >> 1 & 1) s->h[1] = hash2(41, F | X | ib << 8 | un << 12);
        if (LCMASK >> 2 & 1) s->h[2] = hash2(42, F | X | d1 << 8);
        if (LCMASK >> 3 & 1) s->h[3] = hash2(43, F | X | o2 << 8);
        if (LCMASK >> 4 & 1) s->h[4] = hash2(44, hash2(X, o3));
        if (LCMASK >> 5 & 1) s->h[5] = hash2(45, hash2(X ^ hash2(o4, d1), dback(s, 5) | dback(s, 6) << 8));
        if (LCMASK >> 6 & 1) s->h[6] = hash2(46, F | X | sv << 8 | nb << 10 | la << 14 | (ib > 7 ? 7 : ib) << 18);
        if (LCMASK >> 7 & 1) s->h[7] = hash2(47, hash2(X, s->word));
        if (LCMASK >> 8 & 1) s->h[8] = hash2(48, F | (u32)mbx | (u32)mbx2 << 2 | ml << 4 | ml2 << 8 | (ib > 7 ? 7 : ib) << 12 | un << 15);
        if (LCMASK >> 9 & 1) s->h[9] = hash2(49, F | ib | (u32)(s->sf2 > 31 ? 31 : s->sf2) << 4 | (s->prevL > 15 ? 15 : s->prevL) << 9 | s->sf1 << 13);
        if (LCMASK >> 10 & 1) s->h[10] = hash2(50, hash2(X, h7));
        if (LCMASK >> 11 & 1) s->h[11] = hash2(51, F | ib | (u32)s->lst << 4 | ob << 8 | (u32)mbx << 13);
        if (LCMASK >> 12 & 1) s->h[12] = hash2(52, F | X | ob << 8 | ib << 13);
#if LAG
        u32 a1 = s->ind1[d1] == X, a2 = s->ind2[o2 & 0xffff] == X, a3 = s->ind3[(o3 * 0x9E3779B1u) >> (32 - I3B)] == X, a1b = (s->ind1b[d1] >> 8) == X, a2b = (s->ind2b[o2 & 0xffff] >> 8) == X;
        u32 ag = a1 | a2 << 1 | a3 << 2 | a1b << 3 | a2b << 4;
#if IND46
        u32 a4 = s->ind4[(o4 * 0x9E3779B1u) >> (32 - I46B)] == X, a6 = s->ind6[hash2(o4, dback(s, 5) | dback(s, 6) << 8) >> (32 - I46B)] == X;
        ag |= a4 << 5 | a6 << 6;
#endif
        if (LCMASK >> 6 & 1) s->h[6] = hash2(46, F | ag | (ib > 7 ? 7 : ib) << 7 | (u32)mbx << 10 | (u32)s->allmode << 12);
        if (LCMASK >> 13 & 1) s->h[13] = hash2(53, F | a2 | a3 << 1 | (u32)mbx << 2 | (u32)mbx2 << 4 | ml << 6 | ob << 10);
        if (LCMASK >> 14 & 1) s->h[14] = hash2(54, F | X | ag << 8 | (u32)mbx << 15);
        if (LCMASK >> 4 & 1) s->h[4] = hash2(44, F | ob | ib << 5 | a2 << 9 | a3 << 10 | sv << 11 | (u32)s->allmode << 14);
#if LCX
        if (LCMASK >> 0 & 1) s->h[0] = hash2(40, F | X | ag << 8 | (ib > 7 ? 7 : ib) << 13);
        if (LCMASK >> 3 & 1) s->h[3] = hash2(43, hash2(X | o2 << 8, ag | (u32)mbx << 5));
        if (LCMASK >> 9 & 1) s->h[9] = hash2(49, F | ob | ib << 5 | (u32)(s->sf2 > 31 ? 31 : s->sf2) << 9 | (ag & 7) << 14 | un << 17);
#endif
        (void)nearend; (void)la;
#else
        if (LCMASK >> 13 & 1) s->h[13] = hash2(53, F | nearend | ib << 5 | sv << 9);
        if (LCMASK >> 14 & 1) s->h[14] = hash2(54, F | X | d2 << 8 | d3 << 16);
#endif
        if (LCMASK >> 15 & 1) s->h[15] = hash2(55, F | X | sv << 8 | nb << 10 | d1 << 14);
        s->mb = -1;
        return;
    }
    {
        u32 pt = s->prevtok, pt2 = s->prevtok2, lo = s->lastoff;
        u32 d1 = dback(s, 1), d2 = dback(s, 2);
        u32 Lb = s->L > 15 ? 15 : s->L, nc = s->ncand;
        u32 ml = s->mlen > 7 ? 7 : s->mlen;
        u32 mt = s->mtype, f1 = s->sf1, f2 = s->sf2, pl = s->prevL > 15 ? 15 : s->prevL;
        s->h[0] = hash2(20, F | mt);
        s->h[1] = hash2(21, F | (u32)s->lst << 8 | mt << 12 | (u32)s->method << 16);
        s->h[2] = hash2(22, F | pt << 8 | (u32)s->lst << 16 | mt << 20);
        s->h[3] = hash2(23, F | (s->c4 & 0xffff));
        s->h[4] = hash2(24, F | mt << 4 | f1 << 8 | f2 << 16);
        s->h[5] = hash2(25, F | mt << 4 | f2 << 8 | pl << 16);
        s->h[6] = hash2(26, F | d1 << 8 | d2 | mt << 20);
        s->h[7] = hash2(27, F | pt << 8 | pt2);
        s->h[8] = hash2(28, F | nc << 8 | s->K << 12 | Lb << 16 | mt << 20);
        s->h[9] = hash2(29, F | nc << 8 | mt << 12 | (u32)s->allmode << 16 | ml << 17);
        s->h[10] = hash2(30, F | (u32)s->lst << 8 | ml << 12 | mt << 16 | f1 << 20);
        s->h[11] = hash2(31, F | s->lastlits << 8 | (s->c4 & 0xff) << 12 | s->pclass << 20);
        s->h[12] = hash2(32, F | s->q << 8 | s->tk << 16 | f1 << 24);
        s->h[13] = hash2(33, F | (lo & 0xffff) << 8 | mt);
        s->h[14] = hash2(34, F | mt << 4 | (u32)s->lst << 8 | s->prevL << 12 | s->lastlits << 20);
        s->h[15] = hash2(35, F | mt << 4 | d1 << 8 | (s->c4 & 0xff) << 16);
        s->mb = -1;
    }
}

#ifdef CM_TABGEN
static u32 fmask[NF]; static int fperm[NF][NM], fnm[NF];
#endif
#ifndef FTMB
#define FTMB 0
#endif
#ifndef OMSK
#define OMSK 0xffff
#endif
#ifndef DMSK
#define DMSK 0xffffffffu
#endif
#ifdef CM_TABGEN
static void init_fmask(void) { for (int f = 0; f < NF; f++) fmask[f] = isdata(f) ? (u32)(DMSK & (NM >= 32 ? 0xffffffffull : ((1ull << NM) - 1))) : OMSK; fmask[F_MC] = (u32)(NMC >= 32 ? 0xffffffffull : ((1ull << NMC) - 1)); fmask[F_LCONT] = LCMASK; fmask[F_ISM] = ISMMASK;
    for (int f = 0; f < NF; f++) { fnm[f] = 0; for (int i = 0; i < NM; i++) if (fmask[f] >> i & 1) fperm[f][fnm[f]++] = i; } }
#endif
/* ===== the fast path: bits a small model is sure about skip the context mixing ===== */
#ifndef FASTF
#define FASTF ((1u << F_MC) | (1u << F_LIT) | (1u << F_LCONT) | (1u << F_CLASS) | (1u << F_RANK0) | (1u << F_TYPEX) | (1u << F_TSTOP) | (1u << F_L4))
#endif
#ifndef FN
#define FN 32        /* the prediction held this many times in a row */
#endif
#ifndef FT
#define FT 256       /* and is beyond 1 - FT / 65536 */
#endif
#ifndef FLIM
#define FLIM 255
#endif
#ifndef FCB
#define FCB 22       /* bit histories of the fast path's own context: 1 << FCB bytes */
#endif
#define FQ 17
#define FSZ (36864 * FQ)
struct fent { u16 p; u8 run, cnt; };
#ifdef CM_TABGEN
static int frec[256];
#endif
static inline void fast_upd(struct fent *e, int y) {
    int pred = e->p >= 32768; if (y == pred) { if (e->run < 255) e->run++; } else e->run = 0;
    e->p = (u16)((int)e->p + (int)((((y << 16) - y) - (int)e->p) * (long long)frec[e->cnt] >> 16)); if (e->cnt < FLIM) e->cnt++;
}
#ifdef CM_TABGEN
static u8 fqs[256];   /* a bit history, quantized: new, only 1s (7 counts), only 0s (7 counts), mixed (2) */
static void init_fqs(void) { for (int i = 0; i < 256; i++) frec[i] = (int)(65536 / (i + 1.5));   /* (library) was in st_init */ for (int i = 0; i < 256; i++) { int n0 = i < nstates ? sn0[i] : 0, n1 = i < nstates ? sn1[i] : 0;
    #define QN(n) ((n) <= 3 ? (n) - 1 : (n) <= 5 ? 3 : (n) <= 9 ? 4 : (n) <= 15 ? 5 : 6)
    fqs[i] = (u8)(i == 0 || (n0 == 0 && n1 == 0) ? 0 : n0 == 0 ? 1 + QN(n1) : n1 == 0 ? 8 + QN(n0) : 15 + (n1 > n0));
    #undef QN
} }
#define CM_TABGEN_INIT() do { init_tables(); init_states(); init_lib(); init_fmask(); init_fqs(); } while (0)
#define CM_TABGEN_LIST(X, X1) \
    X(short, stretch_t, "static const short stretch_t[4112] __attribute__((unused))"); \
    X(short, squash_t, "static const short squash_t[4096] __attribute__((unused))"); \
    X(int, rectab, "static const int rectab[1024] __attribute__((unused))"); \
    X(u8, nex, "static const u8 nex[264][2] __attribute__((unused))"); \
    X(u8, sdet, "static const u8 sdet[256] __attribute__((unused))"); \
    X(u8, sprio, "static const u8 sprio[256] __attribute__((unused))"); \
    X(int, sdet32, "static const int sdet32[256] __attribute__((unused))"); \
    X(int, sn0, "static const int sn0[256] __attribute__((unused))"); \
    X(int, sn1, "static const int sn1[256] __attribute__((unused))"); \
    X1(int, nstates, "static const int nstates __attribute__((unused))"); \
    X(u32, sminit_t, "static const u32 sminit_t[256] __attribute__((unused))"); \
    X(u32, fmask, "static const u32 fmask[24] __attribute__((unused))"); \
    X(int, fperm, "static const int fperm[24][16] __attribute__((unused))"); \
    X(int, fnm, "static const int fnm[24] __attribute__((unused))"); \
    X(int, frec, "static const int frec[256] __attribute__((unused))"); \
    X(u8, fqs, "static const u8 fqs[256] __attribute__((unused))")
#endif
static inline u32 lb5(u32 l) { return l < 4 ? 0 : l < 8 ? 1 : l < 16 ? 2 : l < 32 ? 3 : 4; }
static inline u32 fkey(ST *s, int field, int b, int c0, int mb, int mb2f, int W0, int W1, u32 *fci) {
    if (isdata(field)) {
        u32 aa = 0, mmk = 0, mm2k = 0, exk = 0, qk = field == F_MC ? 1 + (s->q > 2 ? 2 : s->q) : 0;
        if (field == F_MC && s->alon) { if (W0 + W1 == 0) aa = 1; else if (W0 == 0) aa = s->alc ? 2 : 3; else if (W1 == 0) aa = s->alc ? 4 : 5; else aa = 6 + (W1 > W0); }
        if (mb >= 0 && ((mb + 256) >> (b + 1)) == c0) mmk = 1 + ((mb >> b) & 1) + 2 * lb5(s->mlen);
        if (mb2f >= 0 && ((mb2f + 256) >> (b + 1)) == c0) mm2k = 1 + ((mb2f >> b) & 1) + 2 * (s->mlen2 >= 16);
        if (s->exn && ((s->exs[0] + 256) >> (b + 1)) == c0) exk = 1 + ((s->exs[0] >> b) & 1);
        u32 o3 = dback(s, 1) | dback(s, 2) << 8 | dback(s, 3) << 16;
        u32 hc = hash2(o3 | (u32)field << 24, qk) + (u32)c0 * 0x9E3779B1u; hc ^= hc >> 15; hc *= 0x2C1B3C6Du; *fci = hc >> (32 - FCB);
        return (((((aa * 11 + mmk) * 5 + mm2k) * 3 + exk) * 4 + qk) * 2 + (u32)s->allmode) * FQ + fqs[s->fct[*fci]];
    }
    u32 mlb = s->mlen == 0 ? 0 : s->mlen < 8 ? 1 : s->mlen < 16 ? 2 : 3;
    if (field == F_LCONT) {
        u32 X = s->lx, mbx = s->mlen > 0 ? (s->d[s->mptr & DMASK] == X ? 1 : 2) : 0, mbx2 = s->mlen2 > 0 ? (s->d[s->mptr2 & DMASK] == X ? 1 : 2) : 0;
        u32 L = s->L, ib = L < 4 ? 0 : L < 8 ? 1 : L < 16 ? 2 : L < 32 ? 3 : 4, sv = s->vis[s->lsj] != 0;
        u32 o2 = dback(s, 1) | dback(s, 2) << 8, a2 = s->ind2[o2] == X;
        u32 hc = hash2(X | o2 << 8, 0x51ED27u + ib); hc ^= hc >> 15; hc *= 0x2C1B3C6Du; *fci = hc >> (32 - FCB);
        return (16384 + (((((((s->lun > 2 ? 2 : s->lun) * 2 + (u32)s->allmode) * 3 + mbx) * 3 + mbx2) * 4 + mlb) * 5 + ib) * 2 + sv) * 2 + a2) * FQ + fqs[s->fct[*fci]];
    }
    u32 fi = field == F_CLASS ? 0 : field == F_RANK0 ? 1 : field == F_TYPEX ? 2 : field == F_TSTOP ? 3 : 4;
    u32 nc = s->ncand < 2 ? s->ncand : s->ncand < 4 ? 2 : 3;
    *fci = (u32)-1; (void)b;
    return (28672 + ((((fi * 5 + (u32)(s->lst > 4 ? 4 : s->lst)) * 8 + (s->mtype & 7)) * 2 + (u32)s->allmode) * 4 + mlb) * 4 + nc) * FQ + (u32)(c0 > 15 ? 15 : c0);
}
static int code_bits(ST *s, int field, int v, int nbits) {
    s->field = field;
    int isd = isdata(field);
    int fast = (FASTF >> field) & 1, ready = !fast, curnib = -1;
    if (fast) mm_update(s); else set_ctx(s);
    int mb = isd && s->mlen > 0 ? s->d[s->mptr & DMASK] : -1;
    int mb2f = isd && s->mlen2 > 0 ? s->d[s->mptr2 & DMASK] : -1;
    u8 *TT = isd || !FTMB ? s->tt : s->tt2; u64 NBK = isd || !FTMB ? s->nbk : s->nbk2;
    u32 ml = s->mlen > 15 ? 15 : s->mlen;
    int c0 = 1; u32 j = 1; u8 *bk[NM], *slot[NM]; u32 *smp[NM], *smb[NM];
    const int *perm = fperm[field]; int nm = fnm[field];
    int *X = s->x;
    if (nm < NM) { u32 msk = fmask[field]; for (int i = 0; i < NM; i++) if (!(msk >> i & 1)) { X[i] = 0; X[XB + i] = 0; if (IN2 == 4) X[XD + i] = 0; } }
    /* state maps interleaved: entry (field, state, context) at ((field * 256 + state) * NM + context) */
#if VEC
    int vec = (nm & 7) == 0;
    if (!vec)
#endif
    for (int i = 0; i < nm; i++) smb[i] = s->small + (size_t)field * 256 * NM + perm[i];
#if VEC
    u32 boff[NM] __attribute__((aligned(32))), smo[NM] __attribute__((aligned(32))), vso[NM] __attribute__((aligned(32))), vst[NM] __attribute__((aligned(32))), vidx[NM] __attribute__((aligned(32))), vval[NM] __attribute__((aligned(32)));
    /* L4nf: smo (vector path) straight from perm, smb only for the scalar path */
#ifdef __AVX2__
    if (vec) { __m256i fb = _mm256_set1_epi32(field * 256 * NM); for (int i = 0; i < nm; i += 8) _mm256_store_si256((__m256i *)(smo + i), _mm256_add_epi32(fb, _mm256_loadu_si256((const __m256i *)(perm + i)))); }
#else
    if (vec) for (int i = 0; i < nm; i++) smo[i] = (u32)(field * 256 * NM) + (u32)perm[i];
#endif
#endif
    u8 alb_[NCAND + 1]; u32 alw_[NCAND + 1]; int aln_ = 0;
    for (int b = nbits - 1; b >= 0; b--) {
        mixer *m1 = &s->mx1, *m2 = &s->mx2, *m3 = &s->mx3;
        int k = 0;
        int W0 = 0, W1 = 0;
        if (field == F_MC && s->alon) {
            if (s->alon == 2) {   /* bitset of bytes that followed d[op] at visited positions */
                u32 a = (u32)dback(s, 1); int lo0 = ((c0 << (b + 1)) & 255), w = 1 << b;
                for (int t = 0; t < 2; t++) {
                    int lo = lo0 + t * w, cnt = 0;
                    if (w >= 64) { for (int u = lo >> 6; u < (lo + w) >> 6; u++) cnt += cm_popcount64(s->f1[a][u]); }
                    else { u64 m = (w == 64 ? ~0ull : ((1ull << w) - 1)) << (lo & 63); cnt = cm_popcount64(s->f1[a][lo >> 6] & m); }
                    if (t) W1 = cnt * 16; else W0 = cnt * 16;
                }
            } else {
                /* candidates whose byte starts with the bits coded so far (filtered after each bit) */
                if (b == nbits - 1) { aln_ = s->aln; for (int i = 0; i < aln_; i++) { alb_[i] = s->alb[i]; alw_[i] = s->alw[i]; } }
                for (int i = 0; i < aln_; i++) { if (alb_[i] >> b & 1) W1 += alw_[i]; else W0 += alw_[i]; }
            }
        }
        struct fent *fe = NULL; u32 fci = (u32)-1;
        if (fast) {
            fe = s->fst + fkey(s, field, b, c0, mb, mb2f, W0, W1, &fci);
            if (fe->run >= FN && (fe->p >= 65536 - FT || fe->p <= FT)) {
                int pf = fe->p >> 4; if (pf < 1) pf = 1; if (pf > 4095) pf = 4095;
                int y = (v >> b) & 1;
                y = ac_code(&s->ac, y, pf);
                        fast_upd(fe, y); s->nfast++; if (fci != (u32)-1) s->fct[fci] = nex[s->fct[fci]][y];
                if (aln_) { int m = 0; for (int i = 0; i < aln_; i++) if ((alb_[i] >> b & 1) == y) { alb_[m] = alb_[i]; alw_[m++] = alw_[i]; } aln_ = m; }
                c0 = c0 << 1 | y;
                continue;
            }
            if (!ready) { set_ctx(s); ready = 1; }
        }
        s->nfull++;
        int nibst = b > nbits - 5 ? nbits - 1 : nbits - 5;
        if (curnib != nibst) {
            curnib = nibst;
            u32 nib = ((u32)c0 >> (nibst - b)) | (u32)nbits << 12;
            u8 chk[NM];
            for (int i = 0; i < nm; i++) {
                u32 ix = s->h[perm[i]] + nib * 0x9E3779B1u; ix ^= ix >> 16; ix *= 0x85EBCA77u; ix ^= ix >> 13; ix += (u32)perm[i] * 0x3C6EF372u;
                u64 H = (u64)ix * 0x9E3779B97F4A7C15ull;
                bk[i] = TT + ((((H >> 24) & 0xffffffffull) * NBK >> 32) << 4); chk[i] = (u8)(H >> 56);
                __builtin_prefetch(bk[i], 1);
            }
#if WAY4
            for (int i = 0; i < nm; i++) {
                u8 *b0 = bk[i], *base = (u8 *)((uintptr_t)b0 & ~(uintptr_t)63); int o = (int)(b0 - base);
                u8 *bb = NULL; int bp = 1 << 30;
                for (int t = 0; t < 4; t++) { u8 *c = base + ((o + 16 * t) & 63); if (c[0] == chk[i]) { bb = c; bp = -1; break; } int pr2 = sprio[c[1]]; if (pr2 < bp) { bp = pr2; bb = c; } }
                if (bp >= 0) { memset(bb, 0, 16); bb[0] = chk[i]; }
                bk[i] = bb;
            }
#else
            for (int i = 0; i < nm; i++) {
                u8 *b0 = bk[i], *b1 = (u8 *)((uintptr_t)b0 ^ 16);
                if (b0[0] == chk[i]) continue;
                if (b1[0] == chk[i]) { bk[i] = b1; continue; }
                int p0 = sn0[b0[1]] + sn1[b0[1]], p1 = sn0[b1[1]] + sn1[b1[1]];
                u8 *b = p1 < p0 ? b1 : b0; memset(b, 0, 16); b[0] = chk[i]; bk[i] = b;
            }
#endif
#if VEC
            for (int i = 0; i < nm; i++) boff[i] = (u32)(bk[i] - TT);
#endif
        }
        j = (1u << (nibst - b)) | ((u32)c0 & ((1u << (nibst - b)) - 1));
#if VEC
        if (vec) {
#ifdef __AVX2__
            __m256i J = _mm256_set1_epi32((int)j), FF = _mm256_set1_epi32(255);
            for (int v8 = 0; v8 < nm; v8 += 8) {
                __m256i so = _mm256_add_epi32(_mm256_load_si256((const __m256i *)(boff + v8)), J);
                __m256i stv = _mm256_and_si256(_mm256_i32gather_epi32((const int *)TT, so, 1), FF);
                __m256i idx = _mm256_add_epi32(_mm256_load_si256((const __m256i *)(smo + v8)), _mm256_mullo_epi32(stv, _mm256_set1_epi32(NM)));
                __m256i val = _mm256_i32gather_epi32((const int *)s->small, idx, 4);
                __m256i pp = _mm256_srli_epi32(val, 20);
                __m256i xs = _mm256_i32gather_epi32((const int *)stretch_t, pp, 2);
                xs = _mm256_srai_epi32(_mm256_slli_epi32(xs, 16), 16);
                _mm256_store_si256((__m256i *)(X + v8), xs);
                _mm256_storeu_si256((__m256i *)(X + XB + v8), _mm256_srai_epi32(_mm256_sub_epi32(pp, _mm256_set1_epi32(2048)), 1));
#if IN2 == 4
                { __m256i dm = _mm256_i32gather_epi32((const int *)sdet32, stv, 4); _mm256_storeu_si256((__m256i *)(X + XD + v8), _mm256_and_si256(xs, dm)); }
#endif
                _mm256_store_si256((__m256i *)(vso + v8), so); _mm256_store_si256((__m256i *)(vst + v8), stv);
                _mm256_store_si256((__m256i *)(vidx + v8), idx); _mm256_store_si256((__m256i *)(vval + v8), val);
            }
#else
            /* (library) the same as the AVX2 lanes: context perm[i]'s prediction goes to X[i] (not X[perm[i]]) */
            for (int i = 0; i < nm; i++) {
                u32 so = boff[i] + j, stv = TT[so], idx = smo[i] + stv * NM, val = s->small[idx];
                int pp = (int)(val >> 20), xs = stretch_t[pp];
                X[i] = xs; X[XB + i] = (pp - 2048) >> 1;
#if IN2 == 4
                X[XD + i] = xs & sdet32[stv];
#endif
                vso[i] = so; vst[i] = stv; vidx[i] = idx; vval[i] = val;
            }
#endif
        } else
#endif
        for (int i = 0; i < nm; i++) {
            u8 *sl = bk[i] + j; slot[i] = sl;
            int stt = *sl;
            u32 *sp = smb[i] + stt * NM; smp[i] = sp;
            int pp = (int)(*sp >> 20);
            int x = st(pp), pi = perm[i];
            X[pi] = x;
            X[XB + pi] = (pp - 2048) >> 1;
#if IN2 == 4
            X[XD + pi] = sdet[stt] ? x : 0;
#endif
        }
        int mi = 0, mi2 = 0;
        if (isd && mb2f >= 0 && ((mb2f + 256) >> (b + 1)) == c0) {
            int bit = (mb2f >> b) & 1; int l = s->mlen2 > 31 ? 31 : (int)s->mlen2;
            mi2 = (bit ? 1 : -1) * (l < 16 ? l * 48 : 768 + (l - 16) * 32);
        }
        if (isd && mb >= 0 && ((mb + 256) >> (b + 1)) == c0) {
            int bit = (mb >> b) & 1; int l = s->mlen > 31 ? 31 : (int)s->mlen;
            mi = (bit ? 1 : -1) * (l < 16 ? l * 64 : 1024 + (l - 16) * 32);
        }
        k = NM;
        X[k++] = mi; X[k++] = 256; X[k++] = mi2; X[k] = X[k + 1] = 0;
        int exsel = 0, exa = 0;
        s->exc[0] = s->exc[1] = -1;
        if (isd) for (int e = 0; e < 2 && e < s->exn; e++) {
            int ev = s->exs[e];
            if (((ev + 256) >> (b + 1)) == c0) {
                int eb = (ev >> b) & 1; int cx = ((s->exl[e] * 8 + b) << 2) + (field == F_MC) * 2 + (e > 0);
                s->exc[e] = cx * 2 + eb;
                int pp = s->exsm[e][cx] >> 4; int xx = st(pp);
                X[k + e] = eb ? xx : -xx;
                if (e == 0) { exsel = 1 + eb + 2 * (s->exl[0] > 12 ? 3 : s->exl[0] >> 2); exa = 1 + eb; }
                else exa += 3 * (1 + eb);
            } else X[k + e] = 0;
        } else X[k] = X[k + 1] = 0;
        k += 2;
        int alst = 0, alv = 0;
        X[NM + 5] = X[NM + 6] = 0;
#if IPM
        if (isd) {
            int agr = (s->ipb[0] == s->ipb[5]) | (s->ipb[0] == s->ipb[1]) << 1 | (s->ipb[0] == s->ipb[2]) << 2;
            int ipsum = 0;
            for (int a = 0; a < IPMN; a++) {
                int ev = s->ipb[a];
                if (((ev + 256) >> (b + 1)) == c0) { int eb = (ev >> b) & 1; int cx = ((b * 64 + (field == F_MC) * 32 + (s->q > 3 ? 3 : (int)s->q) * 8 + agr) << 1); s->ipc[a] = cx | eb; int xx = st(s->ipm[a][cx >> 1 << 1 | 0] >> 4); if (IPMC) ipsum += eb ? xx : -xx; else X[NM + 8 + a] = eb ? xx : -xx; }
                else { s->ipc[a] = -1; if (!IPMC) X[NM + 8 + a] = 0; }
            }
            if (IPMC) { ipsum /= IPMC; X[NM + 7] = ipsum > 2047 ? 2047 : ipsum < -2047 ? -2047 : ipsum; }
        } else { for (int a = 0; a < 6; a++) { s->ipc[a] = -1; if (!IPMC) X[NM + 8 + a] = 0; } if (IPMC) X[NM + 7] = 0; }
#endif
        if (field == F_MC && s->alon) {
            if (W0 + W1 > 0) {
                int pv = (W1 * 4096 + 2048) / (W0 + W1 + 1); if (pv < 1) pv = 1; if (pv > 4095) pv = 4095;
                X[NM + 5] = st(pv);
                if (s->alc) { if (W0 == 0) { X[NM + 6] = 1024; alst = 1; } else if (W1 == 0) { X[NM + 6] = -1024; alst = 2; } }
                alv = 1 + (pv >> 9);
            } else alst = 3;
            exsel = 9 + alst + 4 * (s->alon == 2);
            if (exsel > 15) exsel = 15;
        }
        m1->sel = field * 256 + c0;
        m2->sel = field * 32 + (isd ? (mi ? 16 + (int)ml : (int)(s->exm ? 1 : 0)) : (int)(s->ncand > 15 ? 15 : s->ncand));
        m3->sel = isd ? (int)dback(s, 1) : field == F_LCONT ? 256 + NF + (int)s->lx : field == F_ISM ? 512 + NF + (int)dback(s, 1) : 256 + field;
        if (field == F_LCONT) m2->sel = field * 32 + (s->L > 31 ? 31 : (int)s->L);
        if (field == F_ISM) m2->sel = field * 32 + (s->gn > 15 ? 15 : (int)s->gn) + 16 * (int)((SKIPM & 2) && !s->gchk);
        mixer *m4 = &s->mx4; m4->sel = field * 16 + exsel;
        int dq[4]; dot4(X, m1->w + m1->sel * XN, m2->w + m2->sel * XN, m3->w + m3->sel * XN, m4->w + m4->sel * XN, dq);
        int dd1 = dq[0], dd2 = dq[1], dd3 = dq[2], dd4 = dq[3];
        m1->pr = sq(dd1); m2->pr = sq(dd2); m3->pr = sq(dd3); m4->pr = sq(dd4);
        mixer *mf = &s->mf; mf->x[0] = dd1; mf->x[1] = dd2; mf->x[2] = dd3; mf->x[3] = dd4; mf->x[4] = 256; mf->sel = field;
#if M5
        mixer *m5 = &s->mx5; m5->sel = isd ? (int)((((u32)dback(s, 1) << 8 | (u32)dback(s, 2)) * 0x9E3779B1u) >> 22) : 1024 + field * 8 + (int)(s->lst > 4 ? 4 : s->lst);
        mf->x[5] = mxx_dot(m5, X);
#endif
#if MFSEL
        mf->sel = field * 16 + (isd ? (mi ? 8 + (int)(ml >> 1) : (int)(b)) : field == F_LCONT ? (int)(s->L > 15 ? 15 : s->L) : field == F_ISM ? (int)(s->gn > 15 ? 15 : s->gn) : (int)(s->ncand > 7 ? 7 : s->ncand));
#endif
        int pr;
        {   /* final mixer: 8 lanes (6 used) */
            int *w = mf->w + mf->sel * 8;
#ifdef __AVX2__
            __m256i xv = _mm256_loadu_si256((const __m256i *)mf->x), wv = _mm256_srai_epi32(_mm256_load_si256((const __m256i *)w), 8);
            int dd = hsum8(_mm256_mullo_epi32(xv, wv)) >> 8; mf->pr = sq(dd); pr = sq(dd);
#else
            int dd = cm_dot8(mf->x, w); mf->pr = sq(dd); pr = sq(dd);
#endif
        }
        int p1 = apm_p(&s->a1, pr, field * 256 + c0);
        u32 hx = (isd ? (u32)dback(s, 1) : (s->c4 & 0xff)) << 8 | (u32)c0;
#if A2B
        int p2 = apm_p(&s->a2, pr, (int)((((isd ? (u32)(dback(s, 1) | dback(s, 2) << 8) : (s->c4 & 0xffff)) * 0x2F0B3Du + (u32)c0 * 0x9E3779B1u + (u32)field * 0x1234567u) * 0x9E3779B1u) >> 16)); (void)hx;
#else
        int p2 = apm_p(&s->a2, pr, (int)(((hx ^ (u32)field << 16) * 0x9E3779B1u) >> 20));
#endif
        u32 h3 = (isd ? (u32)(dback(s, 1) | dback(s, 2) << 8) : (s->c4 & 0xffff)) * 0x2F0B3Du + (u32)c0 * 0x9E3779B1u + (u32)field * 0x1234567u;
        int p3 = apm_p(&s->a3, pr, field * 1024 + exa * 128 + (s->exn ? s->exl[0] : 0) * 8 + (s->exn > 7 ? 7 : s->exn));
        int p5 = 0;
        if (alv || alst) p5 = apm_p(&s->a5, pr, ((s->alq > 3 ? 3 : s->alq) * 4 + alst) * 16 + alv + 8 * (s->alon == 2));
#if A4
        int p4 = apm_p(&s->a4, pr, field * 64 + (mi ? 32 + (mi > 0) * 16 + (int)ml : (int)(s->exm) * 16 + (isd ? 0 : (int)(s->ncand > 15 ? 15 : s->ncand))));
        int pf = (2 * pr + p1 * 2 + p2 * 2 + p3 + p4) >> 3; (void)h3;
#elif EXAPM
        int pf = (2 * pr + p1 * 2 + p2 * 2 + p3 * 2) >> 3; (void)h3;
#else
        int pf = (2 * pr + p1 * 2 + p2 * 4) >> 3; (void)h3; (void)p3;
#endif
        if (alv || alst) pf = (pf * 5 + p5 * 3) >> 3;
        if (pf < 1) pf = 1; if (pf > 4095) pf = 4095;
        int y = (v >> b) & 1;
        y = ac_code(&s->ac, y, pf);
#if VEC
        if (vec) {
#ifdef __AVX2__
            __m256i T = _mm256_set1_epi32(y ? (1 << 22) - 1 : 0), M10 = _mm256_set1_epi32(1023), LIM = _mm256_set1_epi32(SMLIM), ONE = _mm256_set1_epi32(1), Y = _mm256_set1_epi32(y);
            for (int v8 = 0; v8 < nm; v8 += 8) {
                __m256i val = _mm256_load_si256((const __m256i *)(vval + v8));
                __m256i n = _mm256_and_si256(val, M10), p = _mm256_srli_epi32(val, 10);
                __m256i d = _mm256_sub_epi32(T, p);
                __m256i r = _mm256_i32gather_epi32(rectab, n, 4);
                __m256i A = _mm256_mullo_epi32(_mm256_srai_epi32(d, 7), r);
                __m256i B = _mm256_srli_epi32(_mm256_mullo_epi32(_mm256_and_si256(d, _mm256_set1_epi32(127)), r), 7);
                p = _mm256_add_epi32(p, _mm256_srai_epi32(_mm256_add_epi32(A, B), 9));
                n = _mm256_min_epi32(_mm256_add_epi32(n, ONE), LIM);
                n = _mm256_max_epi32(n, _mm256_and_si256(val, M10));
                __m256i nv = _mm256_or_si256(_mm256_slli_epi32(p, 10), n);
                __m256i stv = _mm256_load_si256((const __m256i *)(vst + v8));
                __m256i nx = _mm256_and_si256(_mm256_i32gather_epi32((const int *)nex, _mm256_add_epi32(_mm256_slli_epi32(stv, 1), Y), 1), _mm256_set1_epi32(255));
                u32 tv[8] __attribute__((aligned(32))), tn[8] __attribute__((aligned(32)));
                _mm256_store_si256((__m256i *)tv, nv); _mm256_store_si256((__m256i *)tn, nx);
                for (int t = 0; t < 8; t++) { s->small[vidx[v8 + t]] = tv[t]; TT[vso[v8 + t]] = (u8)tn[t]; }
            }
#else
            /* (library) the same as the AVX2 lanes: every lane from the values read before coding, written in lane order */
            for (int i = 0; i < nm; i++) {
                u32 val = vval[i]; int n = (int)(val & 1023), p = (int)(val >> 10), r = rectab[n];
                int d = (y ? (1 << 22) - 1 : 0) - p;
                int A = (d >> 7) * r, B = (int)((u32)((d & 127) * r) >> 7);
                p += (A + B) >> 9;
                int n2 = n + 1 < SMLIM ? n + 1 : SMLIM; if (n2 < n) n2 = n;
                s->small[vidx[i]] = (u32)p << 10 | (u32)n2; TT[vso[i]] = nex[vst[i]][y];
            }
#endif
        } else
#endif
        for (int i = 0; i < nm; i++) { slot_upd(smp[i], y, SMLIM); *slot[i] = nex[*slot[i]][y]; }
        upd4(X, m1->w + m1->sel * XN, m2->w + m2->sel * XN, m3->w + m3->sel * XN, m4->w + m4->sel * XN, ((y << 12) - m1->pr) * MXLR, ((y << 12) - m2->pr) * MXLR, ((y << 12) - m3->pr) * MXLR, ((y << 12) - m4->pr) * MXLR); { int *w = mf->w + mf->sel * 8;
#ifdef __AVX2__
          __m256i xv = _mm256_loadu_si256((const __m256i *)mf->x), E = _mm256_set1_epi32(((y << 12) - mf->pr) * MFLR);
          _mm256_store_si256((__m256i *)w, _mm256_add_epi32(_mm256_load_si256((const __m256i *)w), _mm256_srai_epi32(_mm256_add_epi32(_mm256_mullo_epi32(xv, E), _mm256_set1_epi32(0x8000)), 16)));
#else
          cm_upd8(mf->x, w, ((y << 12) - mf->pr) * MFLR);
#endif
        }
        apm_upd(&s->a1, y, APR); apm_upd(&s->a2, y, APR); apm_upd(&s->a3, y, APR);
        if (alv || alst) apm_upd(&s->a5, y, APR);
#if M5
        mxx_upd(&s->mx5, X, y, 8);
#endif
#if A4
        apm_upd(&s->a4, y, 7);
#endif
#if IPM
        for (int a = 0; a < IPMN; a++) if (s->ipc[a] >= 0) { int cx = s->ipc[a] >> 1 << 1, hit = (s->ipc[a] & 1) == y; s->ipm[a][cx] += ((hit ? 65535 : 0) - (int)s->ipm[a][cx]) >> IPR; }
#endif
        for (int e = 0; e < 2; e++) if (s->exc[e] >= 0) { int cx = s->exc[e] >> 1, hit = (s->exc[e] & 1) == y; s->exsm[e][cx] += ((hit ? 65535 : 0) - (int)s->exsm[e][cx]) >> 6; }
        if (fe) { fast_upd(fe, y); if (fci != (u32)-1) s->fct[fci] = nex[s->fct[fci]][y]; }
        if (aln_) { int m = 0; for (int i = 0; i < aln_; i++) if ((alb_[i] >> b & 1) == y) { alb_[m] = alb_[i]; alw_[m++] = alw_[i]; } aln_ = m; }
        c0 = c0 << 1 | y;
    }
    v = c0 & ((1 << nbits) - 1);
    s->c4 = s->c4 << 8 | (u32)v; s->cnt[field]++;
    return v;
}

static int nbits_of(int f) { return f == F_CLASS ? 3 : f == F_LITS ? 2 : (f == F_EOS || f == F_MODE || f == F_RANK0 || f == F_TSTOP || f == F_LCONT || f == F_TYPEX || f == F_L4 || f == F_ISM) ? 1 : f == F_RANK ? 6 : 8; }
static int code_byte(ST *s, int field, int v) { return code_bits(s, field, v, nbits_of(field)); }

static void st_init(ST *s, cm_ctx *cmx, int cmbits) {   /* (library) cmx: allocations (zeroed, 64-byte aligned); tables are constants */
    memset(s, 0, sizeof *s);
    s->cmbits = (u32)cmbits; s->tmask = (1u << (cmbits - 4)) - 1;
    for (int i = 0; i < NM; i++) {
#ifndef SBITS
        s->t[i] = malloc((size_t)1 << cmbits);
#endif
        if (!i) s->small = malloc(sizeof(u32) * 256 * NF * NM + 64);
        for (int k = 0; k < 256 * NF; k++) s->small[(size_t)k * NM + i] = sminit_t[k & 255];
    }
#ifdef SBITS
    s->nbk = (u64)TBMB << 16; s->tt = calloc((size_t)s->nbk * 16 + 192, 1); s->smask = s->nbk - 1;
    if (FTMB) { s->nbk2 = (u64)FTMB << 16; s->tt2 = calloc((size_t)s->nbk2 * 16 + 192, 1); }
#endif
    mx_init(cmx, &s->mx1, XN, NF * 256); mx_init(cmx, &s->mx2, XN, NF * 32); mx_init(cmx, &s->mx3, XN, 768 + NF); mx_init(cmx, &s->mx4, XN, NF * 16); mx_init(cmx, &s->mx5, XN, 1024 + NF * 8); mx_init(cmx, &s->mf, 8, NF * 16); for (int i = 0; i < 8 * NF * 16; i++) s->mf.w[i] = (i % 8) >= 4 ? 0 : 65536 / 4;
    apm_init(cmx, &s->a4, NF * 64); apm_init(cmx, &s->a5, 16 * 16 + 32);
    apm_init(cmx, &s->a1, NF * 256); apm_init(cmx, &s->a2, 65536); apm_init(cmx, &s->a3, NF * 1024);
    s->d = calloc(DSIZE, 1); s->mt = calloc(1u << MTBITS, 4); s->mt2 = calloc(1u << MT2B, 4);
    s->vis = malloc(MAXBLOCK); for (int a = 0; a < 6; a++) for (int b = 0; b < 8 * 64 * 2; b++) s->ipm[a][b] = 32768; s->ind4 = calloc(1 << I46B, 1); s->ind6 = calloc(1 << I46B, 1); s->lbuf = malloc(MAXBLOCK); s->vcnt = malloc(4 * MAXBLOCK); for (int a = 0; a < 2; a++) for (int i = 0; i < 16 * 8 * 4; i++) s->exsm[a][i] = 2048 << 4; s->lenat = calloc(MAXBLOCK, 2); s->pcl = malloc(sizeof(u32) * WALK); s->pcv = malloc(WALK); s->fct = calloc((size_t)1 << FCB, 1); s->fst = malloc(sizeof(struct fent) * FSZ); for (int i = 0; i < FSZ; i++) { s->fst[i].p = 32768; s->fst[i].run = 0; s->fst[i].cnt = 0; }
    for (int i = 0; i < 3; i++) { s->head[i] = malloc(sizeof(u32) << HB); s->prev[i] = malloc(sizeof(u32) * MAXBLOCK); }
}

/* ================= byte I/O for the driver ================= */
/* (library) x: the call's context; encoding, buf is the caller's input and is never written */
typedef struct { u8 *buf; u64 n, pos, cap; int dec; cm_ctx *x; } IO;
static void io_need(IO *io, u64 k) { if (io->pos + k > io->cap) { while (io->pos + k > io->cap) io->cap = io->cap ? io->cap * 2 : 1 << 20; io->buf = cm_realloc(io->x, io->buf, io->cap); } }
/* a raw byte of the file, coded in the given field */
static int RAWB(ST *s, IO *io, int field) {
    if (io->pos >= io->n) return -1;
    io_need(io, 1); if (!io->buf) lz_corrupt("out of memory");
    int v = code_byte(s, field, io->dec ? 0 : io->buf[io->pos]);
    if (io->dec) io->buf[io->pos] = (u8)v;
    io->pos++;
    return v;
}
static int SYM(ST *s, int field, int v) { return code_byte(s, field, v); }

#include <nmmintrin.h>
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
enum { T_FIRSTLIT, T_LITRUN, T_SHORT, T_M2, T_M3, T_M4, T_EOS };
typedef struct { u8 type, S, lits, eosv; u32 z, fin, len, off; u32 litpos; } ins_t;   /* litpos: offset of its literal bytes in the block's compressed data */

/* parse a block; returns the number of instructions, or -1 if it is not a
 * well-formed LZO1X stream that ends exactly at clen with ulen bytes */
static long parse_block(const u8 *src, u32 clen, u32 ulen, ins_t *L, long maxi, int partial, u32 *used) {
    const u8 *ip = src, *ie = src + clen; u32 op = 0; int state = 0; long n = 0;
#define NEED(k) do { if ((u32)(ie - ip) < (u32)(k)) return partial ? n : -1; } while (0)
#define EXT(base, out) do { u32 z_ = 0; for (;;) { NEED(1); if (*ip) break; ip++; z_++; if (z_ > (1u << 20)) return -1; } L[n].z = z_; L[n].fin = *ip; out = (base) + z_ * 255u + *ip++; } while (0)
    NEED(1);
    if (*ip > 17) {
        u32 t = *ip++ - 17u; NEED(t); if (op + t > ulen) return -1;
        L[n].type = T_FIRSTLIT; L[n].S = (u8)(t + 17); L[n].lits = 0; L[n].len = t; L[n].litpos = (u32)(ip - src);
        ip += t; op += t; state = t < 4 ? (int)t : 4; n++; if (used) *used = (u32)(ip - src);
    }
    for (;;) {
        if (n >= maxi) return -1;
        NEED(1);
        u32 t = *ip++, off, len, lits; ins_t *I = &L[n]; memset(I, 0, sizeof *I);
        if (t < 16) {
            if (state == 0) {
                I->type = T_LITRUN; I->S = (u8)t;
                if (t == 0) EXT(15, t);
                t += 3; NEED(t); if (op + t > ulen) return -1;
                I->len = t; I->litpos = (u32)(ip - src); ip += t; op += t; state = 4; n++; if (used) *used = (u32)(ip - src); continue;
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
            else { off += hi; if (off == 0) { if (ip[-1] != 0 || partial) return -1; I->type = T_EOS; I->eosv = (u8)v; I->len = len; n++; return (ip == ie && op == ulen) ? n : -1; } off += 16384; }
        }
        if (off > op || op + len > ulen) return -1;
        I->len = len; I->off = off; I->lits = (u8)lits;
        op += len;
        NEED(lits); if (op + lits > ulen) return -1;
        I->litpos = (u32)(ip - src); ip += lits; op += lits; state = (int)lits; n++; if (used) *used = (u32)(ip - src);
    }
#undef NEED
#undef EXT
}

/* chains over the block: [0] 2 bytes, [1] 3 bytes, [2] 4 bytes */
static inline u32 bget(ST *s, u32 p) { return s->d[(s->bstart + p) & DMASK]; }
/* do the K bytes at block positions j and op agree? */
static inline int beq(const u8 *d, u64 bs, u32 j, u32 op, u32 K) {
    u64 a = (bs + j) & DMASK, b = (bs + op) & DMASK;
    /* L4nf: 8 bytes at a time, the tail as one (overlapping or masked) 4-byte compare; every read stays inside d */
    if (K < 4) {
        if (a + 4 <= DSIZE && b + 4 <= DSIZE) { u32 x, y; memcpy(&x, d + a, 4); memcpy(&y, d + b, 4); return ((x ^ y) & ((1u << (8 * K)) - 1)) == 0; }
    } else if (a + K <= DSIZE && b + K <= DSIZE) {   /* no wrap */
        u32 q = 0;
        for (; q + 8 <= K; q += 8) { u64 x, y; memcpy(&x, d + a + q, 8); memcpy(&y, d + b + q, 8); if (x != y) return 0; }
        if (q < K) { u32 x, y; memcpy(&x, d + a + K - 4, 4); memcpy(&y, d + b + K - 4, 4); if (x != y) return 0;
            if (q + 4 < K) { memcpy(&x, d + a + q, 4); memcpy(&y, d + b + q, 4); if (x != y) return 0; } }
        return 1;
    }
    u32 q = 0; while (q < K && d[(bs + j + q) & DMASK] == d[(bs + op + q) & DMASK]) q++; return q == K; }
static inline u32 keyh(ST *s, u32 p, int ci) {
    u32 k = bget(s, p) | bget(s, p + 1) << 8;
    if (ci >= 1) k |= bget(s, p + 2) << 16;
    if (ci >= 2) k |= (u32)bget(s, p + 3) << 24;
    return ci == 0 ? k : (k * 0x9E3779B1u) >> (32 - HB);
}
static void chains_reset(ST *s) { s->pck = 0; s->pcok = 0; for (int i = 0; i < 3; i++) { memset(s->head[i], 0xff, sizeof(u32) << HB); s->ins[i] = 0; } memset(s->f1, 0, sizeof s->f1); s->f1ins = 0; }
static void chains_upto(ST *s, u32 op) {   /* insert positions p with p + K <= op */
    while (s->f1ins + 2 <= op) { u32 p = s->f1ins++; if (s->allmode || (s->vis[p] & 3)) { u32 a = bget(s, p), b = bget(s, p + 1); s->f1[a][b >> 6] |= 1ull << (b & 63); } }
    for (int ci = 0; ci < 3; ci++) {
        u32 K = (u32)ci + 2;
        while (s->ins[ci] + K <= op) {
            u32 p = s->ins[ci]++;
            if (!s->allmode && !(s->vis[p] & 3)) continue;
            u32 h = keyh(s, p, ci);
            s->prev[ci][p] = s->head[ci][h]; s->head[ci][h] = p;
        }
    }
}
/* candidates for a match at op whose first K bytes are already at op..op+K-1:
 * positions j in [op-omax, op-omin], content equal, most recent first */
static int candidates(ST *s, u32 op, u32 K, u32 omin, u32 omax, u32 *c) {
    int n = 0;
    u32 lo = op > omax ? op - omax : 0;
    if (op < omin) return 0;
    u32 hi = op - omin;   /* j <= hi */
    /* overlap zone: j > op - K */
    for (u32 j = op; j-- > 0 && j + K > op && n < NCAND;) {
        if (j > hi) continue; if (j < lo) break;
        if (!s->allmode && !(s->vis[j] & 3)) continue;
        u32 q = beq(s->d, s->bstart, j, op, K) ? K : 0;
        if (q == K) c[n++] = j;
    }
    int ci = K >= 4 ? 2 : (int)K - 2;
    chains_upto(s, op);
    u32 h = keyh(s, op, ci), j = s->head[ci][h];
    for (int w = 0; j != 0xffffffffu && w < WALK && n < NCAND; w++, j = s->prev[ci][j]) {
        if (j < lo) break;
        if (j > hi) continue;
        if (j + K > op) continue;   /* counted in the overlap zone */
        u32 q = beq(s->d, s->bstart, j, op, K) ? K : 0;
        if (q == K) c[n++] = j;
    }
    return n;
}

#ifndef EXMAX
#define EXMAX 16
#endif
static void ex_compute(ST *s, u32 P, u32 lim) {
    s->exn = 0;
    s->exm = s->exclv && P == s->mend;
    if (s->exm) { s->exl[s->exn] = 0; s->exs[s->exn++] = s->excl; }
#ifndef EXOFF
#define EXOFF 0
#endif
    if (!EXOFF && !s->allmode && P >= 4 && s->vis[P - 3] == 2) {
        chains_upto(s, P < lim ? P : lim);
        u32 a = bget(s, P - 3), b = bget(s, P - 2), c = bget(s, P - 1);
        u32 h = keyh(s, P - 3, 1), j = s->head[1][h];
        for (int w = 0; j != 0xffffffffu && w < EXWALK && s->exn < EXMAX; w++, j = s->prev[1][j]) {
            if (j + 4 > P) continue;
            if (P - 3 - j > 49151) break;
            if (bget(s, j) != a || bget(s, j + 1) != b || bget(s, j + 2) != c) continue;
            u8 e = (u8)bget(s, j + 3); int dup = 0;
            for (int i = 0; i < s->exn; i++) if (s->exs[i] == e) { dup = 1; break; }
            if (!dup) { u32 n = s->vcnt[P - 3] - s->vcnt[j]; int lb = 1; while (lb < 15 && (1u << lb) <= n) lb++; s->exl[s->exn] = (u8)lb; s->exs[s->exn++] = e; }
        }
    }
}
/* K >= 4 at one op: the 4-byte chain is pulled lazily into a list (positions, bytes verified so far);
 * each call checks entries in chain order until NCAND + 1 match or the list and the chain run out */
static int candidates_pc(ST *s, u32 op, u32 K, u32 omin, u32 omax, u32 *c, int *complete) {
    int n = 0; *complete = 1;
    u32 lo = op > omax ? op - omax : 0;
    if (op < omin) return 0;
    u32 hi = op - omin;
    const u8 *dd = s->d; u64 bs = s->bstart;
    if (!(s->pcok && s->pcop == op && s->pck < K)) {   /* a new list */
        chains_upto(s, op);
        s->pcok = 1; s->pcop = op; s->pcn = 0; s->pcw = 0; s->pcend = 0; s->pcj = s->head[2][keyh(s, op, 2)]; s->ovn = 0;
    }
    /* overlap zone, distances 1 .. K - 1: bytes verified so far kept per distance (255: failed) */
    for (u32 d = s->ovn + 1; d < K; d++) s->ovv[d] = 0;
    if (K - 1 > s->ovn) s->ovn = K - 1;
    for (u32 d = 1; d < K && d <= op; d++) {
        u32 j = op - d;
        if (j > hi) continue; if (j < lo) break;
        u32 v = s->ovv[d];
        if (v == 255) continue;
        if (v < K) { if (!beq(dd, bs, j + v, op + v, K - v)) { s->ovv[d] = 255; continue; } s->ovv[d] = (u8)K; }
        if (n >= NCAND) { *complete = 0; s->pck = K; return n; }
        c[n++] = j;
    }
    s->pck = K;
    u32 *pl = s->pcl; u8 *pv = s->pcv; u32 m = 0, i = 0; u8 xk = dd[(bs + op + K - 1) & DMASK];
    /* L4nf: the listed entries first (i < pcn), then the chain is pulled and each new entry is tested
     * right away, byte K-1 first (same accept/reject as beq over all K bytes, same order); only the
     * survivors are stored (at pl[m], m <= entries seen <= pcw <= WALK). Once pulling starts i == pcn
     * stays true, so nothing is left unchecked and the memmove below is skipped. */
    while (i < s->pcn) {
        u32 j = pl[i];
        if (j + K > op) { i++; continue; }
        u32 v = pv[i];
        if (dd[(bs + j + K - 1) & DMASK] != xk) { i++; continue; }
        if (v + 1 < K && !beq(dd, bs, j + v, op + v, K - 1 - v)) { i++; continue; }
        pl[m] = j; pv[m] = (u8)(K > 255 ? 255 : K); m++; i++;   /* K <= RECOMP + 1 here */
        if (n >= NCAND) { *complete = 0; goto done; }
        c[n++] = j;
    }
    if (!s->pcend) {
        const u32 *prv = s->prev[2]; u32 jn = s->pcj, w = s->pcw;
        for (;;) {   /* pull chain entries */
            u32 j = jn;
            if (j == 0xffffffffu || j < lo) { s->pcend = 1; break; }
            if (w >= WALK) { s->pcend = 2; break; }
            w++; jn = prv[j];
            if (j > hi || j + K > op) continue;
            if (dd[(bs + j + K - 1) & DMASK] != xk) continue;
            if (!beq(dd, bs, j, op, K - 1)) continue;
            pl[m] = j; pv[m] = (u8)(K > 255 ? 255 : K); m++;
            if (n >= NCAND) { *complete = 0; break; }
            c[n++] = j;
        }
        s->pcj = jn; s->pcw = w; s->pcn = i;
    }
done:
    /* keep the unchecked rest */
    if (i < s->pcn) { u32 r = s->pcn - i; memmove(pl + m, pl + i, r * sizeof(u32)); memmove(pv + m, pv + i, r); m += r; }
    s->pcn = m;
    if (*complete && s->pcend == 2) *complete = 0;
    return n;
}
static int candidates_c(ST *s, u32 op, u32 K, u32 omin, u32 omax, u32 *c, int *complete) {
    if (PCACHE && K >= 4 && K < 60 && s->allmode) return candidates_pc(s, op, K, omin, omax, c, complete);
    s->pck = K; s->pcop = op; s->pcok = 0;
    int n = 0; *complete = 1;
    u32 lo = op > omax ? op - omax : 0;
    if (op < omin) return 0;
    u32 hi = op - omin;
    for (u32 j = op; j-- > 0 && j + K > op;) {
        if (j > hi) continue; if (j < lo) break;
        if (!s->allmode && !(s->vis[j] & 3)) continue;
        u32 q = beq(s->d, s->bstart, j, op, K) ? K : 0;
        if (q == K) { if (n >= NCAND) { *complete = 0; return n; } c[n++] = j; }
    }
    int ci = K >= 4 ? 2 : (int)K - 2;
    chains_upto(s, op);
    u32 h = keyh(s, op, ci), j = s->head[ci][h]; int w;
    for (w = 0; j != 0xffffffffu && w < WALK; w++, j = s->prev[ci][j]) {
        if (j < lo) return n;
        if (j > hi) continue;
        if (j + K > op) continue;
        /* L4nf: chain 0 is keyed by the 2 bytes themselves (no hash), so for K == 2 they always agree */
        u32 q = K == 2 || beq(s->d, s->bstart, j, op, K) ? K : 0;
        if (q == K) { if (n >= NCAND) { *complete = 0; return n; } c[n++] = j; }
    }
    if (w >= WALK) *complete = 0;
    return n;
}
#ifndef RECOMP
#define RECOMP 24
#endif
/* code one LZO block as symbols. enc: Lst/ni from parse_block, src = the
 * block's bytes. dec: writes the block's bytes to out. */
static int ext_bytes(ST *s, ins_t *J, u8 *out, u32 *ow, int dec, u32 olim) {   /* returns z*255+fin */
    u32 z = 0;
    for (;;) {
        int v = SYM(s, F_EXT, dec ? 0 : (z < J->z ? 0 : (int)J->fin));
        if (dec) { if (*ow >= olim) lz_corrupt("block too long"); out[(*ow)++] = (u8)v; }
        if (v) return (int)(z * 255u + (u32)v);
        z++;
    }
}
/* the candidates' next bytes, one entry per distinct byte with the summed weights 256 / (rank + 2) */
_Static_assert(NCAND + 1 == 64, "alwt has 64 entries");
static const u16 alwt[NCAND + 1] = {   /* 256 / (i + 2) */
#define W4(i) 256 / ((i) + 2), 256 / ((i) + 3), 256 / ((i) + 4), 256 / ((i) + 5)
    W4(0), W4(4), W4(8), W4(12), W4(16), W4(20), W4(24), W4(28), W4(32), W4(36), W4(40), W4(44), W4(48), W4(52), W4(56), W4(60)
#undef W4
};
static void al_cands(ST *s, u32 *cand, int nc, u32 q, int comp) {
    s->alon = ALW; s->alc = comp; s->aln = 0; s->alq = (int)q;
    u32 gen = ++s->algen; const u8 *dd = s->d; u64 bs = s->bstart + q;
    for (int i = 0; i < nc; i++) { u32 b = dd[(bs + cand[i]) & DMASK]; u16 w = alwt[i];
        if (s->alstamp[b] == gen) s->alw[s->alpos[b]] += w; else { s->alstamp[b] = gen; s->alpos[b] = (u8)s->aln; s->alb[s->aln] = (u8)b; s->alw[s->aln++] = w; } }
}
/* would a match start here if the data went on as the decoded match model predicts? */
static void m4f_compute(ST *s, u32 op) {
    mm_update(s); s->m4f = 0;
    u64 mp;
    if (s->mlen > 0) mp = s->mptr; else if (s->mlen2 > 0) mp = s->mptr2; else return;
    if (mp + 4 > s->dpos) { s->m4f = 1; return; }
    u32 k = (u32)s->d[mp & DMASK] | (u32)s->d[(mp + 1) & DMASK] << 8 | (u32)s->d[(mp + 2) & DMASK] << 16 | (u32)s->d[(mp + 3) & DMASK] << 24;
    chains_upto(s, op);
    u32 h = (k * 0x9E3779B1u) >> (32 - HB), j = s->head[2][h];
    s->m4f = 1;
    for (int w = 0; j != 0xffffffffu && w < 8; w++, j = s->prev[2][j]) {
        if (op - j > 49151) break;
        if ((bget(s, j) | bget(s, j + 1) << 8 | bget(s, j + 2) << 16 | bget(s, j + 3) << 24) == k) { u32 dd = op - j; s->m4f = 2 + (dd < 64 ? 0 : dd < 1024 ? 1 : dd < 8192 ? 2 : 3); break; }
    }
}
/* literal gaps as flags: after each match, at each position, "does the next match start here?",
 * else the literal byte. lits <= 3 go in the match's instruction, longer gaps become a literal run. */
static int lf_ok(ins_t *L, long ni) {
    for (long k = 1; k < ni; k++) if (L[k].type == T_LITRUN && !(L[k - 1].type != T_LITRUN && L[k - 1].type != T_FIRSTLIT && L[k - 1].lits == 0)) return 0;
    for (long k = 0; k < ni; k++) if (L[k].type == T_FIRSTLIT && k) return 0;
    return 1;
}
static void put_ext(ST *s, u8 *out, u32 *ow, u32 E, u32 olim) {   /* (library) s: for lz_corrupt */ u32 z = (E - 1) / 255; if ((u64)*ow + z + 1 > olim) lz_corrupt("block too long"); for (u32 t = 0; t < z; t++) out[(*ow)++] = 0; out[(*ow)++] = (u8)(E - z * 255); }
/* dec: out has room for olim bytes; every decoded length, offset and count is checked against the block before use */
static u32 code_block2(ST *s, ins_t *Lst, long ni, const u8 *src, u8 *out, int trunc, u32 ulen, u32 olim) {
    int dec = s->ac.dec; u32 op = 0, ow = 0; int state = 0; long k = 0;
#define OUTB(x) do { if (ow >= olim) lz_corrupt("block too long"); out[ow++] = (u8)(x); } while (0)
#define OUTN(p, n) do { if ((u64)ow + (n) > olim) lz_corrupt("block too long"); memcpy(out + ow, (p), (n)); ow += (n); } while (0)
    ins_t dummy; memset(&dummy, 0, sizeof dummy);
    s->bstart = s->dpos; chains_reset(s); s->nvis = 0; s->exn = 0; s->exm = 0;
    s->lst = 0; s->prevtok = s->prevtok2 = 0; s->exclv = 0; s->tk = 0; s->mtype = 0; s->sf1 = s->sf2 = 0; s->pclass = 0;
#define LIT1(srcpos) ({ ex_compute(s, op, op); int v_ = SYM(s, F_LIT, dec ? 0 : src[srcpos]); if (s->gchk || !(SKIPM & 1)) { s->vis[op] = 2; s->vcnt[op] = s->nvis++; } else s->vis[op] = 4; d_put(s, (u8)v_); op++; v_; })
    /* LZO1X-1 checks fewer positions in long literal runs: offsets c, c + 1 + (c >> 5), ... from the run's start */
#define GCHK(n) do { u32 n__ = (n); if (n__ == 0) s->gnext = 0; s->gchk = s->allmode || n__ == s->gnext; if (n__ == s->gnext) s->gnext = n__ + 1 + (n__ >> 5); } while (0)
    /* the gap: n literals, then a match (or the end) */
#define GAP(nenc, lpos) ({ u32 n_ = 0; for (;;) { if (op >= ulen) break; s->gn = n_; GCHK(n_); if (M4F) m4f_compute(s, op); if (SYM(s, F_ISM, !dec && n_ == (nenc))) { s->m4f = 0; break; } int v_ = LIT1((lpos) + n_); s->m4f = 0; s->lbuf[n_] = (u8)v_; n_++; } n_; })
    {
        ins_t *I = dec ? &dummy : &Lst[0];
        int b = SYM(s, F_FIRST, dec ? 0 : (I->type == T_FIRSTLIT ? I->S : 0));
        if (b > 17) {
            if (dec) OUTB(b);
            u32 t = (u32)b - 17;
            if (dec && t > ulen) lz_corrupt("literals past the block");
            for (u32 i = 0; i < t; i++) { GCHK(i); int v = LIT1(I->litpos + i); if (dec) OUTB(v); }
            state = t < 4 ? (int)t : 4; k = 1;
        } else {
            u32 nenc = 0, lpos = 0;
            if (!dec && I->type == T_LITRUN) { nenc = I->len; lpos = I->litpos; k = 1; }
            s->prevL = 0; s->lastlits = 0;
            u32 n = GAP(nenc, lpos);
            if (n) {
                if (dec) { if (n - 3 <= 15) OUTB(n - 3); else { OUTB(0); put_ext(s, out, &ow, n - 3 - 15, olim); } OUTN(s->lbuf, n); }
                state = 4;
            }
            s->lastlits = n;
        }
        s->lst = state;
    }
    for (;;) {
        if (trunc) { if (SYM(s, F_TSTOP, !dec && k >= ni)) return ow; }
        else if (!dec && k >= ni) return ow;
        ins_t *J = dec ? &dummy : &Lst[k];
        if (op >= ulen) {   /* the end */
            int S = SYM(s, F_TOK0, dec ? 0 : J->S);
            if (dec) OUTB(S);
            if ((S & 7) == 0) ext_bytes(s, J, out, &ow, dec, olim);
            int v = SYM(s, F_LITS, dec ? 0 : J->eosv);
            if (dec) { OUTB(v); OUTB(0); }
            return ow;
        }
        int cls = J->type == T_SHORT ? 1 : 2;
        s->mtype = 0;
        cls = SYM(s, F_CLASS, cls);
        if (dec && cls != 1 && cls != 2) lz_corrupt("bad match class");
        s->pclass = (u32)cls;
        u32 type, len, off, omin = 1, omax = 49151, K = 3, q = 0;
        u32 src_j = dec ? 0 : op - J->off, jl = dec ? 0 : J->len;
        u32 cand[NCAND]; int nc = 0;
        s->cb = -1; s->cn = 0; s->L = 0; s->sf1 = s->sf2 = 0;
        if (cls == 1 || !s->allmode) {
            /* short match, or LZO1X-1 long match: content until one source is left, the rank, then the length */
            if (cls == 1) { type = T_SHORT; omin = state == 4 ? 2049 : 1; omax = omin + 1023; K = state == 4 ? 3 : 2; s->mtype = T_SHORT; }
            else { s->mtype = 7; if (SYM(s, F_L4, dec ? 0 : J->len >= 4)) K = 4; }
            int comp = 0;
            while (q < K) {
                s->q = q; ex_compute(s, op + q, op + 1);
                if (q == 1) { chains_upto(s, op + 1); s->alon = ALW ? 2 : 0; s->alc = 1; s->alq = 1; } else if (q >= 2) al_cands(s, cand, nc, q, comp); else s->alon = 0;
                if (dec && op + q >= ulen) lz_corrupt("match past the block");
                int v = SYM(s, F_MC, dec ? 0 : (int)bget(s, src_j + q)); d_put(s, (u8)v); q++; s->alon = 0;
                if (q >= 2) {
                    nc = candidates_c(s, op, q, omin, omax, cand, &comp);
                    if (nc <= 1) break;
                    s->cb = (int)bget(s, cand[0] + q); s->cn = (u32)nc;
                }
            }
            s->K = q; s->ncand = (u32)nc;
            int r = NCAND;
            if (!dec) for (int i = 0; i < nc; i++) if (cand[i] == src_j) { r = i; break; }
            { int r0 = SYM(s, F_RANK0, r == 0); r = r0 ? 0 : 1 + SYM(s, F_RANK, r - 1); }
            if (r < nc) off = op - cand[r];
            else {
                u32 e2 = dec ? 0 : J->off - omin;
                u32 elo = (u32)SYM(s, F_OESC, (int)(e2 & 255)), ehi = (u32)SYM(s, F_OESC, (int)(e2 >> 8));
                off = omin + (elo | ehi << 8);
                if (dec && (off > op || off > omax)) lz_corrupt("bad match offset");
            }
            if (dec && op + K > ulen) lz_corrupt("match past the block");
            u32 sj = op - off, f1 = 15;
            for (u32 i = 0; i < 15; i++) { u32 p = sj + q + i; if (p >= op) break; if (s->vis[p]) { f1 = i; break; } }
            u32 la = s->vis[sj] ? s->lenat[sj] : 0;
            s->sf1 = f1; s->sf2 = la == 0 ? (s->vis[sj] ? 1u : 0u) : la < 30 ? la : 30 + (la > 64);
            u32 i = q;
            while (i < K) { d_put(s, s->d[(s->dpos - off) & DMASK]); i++; }
            if (cls == 2 && K == 4) {
                s->lop = op; s->lulen = ulen; s->loff = off; s->lun = 1;
                for (;;) {
                    if (op + i >= ulen) break;
                    u8 X = s->d[(s->dpos - off) & DMASK];
                    s->L = i; s->lx = X; s->lsj = sj + i;
                    if (!SYM(s, F_LCONT, jl > i)) break;
                    d_put(s, X); i++;
                }
            }
            len = i;
        } else {
            /* LZO1X-999 long match: the bytes until the end (flags), then the source among those holding them all */
            int comp = 0;
            s->mtype = 7;
            while (q < 3) {
                s->q = q; ex_compute(s, op + q, op + 1);
                if (q == 1) { chains_upto(s, op + 1); s->alon = ALW ? 2 : 0; s->alc = 1; s->alq = 1; } else if (q >= 2) al_cands(s, cand, nc, q, comp); else s->alon = 0;
                if (dec && op + q >= ulen) lz_corrupt("match past the block");
                int v = SYM(s, F_MC, dec ? 0 : (int)bget(s, src_j + q)); d_put(s, (u8)v); q++; s->alon = 0;
                if (q >= 2) { nc = candidates_c(s, op, q, omin, omax, cand, &comp); s->cb = nc ? (int)bget(s, cand[0] + q) : -1; s->cn = (u32)nc; }
            }
            s->lop = op; s->lulen = ulen;
            for (;;) {
                if (op + q >= ulen) break;
                int un = 0; u8 X = 0;
                if (nc > 0) { X = (u8)bget(s, cand[0] + q); un = comp; for (int i = 1; i < nc && un; i++) if (bget(s, cand[i] + q) != X) un = 0; }
                s->L = q; s->lx = X; s->lsj = nc ? cand[0] + q : op + q - 1; s->lun = nc == 0 ? 2u : (u32)un; s->ncand = (u32)nc; s->loff = nc ? op - cand[0] : 0;
                if (!SYM(s, F_LCONT, jl > q)) break;
                u8 v;
                if (un) v = X;
                else { s->q = q; ex_compute(s, op + q, op + 1); s->cb = nc ? X : -1; s->cn = (u32)nc; if (nc) al_cands(s, cand, nc, q, comp); v = (u8)SYM(s, F_MC, dec ? 0 : (int)bget(s, src_j + q)); s->alon = 0; }
                d_put(s, v); q++;
                if (!comp && q <= RECOMP) nc = candidates_c(s, op, q, omin, omax, cand, &comp);
                else { int m = 0; for (int i = 0; i < nc; i++) if (bget(s, cand[i] + q - 1) == v) cand[m++] = cand[i]; nc = m; }
            }
            len = q;
            s->K = q; s->ncand = (u32)nc;
            int r = NCAND;
            if (!dec) for (int i = 0; i < nc; i++) if (cand[i] == src_j) { r = i; break; }
            { int r0 = SYM(s, F_RANK0, r == 0); r = r0 ? 0 : 1 + SYM(s, F_RANK, r - 1); }
            if (r < nc) off = op - cand[r];
            else {
                u32 e2 = dec ? 0 : J->off - omin;
                u32 elo = (u32)SYM(s, F_OESC, (int)(e2 & 255)), ehi = (u32)SYM(s, F_OESC, (int)(e2 >> 8));
                off = omin + (elo | ehi << 8);
                if (dec && (off > op || off > omax)) lz_corrupt("bad match offset");
            }
        }
        if (cls == 2) {
            s->L = len;
            if (off <= 2048 && len <= 8) type = SYM(s, F_TYPEX, dec ? 0 : J->type == T_M2) ? T_M2 : T_M3;
            else type = off > 16384 ? T_M4 : T_M3;
            s->mtype = type;
        }
        if (dec && op + len > ulen) lz_corrupt("match past the block");
        s->vis[op] = 1; s->vcnt[op] = s->nvis++; s->lenat[op] = (u16)(len > 65535 ? 65535 : len);
        s->exclv = 1; s->excl = s->d[(s->dpos - off) & DMASK];
        op += len; s->mend = op;
        s->lastoff = off; s->prevL = len;
        k++;
        /* the gap after the match */
        u32 nenc = 0, lpos = 0;
        if (!dec) { nenc = J->lits; lpos = J->litpos; if (!nenc && k < ni && Lst[k].type == T_LITRUN) { nenc = Lst[k].len; lpos = Lst[k].litpos; k++; } }
        u32 n = GAP(nenc, lpos);
        u32 lits = n <= 3 ? n : 0, S;
        if (type == T_SHORT) S = lits;
        else if (type == T_M2) S = (len - 1) << 5 | lits;
        else if (type == T_M3) S = 32 | (len - 2 <= 31 ? len - 2 : 0);
        else S = 16 | (len - 2 <= 7 ? len - 2 : 0);
        if (dec) {
            if (type == T_SHORT) { u32 o = off - omin; OUTB(lits | (o & 3) << 2); OUTB(o >> 2); }
            else if (type == T_M2) { u32 o = off - 1; OUTB(S | (o & 7) << 2); OUTB(o >> 3); }
            else {
                u32 o = type == T_M3 ? off - 1 : off - 16384;
                OUTB(type == T_M3 ? S : S | (o >> 14) << 3);
                if ((S & (type == T_M3 ? 31 : 7)) == 0) put_ext(s, out, &ow, len - 2 - (type == T_M3 ? 31 : 7), olim);
                u32 v = (o & 16383) << 2 | lits; OUTB(v); OUTB(v >> 8);
            }
            if (n >= 4) { if (n - 3 <= 15) OUTB(n - 3); else { OUTB(0); put_ext(s, out, &ow, n - 3 - 15, olim); } }
            OUTN(s->lbuf, n);
        }
        s->lastlits = n; s->prevtok2 = s->prevtok; s->prevtok = S;
        state = n <= 3 ? (int)n : 4; s->lst = state;
    }
#undef LIT1
#undef GAP
#undef OUTB
#undef OUTN
}
/* ================= driver ================= */
static void driver(ST *s, IO *io, ins_t *Lst, u8 *tmp) {
    while (io->pos < io->n) {
        /* a member: magic */
        u64 mstart = io->pos; int ok = 1;
        for (int i = 0; i < 9; i++) { int v = RAWB(s, io, F_HDR); if (v < 0) return; if (v != lzop_magic[i]) { ok = 0; break; } }
        if (!ok) goto trail;
        u32 flags = 0; int method = 0, hl;
        for (;;) {
            int v = RAWB(s, io, F_HDR); if (v < 0) return;
            hl = hdr_need(io->buf + mstart, (int)(io->pos - mstart), &flags, &method);
            if (hl < 0 || io->pos - mstart > 400) goto trail;
            if (hl > 0 && (u64)hl == io->pos - mstart) break;
        }
        s->method = method; s->allmode = method == 3;
        for (;;) {
            u8 bh[24];
            for (int i = 0; i < 4; i++) { int v = RAWB(s, io, F_BLK); if (v < 0) return; bh[i] = (u8)v; }
            u32 ulen = be32(bh);
            if (!ulen) break;
            for (int i = 4; i < 8; i++) { int v = RAWB(s, io, F_BLK); if (v < 0) return; bh[i] = (u8)v; }
            u32 clen = be32(bh + 4);
            int k = 0; if (flags & 1) k++; if (flags & 0x100) k++; if (clen < ulen) { if (flags & 2) k++; if (flags & 0x200) k++; }
            for (int i = 0; i < 4 * k; i++) { int v = RAWB(s, io, F_BLK); if (v < 0) return; }
            if (clen == 0 || clen > ulen || ulen > MAXBLOCK) goto trail;
            int trunc = clen > io->n - io->pos; u32 avail = trunc ? (u32)(io->n - io->pos) : clen;
            if (clen == ulen) {
                s->exn = 0; s->exm = 0; for (u32 i = 0; i < avail; i++) { int v = RAWB(s, io, F_STORED); d_put(s, (u8)v); }
                if (trunc) return;
                continue;
            }
            /* LZO block: symbols if it parses and re-serializes exactly */
            long ni = -1; u32 used = 0;
            if (!io->dec) { ni = parse_block(io->buf + io->pos, avail, ulen, Lst, (long)MAXBLOCK, trunc, &used); if (ni > 0 && !lf_ok(Lst, ni)) ni = -1; }
            int mode = SYM(s, F_MODE, io->dec ? 0 : ni > 0);
            if (!mode) { for (u32 i = 0; i < avail; i++) RAWB(s, io, F_RAW); if (trunc) return; continue; }
            io_need(io, avail); if (!io->buf) lz_corrupt("out of memory"); memset(s->vis, 0, ulen);
            if (io->dec) { used = code_block2(s, NULL, 0, NULL, io->buf + io->pos, trunc, ulen, avail); if (used > avail || (!trunc && used != clen)) lz_corrupt("block length"); }
            else { code_block2(s, Lst, ni, io->buf + io->pos, tmp, trunc, ulen, avail); if (!trunc) used = clen; }
            io->pos += used;
            if (trunc) { while (io->pos < io->n) RAWB(s, io, F_RAW); return; }
        }
        continue;
    trail:
        while (io->pos < io->n) RAWB(s, io, F_RAW);
    }
}

/* ---- standalone program: none (the library's entry points are written by tools/cm/gen.py) */
