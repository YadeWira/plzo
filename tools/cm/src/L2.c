/* SPDX-License-Identifier: MIT (plzo; lzocm, our own code: see tools/cm/README.md) */
/* lzocm L2: config frozen (see NOTES.md). All -D knobs below may still be overridden. */
#ifndef L2_CONFIG
#define L2_CONFIG
#define CL 1,2,3,14,9,8
#define CM 8,2,0,12,14,4
#define CX 28,22,31,39
#define CT 22,39,28,31,26,38
#define CC 22,26,31,39
#define CR 1
#define FC 0,1,2,3
#define BR0 28,22,31,29,26
#define BCF 22,26,31,20
#define MSEL 1
#define LR 20
#define NPRED 8
#define MIX2 1
#define MTBITS 22
#define DBITS 23
#define TMB 44
#define CAPW 63
#define WAY2
#define FWAY2
#endif
/* lzocm L2 - level 2 of 5: a light context-mixing model for lzop files coded as
 * they are (LZO1X symbols, see v6). Data bytes are coded as "equal to a
 * predicted byte?" flags first (match model / candidate sources), then 8 bits.
 * usage: lzocm c|d in out   |   lzocm s in   (costs per field with -DSTATS)
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#if defined(__AVX2__)
#include <immintrin.h>
#endif

typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;

/* ================= coding engine ================= */
/* (library) the read-only tables: computed once by this code (CM_TABGEN, tools/cm/gen.py tables),
 * used as constants (tab2.h): no libm, nothing written at run time */
#ifdef CM_TABGEN
static int squash_f(int d) { double x = d / 256.0; int p = (int)(4096.0 / (1.0 + exp(-x))); return p > 4095 ? 4095 : p < 1 ? 1 : p; }
static short stretch_t[4096], squash_t[4096];
static void init_tables(void) {
    for (int i = 0; i < 4096; i++) squash_t[i] = (short)squash_f(i - 2048);
    int pi = 0;
    for (int x = -2047; x <= 2047; x++) { int v = squash_f(x); for (int j = pi; j <= v; j++) stretch_t[j] = (short)x; pi = v + 1; }
    for (int j = pi; j < 4096; j++) stretch_t[j] = 2047;
}
#else
#include "tab2.h"
#endif
static inline int sq(int d) { if (d > 2047) d = 2047; if (d < -2047) d = -2047; return squash_t[d + 2048]; }
static inline int st(int p) { return stretch_t[p]; }

#ifdef CM_TABGEN
static int rectab[1024];
#endif
#ifndef SMLIM
#define SMLIM 1023
#endif
static inline void slot_upd(u32 *s, int y) {
    u32 v = *s; int n = v & 1023; int p = (int)(v >> 10);
    int d = (y ? (1 << 22) - 1 : 0) - p;
    p += (int)(((long long)d * rectab[n]) >> 16);
    if (n < SMLIM) n++;
    *s = ((u32)p << 10) | (u32)n;
}
#ifndef SLIMX
#define SLIM 30
#else
#define SLIM SLIMX
#endif
#ifdef CM_TABGEN
static u8 nex[256][2]; static int sn0[256], sn1[256], nstates; static u8 prio[256]; static u8 nexy[2][256];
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
            nex[i][y] = (u8)k; nexy[y][i] = (u8)k;
        }
    }
    for (int i = 0; i < 256; i++) prio[i] = (u8)(sn0[i] + sn1[i]);
    for (int k = 0; k < 256; k++) { double pp = (sn1[k] * 2 + 1.0) / (2.0 * (sn0[k] + sn1[k]) + 2); sminit_t[k] = (u32)(pp * ((1u << 22) - 1)) << 10; }
    for (int i = 0; i < 1024; i++) rectab[i] = 65536 / (i + 2);
}
#define CM_TABGEN_INIT() do { init_tables(); init_states(); } while (0)
#define CM_TABGEN_LIST(X, X1) \
    X(short, stretch_t, "static const short stretch_t[4096] __attribute__((unused))"); \
    X(short, squash_t, "static const short squash_t[4096] __attribute__((unused))"); \
    X(int, rectab, "static const int rectab[1024] __attribute__((unused))"); \
    X(u8, nex, "static const u8 nex[256][2] __attribute__((unused))"); \
    X(int, sn0, "static const int sn0[256] __attribute__((unused))"); \
    X(int, sn1, "static const int sn1[256] __attribute__((unused))"); \
    X1(int, nstates, "static const int nstates __attribute__((unused))"); \
    X(u8, prio, "static const u8 prio[256] __attribute__((unused))"); \
    X(u8, nexy, "static const u8 nexy[2][256] __attribute__((unused))"); \
    X(u32, sminit_t, "static const u32 sminit_t[256] __attribute__((unused))")
#endif
static inline u32 hash2(u32 a, u32 b) { u32 h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u) * 0x85EBCA77u; h ^= h >> 15; h *= 0xC2B2AE3Du; return h ^ (h >> 13); }

typedef struct { u16 *t; int idx; } apm;
static void apm_init(cm_ctx *cmx, apm *a, int n) { a->t = malloc(sizeof(u16) * n * 33); for (int j = 0; j < 33; j++) a->t[j] = (u16)(sq((j - 16) * 128) * 16); for (int i = 1; i < n; i++) memcpy(a->t + i * 33, a->t, 66); }
static inline int apm_p(apm *a, int pr, int cx) { int s = st(pr) + 2048; int lo = s >> 7, w = s & 127; a->idx = cx * 33 + lo + (w >> 6);
    return (a->t[cx * 33 + lo] * (128 - w) + a->t[cx * 33 + lo + 1] * w) >> 11; }
static inline void apm_upd(apm *a, int y, int rate) { int g = (y << 16) + (y << rate) - y - y; a->t[a->idx] += (g - a->t[a->idx]) >> rate; }

/* the decoder's answer to damaged or hostile input (library: the call returns PLZO_CM_E_CORRUPT;
 * s is in scope wherever it is used) */
#define dfail(why) cm_fail(s->ac.f, PLZO_CM_E_CORRUPT)
/* (library) f: the call's context, whose output (encoding) or input (decoding) is the coded stream */
typedef struct { u32 x1, x2, x; cm_ctx *f; int dec; u32 eofs; } coder;
/* a valid stream is never read more than a few bytes past its end (the flush): more means it is cut or damaged */
#define AC_EOFMAX 16
static inline int ac_getc(coder *c) { int ch = cm_getc(c->f); if (ch == CM_EOF) { if (++c->eofs > AC_EOFMAX) cm_fail(c->f, PLZO_CM_E_CORRUPT); return 0; } return ch; }
static void ac_init(coder *c, cm_ctx *f, int dec) { c->x1 = 0; c->x2 = 0xffffffff; c->x = 0; c->f = f; c->dec = dec; c->eofs = 0;
    if (dec) for (int i = 0; i < 4; i++) c->x = (c->x << 8) | (u32)ac_getc(c); }
static inline int ac_code(coder *c, int y, int p) {
    u32 xm = c->x1 + (u32)(((u64)(c->x2 - c->x1) * (u32)p) >> 12);
    if (c->dec) y = c->x <= xm;
    if (y) c->x2 = xm; else c->x1 = xm + 1;
    while (((c->x1 ^ c->x2) & 0xff000000) == 0) {
        if (!c->dec) cm_putc(c->f, (int)(c->x2 >> 24));
        else c->x = (c->x << 8) | (u32)ac_getc(c);
        c->x1 <<= 8; c->x2 = (c->x2 << 8) | 255;
    }
    return y;
}
static void ac_flush(coder *c) { cm_putc(c->f, (int)(c->x1 >> 24)); cm_putc(c->f, 255); cm_putc(c->f, 255); cm_putc(c->f, 255); }

