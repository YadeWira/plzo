/* Differential fuzzer: plzo LZO1B/1C/1F decoders vs system liblzo2
 * (dlopen, test-only).  Usage: fuzz_1bcf <b|c|f> [iters] [seed]
 * SPDX-License-Identifier: MIT
 */
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "../c/plzo_int.h"

typedef int (*lzo_fn)(const uint8_t*, size_t, uint8_t*, size_t*, void*);
typedef int (*our_fn)(const uint8_t*, size_t, uint8_t*, size_t*, int);

static uint64_t rs = 88172645463325252ull;
static uint32_t rnd(void){ rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (uint32_t)rs; }

#define RAWMAX 140000
#define CMPMAX 180000
static uint8_t raw[RAWMAX], comp[CMPMAX + 8], sv[CMPMAX], o1[RAWMAX + 64], o2[RAWMAX + 64];
static uint8_t wrk[8 << 20];
static lzo_fn ref, cmps[16];
static our_fn ours;
static int ncmp;

static int differs(size_t clen, size_t cap, int *r1, int *r2, size_t *l1, size_t *l2)
{
    /* LZO1F's reference may read a few bytes past the end of a truncated
       input; plzo models those bytes as zero, so make them zero here. */
    memset(comp + clen, 0, 8);
    *l1 = cap; *l2 = cap;
    memset(o1, 0xAA, cap + 8); memset(o2, 0xAA, cap + 8);
    *r1 = ref(comp, clen, o1, l1, NULL);
    *r2 = ours(comp, clen, o2, l2, 1);
    return *r1 != *r2 || *l1 != *l2 || memcmp(o1, o2, *l1 < cap ? *l1 : cap);
}

static void gen_raw(size_t n)
{
    int mode = rnd() % 5;
    for (size_t i = 0; i < n; i++) {
        switch (mode) {
        case 0: raw[i] = (uint8_t)rnd(); break;
        case 1: raw[i] = (uint8_t)"abcab"[rnd() % 5]; break;
        case 2: raw[i] = (uint8_t)(i / 97); break;
        case 3: raw[i] = (i && rnd() % 8) ? raw[i - 1 - rnd() % (i < 70000 ? i : 70000)] : (uint8_t)rnd(); break;
        default: /* text-ish with long-distance repeats and runs of noise */
            if (i > 300 && rnd() % 64 == 0) {
                size_t k = rnd() % 40 + 3, src = rnd() % (i - 3);
                while (k-- && i < n) { raw[i] = raw[src++]; i++; }
                i--;
            } else raw[i] = (rnd() % 16) ? (uint8_t)('a' + rnd() % 6) : (uint8_t)rnd();
        }
    }
}

/* random opcode soup: lets rare opcodes and extreme lengths show up */
static size_t gen_soup(void)
{
    size_t n = rnd() % 64 + 1;
    for (size_t i = 0; i < n; i++) {
        uint32_t k = rnd() % 8;
        comp[i] = k == 0 ? 0 : k == 1 ? (uint8_t)(rnd() % 32) : k == 2 ? (uint8_t)(248 + rnd() % 8) : (uint8_t)rnd();
    }
    if (rnd() & 1) { comp[n++] = 0x21; comp[n++] = 0; comp[n++] = 0; }
    return n;
}


/* grammar-driven stream: random but mostly well-formed instructions,
   including rare forms (long literal runs, extended lengths, far offsets).
   Returns the output length the stream should decode to (if offsets valid). */
static int allow_bad;                       /* per stream: may emit bad offsets */
static size_t pick_off(size_t olen, size_t lo, size_t hi)
{
    size_t top = olen < hi ? olen : hi;
    if ((allow_bad && rnd() % 16 == 0) || top < lo) return lo + rnd() % (hi - lo + 1);
    if (rnd() % 4 == 0) { size_t d = rnd() % 3; return top - lo < d ? lo : top - d; }
    return lo + rnd() % (top - lo + 1);
}

static void put_ext(size_t *c, size_t extra)   /* zero-run length extension */
{
    while (extra > 255) { comp[(*c)++] = 0; extra -= 255; }
    comp[(*c)++] = (uint8_t)extra;
}

