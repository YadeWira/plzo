/* SPDX-License-Identifier: MIT (plzo; lzocm, our own code: see tools/cm/README.md) */
/* L3 defaults (c36): RO reordered match coding, candidate list speedups, MC contexts without 1 and 3 */
#ifndef NORO
#define RO 1
#endif
#define CFILT 1
#define FWALK 1
#define FDEDUP 1
#ifndef TYC
#define TYC 1
#endif
#ifndef PMC
#define PMC 1, 2, 3, 5, 7, 8, 9, 10, 11, 12, 14, 15   /* (merged) contexts 1 and 3 back: affordable with the gathers */
#endif
#ifndef FASTT
#define FASTT 1600   /* (merged) was 1400: +39M INSTR, -4.5 KB */
#endif
#ifndef PTOK
#define PTOK 2, 4, 6, 8, 10, 13, 15
#endif
#define SUCC 1
#define VSORT 1
#ifndef SUCCN
#define SUCCN 2
#endif
#ifndef VCTX
#define VCTX 3
#endif
#ifndef SUCCN
#define SUCCN 8
#endif
#ifndef SNMAX
#define SNMAX 8
#endif
#ifndef W1
#define W1 256
#endif
#ifndef N1
#define N1 63
#endif
#ifndef QVB
#define QVB 0
#endif
#ifndef QV
#define QV 2
#endif
#if QV == 1
#ifndef NCH
#define NCH 4
#endif
#else
#ifndef NCH
#define NCH 3
#endif
#endif
#ifndef VCTX
#define VCTX 1
#endif
#ifndef VR
#define VR 5
#endif
#ifndef C12V
#define C12V 1
#endif
#ifndef PMC
#define PMC 1, 2, 3, 5, 7, 8, 9, 10, 11, 12, 14, 15
#endif
#ifndef VOTE
#define VOTE nm + 2
#endif
#ifndef VDEDUP
#define VDEDUP 1
#endif
#ifndef CBIN
#define CBIN 1
#endif
#ifndef NOG14
#define NOG14 1
#endif
#ifndef FSSE
#define FSSE 1
#endif
#ifndef TOKMERGE
#define TOKMERGE 1
#endif
#ifndef GC0
#define GC0 1
#endif
#ifndef G1LIT
#define G1LIT 1
#endif
#ifndef MFSEL
#define MFSEL 1
#endif
#ifndef M2Q
#define M2Q 1
#endif
#ifndef TOKM3
#define TOKM3 1
#endif
#ifndef LITSEL
#define LITSEL 1
#endif
#ifndef MINIT
#define MINIT (1 << 11)
#endif
#ifndef APMW
#define APMW 12
#endif
#ifndef FLR
#define FLR 2
#endif
#ifndef APMR
#define APMR 7
#endif
#ifndef PMC
#define PMC 0, 1, 2, 3, 5, 7, 8, 9, 10, 11, 12, 14, 15
#endif
#ifndef PTOK
#define PTOK 2, 3, 4, 6, 8, 10, 13, 15
#endif
#ifndef NHASH
#define NHASH 1
#endif
#ifndef TBITS
#define TBITS 18, 16, 24, 23, 23, 23, 22, 23, 22, 22, 22, 22, 22, 22, 23, 23
#endif
#define CHASH 1
#define SQB 1
#ifndef TWOAPM
#define ONEAPM 1
#endif
#ifndef PMC
#define PMC 2, 3, 4, 5, 7, 9, 10, 11, 12, 14, 15
#endif
#ifndef PTOK
#define PTOK 2, 4, 6, 8, 10, 12, 13, 15
#endif
#ifndef NOMX16
#define MX16 1
#endif
#define SMSLOW 1
#define MMROLL 1
#ifndef NOSPEC
#define SPEC 1
#endif
#ifndef MLR
#define MLR 56
#endif
#ifndef FASTT
#define FASTT 1600
#endif
#ifndef SMFIX
#define SMFIX 9
#endif
#ifndef PLIT
#define PLIT 2, 3, 4, 5, 7, 8, 9, 10, 12, 13, 14, 15
#endif
#ifndef PTOK
#define PTOK 2, 3, 4, 6, 9, 10, 11, 13, 15
#endif
#ifndef MLR
#define MLR 8
#endif
#ifndef SMFIX
#define SMFIX 10
#endif
#ifndef ESKIP
#define ESKIP 120
#endif
/* lzocm v2 - prototype: an lzop file compressed as it is, byte for byte.
 * LZO1X blocks are coded as symbols: each match's offset is replaced by the
 * first bytes the match produces plus the rank of its source among earlier
 * positions holding those bytes. Blocks that do not re-serialize to their
 * exact bytes, and everything outside lzop blocks, are coded as raw bytes.
 * usage: lzocm c|d in out   |   lzocm s in   (costs per field)
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;

/* (hardening) the decoder on damaged or hostile input: every decoded length, offset and count is checked
 * against the block before use; a violation is an error (library: the call returns PLZO_CM_E_CORRUPT;
 * s is in scope wherever DCHK is used, the coder uses DCHKC) */
#define DCHK(c, why) do { if (__builtin_expect(!(c), 0)) cm_fail(s->ac.f, PLZO_CM_E_CORRUPT); } while (0)
#define DCHKC(c_, cond) do { if (__builtin_expect(!(cond), 0)) cm_fail((c_)->f, PLZO_CM_E_CORRUPT); } while (0)

/* ================= coding engine ================= */
/* (library) the read-only tables: computed once by this code (CM_TABGEN, tools/cm/gen.py tables),
 * used as constants (tab3.h): no libm, nothing written at run time */
#ifdef CM_TABGEN
static int squash_f(int d) { double x = d / 256.0; int p = (int)(4096.0 / (1.0 + exp(-x))); return p > 4095 ? 4095 : p < 1 ? 1 : p; }
static short stretch_t[4096], squash_t[4096]; static int stretch32[4096];
static void init_tables(void) {
    for (int i = 0; i < 4096; i++) squash_t[i] = (short)squash_f(i - 2048);
    int pi = 0;
    for (int x = -2047; x <= 2047; x++) { int v = squash_f(x); for (int j = pi; j <= v; j++) stretch_t[j] = (short)x; pi = v + 1; }
    for (int j = pi; j < 4096; j++) stretch_t[j] = 2047;
    for (int j = 0; j < 4096; j++) stretch32[j] = stretch_t[j];
}
#else
#include "tab3.h"
#endif
#ifdef SQB
static inline int sq(int d) { if (__builtin_expect((unsigned)(d + 2047) <= 4094u, 1)) return squash_t[d + 2048]; return d > 0 ? squash_t[4095] : squash_t[1]; }
#else
static inline int sq(int d) { if (d > 2047) d = 2047; if (d < -2047) d = -2047; return squash_t[d + 2048]; }
#endif
static inline int st(int p) { return stretch_t[p]; }

#ifdef CM_TABGEN
static int rectab[1024];
#endif
static inline void slot_upd(u32 *s, int y, int limit) {
#ifdef SMFIX
    if (y) *s += (~*s) >> SMFIX; else *s -= *s >> SMFIX; return;
#endif
    u32 v = *s; int n = v & 1023; int p = (int)(v >> 10);
    int d = (y ? (1 << 22) - 1 : 0) - p;
    p += (int)(((long long)d * rectab[n]) >> 16);
    if (n < limit) n++;
    *s = ((u32)p << 10) | (u32)n;
}
/* bit histories: a state is a pair (n0, n1) of recent counts, at most 30;
 * the opposite count is halved (+1) when above 2. 216 states, 0 = (0, 0). */
#ifndef SLIM
#define SLIM 30
#endif
#ifdef CM_TABGEN
static u8 nex[256][2]; static int sn0[256], sn1[256], nstates;
static u8 nex0[256], nex1[256];   /* (library) nex's columns (were filled in st_init) */
static u32 sminit_t[256];   /* (library) a state map's initial slots (were computed in st_init, with doubles) */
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
    for (int i = 0; i < 256; i++) { nex0[i] = nex[i][0]; nex1[i] = nex[i][1]; }
    for (int k = 0; k < 256; k++) { double pp = (sn1[k] * 2 + 1.0) / (2.0 * (sn0[k] + sn1[k]) + 2); sminit_t[k] = (u32)(pp * ((1u << 22) - 1)) << 10; }
    for (int i = 0; i < 1024; i++) rectab[i] = 65536 / (i + 2);
}
#endif
#ifdef CHASH
static inline u32 hash2(u32 a, u32 b) { u32 h = (a + 1) * 0x9E3779B1u ^ b * 0x85EBCA77u; return h ^ (h >> 15); }
#else
static inline u32 hash2(u32 a, u32 b) { u32 h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u) * 0x85EBCA77u; h ^= h >> 15; h *= 0xC2B2AE3Du; return h ^ (h >> 13); }
#endif

#define NM 16
#ifndef NMT
#define NMT 16
#endif
#define MAXIN (NM + 4)
#define XN 24   /* mixer inputs, padded */
#ifdef MX16
typedef short xt;
#define XS 32
#define XR 15
#else
typedef int xt;
#define XS XN
#define XR 7
#endif
typedef struct { int n; int *w; int x[4]; int sel; int pr; xt *v; } mixer;
static void mx_init(cm_ctx *cmx, mixer *m, int n, int nsel) { m->n = n;   /* (library) malloc: 64-byte aligned */
#ifdef MX16
    if (n <= 4) { m->w = malloc(sizeof(int) * (size_t)n * nsel + 64); for (int i = 0; i < n * nsel; i++) m->w[i] = (1 << 16) / 4; }
    m->v = malloc(sizeof(xt) * (size_t)XS * nsel + 64); for (size_t i = 0; i < (size_t)XS * nsel; i++) m->v[i] = MINIT;
#else
    m->w = malloc(sizeof(int) * (size_t)n * nsel + 64); for (int i = 0; i < n * nsel; i++) m->w[i] = (1 << 16) / 4;
    m->v = (xt *)m->w;
#endif
}
static inline int mx_dot(mixer *m) { int *w = m->w + m->sel * m->n; int d = 0; for (int i = 0; i < m->n; i++) d += m->x[i] * (w[i] >> 8); int dd = d >> 8; m->pr = sq(dd); return dd; }
static inline int dotx(const int *__restrict w, const int *__restrict x) { int d = 0; for (int i = 0; i < XN; i++) d += x[i] * (w[i] >> 8); return d >> 8; }
static inline void updx(int *__restrict w, const int *__restrict x, int err) { for (int i = 0; i < XN; i++) w[i] += (x[i] * err + 0x8000) >> 16; }
static inline int mxx_dot(mixer *m, const int *x) { int dd = dotx(m->w + m->sel * XN, x); m->pr = sq(dd); return dd; }
static inline void mxx_upd(mixer *m, const int *x, int y, int lr) { updx(m->w + m->sel * XN, x, ((y << 12) - m->pr) * lr); }
static inline void mx_upd(mixer *m, int y, int lr) { int err = ((y << 12) - m->pr) * lr; int *w = m->w + m->sel * m->n; for (int i = 0; i < m->n; i++) w[i] += (m->x[i] * err + 0x8000) >> 16; }