/* ================= fields ================= */
enum { F_HDR, F_BLK, F_STORED, F_LIT, F_MC, F_FIRST, F_TOK0, F_TOK13, F_TOK4, F_EXT, F_LITS, F_EOS, F_RANK, F_OESC, F_MODE, F_RAW, F_CLASS, F_LRUN, F_RANK0, F_PFLAG, F_LFLAG, NF };
static const char *fname[NF] = { "header", "blockhdr", "stored", "literal", "matchbyte", "first", "tok st0", "tok st1-3", "tok st4",
                                 "extlen", "lits", "eos", "rank", "off esc", "mode", "raw", "class", "litrun", "rank0", "pflag", "lflag" };
static int isdata(int f) { return f == F_STORED || f == F_LIT || f == F_MC; }

/* ================= shared state ================= */
#ifndef DBITS
#define DBITS 24
#endif
#define DSIZE (1u << DBITS)
#define DMASK (DSIZE - 1)
#ifndef MTBITS
#define MTBITS 22
#endif
#ifndef MINLEN
#define MINLEN 6
#endif
#define MAXBLOCK (8u << 20)
#define NCAND 63
#define WALK 4096
#define HB 16
#ifndef NT
#define NT 6
#endif
#ifndef TB
#define TB 23
#endif
#define MX 8
#ifndef WINIT
#define WINIT ((1 << 16) / 4)
#endif
#define NG 7

typedef struct {
    coder ac; int dec;
    u8 *tt; u64 nbk; u32 *sm[NF * 8 + NG * 16];
    
    int *mw; apm a2;
    int field; u32 c4; u64 c8; u16 *ft; u32 *fsm[8]; int *fw; int *mw2; u32 mmsm[2][32];
    u64 cnt[NF];
    /* decoded history and the match model */
    u8 *d; u64 dpos, bstart;
    u32 *mt; u64 mptr, mseen; u32 mlen, mh;
    /* lzo state, for contexts */
    int lst, method, allmode; u32 prevtok, prevtok2, lastoff, lastlits, tk, q, L, K, ncand, mtype;
    int exclv; u8 excl;
    /* predicted-byte flags */
    int pfi, pnp, pv, psrc;
    /* block chains */
    u8 *vis; u16 *lenat; u32 *head[3], *prev[3]; u32 ins[3]; u32 head1[256]; u32 *prev1; u32 ins1;
    u32 *vq; u32 nvq;
    u32 sf1, sf2, prevL, pclass, word, lgo, sb;
} ST;

static inline u8 dback(ST *s, u32 k) { return k <= s->dpos ? s->d[(s->dpos - k) & DMASK] : 0; }

static inline void mm_update(ST *s) {
    while (s->mseen < s->dpos) {
        u8 c = s->d[s->mseen & DMASK]; s->mseen++;
        if (s->mlen > 0 && s->d[s->mptr & DMASK] == c) { if (s->mlen < 65535) s->mlen++; s->mptr++; } else s->mlen = 0;
        s->mh = ((s->mh << 4) ^ c) & ((1u << (4 * MINLEN)) - 1);
        if (s->mseen >= MINLEN) {
            u32 h = (s->mh * 0x9E3779B1u) >> (32 - MTBITS);
            if (s->mlen == 0) { u32 c2 = s->mt[h]; if (c2 && s->mseen - c2 < DSIZE - 64) { s->mptr = c2; s->mlen = 1; } }
            s->mt[h] = (u32)s->mseen;
        }
    }
}
static inline int mm_pred(ST *s) { mm_update(s); return s->mlen > 0 ? s->d[s->mptr & DMASK] : -1; }
static inline void d_put(ST *s, u8 c) { s->d[s->dpos & DMASK] = c; s->dpos++; s->c8 = s->c8 << 8 | c;
#ifdef WORD
    u32 l = c | 32u; s->word = (l >= 'a' && l <= 'z') ? s->word * 0x2C9277B5u + l : 0;
#endif
}

/* field -> context group: 0 literal, 1 match content, 2 tokens, 3 flags, 4 raw, 5 class/lits/litrun, 6 misc */
static const u8 grp_tab[NF] = { [F_HDR] = 4, [F_BLK] = 4, [F_STORED] = 0, [F_LIT] = 0, [F_MC] = 1, [F_FIRST] = 6, [F_TOK0] = 2, [F_TOK13] = 2, [F_TOK4] = 2,
    [F_EXT] = 6, [F_LITS] = 5, [F_EOS] = 6, [F_RANK] = 6, [F_OESC] = 6, [F_MODE] = 6, [F_RAW] = 4, [F_CLASS] = 5, [F_LRUN] = 5, [F_RANK0] = 6, [F_PFLAG] = 3, [F_LFLAG] = 3 };
static inline int grp_of(int f) { return grp_tab[f]; }

#ifndef LR
#define LR 8
#endif
#ifndef LRF
#define LRF LR
#endif
#ifndef SMRATE
#define SMRATE 7
#endif
/* context sets, by id: NC contexts per group */
#define NC 6   /* at most */
#ifndef CL
#define CL 1, 2, 3, 5
#endif
#ifndef CM
#define CM 1, 2, 4, 12
#endif
#ifndef CT
#define CT 22, 24, 28, 31
#endif
#ifndef CF
#define CF 40, 41, 42, 43
#endif
#ifndef CR
#define CR 0, 1
#endif
#ifndef CC
#define CC 22, 24, 28, 31
#endif
#ifndef CX
#define CX 22, 24, 28, 31
#endif
static const int ctx_l[] = { CL }, ctx_m[] = { CM }, ctx_t[] = { CT }, ctx_f[] = { CF }, ctx_r[] = { CR }, ctx_c[] = { CC }, ctx_x[] = { CX };
static const int *const ctx_set[NG] = { ctx_l, ctx_m, ctx_t, ctx_f, ctx_r, ctx_c, ctx_x };
static const int ctx_n[NG] = { sizeof ctx_l / 4, sizeof ctx_m / 4, sizeof ctx_t / 4, sizeof ctx_f / 4, sizeof ctx_r / 4, sizeof ctx_c / 4, sizeof ctx_x / 4 };