static size_t gen_struct(char v, size_t *outn)
{
    size_t c = 0, olen = 0, target = rnd() % (rnd() % 8 ? 3000 : 90000) + 1;
    int lit = 0;                                    /* after-literal state */
    allow_bad = rnd() % 4 == 0;
    while (olen < target && c + 70000 < CMPMAX) {
        uint32_t k = rnd() % 8;
        if (!lit && (olen == 0 || k < 3)) {         /* literal run */
            size_t n;
            uint32_t f = rnd() % 8;
            lit = 1;
            if (f < 5) { n = rnd() % 31 + 1; comp[c++] = (uint8_t)n; }
            else if (v != 'f') {
                comp[c++] = 0;
                if (f < 7) { n = rnd() % 249; comp[c++] = (uint8_t)n; if (n == 248) lit = 0; n += 32; }
                else { uint32_t e = 249 + rnd() % (rnd() % 4 ? 3 : 7); comp[c++] = (uint8_t)e; n = (size_t)256 << (e - 248); lit = 0; }
            } else {
                n = 32 + rnd() % (f < 7 ? 224 : 3000);
                comp[c++] = 0; put_ext(&c, n - 31);
            }
            for (size_t i = 0; i < n; i++) comp[c++] = (uint8_t)rnd();
            olen += n;
            continue;
        }
        size_t len, off, lits = 0;
        if (v != 'f') {
            if (lit && k < 3) {                     /* M1 */
                off = pick_off(olen, 1, 8192) - 1;
                comp[c++] = (uint8_t)(off & 31); comp[c++] = (uint8_t)(off >> 5);
                comp[c++] = (uint8_t)rnd(); olen += 4; lit = 1; continue;
            }
            if (k < 6) {                            /* M2 */
                len = rnd() % 6 + 3; off = pick_off(olen, 1, 8192) - 1;
                comp[c++] = (uint8_t)(((len - 1) << 5) | (off & 31)); comp[c++] = (uint8_t)(off >> 5);
                olen += len; lit = 0; continue;
            }
            len = rnd() % 4 ? rnd() % 31 + 4 : rnd() % 2000 + 35;   /* M3 */
            off = pick_off(olen, 1, v == 'b' ? 65535 : 16383);
            if (len <= 34) comp[c++] = (uint8_t)(32 + len - 3);
            else { comp[c++] = 32; put_ext(&c, len - 34); }
            if (v == 'c') {
                lits = rnd() % 4;
                comp[c++] = (uint8_t)((off & 63) | (lits << 6)); comp[c++] = (uint8_t)(off >> 6);
            } else { comp[c++] = (uint8_t)off; comp[c++] = (uint8_t)(off >> 8); }
        } else {
            lits = rnd() % 4;
            if (lit && k < 3 && (olen > 2048 || allow_bad)) {   /* short far */
                off = pick_off(olen, 2049, 2049 + 2047) - 2049;
                comp[c++] = (uint8_t)(((off & 7) << 2) | lits); comp[c++] = (uint8_t)(off >> 3); len = 3;
            } else if (k < 6) {                     /* M2 */
                len = rnd() % 6 + 3; off = pick_off(olen, 1, 2048) - 1;
                comp[c++] = (uint8_t)(((len - 2) << 5) | ((off & 7) << 2) | lits); comp[c++] = (uint8_t)(off >> 3);
            } else {                                /* M3 */
                len = rnd() % 4 ? rnd() % 31 + 3 : rnd() % 2000 + 34;
                off = pick_off(olen, 1, 16383);
                if (len <= 33) comp[c++] = (uint8_t)(0xe0 + len - 2);
                else { comp[c++] = 0xe0; put_ext(&c, len - 33); }
                comp[c++] = (uint8_t)((off << 2) | lits); comp[c++] = (uint8_t)(off >> 6);
            }
        }
        olen += len + lits;
        for (size_t i = 0; i < lits; i++) comp[c++] = (uint8_t)rnd();
        lit = lits != 0;
    }
    comp[c++] = v == 'f' ? 0xe1 : 0x21; comp[c++] = 0; comp[c++] = 0;
    *outn = olen;
    return c;
}