typedef struct { u16 *t; int idx; } apm;
static void apm_init(cm_ctx *cmx, apm *a, int n) { a->t = malloc(sizeof(u16) * n * 33); u16 row[33]; for (int j = 0; j < 33; j++) row[j] = (u16)(sq((j - 16) * 128) * 16); for (int i = 0; i < n; i++) memcpy(a->t + i * 33, row, sizeof row); }
static inline int apm_p(apm *a, int pr, int cx) { int s = st(pr) + 2048; int lo = s >> 7, w = s & 127; a->idx = cx * 33 + lo + (w >> 6);
    return (a->t[cx * 33 + lo] * (128 - w) + a->t[cx * 33 + lo + 1] * w) >> 11; }
static inline void apm_upd(apm *a, int y, int rate) { int g = (y << 16) + (y << rate) - y - y; a->t[a->idx] += (g - a->t[a->idx]) >> rate; }

/* (library) f: the call's context, whose output (encoding) or input (decoding) is the coded stream */
typedef struct { u32 x1, x2, x; cm_ctx *f; int dec, neof; } coder;
static void ac_init(coder *c, cm_ctx *f, int dec) { c->x1 = 0; c->x2 = 0xffffffff; c->x = 0; c->f = f; c->dec = dec; c->neof = 0;
    if (dec) for (int i = 0; i < 4; i++) { int ch = cm_getc(f); c->x = (c->x << 8) | (u32)(ch == CM_EOF ? 0 : ch); } }
static inline int ac_code(coder *c, int y, int p) {
    u32 xm = c->x1 + (u32)(((u64)(c->x2 - c->x1) * (u32)p) >> 12);
    if (c->dec) y = c->x <= xm;
    if (y) c->x2 = xm; else c->x1 = xm + 1;
    while (((c->x1 ^ c->x2) & 0xff000000) == 0) {
        if (!c->dec) cm_putc(c->f, (int)(c->x2 >> 24));
        else { int ch = cm_getc(c->f); if (ch == CM_EOF) { ch = 0; DCHKC(c, ++c->neof <= 16); } c->x = (c->x << 8) | (u32)ch; }   /* (hardening) a few bytes past the end are 0 (a trimmed flush), more is damage */
        c->x1 <<= 8; c->x2 = (c->x2 << 8) | 255;
    }
    return y;
}
static void ac_flush(coder *c) { cm_putc(c->f, (int)(c->x1 >> 24)); cm_putc(c->f, 255); cm_putc(c->f, 255); cm_putc(c->f, 255); }

/* ================= fields ================= */
enum { F_HDR, F_BLK, F_STORED, F_LIT, F_MC, F_FIRST, F_TOK0, F_TOK13, F_TOK4, F_EXT, F_LITS, F_EOS, F_RANK, F_OESC, F_MODE, F_RAW, F_CLASS, F_LRUN, F_RANK0, F_MCF, F_TYPE, NF };
static const char *fname[NF] = { "header", "blockhdr", "stored", "literal", "matchbyte", "first", "tok st0", "tok st1-3", "tok st4",
                                 "extlen", "lits", "eos", "rank", "off esc", "mode", "raw", "class", "litrun", "rank0", "mcflag", "type" };
static int isdata(int f) { return f == F_STORED || f == F_LIT || f == F_MC || f == F_MCF; }

/* ================= shared state ================= */
#define DBITS 24
#define DSIZE (1u << DBITS)
#define DMASK (DSIZE - 1)
#ifndef MTBITS
#define MTBITS 22
#endif
#define MAXBLOCK (8u << 20)
#define NCAND 63
#define WALK 4096
#define HB 16

typedef struct {
    /* coder */
    coder ac; int dec;
    u32 cmbits; u8 *t[NM]; u32 *sm[NM]; u32 tmask; int tsh[NM]; u32 h[NM]; u32 idx[NM];
    u8 *tbase; u32 *smbase;   /* (merged) all t[i] in one block, all sm[i] in one block: 32-bit offsets for AVX2 gathers */
    mixer mx1, mx2, mx3, mf; apm a1, a2, a3;
    xt x[32] __attribute__((aligned(64)));
    int field, c0, pr, mb, cb; u32 c4, cn; u8 cnb[64]; u16 vt[2][1024]; u8 dv[64], dc[64]; int ndv, trunc; u32 coff; u32 dstamp, dmark[256]; u8 dpos_[256]; u32 fK, fop, fomin, fomax; int fn, fok; u32 sins; u8 sv1[256][8], sc1[256][8], sn1[256];
    u64 cnt[NF];
    /* decoded history */
    u8 *d; u64 dpos, bstart;
    u32 *mt; u64 mptr, mseen; u32 mlen;
    u32 *mt2; u64 mptr2; u32 mlen2; int mb2;
    /* lzo state, for contexts */
    int lst, method, allmode; u32 prevtok, prevtok2, lastoff, lastlits, tk, q, L, K, ncand, mtype;
    int exclv; u8 excl; int pv, pk, pmiss;
    /* block chains */
    u8 *vis; u16 *lenat; u32 *head[4], *prev[4]; u32 ins[4]; u32 *vl, nvl;
    u32 sf1, sf2, prevL, pclass, srcok, word; int mi; u32 h6, h4, lix, lsh;
} ST;

static inline u8 dback(ST *s, u32 k) { return k <= s->dpos ? s->d[(s->dpos - k) & DMASK] : 0; }