static inline u32 hh(u64 x, u32 id) { x = (x + id) * 0x9E3779B97F4A7C15ull; return (u32)(x >> 32) ^ (u32)x; }
static inline __attribute__((always_inline)) u32 ctx_hash(ST *s, int id, u32 g, u64 c8) {
    u32 F = (u32)s->field << 24;
    u32 d1 = (u32)c8 & 255;
    u32 ex = s->exclv ? 256u + s->excl : 0u;
    u32 pv = (u32)(s->pv + 1), ml = s->mlen > 15 ? 15 : s->mlen;
    switch (id) {
    /* data */
    case 0: return hh(g, 0);
    case 1: return hh(d1 | g << 8, 1u << 28);
    case 2: return hh((c8 & 0xffff) | (u64)g << 16, 2u << 28);
    case 3: return hh((c8 & 0xffffff) | (u64)g << 24, 3u << 28);
    case 4: return hh((c8 & 0xffffffff) | (u64)g << 32, 4u << 28);
    case 5: return hh((c8 & 0xffffffffffffull) * 0x2F0B3D5u + g, 5u << 28);
    case 6: return hh(c8 * 0x2F0B3D5u + g, 6u << 28);
    case 7: return hh(s->word + g, 7u << 28);
    case 8: return hh(g << 16 | ex, 8u << 28);
    case 9: return hh(ex | d1 << 9 | g << 17, 9u << 28);
    case 10: return hh(pv | ml << 9 | g << 13, 10u << 28);
    case 11: return hh(g << 16 | (u32)(s->field == F_MC ? (s->L > 15 ? 15 : s->L) << 4 | s->mtype : 0) << 8 | d1, 11u << 28);
    case 12: return hh(pv | d1 << 9 | g << 17, 12u << 28);
    case 13: return hh((c8 & 0xffff) | g << 16 | (u32)s->lst << 20, 13u << 28);
    case 14: return hh(((c8 >> 8) & 0xffff) | g << 16, 14u << 28);
    case 15: return hh((c8 & 0xff) | (c8 & 0xffff0000) >> 8 | g << 24, 15u << 28);
    case 16: return hh((u64)pv | (c8 & 0xffff) << 9 | (u64)g << 25, 16u << 28);
    case 17: return hh((u64)pv | (c8 & 0xffffff) << 9 | (u64)g << 33, 17u << 28);
    case 18: return hh((u64)ex | (c8 & 0xffff) << 9 | (u64)g << 25, 18u << 28);
    case 19: return hh((c8 & 0xffffffffffull) * 0x2F0B3D5u + g, 19u << 28);
    /* tokens */
    case 20: return hh(F | s->mtype, 20u << 26);
    case 21: return hh(F | (u32)s->lst << 8 | s->mtype << 12 | (u32)s->method << 16, 21u << 26);
    case 22: return hh(F | s->prevtok << 8 | (u32)s->lst << 16 | s->mtype << 20, 22u << 26);
    case 23: return hh(F | (s->c4 & 0xffff), 23u << 26);
    case 24: return hh(F | s->mtype << 4 | s->sf1 << 8 | s->sf2 << 16, 24u << 26);
    case 25: return hh(F | s->mtype << 4 | s->sf2 << 8 | (s->prevL > 15 ? 15 : s->prevL) << 16, 25u << 26);
    case 26: return hh(F | (c8 & 0xffff) | s->mtype << 20, 26u << 26);
    case 27: return hh(F | s->prevtok << 8 | s->prevtok2, 27u << 26);
    case 28: return hh(F | s->ncand << 8 | s->K << 12 | (s->L > 15 ? 15 : s->L) << 16 | s->mtype << 20, 28u << 26);
    case 29: return hh(F | s->ncand << 8 | s->mtype << 12 | (u32)s->allmode << 16 | (s->mlen > 7 ? 7 : s->mlen) << 17, 29u << 26);
    case 30: return hh(F | (u32)s->lst << 8 | (s->mlen > 7 ? 7 : s->mlen) << 12 | s->mtype << 16 | s->sf1 << 20, 30u << 26);
    case 31: return hh(F | s->lastlits << 8 | (s->c4 & 0xff) << 12 | s->pclass << 20, 31u << 26);
    case 32: return hh(F | s->q << 8 | s->tk << 16 | s->sf1 << 24, 32u << 26);
    case 33: return hh(F | (s->lastoff & 0xffff) << 8 | s->mtype, 33u << 26);
    case 34: return hh(F | s->mtype << 4 | (u32)s->lst << 8 | s->prevL << 12 | s->lastlits << 20, 34u << 26);
    case 35: return hh(F | s->mtype << 4 | d1 << 8 | (s->c4 & 0xff) << 16, 35u << 26);
    case 36: return hh(F | s->mtype << 4 | s->lgo << 8 | (s->sf2 > 15 ? 15 : s->sf2) << 13, 36u << 26);
    case 37: return hh(F | s->mtype << 4 | s->lgo << 8 | (u32)s->lst << 13 | (u32)s->allmode << 16, 37u << 26);
    case 38: return hh(F | s->mtype << 4 | (s->sb & 0xffff) << 8, 38u << 26);
    case 39: return hh(F | s->mtype << 4 | s->sf1 << 8 | s->lgo << 12, 39u << 26);
    case 60: return hh(F | s->mtype << 4 | (s->sb & 0xff) << 8 | s->sf1 << 16 | (s->sf2 > 15 ? 15 : s->sf2) << 20, 60u << 26);
    /* predicted-byte flags: s->psrc = which predictor (0 match model, 1 candidates), s->pfi = flag index */
    case 40: return hh((u32)s->psrc << 4 | (u32)s->pfi << 8 | g << 12 | ml << 16, 40u << 26);
    case 41: return hh((u32)s->psrc << 4 | (u32)s->pfi << 8 | g << 12 | pv << 16, 41u << 26);
    case 42: return hh((u32)s->psrc << 4 | (u32)s->pfi << 8 | g << 12 | (s->ncand > 15 ? 15 : s->ncand) << 16 | (u32)s->pnp << 20 | (u32)(s->exclv && s->excl == s->pv) << 24, 42u << 26);
    case 43: return hh((u32)s->psrc << 4 | g << 12 | pv << 16 | d1 << 25, 43u << 26);
    case 44: return hh((u32)s->psrc << 4 | (u32)s->pfi << 8 | g << 12 | (u32)s->lst << 16 | s->mtype << 20 | (u32)(s->exclv && s->excl == s->pv) << 24, 44u << 26);
    case 45: return hh((u64)s->psrc | g << 4 | (c8 & 0xffff) << 8 | (u64)pv << 24, 45u << 26);
    case 46: return hh((u64)s->psrc | g << 4 | (c8 & 0xffffff) << 8 | (u64)pv << 32, 46u << 26);
    case 47: return hh((u32)s->psrc | g << 4 | d1 << 8 | pv << 16 | (u32)s->pfi << 25, 47u << 26);
    case 48: return hh((u64)s->psrc | g << 4 | (c8 & 0xffffffff) << 8 | (u64)pv << 40, 48u << 26);
    case 49: return hh((u32)s->psrc | g << 4 | ml << 8 | pv << 12 | (u32)s->pfi << 21, 49u << 26);
    case 50: return hh((u32)s->psrc | g << 4 | (u32)s->lst << 8 | pv << 12 | d1 << 21, 50u << 26);
    }
    return 0;
}