int main(int argc, char **argv)
{
    const char *v = argc > 1 ? argv[1] : "b";
    long iters = argc > 2 ? atol(argv[2]) : 100000;
    if (argc > 3) rs ^= (uint64_t)atoll(argv[3]) * 0x9E3779B97F4A7C15ull;
    void *h = dlopen("liblzo2.so.2", RTLD_NOW);
    if (!h) { fprintf(stderr, "no liblzo2\n"); return 2; }
    char name[64];
    snprintf(name, sizeof name, "lzo1%s_decompress_safe", v); ref = (lzo_fn)dlsym(h, name);
    static const char *lv[] = {"1","2","3","4","5","6","7","8","9","99","999"};
    for (unsigned i = 0; i < sizeof lv / sizeof *lv; i++) {
        snprintf(name, sizeof name, "lzo1%s_%s_compress", v, lv[i]);
        lzo_fn f = (lzo_fn)dlsym(h, name);
        if (f) cmps[ncmp++] = f;
    }
    ours = v[0] == 'b' ? plzo_1b_decode : v[0] == 'c' ? plzo_1c_decode : plzo_1f_decode;
    if (!ref || !ncmp) { fprintf(stderr, "missing symbols\n"); return 2; }

    long bad = 0, valid = 0;
    for (long it = 0; it < iters; it++) {
        size_t n, clen;
        int kind = rnd() % 16;
        if (kind == 0) {
            clen = gen_soup(); n = rnd() % 2000;
            if (v[0] == 'f' && clen >= 3 && comp[clen - 3] == 0x21) comp[clen - 3] = 0xe1;
        } else if (kind < 5) {
            clen = gen_struct(v[0], &n);
            if (n > RAWMAX) n = RAWMAX;
            if (rnd() & 1) {
                int m = rnd() % 3;
                if (m == 0) comp[rnd() % clen] = (uint8_t)rnd();
                else if (m == 1) clen = rnd() % (clen + 1);
                else comp[rnd() % clen] ^= (uint8_t)(1u << (rnd() % 8));
            }
        } else {
            n = rnd() % (it % 16 ? 400 : it % 64 ? 20000 : RAWMAX);
            gen_raw(n);
            clen = CMPMAX;
            cmps[rnd() % ncmp](raw, n, comp, &clen, wrk);
            int muts = (kind < 9) ? 0 : (int)(rnd() % 4);
            for (int k = 0; k < muts && clen; k++) {
                int m = rnd() % 4;
                if (m == 0) comp[rnd() % clen] = (uint8_t)rnd();
                else if (m == 1) clen = rnd() % (clen + 1);
                else if (m == 2) comp[rnd() % clen] ^= (uint8_t)(1u << (rnd() % 8));
                else { size_t p = rnd() % clen; comp[p] = (uint8_t)(rnd() % 3 ? 0 : 0xff); }
            }
        }
        size_t cap;
        switch (rnd() % 4) {
        case 0: cap = rnd() % (n + 2); break;
        case 1: cap = n > 0 ? n - 1 + rnd() % 3 : rnd() % 3; break;
        default: cap = n + rnd() % 3;
        }
        if (cap > RAWMAX) cap = RAWMAX;
        int r1, r2; size_t l1, l2;
        if (differs(clen, cap, &r1, &r2, &l1, &l2)) {
            for (int pass = 0; pass < 3; pass++)
                for (size_t i = 0; i < clen; ) {
                    memcpy(sv, comp, clen);
                    memmove(comp + i, comp + i + 1, clen - i - 1);
                    if (differs(clen - 1, cap, &r1, &r2, &l1, &l2)) clen--;
                    else { memcpy(comp, sv, clen); i++; }
                }
            while (cap > 0 && differs(clen, cap - 1, &r1, &r2, &l1, &l2)) cap--;
            differs(clen, cap, &r1, &r2, &l1, &l2);
            if (bad++ < 12) {
                printf("MISMATCH it=%ld clen=%zu cap=%zu ref=%d/%zu ours=%d/%zu : ", it, clen, cap, r1, l1, r2, l2);
                for (size_t i = 0; i < clen && i < 100; i++) printf("%02x", comp[i]);
                printf("\n");
            }
        } else if (r1 == 0) valid++;
    }
    printf("1%s: %ld iters (%ld decoded OK), %ld mismatches\n", v, iters, valid, bad);
    return bad != 0;
}