static void mm_update(ST *s) {   /* decoded match model */
    while (s->mseen < s->dpos) {
        u8 c = s->d[s->mseen & DMASK]; s->mseen++;
        if (s->mlen > 0 && s->d[s->mptr & DMASK] == c) { s->mlen++; s->mptr++; } else s->mlen = 0;
#ifdef MMROLL
        s->h6 = s->h6 * 0x2F0B3D1u + c - (s->mseen >= 7 ? s->d[(s->mseen - 7) & DMASK] * 0x634D7DE1u : 0u); s->h4 = s->h4 << 8 | c;
        if (s->mseen >= 6) {
            u32 h = (s->h6 * 0x9E3779B1u) >> (32 - MTBITS);
#else
        if (s->mseen >= 6) {
            u32 h = 0; for (u32 k = 1; k <= 6; k++) h = h * 0x2F0B3D1 + s->d[(s->mseen - k) & DMASK];
            h = (h * 0x9E3779B1u) >> (32 - MTBITS);
#endif
            if (s->mlen == 0) { u32 c2 = s->mt[h]; if (c2 && s->mseen - c2 < DSIZE - 64) { s->mptr = c2; s->mlen = 1; } }
            s->mt[h] = (u32)s->mseen;
        }
        if (s->mlen2 > 0 && s->d[s->mptr2 & DMASK] == c) { s->mlen2++; s->mptr2++; } else s->mlen2 = 0;
        if (s->mseen >= 4) {
#ifdef MMROLL
            u32 h = s->h4;
#else
            u32 h = (u32)s->d[(s->mseen - 1) & DMASK] | (u32)s->d[(s->mseen - 2) & DMASK] << 8 | (u32)s->d[(s->mseen - 3) & DMASK] << 16 | (u32)s->d[(s->mseen - 4) & DMASK] << 24;
#endif
            h = (h * 0x9E3779B1u) >> (32 - 20);
            if (s->mlen2 == 0) { u32 c2 = s->mt2[h]; if (c2 && s->mseen - c2 < DSIZE - 64) { s->mptr2 = c2; s->mlen2 = 1; } }
            s->mt2[h] = (u32)s->mseen;
        }
    }
}
static inline void d_put(ST *s, u8 c) { s->d[s->dpos & DMASK] = c; s->dpos++; u32 l = c | 32u; s->word = (l >= 'a' && l <= 'z') ? s->word * 0x2C9277B5u + l : 0; }

#ifndef PLIT
#define PLIT 1, 2, 3, 4, 5, 7, 8, 9, 10, 11, 12, 13, 14, 15
#endif
#ifndef PMC
#define PMC 2, 3, 4, 7, 8, 9, 10, 11, 12, 14, 15
#endif
#ifndef PTOK
#define PTOK 2, 3, 4, 6, 7, 9, 10, 11, 13, 15
#endif
#ifndef NMIX
#define NMIX 3
#endif
#ifndef SLIMIT
#define SLIMIT 1023
#endif
#ifndef PRAW
#define PRAW 0, 3, 11
#endif
static const int plit[] = { PLIT }, pmc[] = { PMC }, ptok[] = { PTOK }, praw[] = { PRAW };
#define NPRAW ((int)(sizeof praw / sizeof *praw))
#define NPLIT ((int)(sizeof plit / sizeof *plit))
#define NPMC ((int)(sizeof pmc / sizeof *pmc))
#define NPTOK ((int)(sizeof ptok / sizeof *ptok))
#ifndef PMCF
#define PMCF 0, 1, 2, 3, 4, 5, 6, 7
#endif
static const int pmcf[] = { PMCF };
#define NPMCF ((int)(sizeof pmcf / sizeof *pmcf))
#ifdef PTOK2
static const int ptok2[] = { PTOK2 };
#define NPTOK2 ((int)(sizeof ptok2 / sizeof *ptok2))
#define ISMINOR(f) ((f) == F_RANK0 || (f) == F_EOS || (f) == F_LITS || (f) == F_EXT || (f) == F_RANK || (f) == F_LRUN || (f) == F_OESC || (f) == F_MODE || (f) == F_FIRST)
#else
#define ISMINOR(f) 0
#endif
#ifdef CM_TABGEN
static u32 msk_lit, msk_mc, msk_tok, msk_raw, msk_mcf, msk_tok2;
static void init_masks(void) {
    for (int i = 0; i < NPLIT; i++) msk_lit |= 1u << plit[i];
    for (int i = 0; i < NPMC; i++) msk_mc |= 1u << pmc[i];
    for (int i = 0; i < NPTOK; i++) msk_tok |= 1u << ptok[i];
#ifdef PTOK2
    for (int i = 0; i < NPTOK2; i++) msk_tok2 |= 1u << ptok2[i];
#endif
    for (int i = 0; i < NPRAW; i++) msk_raw |= 1u << praw[i];
    for (int i = 0; i < NPMCF; i++) msk_mcf |= 1u << pmcf[i];
}
#define CM_TABGEN_INIT() do { init_tables(); init_states(); init_masks(); } while (0)
#define CM_TABGEN_LIST(X, X1) \
    X(short, stretch_t, "static const short stretch_t[4096] __attribute__((unused))"); \
    X(short, squash_t, "static const short squash_t[4096] __attribute__((unused))"); \
    X(int, stretch32, "static const int stretch32[4096] __attribute__((unused))"); \
    X(int, rectab, "static const int rectab[1024] __attribute__((unused))"); \
    X(u8, nex, "static const u8 nex[256][2] __attribute__((unused))"); \
    X(int, sn0, "static const int sn0[256] __attribute__((unused))"); \
    X(int, sn1, "static const int sn1[256] __attribute__((unused))"); \
    X1(int, nstates, "static const int nstates __attribute__((unused))"); \
    X(u8, nex0, "static const u8 nex0[256] __attribute__((unused))"); \
    X(u8, nex1, "static const u8 nex1[256] __attribute__((unused))"); \
    X(u32, sminit_t, "static const u32 sminit_t[256] __attribute__((unused))"); \
    X1(u32, msk_lit, "static const u32 msk_lit __attribute__((unused))"); \
    X1(u32, msk_mc, "static const u32 msk_mc __attribute__((unused))"); \
    X1(u32, msk_tok, "static const u32 msk_tok __attribute__((unused))"); \
    X1(u32, msk_raw, "static const u32 msk_raw __attribute__((unused))"); \
    X1(u32, msk_mcf, "static const u32 msk_mcf __attribute__((unused))"); \
    X1(u32, msk_tok2, "static const u32 msk_tok2 __attribute__((unused))")
#endif
static void set_ctx(ST *s) {
    int f = s->field; u32 F = (u32)f << 24;
    mm_update(s);
    if (isdata(f)) {
        u32 M = f == F_MC ? msk_mc : msk_lit;
        u32 d1, d2, d3, d4, d5, d6, d7, d8;
        if (s->dpos >= 8) { const u8 *D = s->d; u64 p = s->dpos;
            d1 = D[(p - 1) & DMASK]; d2 = D[(p - 2) & DMASK]; d3 = D[(p - 3) & DMASK]; d4 = D[(p - 4) & DMASK];
            d5 = D[(p - 5) & DMASK]; d6 = D[(p - 6) & DMASK]; d7 = D[(p - 7) & DMASK]; d8 = D[(p - 8) & DMASK]; }
        else { d1 = dback(s, 1); d2 = dback(s, 2); d3 = dback(s, 3); d4 = dback(s, 4); d5 = dback(s, 5); d6 = dback(s, 6); d7 = dback(s, 7); d8 = dback(s, 8); }
        u32 o2 = d1 | d2 << 8, o3 = o2 | d3 << 16, o4 = o3 | d4 << 24;
        int mb = s->mlen > 0 ? s->d[s->mptr & DMASK] : -1;
        u32 g = f == F_MC ? 1u + (s->q > 3 ? 3 : s->q) : f == F_LIT ? 5u : 0u;     /* data group */
        if (f == F_MCF) {
            u32 pv = (u32)s->pv, k = (u32)s->pk, q = s->q > 3 ? 3 : s->q, ql = q | k << 2 | (u32)s->allmode << 4;
            u32 mlq = s->mlen > 15 ? 15 : s->mlen, ml2 = s->mlen2 > 15 ? 15 : s->mlen2;
            int mb2 = s->mlen2 > 0 ? s->d[s->mptr2 & DMASK] : -1;
            u32 agree = (u32)(mb == (int)pv) | (u32)(mb2 == (int)pv) << 1 | (u32)(s->cb == (int)pv) << 2;
            M = msk_mcf;
#define HF(k, e) if (M >> (k) & 1) s->h[k] = hash2(40 + k, e)
            HF(0, pv | ql << 8);
            HF(1, pv | d1 << 8 | ql << 16);
            HF(2, pv | o2 << 8 | k << 24);
            HF(3, hash2(o4, pv | ql << 8));
            HF(4, agree | mlq << 3 | ml2 << 7 | ql << 11 | (s->cn > 3 ? 3 : s->cn) << 17);
            HF(5, s->word ^ pv << 24 ^ ql << 20);
            if (M >> 6 & 1) { u32 h7 = ((((((d1 * 0x2F0B3D + d2) * 0x2F0B3D + d3) * 0x2F0B3D + d4) * 0x2F0B3D + d5) * 0x2F0B3D + d6) * 0x2F0B3D + d7) * 0x2F0B3D + d8; s->h[6] = hash2(46, h7 ^ pv << 24 ^ k << 22); }
            HF(7, pv | (s->L > 15 ? 15 : s->L) << 8 | s->mtype << 12 | ql << 16);
            HF(8, agree | ql << 3 | d1 << 9 | mlq << 17);
            HF(9, pv | (s->exclv ? 256u + s->excl : 0u) << 8 | ql << 17);
            HF(10, hash2(o3, pv | k << 8));
            HF(11, pv | d2 << 8 | d3 << 16 | k << 24);
            HF(12, pv | (s->L > 15 ? 15 : s->L) << 8 | s->mtype << 12 | d1 << 16 | k << 24);
            HF(13, pv | d1 << 8 | d3 << 16 | d4 << 24);
            HF(14, agree | mlq << 3 | ql << 7 | (s->cn > 15 ? 15 : s->cn) << 13 | (u32)s->lst << 17);
            HF(15, pv | (u32)s->lst << 8 | ql << 12 | (u32)s->prevL << 18);
            s->mb = mb; s->mb2 = mb2;
            return;
        }
#ifndef QMASK
#define QMASK 0
#endif
#define H(k, e) if (M >> (k) & 1) s->h[k] = hash2((k) | ((QMASK >> (k) & 1) ? g << 8 : 0u), e)
#ifdef GC0
        H(0, g >= 5 ? g : 1);
#else
        H(0, g);
#endif
#ifdef G1LIT
        H(1, d1 | (g >= 5 ? g : 1) << 8);
#else
        H(1, d1 | g << 8);
#endif
        H(2, o2);
        H(3, o3);
        H(4, o4);
        H(5, hash2(o4, d5 | d6 << 8));
        if (M >> 6 & 1) { u32 h7 = ((((((d1 * 0x2F0B3D + d2) * 0x2F0B3D + d3) * 0x2F0B3D + d4) * 0x2F0B3D + d5) * 0x2F0B3D + d6) * 0x2F0B3D + d7) * 0x2F0B3D + d8; s->h[6] = hash2(6 | ((QMASK >> 6 & 1) ? g << 8 : 0u), h7); }
        H(7, s->word);
        u32 ex = s->pmiss ? (u32)s->pmiss | 512u : s->exclv ? 256u + s->excl : 0u;
        u32 gc = g >= 5 ? g : 1;
#ifdef GC8
        H(8, gc << 16 | ex);
#else
        H(8, g << 16 | ex);
#endif
#ifdef GC9
        H(9, ex | d1 << 10 | gc << 18);
#else
        H(9, ex | d1 << 10 | g << 18);
#endif
        H(10, (mb < 0 ? 0u : 256u + (u32)mb) | (s->mlen > 15 ? 15u : s->mlen) << 9);
#ifdef GC11
        H(11, gc << 16 | (u32)(f == F_MC ? (s->L > 15 ? 15 : s->L) << 4 | s->mtype : 0) << 8 | d1);
#else
        H(11, g << 16 | (u32)(f == F_MC ? (s->L > 15 ? 15 : s->L) << 4 | s->mtype : 0) << 8 | d1);
#endif
        if (M >> 12 & 1) {
#ifdef C12V
            if (f == F_MC) s->h[12] = s->cb < 0 ? hash2(12, s->q << 11 | (u32)s->allmode << 15) : hash2(hash2(12, (u32)s->dv[0] | (u32)(s->ndv > 1 ? s->dv[1] : 0) << 8 | (u32)(s->ndv > 3 ? 3 : s->ndv) << 16 | (s->q > 7 ? 7 : s->q) << 18 | (u32)s->allmode << 21), C12V == 2 ? d1 : 0);
#else
            if (f == F_MC) s->h[12] = hash2(12, (s->cb < 0 ? 0u : 256u + (u32)s->cb) | (s->cn > 3 ? 3 : s->cn) << 9 | s->q << 11 | (u32)s->allmode << 15);
#endif
            else s->h[12] = hash2(12, (mb < 0 ? 0u : 256u + (u32)mb) | d1 << 9 | g << 17);
        }
#ifdef NOG13
        H(13, o2 | (u32)s->lst << 20);
#else
        H(13, o2 | g << 16 | (u32)s->lst << 20);
#endif
#ifdef NOG14
        H(14, d2 | d3 << 8);
#else
        H(14, d2 | d3 << 8 | g << 16);
#endif
        H(15, d1 | d3 << 8 | d4 << 16);
        s->mb = mb; s->mb2 = s->mlen2 > 0 ? s->d[s->mptr2 & DMASK] : -1;
        return;
    }
    {
        u32 M = (f == F_RAW || f == F_HDR || f == F_BLK) ? msk_raw : ISMINOR(f) ? msk_tok2 : msk_tok;
#ifdef TOKMERGE
        if (f == F_TOK13 || f == F_TOK4) F = (u32)F_TOK0 << 24 | (u32)(TOKMERGE & 1 ? 0 : s->lst) << 28;
#endif
        u32 pt = s->prevtok, pt2 = s->prevtok2, lo = s->lastoff;
        u32 d1 = dback(s, 1), d2 = dback(s, 2);
        u32 Lb = s->L > 15 ? 15 : s->L, nc = s->ncand;
        u32 ml = s->mlen > 7 ? 7 : s->mlen;
        u32 mt = s->mtype, f1 = s->sf1, f2 = s->sf2, pl = s->prevL > 15 ? 15 : s->prevL;
#define G(k, e) if (M >> (k) & 1) s->h[k] = hash2(20 + k, e)
        G(0, F | mt);
        G(1, F | (u32)s->lst << 8 | mt << 12 | (u32)s->method << 16);
        G(2, F | pt << 8 | (u32)s->lst << 16 | mt << 20);
        G(3, F | (s->c4 & 0xffff));
        G(4, F | mt << 4 | f1 << 8 | f2 << 16);
        G(5, F | mt << 4 | f2 << 8 | pl << 16);
        G(6, F | d1 << 8 | d2 | mt << 20);
        G(7, F | pt << 8 | pt2);
        G(8, F | nc << 8 | s->K << 12 | Lb << 16 | mt << 20);
        G(9, F | nc << 8 | mt << 12 | (u32)s->allmode << 16 | ml << 17);
        G(10, F | (u32)s->lst << 8 | ml << 12 | mt << 16 | f1 << 20);
        G(11, F | s->lastlits << 8 | (s->c4 & 0xff) << 12 | s->pclass << 20);
        G(12, F | s->q << 8 | s->tk << 16 | f1 << 24);
#ifdef TYC
        if (f == F_TYPE) {
            if (TYC & 1) G(13, F | (s->coff >> 4) << 8 | mt << 4 | (s->q > 3 ? 3 : s->q) << 16 | f1 << 20);
            else G(13, F | (lo & 0xffff) << 8 | mt);
            if (TYC & 2) G(15, F | mt << 4 | f2 << 8 | (s->coff >> 7) << 16);
            else G(15, F | mt << 4 | d1 << 8 | (s->c4 & 0xff) << 16);
            if (TYC & 4) G(2, F | f2 << 8 | f1 << 16 | mt << 20 | (s->q > 3 ? 3 : s->q) << 24);
            else G(2, F | pt << 8 | (u32)s->lst << 16 | mt << 20);
            s->mb = -1; return;
        }
#endif
        G(13, F | (lo & 0xffff) << 8 | mt);
        G(14, F | mt << 4 | (u32)s->lst << 8 | s->prevL << 12 | s->lastlits << 20);
        G(15, F | mt << 4 | d1 << 8 | (s->c4 & 0xff) << 16);
        s->mb = -1;
    }
#undef H
#undef G
}


#include <immintrin.h>
#if defined(MX16) && !defined(__AVX2__)
/* the same arithmetic as the AVX2 code below: int32 sums that wrap, mulhrs, saturating adds */
static inline int dotn(const short *__restrict w, const short *__restrict x, int n) {
    u32 acc = 0;
    for (int i = 0; i < n; i++) acc += (u32)((int)w[i] * (int)x[i]);
    return (int)acc >> 13;
}
static inline void updn(short *__restrict w, const short *__restrict x, int err, int n) {
    int e = (short)(err >> 1);
    for (int i = 0; i < n; i++) {
        int m = (short)(((int)x[i] * e + 0x4000) >> 15);
        int v = w[i] + m; w[i] = (short)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    }
}
#elif defined(MX16)
static inline int dotn(const short *__restrict w, const short *__restrict x, int n) {
    __m256i acc = _mm256_setzero_si256();
    for (int i = 0; i < n; i += 16) acc = _mm256_add_epi32(acc, _mm256_madd_epi16(_mm256_load_si256((const __m256i *)(w + i)), _mm256_load_si256((const __m256i *)(x + i))));
    __m128i t = _mm_add_epi32(_mm256_castsi256_si128(acc), _mm256_extracti128_si256(acc, 1));
    t = _mm_add_epi32(t, _mm_shuffle_epi32(t, 0x4e)); t = _mm_add_epi32(t, _mm_shuffle_epi32(t, 0xb1));
    return _mm_cvtsi128_si32(t) >> 13;
}
static inline void updn(short *__restrict w, const short *__restrict x, int err, int n) {
    __m256i e = _mm256_set1_epi16((short)(err >> 1));
    for (int i = 0; i < n; i += 16) {
        __m256i *wp = (__m256i *)(w + i);
        _mm256_store_si256(wp, _mm256_adds_epi16(_mm256_load_si256(wp), _mm256_mulhrs_epi16(_mm256_load_si256((const __m256i *)(x + i)), e)));
    }
}
#else
static inline int dotn(const int *__restrict w, const int *__restrict x, int n) {
#ifdef __AVX2__
    __m256i acc = _mm256_setzero_si256();
    for (int i = 0; i < n; i += 8) acc = _mm256_add_epi32(acc, _mm256_mullo_epi32(_mm256_srai_epi32(_mm256_load_si256((const __m256i *)(w + i)), 8), _mm256_load_si256((const __m256i *)(x + i))));
    __m128i t = _mm_add_epi32(_mm256_castsi256_si128(acc), _mm256_extracti128_si256(acc, 1));
    t = _mm_add_epi32(t, _mm_shuffle_epi32(t, 0x4e)); t = _mm_add_epi32(t, _mm_shuffle_epi32(t, 0xb1));
    return _mm_cvtsi128_si32(t) >> 8;
#else
    int d = 0; for (int i = 0; i < n; i++) d += x[i] * (w[i] >> 8); return d >> 8;
#endif
}
static inline void updn(int *__restrict w, const int *__restrict x, int err, int n) {
#ifdef __AVX2__
    __m256i e = _mm256_set1_epi32(err), r = _mm256_set1_epi32(0x8000);
    for (int i = 0; i < n; i += 8) {
        __m256i *wp = (__m256i *)(w + i);
        __m256i d = _mm256_srai_epi32(_mm256_add_epi32(_mm256_mullo_epi32(_mm256_load_si256((const __m256i *)(x + i)), e), r), 16);
        _mm256_store_si256(wp, _mm256_add_epi32(_mm256_load_si256(wp), d));
    }
#else
    for (int i = 0; i < n; i++) w[i] += (x[i] * err + 0x8000) >> 16;
#endif
}
#endif

static inline __attribute__((always_inline)) int code_bits_t(ST *s, int field, int v, int nbits, const int *perm, const int nm, const int isd) {
    int mb = s->mb;
    u32 ml = s->mlen > 15 ? 15 : s->mlen;
#if defined(__AVX2__) && defined(MX16) && !defined(NOGATHER)
    /* (merged) the slot / state map / stretch lookups of the nm contexts with AVX2 gathers, 8 lanes at a
     * time; the same values as the scalar code (#else). Lanes >= nm point at valid memory and are not used. */
#define L3G 1
    const int NV = nm > 8 ? 2 : 1;
    u8 *const tbase = s->tbase; u32 *const smbase = s->smbase;
    u32 slo_[16] __attribute__((aligned(32))), spo_[16] __attribute__((aligned(32))), bko_[16] __attribute__((aligned(32))), chk_[16] __attribute__((aligned(32)));
    __m256i vtbo[2], vsmo[2], vhh[2], vtsv[2], vbko[2] = { _mm256_setzero_si256(), _mm256_setzero_si256() };
    {
        u32 a[4][16] __attribute__((aligned(32)));
        for (int i = 0; i < 16; i++) {
            if (i < nm) { int k = perm[i]; a[0][i] = (u32)(s->t[k] - tbase); a[1][i] = (u32)(s->sm[k] - smbase); a[2][i] = s->h[k]; a[3][i] = (u32)s->tsh[k]; }
            else { a[0][i] = 0; a[1][i] = 0; a[2][i] = 0; a[3][i] = 31; }
        }
        for (int v_ = 0; v_ < 2; v_++) {
            vtbo[v_] = _mm256_load_si256((const __m256i *)(a[0] + 8 * v_)); vsmo[v_] = _mm256_load_si256((const __m256i *)(a[1] + 8 * v_));
            vhh[v_] = _mm256_load_si256((const __m256i *)(a[2] + 8 * v_)); vtsv[v_] = _mm256_load_si256((const __m256i *)(a[3] + 8 * v_));
        }
    }
    static const short xmask_[32] = { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };
    const __m256i xkeep = _mm256_loadu_si256((const __m256i *)(xmask_ + 16 - nm));   /* -1 in lanes < nm */
#define SLP(i) (tbase + slo_[i])
#define SPP(i) (smbase + spo_[i])
#else
    u8 *tb[NM], *bk[NM], *slp[NM]; u32 *smb[NM], *spp[NM], hh[NM]; int tsv[NM];
    for (int i = 0; i < nm; i++) { tb[i] = s->t[perm[i]]; smb[i] = s->sm[perm[i]]; hh[i] = s->h[perm[i]]; tsv[i] = s->tsh[perm[i]]; }
#define SLP(i) slp[i]
#define SPP(i) spp[i]
#endif
    int nx = isd ? nm + 3 : nm + 1; nx = (nx + XR) & ~XR;
    xt *X = s->x;
    for (int i = 0; i < nx; i++) X[i] = 0;
    X[nm] = 256;
    u32 tmask = s->tmask; int tsh = 32 - (int)s->cmbits + 4;
    int c0 = 1; u32 j = 1;
    mixer *m1 = &s->mx1, *m2 = &s->mx2, *m3 = &s->mx3, *mf = &s->mf;
#ifdef M2Q
#ifdef M2L
    int m2base = field * 32 + (field == F_MC ? (int)((s->q > 7 ? 7 : s->q) << 1 | (s->exclv ? 1 : 0)) : field == F_LIT ? (int)(s->lix << 1 | s->lsh << 3 | (s->exclv ? 1 : 0)) : isd ? (int)(s->exclv ? 1 : 0) : (int)(s->ncand > 15 ? 15 : s->ncand));
#else
    int m2base = field * 32 + (field == F_MC ? (int)((s->q > 7 ? 7 : s->q) << 1 | (s->exclv ? 1 : 0)) : isd ? (int)(s->exclv ? 1 : 0) : (int)(s->ncand > 15 ? 15 : s->ncand));
#endif
#else
    int m2base = field * 32 + (isd ? (int)(s->exclv ? 1 : 0) : (int)(s->ncand > 15 ? 15 : s->ncand));
#endif
#if 1
#ifdef LITSEL
#ifdef MCSEL2
    int fsel = (field * 8 + (field == F_MC ? (s->q > 3 ? 3 : (int)s->q) | (s->cb >= 0) << 2 : field == F_LIT ? (int)(s->lix | s->lsh << 2) : isd ? 0 : (int)s->mtype)) * 256;
#else
    int fsel = (field * 8 + (field == F_MC ? (s->q > 7 ? 7 : (int)s->q) : field == F_LIT ? (int)(s->lix | s->lsh << 2) : isd ? 0 : (int)s->mtype)) * 256;
#endif
#else
    int fsel = (field * 8 + (field == F_MC ? (s->q > 7 ? 7 : (int)s->q) : isd ? 0 : (int)s->mtype)) * 256;
#endif
#else
    int fsel = (field * 8 + (isd ? 0 : (int)s->mtype)) * 256;
#endif
#ifdef TOKM3
#ifdef M3MC
    int m3sel = field == F_MC ? 256 + (int)((s->q > 7 ? 7 : s->q) << 5 | (s->cn > 15 ? 15 : s->cn) << 1 | (s->cb >= 0)) : isd ? (int)dback(s, 1) + (field == F_MCF ? 512 : 0) : 1024 + field * 64 + (int)(s->pclass & 7) * 8 + (s->lst & 7);
#else
    int m3sel = isd ? (int)dback(s, 1) + (field == F_MC ? 256 : field == F_MCF ? 512 : 0) : 1024 + field * 64 + (int)(s->pclass & 7) * 8 + (s->lst & 7);
#endif
#else
    int m3sel = isd ? (int)dback(s, 1) + (field == F_MC ? 256 : field == F_MCF ? 512 : 0) : 768 + field;
#endif
    u32 a2h = (isd ? (u32)dback(s, 1) : (s->c4 & 0xff)) << 8 ^ (u32)field << 16;
    u16 *vtp = 0; (void)vtp;
#ifdef VSORT
    u8 vsv[64]; int vcum[65], vlo = 0, vhi = 0, vmid = 0;
    if (field == F_MC && s->cb >= 0) {   /* candidate bytes sorted, with cumulative counts: the bytes matching the coded prefix are a range */
        int n = s->ndv; u8 vc[64];
        for (int i = 0; i < n; i++) { u8 v_ = s->dv[i], c_ = s->dc[i]; int k = i; while (k > 0 && vsv[k - 1] > v_) { vsv[k] = vsv[k - 1]; vc[k] = vc[k - 1]; k--; } vsv[k] = v_; vc[k] = c_; }
        vcum[0] = 0; for (int i = 0; i < n; i++) vcum[i + 1] = vcum[i] + vc[i];
        vhi = n;
    }
#endif
#ifdef VSURV
    u8 sv[64]; int nsv = 0;
    if (field == F_MC && s->cb >= 0) { nsv = (int)s->cn; memcpy(sv, s->cnb, 64); }
#endif
    for (int b = nbits - 1; b >= 0; b--) {
#ifdef L3G
        if (b == nbits - 1 || b == nbits - 5) {
            u32 nib = (u32)c0 | (u32)nbits << 12;
            for (int v_ = 0; v_ < NV; v_++) {
                __m256i ix = _mm256_mullo_epi32(_mm256_xor_si256(vhh[v_], _mm256_set1_epi32((int)nib)), _mm256_set1_epi32((int)0x9E3779B1u));
                vbko[v_] = _mm256_add_epi32(vtbo[v_], _mm256_slli_epi32(_mm256_srlv_epi32(ix, vtsv[v_]), 4));
                _mm256_store_si256((__m256i *)(bko_ + 8 * v_), vbko[v_]);
                _mm256_store_si256((__m256i *)(chk_ + 8 * v_), _mm256_and_si256(ix, _mm256_set1_epi32(255)));
            }
            for (int i = 0; i < nm; i++) { u8 *bk_ = tbase + bko_[i]; if (bk_[0] != (u8)chk_[i]) { memset(bk_, 0, 16); bk_[0] = (u8)chk_[i]; } }
            j = 1;
        }
        {
            __m256i jv = _mm256_set1_epi32((int)j), xs[2];
            for (int v_ = 0; v_ < NV; v_++) {
                __m256i so = _mm256_add_epi32(vbko[v_], jv);
                __m256i sl = _mm256_and_si256(_mm256_i32gather_epi32((const int *)tbase, so, 1), _mm256_set1_epi32(255));
                __m256i spi = _mm256_add_epi32(vsmo[v_], sl);
                __m256i spv = _mm256_i32gather_epi32((const int *)smbase, spi, 4);
                xs[v_] = _mm256_i32gather_epi32(stretch32, _mm256_srli_epi32(spv, 20), 4);
                _mm256_store_si256((__m256i *)(slo_ + 8 * v_), so); _mm256_store_si256((__m256i *)(spo_ + 8 * v_), spi);
            }
            __m256i xp = _mm256_permute4x64_epi64(_mm256_packs_epi32(xs[0], NV == 2 ? xs[1] : _mm256_setzero_si256()), 0xD8);
            __m256i xo = _mm256_load_si256((const __m256i *)X);
            _mm256_store_si256((__m256i *)X, _mm256_blendv_epi8(xo, xp, xkeep));
        }
#else
        if (b == nbits - 1 || b == nbits - 5) {
            u32 nib = (u32)c0 | (u32)nbits << 12;
            u8 chk[NM];
            for (int i = 0; i < nm; i++) {
#ifdef NHASH
                u32 ix = (hh[i] ^ nib) * 0x9E3779B1u;
                bk[i] = tb[i] + ((ix >> tsv[i]) << 4); chk[i] = (u8)ix;
#else
                u32 ix = hh[i] + nib * 0x9E3779B1u; ix ^= ix >> 16; ix *= 0x85EBCA77u; ix ^= ix >> 13;
                bk[i] = tb[i] + ((ix & tmask) << 4); chk[i] = (u8)(ix >> 24);
#endif
                __builtin_prefetch(bk[i], 1);
            }
            for (int i = 0; i < nm; i++)
                if (bk[i][0] != chk[i]) { memset(bk[i], 0, 16); bk[i][0] = chk[i]; }
            j = 1;
        }
        for (int i = 0; i < nm; i++) {
            u8 *sl = bk[i] + j; u32 *sp = smb[i] + *sl;
            slp[i] = sl; spp[i] = sp;
            X[i] = stretch_t[*sp >> 20];
        }
#endif
        int mi = 0;
        if (field == F_MCF) {
            int pv = s->pv, l1 = s->mlen > 31 ? 31 : (int)s->mlen, l2 = s->mlen2 > 31 ? 31 : (int)s->mlen2;
            mi = mb < 0 ? 0 : (mb == pv ? 1 : -1) * (l1 < 16 ? l1 * 64 : 1024 + (l1 - 16) * 32);
            int mi2 = s->mb2 < 0 ? 0 : (s->mb2 == pv ? 1 : -1) * (l2 < 16 ? l2 * 48 : 768 + (l2 - 16) * 32);
            X[nm + 1] = mi; X[nm + 2] = mi2;
        } else if (isd) {
            int mi2 = 0;
            if (s->mb2 >= 0 && s->mb2 + 256 != s->pmiss && ((s->mb2 + 256) >> (b + 1)) == c0) {
                int bit = (s->mb2 >> b) & 1; int l = s->mlen2 > 31 ? 31 : (int)s->mlen2;
                mi2 = (bit ? 1 : -1) * (l < 16 ? l * 48 : 768 + (l - 16) * 32);
            }
            if (mb >= 0 && mb + 256 != s->pmiss && ((mb + 256) >> (b + 1)) == c0) {
                int bit = (mb >> b) & 1; int l = s->mlen > 31 ? 31 : (int)s->mlen;
                mi = (bit ? 1 : -1) * (l < 16 ? l * 64 : 1024 + (l - 16) * 32);
            }
            X[nm + 1] = mi; X[nm + 2] = mi2;
#ifdef CBIN
            if (field == F_MC) {
                int cbi = 0;
                if (s->cb >= 0 && ((s->cb + 256) >> (b + 1)) == c0) { int bit = (s->cb >> b) & 1; cbi = (bit ? 1 : -1) * (s->cn <= 2 ? 1024 : s->cn <= 4 ? 640 : 384); }
#ifdef CBFB
                if (s->cb >= 0) X[nm + 2] = cbi;
#else
                X[CBIN == 1 ? nm + 2 : nm] = cbi;
#endif
#ifdef VOTE
                vtp = 0;
                if (s->cb >= 0) {
#ifdef VDEDUP
#ifdef VSORT
                    vmid = vlo; while (vmid < vhi && !(vsv[vmid] >> b & 1)) vmid++;
                    int n0 = vcum[vmid] - vcum[vlo], n1 = vcum[vhi] - vcum[vmid];
#else
                    int n0 = 0, n1 = 0;
                    for (int i_ = 0; i_ < s->ndv; i_++) { int cv = s->dv[i_] + 256; if ((cv >> (b + 1)) == c0) { if (cv >> b & 1) n1 += s->dc[i_]; else n0 += s->dc[i_]; } }
#endif
#elif defined(VSURV)
                    int n1 = 0;
                    for (int i_ = 0; i_ < nsv; i_++) n1 += sv[i_] >> b & 1;
                    int n0 = nsv - n1;
#else
                    int n0 = 0, n1 = 0, nc_ = (int)s->cn;
                    for (int i_ = 0; i_ < nc_; i_++) { int cv = s->cnb[i_] + 256; if ((cv >> (b + 1)) == c0) { if (cv >> b & 1) n1++; else n0++; } }
#endif
                    static const u8 bkt[64] = { 0,1,2,3,3,4,4,4,4,5,5,5,5,5,5,5, 5,5,5,5,5,5,5,5,5,5,5,5,5,5,5,5, 5,5,5,5,5,5,5,5,5,5,5,5,5,5,5,5, 5,5,5,5,5,5,5,5,5,5,5,5,5,5,5,5 };
#ifndef VCTX
#define VCTX 0
#endif
                    int vx = bkt[n0 > 63 ? 63 : n0] * 6 + bkt[n1 > 63 ? 63 : n1];
                    if (VCTX & 1) { int cv = s->cb + 256; vx = vx * 3 + ((cv >> (b + 1)) == c0 ? 1 + (cv >> b & 1) : 0); }
                    if (VCTX & 2) vx = vx * 4 + (s->q > 3 ? 3 : (int)s->q);
                    if (VCTX & 4) vx = vx * 2 + (b == 7);
                    vtp = &s->vt[s->allmode][vx];
                    X[VOTE] = stretch_t[*vtp >> 4];
                }
#endif
            }
#endif
        }
        xt *w1 = m1->v + (fsel + c0) * XS;
        int dd1 = dotn(w1, X, nx), pr1 = sq(dd1);
#ifndef FASTT
#define FASTT 99999
#endif
        int fast = dd1 > FASTT || dd1 < -FASTT;
        xt *w2 = 0, *w3 = 0; int *wf = 0; int dd2 = 0, dd3 = 0, pr2 = 0, pr3 = 0, pr = pr1, pf;
        if (fast) pf = pr1;
        else {
            w2 = m2->v + (isd && mi ? field * 32 + 16 + (int)ml : m2base) * XS;
            w3 = m3->v + m3sel * XS;
#ifdef MFSEL
            wf = mf->w + (fsel >> 8) * 4;
#else
            wf = mf->w + field * 4;
#endif
            dd2 = dotn(w2, X, nx); pr2 = sq(dd2);
            dd3 = dotn(w3, X, nx); pr3 = sq(dd3);
#if defined(FSSE) && defined(__SSE4_1__)
            __m128i fx = _mm_set_epi32(256, dd3, dd2, dd1), fw = _mm_loadu_si128((const __m128i *)wf);
            __m128i fp = _mm_mullo_epi32(fx, _mm_srai_epi32(fw, 8));
            fp = _mm_add_epi32(fp, _mm_shuffle_epi32(fp, 0x4e)); fp = _mm_add_epi32(fp, _mm_shuffle_epi32(fp, 0xb1));
            int df = _mm_cvtsi128_si32(fp) >> 8;
#else
            int df = (int)((u32)dd1 * (u32)(wf[0] >> 8) + (u32)dd2 * (u32)(wf[1] >> 8) + (u32)dd3 * (u32)(wf[2] >> 8) + 256u * (u32)(wf[3] >> 8)) >> 8;
#endif
            pr = sq(df);
#ifndef ONEAPM
            int p1 = apm_p(&s->a1, pr, fsel + c0);
#endif
#ifdef APMV
            int p2 = apm_p(&s->a2, pr, vtp ? 4096 + (int)(vtp - s->vt[s->allmode]) : (int)((((a2h | (u32)c0)) * 0x9E3779B1u) >> 20));
#else
            int p2 = apm_p(&s->a2, pr, (int)((((a2h | (u32)c0)) * 0x9E3779B1u) >> 20));
#endif
#ifdef ONEAPM
            pf = (pr * (16 - APMW) + p2 * APMW) >> 4;
#else
            pf = (2 * pr + p1 * 2 + p2 * 4) >> 3;
#endif
        }
        if (pf < 1) pf = 1; if (pf > 4095) pf = 4095;
        int y = (v >> b) & 1;
        y = ac_code(&s->ac, y, pf);
#ifdef VOTE
        if (vtp) { if (y) *vtp += (65535 - *vtp) >> VR; else *vtp -= *vtp >> VR;
#ifdef VSORT
            if (y) vlo = vmid; else vhi = vmid;
#endif
        }
#ifdef VSURV
        if (nsv) { int k_ = 0; for (int i_ = 0; i_ < nsv; i_++) { u8 c_ = sv[i_]; sv[k_] = c_; k_ += (c_ >> b & 1) == y; } nsv = k_; }
#endif
#endif
#ifdef SMSLOW
#ifndef SMT
#define SMT 0
#endif
        if (fast || (SMT && ((y << 12) - pf < SMT && (y << 12) - pf > -SMT))) {
            if (y) for (int i = 0; i < nm; i++) { u8 *sl = SLP(i); *sl = nex1[*sl]; }
            else for (int i = 0; i < nm; i++) { u8 *sl = SLP(i); *sl = nex0[*sl]; }
        } else {
            if (y) for (int i = 0; i < nm; i++) { u32 *sp = SPP(i); u8 *sl = SLP(i); *sp += (~*sp) >> SMFIX; *sl = nex1[*sl]; }
            else for (int i = 0; i < nm; i++) { u32 *sp = SPP(i); u8 *sl = SLP(i); *sp -= *sp >> SMFIX; *sl = nex0[*sl]; }
        }
#elif defined(SMNOUPD)
        if (y) for (int i = 0; i < nm; i++) { u8 *sl = SLP(i); *sl = nex1[*sl]; }
        else for (int i = 0; i < nm; i++) { u8 *sl = SLP(i); *sl = nex0[*sl]; }
#else
        if (y) for (int i = 0; i < nm; i++) { u32 *sp = SPP(i); u8 *sl = SLP(i); *sp += (~*sp) >> SMFIX; *sl = nex1[*sl]; }
        else for (int i = 0; i < nm; i++) { u32 *sp = SPP(i); u8 *sl = SLP(i); *sp -= *sp >> SMFIX; *sl = nex0[*sl]; }
#endif
#ifdef MX16
#define MUPD(w, p) do { int e_ = (y << 12) - (p); if (e_ > ESKIP || e_ < -ESKIP) updn(w, X, e_ * MLR / 8, nx); } while (0)
#else
#define MUPD(w, p) do { int e_ = (y << 12) - (p); if (e_ > ESKIP || e_ < -ESKIP) updn(w, X, e_ * MLR, nx); } while (0)
#endif
        MUPD(w1, pr1);
        if (!fast) {
            MUPD(w2, pr2);
            MUPD(w3, pr3);
            int err = ((y << 12) - pr) * FLR;
#if defined(FSSE) && defined(__SSE4_1__)
            { __m128i fx = _mm_set_epi32(256, dd3, dd2, dd1);
              __m128i d = _mm_srai_epi32(_mm_add_epi32(_mm_mullo_epi32(fx, _mm_set1_epi32(err)), _mm_set1_epi32(0x8000)), 16);
              _mm_storeu_si128((__m128i *)wf, _mm_add_epi32(_mm_loadu_si128((const __m128i *)wf), d)); }
#else
            wf[0] += (int)((u32)dd1 * (u32)err + 0x8000u) >> 16; wf[1] += (int)((u32)dd2 * (u32)err + 0x8000u) >> 16; wf[2] += (int)((u32)dd3 * (u32)err + 0x8000u) >> 16; wf[3] += (int)(256u * (u32)err + 0x8000u) >> 16;
#endif
#ifndef ONEAPM
            apm_upd(&s->a1, y, 7);
#endif
            apm_upd(&s->a2, y, APMR);
        }
        c0 = c0 << 1 | y; j = j << 1 | (u32)y;
    }
    v = c0 & ((1 << nbits) - 1);
    s->c4 = s->c4 << 8 | (u32)v; s->cnt[field]++;
    return v;
#undef SLP
#undef SPP
#undef L3G
}
#ifdef SPEC
static __attribute__((noinline)) int cb_mc8(ST *s, int f, int v) { return code_bits_t(s, f, v, 8, pmc, NPMC, 1); }
static __attribute__((noinline)) int cb_lit8(ST *s, int f, int v) { return code_bits_t(s, f, v, 8, plit, NPLIT, 1); }
static __attribute__((noinline)) int cb_raw8(ST *s, int f, int v) { return code_bits_t(s, f, v, 8, praw, NPRAW, 0); }
static __attribute__((noinline)) int cb_tok(ST *s, int f, int v, int nb) { return code_bits_t(s, f, v, nb, ptok, NPTOK, 0); }
#ifdef PTOK2
static __attribute__((noinline)) int cb_tok2(ST *s, int f, int v, int nb) { return code_bits_t(s, f, v, nb, ptok2, NPTOK2, 0); }
#endif
static __attribute__((noinline)) int cb_gen(ST *s, int f, int v, int nb, const int *perm, int nm, int isd) { return code_bits_t(s, f, v, nb, perm, nm, isd); }
static int code_bits(ST *s, int field, int v, int nbits) {
    s->field = field; set_ctx(s);
    if (field == F_MC && nbits == 8) return cb_mc8(s, field, v);
    if ((field == F_LIT || field == F_STORED) && nbits == 8) return cb_lit8(s, field, v);
    if ((field == F_RAW || field == F_HDR || field == F_BLK) && nbits == 8) return cb_raw8(s, field, v);
    if (field == F_MCF) return cb_gen(s, field, v, nbits, pmcf, NPMCF, 1);
    if (isdata(field)) return cb_gen(s, field, v, nbits, plit, NPLIT, 1);
    if (field == F_RAW || field == F_HDR || field == F_BLK) return cb_gen(s, field, v, nbits, praw, NPRAW, 0);
#ifdef PTOK2
    if (ISMINOR(field)) return cb_tok2(s, field, v, nbits);
#endif
    return cb_tok(s, field, v, nbits);
}
#else
static int code_bits(ST *s, int field, int v, int nbits) {
    s->field = field; set_ctx(s);
    int isd = isdata(field);
    const int *perm; int nm;
    if (field == F_MCF) { perm = pmcf; nm = NPMCF; } else if (field == F_MC) { perm = pmc; nm = NPMC; } else if (isd) { perm = plit; nm = NPLIT; } else if (field == F_RAW || field == F_HDR || field == F_BLK) { perm = praw; nm = NPRAW; } else { perm = ptok; nm = NPTOK; }
    return code_bits_t(s, field, v, nbits, perm, nm, isd);
}
#endif

#ifdef SILENT
static const int psil[] = { SILENT };
#define NPSIL ((int)(sizeof psil / sizeof *psil))
static void silent_upd(ST *s, int field, int v) {   /* learn byte v in some contexts of field, without coding */
    s->field = field; set_ctx(s);
    u32 tmask = s->tmask; int c0 = 1;
    for (int i = 0; i < NPSIL; i++) {
        int k = psil[i]; u32 hk = s->h[k]; u8 *tb = s->t[k]; u32 *sm = s->sm[k];
        c0 = 1;
        for (int half = 0; half < 2; half++) {
            u32 nib = (u32)c0 | 8u << 12;
            u32 ix = hk + nib * 0x9E3779B1u; ix ^= ix >> 16; ix *= 0x85EBCA77u; ix ^= ix >> 13;
            u8 *bk = tb + ((ix & tmask) << 4); u8 chk = (u8)(ix >> 24);
            if (bk[0] != chk) { memset(bk, 0, 16); bk[0] = chk; }
            u32 j = 1;
            for (int b = 7 - 4 * half; b >= 4 - 4 * half; b--) {
                int y = (v >> b) & 1; u8 *sl = bk + j; u32 *sp = sm + *sl;
                if (y) { *sp += (~*sp) >> SMFIX; *sl = nex1[*sl]; } else { *sp -= *sp >> SMFIX; *sl = nex0[*sl]; }
                j = j << 1 | (u32)y; c0 = c0 << 1 | y;
            }
        }
    }
}
#endif
static int nbits_of(int f) { return f == F_CLASS ? 3 : f == F_LITS ? 2 : (f == F_EOS || f == F_MODE || f == F_RANK0) ? 1 : f == F_RANK ? 6 : 8; }
static int code_byte(ST *s, int field, int v) { return code_bits(s, field, v, nbits_of(field)); }

static void st_init(ST *s, cm_ctx *cmx, int cmbits) {   /* (library) cmx: allocations; tables are constants */
    memset(s, 0, sizeof *s);
    s->cmbits = (u32)cmbits; s->tmask = (1u << (cmbits - 4)) - 1;
    for (int a_ = 0; a_ < 2; a_++) for (int i_ = 0; i_ < 1024; i_++) s->vt[a_][i_] = 32768;
    {   /* (merged) the context tables carved from one zeroed block, the state maps from another */
        static const int tbits[NM] = { TBITS }; size_t tot = 0;
        for (int i = 0; i < NM; i++) tot += (size_t)1 << tbits[i];
        s->tbase = calloc(tot + 128, 1);   /* (library) 64-byte aligned */
        s->smbase = malloc(sizeof(u32) * 256 * NM);
        for (int i = 0, o = 0; i < NM; o += 1 << tbits[i], i++) { s->tsh[i] = 32 - tbits[i] + 4; s->t[i] = s->tbase + o; s->sm[i] = s->smbase + 256 * i; }
    }
    for (int i = 0; i < NM; i++) memcpy(s->sm[i], sminit_t, sizeof(u32) * 256);
    mx_init(cmx, &s->mx1, XN, NF * 256 * 8); mx_init(cmx, &s->mx2, XN, NF * 32); mx_init(cmx, &s->mx3, XN, 1024 + NF * 64); mx_init(cmx, &s->mf, 4, NF * 8); for (int i = 0; i < 4 * NF * 8; i++) s->mf.w[i] = (i & 3) == 3 ? 0 : 65536 / 3;
    apm_init(cmx, &s->a1, NF * 256 * 8); apm_init(cmx, &s->a2, 4096 + 1024);
    s->d = calloc(DSIZE, 1); s->mt = calloc(1u << MTBITS, 4); s->mt2 = calloc(1u << 20, 4);
    s->vis = malloc(MAXBLOCK); s->lenat = calloc(MAXBLOCK, 2); s->vl = malloc(4 * MAXBLOCK);
    for (int i = 0; i < 4; i++) { s->head[i] = malloc(sizeof(u32) << HB); s->prev[i] = malloc(sizeof(u32) * MAXBLOCK); }
}

/* ================= byte I/O for the driver ================= */
/* (library) x: the call's context; encoding, buf is the caller's input and is never written */
typedef struct { u8 *buf; u64 n, pos, cap; int dec; cm_ctx *x; } IO;
static void io_need(IO *io, u64 k) { if (io->pos + k > io->cap) { while (io->pos + k > io->cap) io->cap = io->cap ? io->cap * 2 : 1 << 20; io->buf = cm_realloc(io->x, io->buf, io->cap); } }
/* a raw byte of the file, coded in the given field */
static int RAWB(ST *s, IO *io, int field) {
    if (io->pos >= io->n) return -1;
    io_need(io, 1);   /* (library) a failed allocation ends the call (PLZO_CM_E_NOMEM) */
    int v = code_byte(s, field, io->dec ? 0 : io->buf[io->pos]);
    if (io->dec) io->buf[io->pos] = (u8)v;
    io->pos++;
    return v;
}
static int SYM(ST *s, int field, int v) { return code_byte(s, field, v); }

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

/* chains over the block: [0] 2 bytes, [1] 3 bytes, [2] 4 bytes */
static inline u32 bget(ST *s, u32 p) { return s->d[(s->bstart + p) & DMASK]; }
static inline u32 keyh(ST *s, u32 p, int ci) {
    if (ci == 3) return bget(s, p);
    u32 k = bget(s, p) | bget(s, p + 1) << 8;
    if (ci >= 1) k |= bget(s, p + 2) << 16;
    if (ci >= 2) k |= bget(s, p + 3) << 24;
    return ci == 0 ? k : (k * 0x9E3779B1u) >> (32 - HB);
}
static void chains_reset(ST *s) { s->nvl = 0; s->sins = 0; for (int i = 0; i < NCH; i++) { memset(s->head[i], 0xff, i == 3 ? 1024 : sizeof(u32) << HB); s->ins[i] = 0; } }
static void chains_upto(ST *s, u32 op) {   /* insert positions p with p + K <= op */
    for (int ci = 0; ci < NCH; ci++) {
        u32 K = ci == 3 ? 1 : (u32)ci + 2;
        if (s->allmode) {
            while (s->ins[ci] + K <= op) {
                u32 p = s->ins[ci]++;
                u32 h = keyh(s, p, ci);
                s->prev[ci][p] = s->head[ci][h]; s->head[ci][h] = p;
            }
        } else {   /* ins[] indexes the list of visited positions */
            while (s->ins[ci] < s->nvl && s->vl[s->ins[ci]] + K <= op) {
                u32 p = s->vl[s->ins[ci]++];
                u32 h = keyh(s, p, ci);
                s->prev[ci][p] = s->head[ci][h]; s->head[ci][h] = p;
            }
        }
    }
}
/* candidates for a match at op whose first K bytes are already at op..op+K-1:
 * positions j in [op-omax, op-omin], content equal, most recent first */
static int candidates(ST *s, u32 op, u32 K, u32 omin, u32 omax, u32 *c) {
    int n = 0;
    u32 lo = op > omax ? op - omax : 0;
#ifdef CFILT
    if (s->fok && s->fK + 1 == K && s->fop == op && s->fomin == omin && s->fomax == omax) {   /* the last list was complete: filter it */
        u32 b = bget(s, op + K - 1);
        for (int i = 0; i < s->fn; i++) if (bget(s, c[i] + K - 1) == b) c[n++] = c[i];
        s->trunc = 0; s->fK = K; s->fn = n;
        return n;
    }
#endif
    if (op < omin) return 0;
    u32 hi = op - omin;   /* j <= hi */
    /* overlap zone: j > op - K */
    for (u32 j = op; j-- > 0 && j + K > op && n < NCAND;) {
        if (j > hi) continue; if (j < lo) break;
        if (!s->allmode && !s->vis[j]) continue;
        u32 q = 0; while (q < K && bget(s, j + q) == bget(s, op + q)) q++;
        if (q == K) c[n++] = j;
    }
    int ci = K >= 4 ? 2 : K == 1 ? 3 : (int)K - 2;
    chains_upto(s, op);
    u32 h = keyh(s, op, ci), j = s->head[ci][h];
#ifndef N2
#define N2 NCAND
#endif
    int wmax = K == 1 ? W1 : WALK, w = 0, nmax = K == 1 ? N1 : K == 2 ? N2 : NCAND;
#ifdef FWALK
    if (K <= 3) {   /* the same walk, the key bytes loaded once */
        const u8 *d = s->d; u32 bs = s->bstart; u32 *pv = s->prev[ci];
        u32 t0 = bget(s, op), t1 = bget(s, op + 1), t2 = K == 3 ? bget(s, op + 2) : 0;
        for (; j != 0xffffffffu && w < wmax && n < nmax; w++, j = pv[j]) {
            if (j < lo) break;
            if (j > hi || j + K > op) continue;
            u32 b = bs + j;
            if (d[b & DMASK] == t0 && d[(b + 1) & DMASK] == t1 && (K == 2 || d[(b + 2) & DMASK] == t2)) c[n++] = j;
        }
    } else
#endif
    for (; j != 0xffffffffu && w < wmax && n < nmax; w++, j = s->prev[ci][j]) {
        if (j < lo) break;
        if (j > hi) continue;
        if (j + K > op) continue;   /* counted in the overlap zone */
        u32 q = 0; while (q < K && bget(s, j + q) == bget(s, op + q)) q++;
        if (q == K) c[n++] = j;
    }
    s->trunc = j != 0xffffffffu && j >= lo && (w >= wmax || n >= nmax);
#ifdef CFILT
    s->fok = !s->trunc && n < nmax && n < NCAND; s->fK = K; s->fop = op; s->fomin = omin; s->fomax = omax; s->fn = n;
#endif
    return n;
}

#ifndef SCAP
#define SCAP 255
#endif
static void succ_add(ST *s, u8 X, u8 Y) {   /* most-recent-first list of the bytes that followed X at visited positions, with counts */
    u8 *v = s->sv1[X], *c = s->sc1[X]; int n = s->sn1[X], k = 0;
    while (k < n && v[k] != Y) k++;
    u8 cnt = k < n ? (c[k] < SCAP ? c[k] + 1 : SCAP) : 1;
    if (k == n) { if (n < SNMAX) s->sn1[X] = (u8)++n; else k = n - 1; }
    for (int i = k; i > 0; i--) { v[i] = v[i - 1]; c[i] = c[i - 1]; }
    v[0] = Y; c[0] = cnt;
}
/* code one LZO block as symbols. enc: Lst/ni from parse_block, src = the
 * block's bytes. dec: writes the block's bytes to out. */
static int ext_bytes(ST *s, ins_t *J, u8 *out, u32 *ow, int dec, u32 cap) {   /* returns z*255+fin; dec: at most cap bytes in out */
    u32 z = 0;
    for (;;) {
        int v = SYM(s, F_EXT, dec ? 0 : (z < J->z ? 0 : (int)J->fin));
        if (dec) { DCHK(*ow < cap, "extended length past the block"); out[(*ow)++] = (u8)v; }
        if (v) return (int)(z * 255u + (u32)v);
        z++;
    }
}
static u32 code_block(ST *s, ins_t *Lst, long ni, const u8 *src, u8 *out, int partial, u32 ulen, u32 cap) {   /* dec: out holds cap bytes, the block decodes to ulen */
    int dec = s->ac.dec; u32 op = 0, ow = 0; int state = 0; long k = 0;
    if (partial) {   /* a truncated block: the number of complete instructions first */
        u32 n = 0;
        for (int i = 0; i < 3; i++) n |= (u32)code_bits(s, F_OESC, dec ? 0 : (int)((u32)ni >> (8 * i) & 255), 8) << (8 * i);
        ni = (long)n;
    }
    ins_t dummy; memset(&dummy, 0, sizeof dummy);
    s->bstart = s->dpos; chains_reset(s);
    s->lst = 0; s->prevtok = s->prevtok2 = 0; s->exclv = 0; s->tk = 0; s->mtype = 0; s->sf1 = s->sf2 = 0;
#define LITS_OUT(cnt, pos) do { if (dec) DCHK(op + (cnt) <= ulen && ow + (cnt) <= cap, "literals past the block"); for (u32 q_ = 0; q_ < (cnt); q_++) { s->lix = q_ < 3 ? q_ : 3; s->lsh = (cnt) <= 3; int v_ = SYM(s, F_LIT, dec ? 0 : src[(pos) + q_]); s->vis[op] = 1; s->vl[s->nvl++] = op; d_put(s, (u8)v_); op++; s->exclv = 0; if (dec) out[ow++] = (u8)v_; } } while (0)
    {
        ins_t *I = dec ? &dummy : &Lst[0];
        int b = SYM(s, F_FIRST, dec ? 0 : (I->type == T_FIRSTLIT ? I->S : 0));
        if (b > 17) {
            if (dec) { DCHK(cap > 0, "empty block"); out[ow++] = (u8)b; }
            u32 t = (u32)b - 17; LITS_OUT(t, I->litpos);
            state = t < 4 ? (int)t : 4; s->lst = state; k = 1;
        }
    }
    for (;;) {
        if ((!dec || partial) && k >= ni) return ow;
        ins_t *J = dec ? &dummy : &Lst[k];
        /* the class: 0 literal run, 1 short match, 2 M2, 3 M3, 4 M4 (or the end) */
        int cls = 0;
        s->mtype = 0;
#ifdef RO
        int ro = !s->allmode, cls2 = 0;
        if (ro) {   /* 0 literal run, 1 match of 3+ bytes, 2 match of 2 bytes (short, states 1-3), 3 end */
            if (!dec) cls2 = J->type == T_LITRUN ? 0 : J->type == T_EOS ? 3 : (J->type == T_SHORT && state != 4) ? 2 : 1;
            cls2 = code_bits(s, F_CLASS, cls2, 2);
            cls = cls2 == 0 ? 0 : cls2 == 2 ? 1 : cls2 == 3 ? 4 : 5;   /* 5: type not known yet */
            s->pclass = (u32)cls;
        } else
#endif
        {
        if (!dec) cls = J->type == T_LITRUN ? 0 : J->type == T_SHORT ? 1 : J->type == T_M2 ? 2 : J->type == T_M3 ? 3 : 4;
        cls = SYM(s, F_CLASS, cls);
        if (dec) DCHK(cls <= 4, "bad instruction class");
        s->pclass = (u32)cls;
        }
        if (cls == 0) {   /* literal run (only in state 0) */
            int S = code_bits(s, F_LRUN, dec ? 0 : J->S, 4);
            u32 n0 = (u32)S;
            if (dec) { DCHK(ow < cap, "literal run past the block"); out[ow++] = (u8)S; }
            if (S == 0) n0 = 15 + (u32)ext_bytes(s, J, out, &ow, dec, cap);
            if (dec) DCHK(op + n0 + 3 <= ulen, "literal run past the block");
            s->lenat[op] = 0;
            LITS_OUT(n0 + 3, J->litpos);
            state = 4; s->lst = 4; k++;
            continue;
        }
        u32 type = cls == 1 ? T_SHORT : cls == 2 ? T_M2 : cls == 3 ? T_M3 : cls == 4 ? T_M4 : 1;
        s->mtype = type;
        u32 tokpos = ow;
        if (dec) { DCHK(ow < cap, "instruction past the block"); out[ow++] = 0; }   /* the token, filled in at the end */
        if (type == T_M4) {
            int e;
#ifdef RO
            if (ro) e = 1; else
#endif
            e = SYM(s, F_EOS, dec ? 0 : J->type == T_EOS);
            if (e) {
                int S = 16 | code_bits(s, F_TOK0, dec ? 0 : J->S & 7, 3);
                if (dec) out[tokpos] = (u8)S;
                if ((S & 7) == 0) ext_bytes(s, J, out, &ow, dec, cap);
                int v = SYM(s, F_LITS, dec ? 0 : J->eosv);
                if (dec) { DCHK(ow + 2 <= cap, "end marker past the block"); out[ow++] = (u8)v; out[ow++] = 0; }
                return ow;
            }
        }
        u32 omin, omax, K;
        if (type == T_SHORT) { omin = state == 4 ? 2049 : 1; omax = omin + 1023; K = state == 4 ? 3 : 2; }
        else if (type == T_M2) { omin = 1; omax = 2048; K = 3; }
        else if (type == T_M3) { omin = 1; omax = 16384; K = 3; }
        else if (type == T_M4) { omin = 16385; omax = 49151; K = 3; }
        else { omin = 1; omax = 49151; K = 3; }   /* RO: any match of 3+ bytes, the type comes after the source */
        int fS = state == 0 ? F_TOK0 : state == 4 ? F_TOK4 : F_TOK13;
        int S = 0; u32 len = 0, lits = 0;
        s->L = 0; s->sf1 = s->sf2 = 0;
#define CODE_LEN() do { \
            if (type == T_SHORT) S = code_bits(s, fS, dec ? 0 : J->S, 2); \
            else if (type == T_M2) { int v_ = code_bits(s, fS, dec ? 0 : (((J->S >> 5) - 2) << 2 | (J->S & 3)), 5); S = ((v_ >> 2) + 2) << 5 | (v_ & 3); } \
            else if (type == T_M3) S = 32 | code_bits(s, fS, dec ? 0 : J->S & 31, 5); \
            else S = 16 | code_bits(s, fS, dec ? 0 : J->S & 7, 3); \
            s->c4 = (s->c4 & ~0xffu) | (u32)S; \
            if (type == T_SHORT) { lits = (u32)S & 3; len = K; } \
            else if (type == T_M2) { lits = (u32)S & 3; len = ((u32)S >> 5) + 1; } \
            else if (type == T_M3) { len = (u32)S & 31; if (!len) len = 31 + (u32)ext_bytes(s, J, out, &ow, dec, cap); len += 2; } \
            else { len = (u32)S & 7; if (!len) len = 7 + (u32)ext_bytes(s, J, out, &ow, dec, cap); len += 2; } \
            s->L = len; \
            if (type == T_M3 || type == T_M4) lits = (u32)SYM(s, F_LITS, dec ? 0 : J->lits); \
        } while (0)
        /* LZO1X-999 does not take the most recent source: the length first, then up to 8 bytes */
        if (s->allmode) { CODE_LEN(); K = len < 8 ? len : 8; }
        /* the match's first bytes, until one source is left, then the rank of its source */
        u32 src_j = dec ? 0 : op - J->off;
        u32 cand[NCAND]; int nc = 0; u32 q = 0;
        s->cb = -1; s->cn = 0;
        while (q < K) {
            s->q = q; int v, tv = dec ? 0 : (int)bget(s, src_j + q);
#ifdef MCFLAG
            mm_update(s);
            int pv = -1, pk = 0;
            if (q >= 2 && s->cb >= 0) { pv = s->cb; pk = 0; }
            else if (s->mlen > 0) { pv = s->d[s->mptr & DMASK]; pk = 1; }
            else if (s->mlen2 > 0) { pv = s->d[s->mptr2 & DMASK]; pk = 2; }
#ifndef MCFQ
#define MCFQ 15
#endif
            if (pv >= 0 && (MCFQ >> (q > 3 ? 3 : q) & 1)) {
                s->pv = pv; s->pk = pk;
                if (code_bits(s, F_MCF, tv == pv, 1)) { v = pv;
#ifdef SILENT
                    silent_upd(s, F_MC, v);
#endif
                }
                else { s->pmiss = 256 + pv; v = SYM(s, F_MC, tv); s->pmiss = 0; }
            } else
#endif
            v = SYM(s, F_MC, tv);
            d_put(s, (u8)v); q++;
#ifdef SUCC
            if (q == 1) {
                while (s->sins < s->nvl && s->vl[s->sins] + 1 < op) { u32 p = s->vl[s->sins++]; succ_add(s, (u8)bget(s, p), (u8)bget(s, p + 1)); }
                u8 X = (u8)v; int n = s->sn1[X];
                if (n) { if (n > SUCCN) n = SUCCN; s->cb = s->sv1[X][0]; s->ndv = n; u32 t = 0; for (int i_ = 0; i_ < n; i_++) { s->dv[i_] = s->sv1[X][i_]; s->dc[i_] = s->sc1[X][i_]; t += s->sc1[X][i_]; } s->cn = t > 63 ? 63 : t; }
                else { s->cb = -1; s->cn = 0; }
            }
#endif
            if (q >= QV) {
                nc = candidates(s, op, q, omin, omax, cand);
                if (q == 1) {
                    if (QVB && nc <= 1 && !s->trunc) break;
                    if (nc == 0) { s->cb = -1; s->cn = 0; continue; }
                } else
                if (nc <= 1) break;
                s->cb = (int)bget(s, cand[0] + q); s->cn = (u32)nc; 
#ifdef VDEDUP
                s->ndv = 0;
#ifdef FDEDUP
                { u32 st_ = ++s->dstamp; if (!st_) { memset(s->dmark, 0, sizeof s->dmark); st_ = s->dstamp = 1; } const u8 *d_ = s->d; u32 b_ = s->bstart + q; int nd_ = 0;
                  for (int i_ = 0; i_ < nc; i_++) { u8 c_ = d_[(b_ + cand[i_]) & DMASK];
                    if (s->dmark[c_] != st_) { s->dmark[c_] = st_; s->dpos_[c_] = (u8)nd_; s->dv[nd_] = c_; s->dc[nd_] = 1; nd_++; }
                    else s->dc[s->dpos_[c_]]++; }
                  s->ndv = nd_; }
#else
                for (int i_ = 0; i_ < nc; i_++) { u8 c_ = (u8)bget(s, cand[i_] + q); int k_ = 0; while (k_ < s->ndv && s->dv[k_] != c_) k_++; if (k_ == s->ndv) { s->dv[k_] = c_; s->dc[k_] = 0; s->ndv++; } s->dc[k_]++; }
#endif
#else
                for (int i_ = 0; i_ < nc; i_++) s->cnb[i_] = (u8)bget(s, cand[i_] + q);
#endif
            }
        }
        s->K = q; s->ncand = (u32)nc;
        int r = NCAND;
        if (!dec) for (int i = 0; i < nc; i++) if (cand[i] == src_j) { r = i; break; }
        { int r0 = SYM(s, F_RANK0, r == 0); r = r0 ? 0 : 1 + SYM(s, F_RANK, r - 1); }
        u32 off;
        if (r < nc) off = op - cand[r];
        else {
            u32 e = dec ? 0 : J->off - omin;
            u32 elo = (u32)SYM(s, F_OESC, (int)(e & 255)), ehi = (u32)SYM(s, F_OESC, (int)(e >> 8));
            off = omin + (elo | ehi << 8);
        }
        if (dec) DCHK(off <= op, "match offset before the block");
        if (!s->allmode) {
            /* what the source looked like: the next boundary after src+q, and the match that started there */
            u32 sj = op - off, f1 = 15;
            for (u32 i = 0; i < 15; i++) { u32 p = sj + q + i; if (p >= op) break; if (s->vis[p]) { f1 = i; break; } }
            u32 la = s->vis[sj] ? s->lenat[sj] : 0;
            s->sf1 = f1; s->sf2 = la == 0 ? (s->vis[sj] ? 1u : 0u) : la < 30 ? la : 30 + (la > 64);
#ifdef RO
            if (type == 1) {   /* the type, given the offset: only off <= 2048 (M2 or M3) and 2049..3072 in state 4 (short or M3) are open */
                u32 tt;
                if (off > 16384) tt = T_M4;
                else if (off > 3072 || (off > 2048 && state != 4)) tt = T_M3;
                else {
                    int amb = off > 2048;   /* 2049..3072, state 4: short or M3 */
                    s->mtype = 6 + amb; s->coff = off;   /* 6, 7: below 8, the selectors index field * 8 + mtype */
                    int y = code_bits(s, F_TYPE, dec ? 0 : (amb ? J->type == T_SHORT : J->type == T_M3), 1);
                    tt = amb ? (y ? T_SHORT : T_M3) : (y ? T_M3 : T_M2);
                }
                type = tt; s->mtype = type;
                s->pclass = type == T_SHORT ? 1 : type == T_M2 ? 2 : type == T_M3 ? 3 : 4;
                if (type == T_SHORT) { omin = 2049; K = 3; }
                else if (type == T_M4) omin = 16385;
                else omin = 1;
            }
#endif
            CODE_LEN();
        }
#undef CODE_LEN
        if (dec) DCHK(len >= q && op + len <= ulen, "match past the block");
        s->vis[op] = 1; s->vl[s->nvl++] = op; s->lenat[op] = (u16)(len > 65535 ? 65535 : len);
        for (u32 qq = q; qq < len; qq++) d_put(s, s->d[(s->dpos - off) & DMASK]);
        s->exclv = 1; s->excl = s->d[(s->dpos - off) & DMASK];
        op += len;
        if (dec) {
            DCHK(ow + (type == T_SHORT || type == T_M2 ? 1u : 2u) <= cap, "match past the block");
            if (type == T_SHORT) { u32 o = off - omin; out[tokpos] = (u8)(lits | (o & 3) << 2); out[ow++] = (u8)(o >> 2); }
            else if (type == T_M2) { u32 o = off - 1; out[tokpos] = (u8)((u32)S | (o & 7) << 2); out[ow++] = (u8)(o >> 3); }
            else if (type == T_M3) { u32 v = (off - 1) << 2 | lits; out[tokpos] = (u8)S; out[ow++] = (u8)v; out[ow++] = (u8)(v >> 8); }
            else { u32 o = off - 16384; u32 v = (o & 16383) << 2 | lits; out[tokpos] = (u8)((u32)S | (o >> 14) << 3); out[ow++] = (u8)v; out[ow++] = (u8)(v >> 8); }
        }
        s->lastoff = off; s->lastlits = lits; s->prevtok2 = s->prevtok; s->prevtok = (u32)S; s->prevL = len;
        k++;
        if (lits) LITS_OUT(lits, J->litpos);
        state = (int)lits; s->lst = state;
    }
#undef LITS_OUT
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
            if (clen > io->n - io->pos) {   /* a truncated block: its complete instructions as symbols, the rest raw */
                u32 avail = (u32)(io->n - io->pos), used = 0; long ni = 0;
                if (clen == ulen) goto trail;
                if (!io->dec) ni = parse_block(io->buf + io->pos, avail, ulen, Lst, (long)MAXBLOCK, &used);
                int mode = SYM(s, F_MODE, io->dec ? 0 : ni > 0);
                if (!mode) goto trail;
                io_need(io, avail); memset(s->vis, 0, ulen);
                if (io->dec) used = code_block(s, NULL, 0, NULL, io->buf + io->pos, 1, ulen, avail);
                else code_block(s, Lst, ni, io->buf + io->pos, tmp, 1, ulen, avail);
                io->pos += used;
                goto trail;
            }
            if (clen == ulen) {
                for (u32 i = 0; i < clen; i++) { int v = RAWB(s, io, F_STORED); d_put(s, (u8)v); }
                continue;
            }
            /* LZO block: symbols if it parses and re-serializes exactly */
            long ni = -1;
            if (!io->dec) ni = parse_block(io->buf + io->pos, clen, ulen, Lst, (long)MAXBLOCK, NULL);
            int mode = SYM(s, F_MODE, io->dec ? 0 : ni > 0);
            if (!mode) { for (u32 i = 0; i < clen; i++) RAWB(s, io, F_RAW); continue; }
            io_need(io, clen); memset(s->vis, 0, ulen);
            if (io->dec) { u32 w = code_block(s, NULL, 0, NULL, io->buf + io->pos, 0, ulen, clen); DCHK(w == clen, "block shorter than its header says"); }
            else code_block(s, Lst, ni, io->buf + io->pos, tmp, 0, ulen, clen);
            io->pos += clen;
        }
        continue;
    trail:
        while (io->pos < io->n) RAWB(s, io, F_RAW);
    }
}

/* ---- standalone program: none (the library's entry points are written by tools/cm/gen.py) */