#ifndef MXC
#define MXC 8
#endif
#ifndef TMB
#define TMB 48
#endif
static inline __attribute__((always_inline)) int code_bits_g(ST *s, int field, int v, int nbits, int msub, const int grp) {
    s->field = field;
    const int isd = grp < 2, NCG = ctx_n[grp];
    u32 g = (field == F_MC || field == F_PFLAG) ? 1u + (s->q > 3 ? 3 : s->q) : (field == F_LIT || field == F_LFLAG) ? 5u : 0u;
    u64 c8 = s->c8;
    u32 h[MXC];
#pragma GCC unroll 16
    for (int i = 0; i < NCG; i++) h[i] = ctx_hash(s, ctx_set[grp][i], g, c8);
    int mb = isd ? mm_pred(s) : -1;
    int ml = s->mlen > 31 ? 31 : (int)s->mlen;
#ifndef MSK
#define MSK 64
#endif
    int mstr = (ml < 16 ? ml * MSK : MSK * 16 + (ml - 16) * (MSK / 2));
    int c0 = 1; u32 j = 1; u8 *bk[MXC];
    u32 *smg[MXC];
#pragma GCC unroll 16
#ifdef SMF
    for (int i = 0; i < NCG; i++) smg[i] = s->sm[field * 8 + i];
#else
    for (int i = 0; i < NCG; i++) smg[i] = s->sm[grp * 16 + i];
#endif
    int X[MXC] __attribute__((aligned(32)));
    X[MXC - 1] = 256; for (int i = NCG; i < MXC - 1; i++) X[i] = 0;
    int *wb = s->mw + field * 256 * 4 * MXC;
    for (int b = nbits - 1; b >= 0; b--) {
        if (b == nbits - 1 || b == nbits - 5) {
            u32 nib = (u32)c0 | (u32)nbits << 12;
#pragma GCC unroll 16
            for (int i = 0; i < NCG; i++) {
                u32 ix = h[i] + nib * 0x9E3779B1u; ix ^= ix >> 16; ix *= 0x85EBCA77u; ix ^= ix >> 13;
                u8 *p = s->tt + (((u64)ix * s->nbk) >> 32 << 4); u8 c = (u8)ix;
#ifdef WAY4
                if (p[0] != c) {
                    u8 *b0 = (u8 *)((uintptr_t)p & ~(uintptr_t)63), *q = 0, *lo = p; int lp = 1000;
                    for (int k = 0; k < 4; k++) { u8 *pk = b0 + 16 * ((((uintptr_t)p >> 4) + k) & 3); if (pk[0] == c) { q = pk; break; } if (prio[pk[1]] < lp) { lp = prio[pk[1]]; lo = pk; } }
                    if (q) p = q; else { p = lo; memset(p, 0, 16); p[0] = c; }
                }
#elif defined(WAY2)
                if (p[0] != c) {
                    u8 *p2 = (u8 *)((uintptr_t)p ^ 16);
                    if (p2[0] == c) p = p2;
                    else { if (prio[p2[1]] < prio[p[1]]) p = p2; memset(p, 0, 16); p[0] = c; }
                }
#else
                if (p[0] != c) { memset(p, 0, 16); p[0] = c; }
#endif
                bk[i] = p;
            }
            j = 1;
        }
        u32 *smp[MXC];
#pragma GCC unroll 16
        for (int i = 0; i < NCG; i++) { smp[i] = smg[i] + bk[i][j]; X[i] = st((int)(*smp[i] >> 20)); }
        if (isd) X[MXC - 2] = (mb >= 0 && ((mb + 256) >> (b + 1)) == c0) ? (((mb >> b) & 1) ? mstr : -mstr) : 0;
#ifndef MSEL
#define MSEL 1
#endif
        int ms = 0;
        if (MSEL == 1 && isd) ms = (mb >= 0 && ((mb + 256) >> (b + 1)) == c0) ? 1 + (ml > 15) : 0;
        int *w = wb + ((msub ? msub : c0) * 4 + ms) * MXC;
        int dd;
#ifdef __AVX2__
        __m256i xv = _mm256_load_si256((const __m256i *)X), wv = _mm256_load_si256((const __m256i *)w);
        __m256i pv = _mm256_mullo_epi32(xv, _mm256_srai_epi32(wv, 8));
#if MXC == 16
        __m256i xv2 = _mm256_load_si256((const __m256i *)(X + 8)), wv2 = _mm256_load_si256((const __m256i *)(w + 8));
        pv = _mm256_add_epi32(pv, _mm256_mullo_epi32(xv2, _mm256_srai_epi32(wv2, 8)));
#endif
        __m128i a = _mm_add_epi32(_mm256_castsi256_si128(pv), _mm256_extracti128_si256(pv, 1));
        a = _mm_add_epi32(a, _mm_shuffle_epi32(a, 0x4e)); a = _mm_add_epi32(a, _mm_shuffle_epi32(a, 0xb1));
        dd = _mm_cvtsi128_si32(a) >> 8;
#else
        dd = MXC == 8 ? cm_dot8(X, w) : cm_dotn(X, w, MXC);   /* (library) wrapping int32, as the AVX2 code */
#endif
#ifndef MIX2
#define MIX2 0
#endif
        const int m2 = (MIX2 == 1 && isd) || MIX2 == 2;
        int *w2 = 0, dd2 = 0, pr1 = 0, pr2 = 0, pr;
#ifdef __AVX2__
        __m256i wq = _mm256_setzero_si256();
#endif
        if (m2) {
            w2 = s->mw2 + (isd ? (int)((c8 & 255) * 2 + (field == F_MC)) : 512 + field) * MXC;
#ifdef __AVX2__
            wq = _mm256_load_si256((const __m256i *)w2);
            __m256i p2 = _mm256_mullo_epi32(xv, _mm256_srai_epi32(wq, 8));
            __m128i a2 = _mm_add_epi32(_mm256_castsi256_si128(p2), _mm256_extracti128_si256(p2, 1));
            a2 = _mm_add_epi32(a2, _mm_shuffle_epi32(a2, 0x4e)); a2 = _mm_add_epi32(a2, _mm_shuffle_epi32(a2, 0xb1));
            dd2 = _mm_cvtsi128_si32(a2) >> 8;
#else
            dd2 = cm_dot8(X, w2);   /* (library) the same 8 lanes as the AVX2 code */
#endif
            pr1 = sq(dd); pr2 = sq(dd2); pr = sq((dd + dd2) >> 1);
        } else pr = pr1 = sq(dd);
        int pf = pr; pf += pf < 1; pf -= pf > 4095;
        int y = (v >> b) & 1;
        y = ac_code(&s->ac, y, pf);
#ifdef NOSMUPD
#pragma GCC unroll 16
        for (int i = 0; i < NCG; i++) bk[i][j] = nex[bk[i][j]][y];
#else
        /* the same update, specialised on y */
        if (y) {
#pragma GCC unroll 16
            for (int i = 0; i < NCG; i++) { *smp[i] += (int)((u32)(((1 << 22) - (int)(*smp[i] >> 10)) >> SMRATE) << 10); bk[i][j] = nexy[1][bk[i][j]]; }
        } else {
#pragma GCC unroll 16
            for (int i = 0; i < NCG; i++) { *smp[i] += (int)((u32)((-(int)(*smp[i] >> 10)) >> SMRATE) << 10); bk[i][j] = nexy[0][bk[i][j]]; }
        }
#endif
        int err = ((y << 12) - pr1) * LR;
        if (m2) {
#ifdef __AVX2__
            __m256i e2 = _mm256_set1_epi32(((y << 12) - pr2) * LR), r2 = _mm256_set1_epi32(0x8000);
            wq = _mm256_add_epi32(wq, _mm256_srai_epi32(_mm256_add_epi32(_mm256_mullo_epi32(xv, e2), r2), 16));
            _mm256_store_si256((__m256i *)w2, wq);
#else
            cm_upd8(X, w2, ((y << 12) - pr2) * LR);
#endif
        }
#ifdef __AVX2__
        __m256i ev = _mm256_set1_epi32(err), rnd = _mm256_set1_epi32(0x8000);
        wv = _mm256_add_epi32(wv, _mm256_srai_epi32(_mm256_add_epi32(_mm256_mullo_epi32(xv, ev), rnd), 16));
        _mm256_store_si256((__m256i *)w, wv);
#if MXC == 16
        wv2 = _mm256_add_epi32(wv2, _mm256_srai_epi32(_mm256_add_epi32(_mm256_mullo_epi32(xv2, ev), rnd), 16));
        _mm256_store_si256((__m256i *)(w + 8), wv2);
#endif
#else
        cm_updn(X, w, err, MXC);
#endif
        c0 = c0 << 1 | y; j = j << 1 | (u32)y;
    }
    v = c0 & ((1 << nbits) - 1);
    s->c4 = s->c4 << 8 | (u32)v; s->cnt[field]++;
    return v;
}
static __attribute__((noinline)) int code_bits0(ST *s, int field, int v, int nbits, int msub) { return code_bits_g(s, field, v, nbits, msub, 0); }
static __attribute__((noinline)) int code_bits1(ST *s, int field, int v, int nbits, int msub) { return code_bits_g(s, field, v, nbits, msub, 1); }
static __attribute__((noinline)) int code_bits2(ST *s, int field, int v, int nbits, int msub) { return code_bits_g(s, field, v, nbits, msub, 2); }
static __attribute__((noinline)) int code_bits3(ST *s, int field, int v, int nbits, int msub) { return code_bits_g(s, field, v, nbits, msub, 3); }
static __attribute__((noinline)) int code_bits4(ST *s, int field, int v, int nbits, int msub) { return code_bits_g(s, field, v, nbits, msub, 4); }
static __attribute__((noinline)) int code_bits5(ST *s, int field, int v, int nbits, int msub) { return code_bits_g(s, field, v, nbits, msub, 5); }
static __attribute__((noinline)) int code_bits6(ST *s, int field, int v, int nbits, int msub) { return code_bits_g(s, field, v, nbits, msub, 6); }
static inline int code_bits(ST *s, int field, int v, int nbits, int msub) {
    switch (grp_of(field)) { case 0: return code_bits0(s, field, v, nbits, msub); case 1: return code_bits1(s, field, v, nbits, msub);
    case 2: return code_bits2(s, field, v, nbits, msub); case 3: return code_bits3(s, field, v, nbits, msub); case 4: return code_bits4(s, field, v, nbits, msub); case 5: return code_bits5(s, field, v, nbits, msub); default: return code_bits6(s, field, v, nbits, msub); }
}

#ifndef NPRED
#define NPRED 4
#endif
/* a data byte: flags "== pred[i]" then, if none, the 8 bits */
/* ---- binary decisions with a flat table of (check, state) slots ---- */
#ifndef FB
#define FB 22
#endif
#ifndef FC
#define FC 0, 1, 2, 3, 4
#endif
static const int fc_ids[] = { FC };
#define NFC ((int)(sizeof fc_ids / sizeof(int)))
static inline u32 fmix(u32 x) { x ^= x >> 15; x *= 0x2C1B3C6Du; x ^= x >> 12; x *= 0x297A2D39u; return x ^ (x >> 15); }
static inline __attribute__((always_inline)) int bin_code(ST *s, int field, int y, const u32 *h, int n, int sel) {
    u16 *sl[8]; u32 *smp[8];
    int X[MX] __attribute__((aligned(32)));
    for (int i = 0; i < 7; i++) X[i] = 0;
    X[7] = 256;
#pragma GCC unroll 8
    for (int i = 0; i < n; i++) {
        u32 ix = h[i]; u16 *p = s->ft + (ix >> (32 - FB)); u32 c = (ix & 255) << 8;
#ifdef FWAY2
        if ((u32)(*p & 0xff00) != c) { u16 *p2 = (u16 *)((uintptr_t)p ^ 2); if ((u32)(*p2 & 0xff00) == c) p = p2; else { if (prio[*p2 & 255] < prio[*p & 255]) p = p2; *p = (u16)c; } }
#else
        if ((u32)(*p & 0xff00) != c) *p = (u16)c;
#endif
        sl[i] = p; smp[i] = s->fsm[i] + (*p & 255); X[i] = st((int)(*smp[i] >> 20));
    }
    int *w = s->fw + sel * MX;
    int dd;
#ifdef __AVX2__
    __m256i xv = _mm256_load_si256((const __m256i *)X), wv = _mm256_load_si256((const __m256i *)w);
    __m256i pv = _mm256_mullo_epi32(xv, _mm256_srai_epi32(wv, 8));
    __m128i a = _mm_add_epi32(_mm256_castsi256_si128(pv), _mm256_extracti128_si256(pv, 1));
    a = _mm_add_epi32(a, _mm_shuffle_epi32(a, 0x4e)); a = _mm_add_epi32(a, _mm_shuffle_epi32(a, 0xb1));
    dd = _mm_cvtsi128_si32(a) >> 8;
#else
    dd = cm_dot8(X, w);
#endif
    int pr = sq(dd);
    int pf = pr; pf += pf < 1; pf -= pf > 4095;
    y = ac_code(&s->ac, y, pf);
    if (y) {   /* the same update, specialised on y */
#pragma GCC unroll 8
        for (int i = 0; i < n; i++) { *smp[i] += (int)((u32)(((1 << 22) - (int)(*smp[i] >> 10)) >> SMRATE) << 10); *sl[i] = (u16)((*sl[i] & 0xff00) | nexy[1][*sl[i] & 255]); }
    } else {
#pragma GCC unroll 8
        for (int i = 0; i < n; i++) { *smp[i] += (int)((u32)((-(int)(*smp[i] >> 10)) >> SMRATE) << 10); *sl[i] = (u16)((*sl[i] & 0xff00) | nexy[0][*sl[i] & 255]); }
    }
    int err = ((y << 12) - pr) * LRF;
#ifdef __AVX2__
    __m256i ev = _mm256_set1_epi32(err), rnd = _mm256_set1_epi32(0x8000);
    wv = _mm256_add_epi32(wv, _mm256_srai_epi32(_mm256_add_epi32(_mm256_mullo_epi32(xv, ev), rnd), 16));
    _mm256_store_si256((__m256i *)w, wv);
#else
    cm_upd8(X, w, err);
#endif
    s->cnt[field]++;
    return y;
}

/* a data byte: flags "== pred[i]" then, if none, the 8 bits */
#ifndef BR0
#define BR0 28, 22, 31, 29
#endif
#ifndef BCF
#define BCF 22, 26, 31
#endif
static const int br0_ids[] = { BR0 }, bcf_ids[] = { BCF };
static inline __attribute__((always_inline)) int bin_ids(ST *s, int field, int y, const int *ids, int n, int sel) {
    u32 h[8]; s->field = field;
#pragma GCC unroll 8
    for (int k = 0; k < n; k++) h[k] = fmix(ctx_hash(s, ids[k], 0, s->c8));
    return bin_code(s, field, y, h, n, sel);
}
static __attribute__((noinline)) int code_rank0(ST *s, int y) { return bin_ids(s, F_RANK0, y, br0_ids, sizeof br0_ids / 4, 200); }
static __attribute__((noinline)) int code_eos(ST *s, int y) { return bin_ids(s, F_EOS, y, br0_ids, sizeof br0_ids / 4, 201); }
static __attribute__((noinline)) int code_clsflag(ST *s, int y) { return bin_ids(s, F_CLASS, y, bcf_ids, sizeof bcf_ids / 4, 202); }

static int code_data(ST *s, int field, int v, const int *pred, int np, int psrc) {
    s->pnp = np; s->psrc = psrc;
    if (np) {
        u32 g = field == F_MC ? 1u + (s->q > 3 ? 3 : s->q) : field == F_LIT ? 5u : 0u;
        u64 c8 = s->c8; u32 ml = s->mlen > 15 ? 15 : s->mlen;
        u32 G = (u32)psrc << 4 | g;
        u32 bo1 = hh((c8 & 0xff) | G << 8, 0x51u), bo2 = hh((c8 & 0xffff) | G << 16, 0x52u), bo3 = hh((c8 & 0xffffff) | (u64)G << 24, 0x53u);
        u32 bst = hh(G | (s->ncand > 15 ? 15 : s->ncand) << 8 | (u32)np << 12 | ml << 16, 0x54u);
        int fsel = (field == F_LFLAG || field != F_MC) * 128 + (field == F_MC ? 1 + (s->q > 2 ? 2 : (int)s->q) : 0);
        int ff = field == F_MC ? F_PFLAG : F_LFLAG;
        for (int i = 0; i < np; i++) {
            u32 pv = (u32)pred[i], h[8], ex = s->exclv && s->excl == pv;
#pragma GCC unroll 8
            for (int k = 0; k < NFC; k++) {
                switch (fc_ids[k]) {
                case 0: h[k] = fmix(bst + (u32)i * 0x9E3779B1u + ex * 0x85EBCA77u); break;
                case 1: h[k] = fmix(bo1 + pv * 0x9E3779B1u); break;
                case 2: h[k] = fmix(bo2 + pv * 0x9E3779B1u); break;
                case 3: h[k] = fmix(bo3 + pv * 0x9E3779B1u); break;
                case 4: h[k] = fmix(bo3 + (u32)i * 0x85EBCA77u + 0x1234567u); break;
                case 5: h[k] = fmix(bst ^ (pv << 20) ^ (u32)i << 28); break;
                case 6: h[k] = fmix(bo2 + (u32)i * 0x85EBCA77u + 0x7654321u); break;
                case 7: h[k] = fmix(bo1 + (u32)i * 0x85EBCA77u + ex * 0x2545F491u + 0x3456789u); break;
                }
            }
            int sel = fsel + ((psrc * 4 + (i > 3 ? 3 : i)) * 4);
            if (bin_code(s, ff, v == pred[i], h, NFC, sel)) return pred[i];
        }
    }
    s->pv = np ? pred[0] : -1;
    return code_bits(s, field, v, 8, 0);
}

static int nbits_of(int f) { return f == F_CLASS ? 3 : f == F_LITS ? 2 : (f == F_EOS || f == F_MODE || f == F_RANK0) ? 1 : f == F_RANK ? 6 : 8; }
static int code_byte(ST *s, int field, int v) {
    if (field == F_STORED) { int p = mm_pred(s); return code_data(s, field, v, &p, p >= 0, 0); }
    return code_bits(s, field, v, nbits_of(field), 0);
}

static void st_init(ST *s, cm_ctx *cmx, int cmbits) {   /* (library) cmx: allocations; tables are constants */
    memset(s, 0, sizeof *s);
    (void)cmbits;
    s->nbk = (u64)TMB << 16; s->tt = calloc(s->nbk * 16 + 64, 1);   /* 64-byte aligned */
    for (int i = 0; i < NF * 8 + NG * 16; i++) {
        s->sm[i] = malloc(sizeof(u32) * 256);
        memcpy(s->sm[i], sminit_t, sizeof(u32) * 256);
    }
    s->mw = malloc(sizeof(int) * MXC * NF * 256 * 4); for (int i = 0; i < MXC * NF * 256 * 4; i++) s->mw[i] = WINIT;
    apm_init(cmx, &s->a2, 4096);
    s->mw2 = malloc(sizeof(int) * MXC * 1024); for (int i = 0; i < MXC * 1024; i++) s->mw2[i] = WINIT;
    s->ft = calloc((size_t)1 << FB, 2); s->fw = malloc(sizeof(int) * MX * 256); for (int i = 0; i < MX * 256; i++) s->fw[i] = WINIT;
    for (int i = 0; i < 8; i++) { s->fsm[i] = malloc(sizeof(u32) * 256); memcpy(s->fsm[i], sminit_t, sizeof(u32) * 256); }
    for (int i = 0; i < 64; i++) s->mmsm[i >> 5][i & 31] = (u32)((i & 31) == 0 ? 2048 : 4096 - 2048 / ((i & 31) + 1)) << 20;
    s->d = calloc(DSIZE, 1); s->mt = calloc(1u << MTBITS, 4);
    s->vis = malloc(MAXBLOCK); s->lenat = calloc(MAXBLOCK, 2); s->vq = malloc(4 * MAXBLOCK);
    for (int i = 0; i < 3; i++) { s->head[i] = malloc(sizeof(u32) << HB); s->prev[i] = malloc(sizeof(u32) * MAXBLOCK); }
    s->prev1 = malloc(sizeof(u32) * MAXBLOCK);
}
/* ================= byte I/O for the driver ================= */
/* (library) x: the call's context; encoding, buf is the caller's input and is never written */
typedef struct { u8 *buf; u64 n, pos, cap; int dec; cm_ctx *x; } IO;
static void io_need(IO *io, u64 k) { if (io->pos + k > io->cap) { while (io->pos + k > io->cap) io->cap = io->cap ? io->cap * 2 : 1 << 20; io->buf = cm_realloc(io->x, io->buf, io->cap); } }
/* a raw byte of the file, coded in the given field */
static int RAWB(ST *s, IO *io, int field) {
    if (io->pos >= io->n) return -1;
    io_need(io, 1);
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

#ifndef Q1MODE
#define Q1MODE 1
#endif
#ifndef W1
#define W1 32
#endif
#ifndef CAPW
#define CAPW 8
#endif
/* chains over the block: [0] 2 bytes, [1] 3 bytes, [2] 4 bytes */
static inline u32 bget(ST *s, u32 p) { return s->d[(s->bstart + p) & DMASK]; }
static inline u32 keyh(ST *s, u32 p, int ci) {
    u32 k = bget(s, p) | bget(s, p + 1) << 8;
    if (ci >= 1) k |= bget(s, p + 2) << 16;
    if (ci >= 2) k |= bget(s, p + 3) << 24;
    return ci == 0 ? k : (k * 0x9E3779B1u) >> (32 - HB);
}
static void chains_reset(ST *s) { for (int i = 0; i < 3; i++) { memset(s->head[i], 0xff, sizeof(u32) << HB); s->ins[i] = 0; } s->nvq = 0; memset(s->head1, 0xff, sizeof s->head1); s->ins1 = 0; }
static void chain1_upto(ST *s, u32 op) {   /* 1-byte chain: positions p < op */
    if (s->allmode) { while (s->ins1 < op) { u32 p = s->ins1++; u32 c = bget(s, p); s->prev1[p] = s->head1[c]; s->head1[c] = p; } }
    else { while (s->ins1 < s->nvq && s->vq[s->ins1] < op) { u32 p = s->vq[s->ins1++]; u32 c = bget(s, p); s->prev1[p] = s->head1[c]; s->head1[c] = p; } }
}
static void chains_upto(ST *s, u32 op) {   /* insert positions p with p + K <= op */
    for (int ci = 0; ci < (s->allmode ? 3 : 2); ci++) {
        u32 K = (u32)ci + 2;
        if (s->allmode) {
            while (s->ins[ci] + K <= op) {
                u32 p = s->ins[ci]++;
                u32 h = keyh(s, p, ci);
                s->prev[ci][p] = s->head[ci][h]; s->head[ci][h] = p;
            }
        } else {
            while (s->ins[ci] < s->nvq && s->vq[s->ins[ci]] + K <= op) {
                u32 p = s->vq[s->ins[ci]++];
                u32 h = keyh(s, p, ci);
                s->prev[ci][p] = s->head[ci][h]; s->head[ci][h] = p;
            }
        }
    }
}
/* candidates for a match at op whose first K bytes are already at op..op+K-1:
 * positions j in [op-omax, op-omin], content equal, most recent first.
 * *trunc is set when the list may be incomplete */
static int candidates(ST *s, u32 op, u32 K, u32 omin, u32 omax, u32 *c, int *trunc, int cap) {
    int n = 0;
    u32 lo = op > omax ? op - omax : 0;
    *trunc = 0;
    if (op < omin) return 0;
    u32 hi = op - omin;   /* j <= hi */
    for (u32 j = op; j-- > 0 && j + K > op && n < cap;) {
        if (j > hi) continue; if (j < lo) break;
        if (!s->allmode && !s->vis[j]) continue;
        u32 q = 0; while (q < K && bget(s, j + q) == bget(s, op + q)) q++;
        if (q == K) c[n++] = j;
    }
    int ci = K >= 4 ? 2 : (int)K - 2;
    chains_upto(s, op);
    u32 h = keyh(s, op, ci), j = s->head[ci][h];
    int w = 0;
    for (; j != 0xffffffffu && w < WALK && n < cap; w++, j = s->prev[ci][j]) {
        if (j < lo) break;
        if (j > hi) continue;
        if (j + K > op) continue;   /* counted in the overlap zone */
        u32 q = 0; while (q < K && bget(s, j + q) == bget(s, op + q)) q++;
        if (q == K) c[n++] = j;
    }
    if (n >= cap || (w >= WALK && j != 0xffffffffu)) *trunc = 1;
    return n;
}

static int ext_bytes(ST *s, ins_t *J, u8 *out, u32 *ow, u32 ocap, int dec) {   /* returns z*255+fin */
    u32 z = 0;
    for (;;) {
        int v = code_bits(s, F_EXT, dec ? 0 : (z < J->z ? 0 : (int)J->fin), 8, 0);
        if (dec) { if (*ow >= ocap) dfail("length extension past the block"); out[(*ow)++] = (u8)v; }
        if (v) return (int)(z * 255u + (u32)v);
        z++;
    }
}
/* token bits that are not implied by the class */
static inline int tok_nb(u32 type) { return type == T_SHORT ? 2 : type == T_M2 ? 5 : type == T_M3 ? 5 : 3; }
static inline int tok_v(u32 type, int S) { return type == T_SHORT ? S : type == T_M2 ? (S >> 5) << 2 | (S & 3) : type == T_M3 ? S & 31 : S & 7; }
static inline int tok_S(u32 type, int v) { return type == T_SHORT ? v : type == T_M2 ? (v >> 2) << 5 | (v & 3) : type == T_M3 ? 32 | v : 16 | v; }

/* ulen: the block's decoded length; ocap: room in out (the decoder checks every count against both) */
static u32 code_block(ST *s, ins_t *Lst, long ni, const u8 *src, u8 *out, int partial, u32 ulen, u32 ocap) {
    int dec = s->ac.dec; u32 op = 0, ow = 0; int state = 0; long k = 0;
    if (partial) {   /* a truncated block: the number of complete instructions first */
        u32 n = 0;
        for (int i = 0; i < 3; i++) n |= (u32)code_bits(s, F_OESC, dec ? 0 : (int)((u32)ni >> (8 * i) & 255), 8, 0) << (8 * i);
        ni = (long)n;
    }
    ins_t dummy; memset(&dummy, 0, sizeof dummy);
    s->bstart = s->dpos; chains_reset(s);
    s->lst = 0; s->prevtok = s->prevtok2 = 0; s->exclv = 0; s->tk = 0; s->mtype = 0; s->sf1 = s->sf2 = 0;
#define OUTB(v) do { if (ow >= ocap) dfail("block longer than its header says"); out[ow++] = (u8)(v); } while (0)
#define LITS_CHK(cnt) do { if (dec && ((u64)op + (cnt) > ulen || (u64)ow + (cnt) > ocap)) dfail("literals past the block"); } while (0)
#define LITS_OUT(cnt, pos) do { LITS_CHK(cnt); for (u32 q_ = 0; q_ < (cnt); q_++) { int p_ = mm_pred(s); \
            int v_ = code_data(s, F_LIT, dec ? 0 : src[(pos) + q_], &p_, p_ >= 0, 0); \
            s->vis[op] = 1; s->vq[s->nvq++] = op; d_put(s, (u8)v_); op++; s->exclv = 0; if (dec) out[ow++] = (u8)v_; } } while (0)
    {
        ins_t *I = dec ? &dummy : &Lst[0];
        int b = code_bits(s, F_FIRST, dec ? 0 : (I->type == T_FIRSTLIT ? I->S : 0), 8, 0);
        if (b > 17) {
            if (dec) OUTB(b);
            u32 t = (u32)b - 17; LITS_OUT(t, I->litpos);
            state = t < 4 ? (int)t : 4; s->lst = state; k = 1;
        }
    }
    for (;;) {
        if ((!dec || partial) && k >= ni) return ow;
        ins_t *J = dec ? &dummy : &Lst[k];
        int cls = 0;
        if (!dec) cls = J->type == T_LITRUN ? 0 : J->type == T_SHORT ? 1 : J->type == T_M2 ? 2 : J->type == T_M3 ? 3 : 4;
        s->mtype = 0;
#ifdef CLS3
        cls = code_bits(s, F_CLASS, cls, 3, 0);
#else
        if (state == 0 && code_clsflag(s, cls == 0)) cls = 0;
        else cls = 1 + code_bits(s, F_CLASS, cls - 1, 2, 0);
#endif
        s->pclass = (u32)cls;
        if (cls == 0) {   /* literal run (only in state 0) */
            int S = code_bits(s, F_LRUN, dec ? 0 : J->S, 4, 0);
            u32 n0 = (u32)S;
            if (dec) OUTB(S);
            if (S == 0) n0 = 15 + (u32)ext_bytes(s, J, out, &ow, ocap, dec);
            LITS_CHK(n0 + 3);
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
            int e = code_eos(s, dec ? 0 : J->type == T_EOS);
            if (e) {
                int S = tok_S(T_M4, code_bits(s, F_TOK0, dec ? 0 : tok_v(T_M4, J->S), 3, 0));
                if (dec) out[tokpos] = (u8)S;
                if ((S & 7) == 0) ext_bytes(s, J, out, &ow, ocap, dec);
                int v = code_bits(s, F_LITS, dec ? 0 : J->eosv, 2, 0);
                if (dec) { OUTB(v); OUTB(0); if (!partial && (op != ulen || ow != ocap)) dfail("end of block at the wrong place"); }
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
        s->L = 0; s->sf1 = s->sf2 = 0; s->lgo = 0; s->sb = 0;
#define CODE_LEN() do { \
            S = tok_S(type, code_bits(s, fS, dec ? 0 : tok_v(type, J->S), tok_nb(type), 0)); \
            if (type == T_SHORT) { lits = (u32)S & 3; len = K; } \
            else if (type == T_M2) { lits = (u32)S & 3; len = ((u32)S >> 5) + 1; } \
            else if (type == T_M3) { len = (u32)S & 31; if (!len) len = 31 + (u32)ext_bytes(s, J, out, &ow, ocap, dec); len += 2; } \
            else { len = (u32)S & 7; if (!len) len = 7 + (u32)ext_bytes(s, J, out, &ow, ocap, dec); len += 2; } \
            s->L = len; \
            if (type == T_M3 || type == T_M4) lits = (u32)code_bits(s, F_LITS, dec ? 0 : J->lits, 2, 0); \
        } while (0)
        if (s->allmode) { CODE_LEN(); K = len < 8 ? len : 8; }
        /* the match's first bytes, until one source is left, then the rank of its source */
        u32 src_j = dec ? 0 : op - J->off;
        u32 cand[NCAND]; int nc = 0, trunc = 1; u32 q = 0;
        s->ncand = 0;
        while (q < K) {
            s->q = q;
            int pred[NPRED], np = 0, psrc = 0;
            u64 seen[4] = { 0, 0, 0, 0 };
#define ADDP(bb) do { int b_ = (bb); if (!((seen[b_ >> 6] >> (b_ & 63)) & 1)) { seen[b_ >> 6] |= 1ull << (b_ & 63); pred[np++] = b_; } } while (0)
            if (q >= 2) {
#ifdef FREQ9
                if (s->allmode) {
                    int cntb[256], ub[NCAND], nu = 0;
                    for (int i = 0; i < nc; i++) { int bb = (int)bget(s, cand[i] + q); if (!((seen[bb >> 6] >> (bb & 63)) & 1)) { seen[bb >> 6] |= 1ull << (bb & 63); cntb[bb] = 0; ub[nu++] = bb; } cntb[bb]++; }
                    for (int k = 0; k < nu && np < NPRED; k++) { int bi = -1, bc = 0; for (int t = 0; t < nu; t++) if (ub[t] >= 0 && cntb[ub[t]] > bc) { bc = cntb[ub[t]]; bi = t; } pred[np++] = ub[bi]; ub[bi] = -1; }
                } else
#endif
                for (int i = 0; i < nc && np < NPRED; i++) ADDP((int)bget(s, cand[i] + q));
                psrc = 1;
            }
#if Q1MODE > 0
            else if (q == 1) {
                int p = mm_pred(s);
                if (Q1MODE == 1 && p >= 0) ADDP(p);
                if (op >= omin) {
                    chain1_upto(s, op);
                    u32 lo = op > omax ? op - omax : 0, hi = op - omin, j = s->head1[bget(s, op)];
                    for (int w = 0; j != 0xffffffffu && w < W1 && np < NPRED; w++, j = s->prev1[j]) {
                        if (j < lo) break;
                        if (j > hi) continue;
                        ADDP((int)bget(s, j + 1));
                    }
                }
                if (Q1MODE == 2 && np == 0 && p >= 0) pred[np++] = p;
                psrc = 2;
            }
#endif
            else { int p = mm_pred(s); if (p >= 0) pred[np++] = p; }
#undef ADDP
            int v = code_data(s, F_MC, dec ? 0 : (int)bget(s, src_j + q), pred, np, psrc);
            d_put(s, (u8)v); q++;
            if (q >= 2) {
                if (q == 2 || trunc) nc = candidates(s, op, q, omin, omax, cand, &trunc, CAPW);
                else { int m = 0; u32 bq = bget(s, op + q - 1); for (int i = 0; i < nc; i++) if (bget(s, cand[i] + q - 1) == bq) cand[m++] = cand[i]; nc = m; }
                s->ncand = trunc ? 15u : (u32)(nc > 14 ? 14 : nc);
                if (nc <= 1) break;
            }
        }
        s->K = q;
        if (dec && q < 2) dfail("match shorter than 2 bytes");
        int r = NCAND;
        if (!dec) {
            for (int i = 0; i < nc; i++) if (cand[i] == src_j) { r = i; break; }
            if (r == NCAND && trunc) {
                u32 c2[NCAND]; int t2; int n2 = candidates(s, op, q, omin, omax, c2, &t2, NCAND);
                for (int i = nc; i < n2; i++) if (c2[i] == src_j) { r = i; break; }
            }
        }
        { int r0 = code_rank0(s, r == 0); r = r0 ? 0 : 1 + code_bits(s, F_RANK, r - 1, 6, 0); }
        if (r >= nc && trunc && r < NCAND) { int t2; nc = candidates(s, op, q, omin, omax, cand, &t2, NCAND); }
        u32 off;
        if (r < nc) off = op - cand[r];
        else {
            u32 e = dec ? 0 : J->off - omin;
            u32 elo = (u32)code_bits(s, F_OESC, (int)(e & 255), 8, 0), ehi = (u32)code_bits(s, F_OESC, (int)(e >> 8), 8, 0);
            off = omin + (elo | ehi << 8);
        }
        if (dec && (off > op || off == 0)) dfail("match offset before the block");
        if (!s->allmode) {
            u32 sj = op - off, f1 = 15;
            for (u32 i = 0; i < 15; i++) { u32 p = sj + q + i; if (p >= op) break; if (s->vis[p]) { f1 = i; break; } }
            u32 la = s->vis[sj] ? s->lenat[sj] : 0;
            s->sf1 = f1; s->sf2 = la == 0 ? (s->vis[sj] ? 1u : 0u) : la < 30 ? la : 30 + (la > 64);
            s->lgo = (u32)(32 - __builtin_clz(off)); s->sb = bget(s, sj + q) | bget(s, sj + q + 1) << 8;
            CODE_LEN();
        }
#undef CODE_LEN
        if (dec && (len < q || (u64)op + len > ulen)) dfail("match past the block");
        s->vis[op] = 1; s->vq[s->nvq++] = op; s->lenat[op] = (u16)(len > 65535 ? 65535 : len);
#ifdef WORD
        for (u32 qq = q; qq < len; qq++) d_put(s, s->d[(s->dpos - off) & DMASK]);
#else
        if (q < len) {
            u8 *d = s->d; u64 dp = s->dpos;
            for (u32 qq = q; qq < len; qq++, dp++) d[dp & DMASK] = d[(dp - off) & DMASK];
            s->dpos = dp; u64 c8 = 0;
            for (u32 k = 8; k > 0; k--) c8 = c8 << 8 | d[(dp - k) & DMASK];
            s->c8 = c8;
        }
#endif
        s->exclv = 1; s->excl = s->d[(s->dpos - off) & DMASK];
        op += len;
        if (dec) {
            if (type == T_SHORT) { u32 o = off - omin; out[tokpos] = (u8)(lits | (o & 3) << 2); OUTB(o >> 2); }
            else if (type == T_M2) { u32 o = off - 1; out[tokpos] = (u8)((u32)S | (o & 7) << 2); OUTB(o >> 3); }
            else if (type == T_M3) { u32 v = (off - 1) << 2 | lits; out[tokpos] = (u8)S; OUTB(v); OUTB(v >> 8); }
            else { u32 o = off - 16384; u32 v = (o & 16383) << 2 | lits; out[tokpos] = (u8)((u32)S | (o >> 14) << 3); OUTB(v); OUTB(v >> 8); }
        }
        s->lastoff = off; s->lastlits = lits; s->prevtok2 = s->prevtok; s->prevtok = (u32)S; s->prevL = len;
        k++;
        if (lits) LITS_OUT(lits, J->litpos);
        state = (int)lits; s->lst = state;
    }
#undef LITS_OUT
#undef LITS_CHK
#undef OUTB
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
            if (io->dec) code_block(s, NULL, 0, NULL, io->buf + io->pos, 0, ulen, clen);
            else code_block(s, Lst, ni, io->buf + io->pos, tmp, 0, ulen, clen);
            io->pos += clen;
        }
        continue;
    trail:
        while (io->pos < io->n) RAWB(s, io, F_RAW);
    }
}

/* ---- standalone program: none (the library's entry points are written by tools/cm/gen.py) */
