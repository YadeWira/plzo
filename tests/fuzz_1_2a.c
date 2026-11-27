/* Differential fuzzer: plzo LZO1 / LZO1A / LZO2A decoders vs the system
 * liblzo2 (dlopen, test-only; plzo never links it).
 * SPDX-License-Identifier: MIT
 *
 * usage: fuzz_1_2a {1|1a|2a} [iters] [seed]
 *
 * 1, 1a: the reference decoders are unchecked, so they are only ever fed
 *   valid streams: (a) output of every reference compressor for the variant
 *   on random data of random size, (b) synthetic valid streams built from
 *   random instructions (exercises encodings the compressors never emit).
 *   We compare rc/out_len/bytes, with exact and oversized capacity, and also
 *   check that a too-small capacity and truncated input fail cleanly.
 * 2a: reference has a safe decoder: compressor output or synthetic streams,
 *   then random mutations/truncation and random output capacity; rc, out_len
 *   and bytes must match exactly. Failing cases are shrunk and saved.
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

#define RAWMAX 300000
static uint8_t raw[RAWMAX], comp[RAWMAX * 2], o1[RAWMAX * 2], o2[RAWMAX * 2];
static uint8_t wrk[8 << 20];

static size_t gen_raw(long it)
{
    size_t n = it % 50 == 0 ? rnd() % RAWMAX : rnd() % (it % 8 ? 400 : 20000);
    int mode = rnd() % 5;
    for (size_t i = 0; i < n; i++)
        raw[i] = mode == 0 ? (uint8_t)rnd() : mode == 1 ? "abcab"[rnd() % 5] :
                 mode == 2 ? (uint8_t)(i / 97) :
                 mode == 3 ? (rnd() % 8 && i ? raw[i - 1 - rnd() % (i < 9000 ? i : 9000)] : (uint8_t)rnd()) :
                 (rnd() % 64 ? 0 : (uint8_t)rnd());
    return n;
}

/* synthetic valid LZO1/LZO1A stream; returns length, sets *outn */
static size_t gen_1(int a, size_t *outn)
{
    size_t c = 0, o = 0; int after_lit = 0;
    int k = 1 + rnd() % 60;
    while (k--) {
        int r = rnd() % 10;
        if (!after_lit || r < 3) {
            if (after_lit && a) goto match;  /* 1A: no literal run right after a short one */
            size_t t;
            int f = rnd() % 4;
            if (f == 0) { t = 1 + rnd() % 31; comp[c++] = (uint8_t)t; }
            else if (f == 1 || o > 60000) { uint8_t n = rnd() % 249; comp[c++] = 0; comp[c++] = n; t = n + 32u; }
            else { uint8_t n = 249 + rnd() % 7; comp[c++] = 0; comp[c++] = n; t = (size_t)256 << (n - 248); }
            for (size_t i = 0; i < t; i++) comp[c++] = (uint8_t)rnd();
            o += t; after_lit = !(f >= 1 && t >= 280);   /* 280+ runs: "after match" */
            continue;
        }
    match:
        if (o == 0) continue;
        {
            size_t maxo = o < 8192 ? o : 8192, off = 1 + rnd() % maxo;
            if (a && after_lit && rnd() % 2) {
                size_t v = off - 1;
                comp[c++] = (uint8_t)(v & 31); comp[c++] = (uint8_t)(v >> 5);
                comp[c++] = (uint8_t)rnd(); o += 4; after_lit = 1;
                continue;
            }
            unsigned lc = 1 + rnd() % 7; size_t v = off - 1;
            comp[c++] = (uint8_t)(lc << 5 | (v & 31)); comp[c++] = (uint8_t)(v >> 5);
            if (lc == 7) { uint8_t e = (uint8_t)rnd(); comp[c++] = e; o += 9u + e; }
            else o += lc + 2;
            after_lit = 0;
        }
    }
    *outn = o;
    return c;
}

/* synthetic LZO2A stream (usually valid) */
static size_t gen_2a(void)
{
    size_t c = 0, o = 0, fpos = 0; unsigned nb = 0;
#define PUTBIT(b) do { if (nb == 0) { fpos = c++; comp[fpos] = 0; nb = 8; } \
        if (b) { comp[fpos] |= (uint8_t)(1u << (8 - nb)); } nb--; } while (0)
    int k = rnd() % 80;
    while (k-- && o < 100000) {
        int r = rnd() % 4;
        if (r == 0 || o == 0) { PUTBIT(0); comp[c++] = (uint8_t)rnd(); o++; }
        else if (r == 1) {
            size_t off = 1 + rnd() % (o < 256 ? o : 256); unsigned l = rnd() % 4;
            PUTBIT(1); PUTBIT(0); PUTBIT(l & 1); PUTBIT(l >> 1);
            comp[c++] = (uint8_t)(off - 1); o += 2 + l;
        } else {
            size_t off = 1 + rnd() % (o < 8191 ? o : 8191); unsigned lc = rnd() % 8;
            PUTBIT(1); PUTBIT(1);
            comp[c++] = (uint8_t)(lc << 5 | (off & 31)); comp[c++] = (uint8_t)(off >> 5);
            if (lc == 0) {
                size_t e = rnd() % 3 ? rnd() % 300 : rnd() % 3000;
                o += 9 + e;
                while (e > 255) { comp[c++] = 0; e -= 255; }
                if (e == 0) { comp[c++] = 0; e = 255; o += 255; } /* avoid run of zeros ending */
                comp[c++] = (uint8_t)e;
            } else o += lc + 2;
        }
    }
    PUTBIT(1); PUTBIT(1); comp[c++] = (uint8_t)(1 + rnd() % 7) << 5; comp[c++] = 0;
    return c;
#undef PUTBIT
}

int main(int argc, char **argv)
{
    const char *v = argc > 1 ? argv[1] : "1";
    long iters = argc > 2 ? atol(argv[2]) : 100000;
    if (argc > 3) rs ^= (uint64_t)atoll(argv[3]) * 0x9E3779B97F4A7C15ull;
    void *h = dlopen("liblzo2.so.2", RTLD_NOW);
    if (!h) { fprintf(stderr, "no liblzo2\n"); return 2; }
    long bad = 0, n_comp = 0, n_syn = 0;

    if (strcmp(v, "2a")) {
        int a = !strcmp(v, "1a");
        lzo_fn ref = (lzo_fn)dlsym(h, a ? "lzo1a_decompress" : "lzo1_decompress");
        lzo_fn cs[2] = { (lzo_fn)dlsym(h, a ? "lzo1a_compress" : "lzo1_compress"),
                         (lzo_fn)dlsym(h, a ? "lzo1a_99_compress" : "lzo1_99_compress") };
        our_fn ours = a ? plzo_1a_decode : plzo_1_decode;
        for (long it = 0; it < iters; it++) {
            size_t n, clen;
            int syn = rnd() % 3 == 0;
            if (syn) { clen = gen_1(a, &n); n_syn++; }
            else {
                n = gen_raw(it); clen = sizeof comp;
                if (cs[rnd() % 2](raw, n, comp, &clen, wrk) != 0) { printf("compress failed\n"); return 2; }
                n_comp++;
            }
            size_t big = n + 4096, l1 = big, l2 = big, l3 = n;
            int r1 = ref(comp, clen, o1, &l1, NULL);
            int r2 = ours(comp, clen, o2, &l2, 1);
            int ok = r1 == r2 && l1 == l2 && !memcmp(o1, o2, l1) && r1 == 0 && l1 == n
                     && (syn || !memcmp(o1, raw, n));
            int r3 = ours(comp, clen, o2, &l3, 0);           /* exact capacity */
            ok = ok && r3 == 0 && l3 == n && !memcmp(o1, o2, n);
            if (n) {                                          /* small capacity */
                size_t l4 = rnd() % n;
                int r4 = ours(comp, clen, o2, &l4, 1);
                ok = ok && r4 == PLZO_E_OUTPUT_OVERRUN && !memcmp(o1, o2, l4);
            }
            if (clen) {                                       /* truncated input */
                size_t tl = rnd() % clen, l5 = big;
                int r5 = ours(comp, tl, o2, &l5, 1);
                ok = ok && (r5 == 0 || r5 == PLZO_E_INPUT_OVERRUN || r5 == PLZO_E_LOOKBEHIND_OVERRUN)
                        && !memcmp(o1, o2, l5);
            }
            if (!ok && bad++ < 10) {
                printf("MISMATCH it=%ld syn=%d n=%zu clen=%zu ref=%d/%zu ours=%d/%zu exact=%d/%zu\n",
                       it, syn, n, clen, r1, l1, r2, l2, r3, l3);
                char fn[64]; snprintf(fn, sizeof fn, "fail_%s_%ld.bin", v, bad);
                FILE *f = fopen(fn, "wb"); if (f) { fwrite(comp, 1, clen, f); fclose(f); }
            }
        }
        printf("%s: %ld iters (%ld compressor, %ld synthetic), %ld mismatches\n",
               v, iters, n_comp, n_syn, bad);
        return bad != 0;
    }

    lzo_fn ref = (lzo_fn)dlsym(h, "lzo2a_decompress_safe");
    lzo_fn cmp = (lzo_fn)dlsym(h, "lzo2a_999_compress");
    for (long it = 0; it < iters; it++) {
        size_t n, clen;
        if (rnd() % 3 == 0) { clen = gen_2a(); n = 1000; n_syn++; }
        else {
            n = gen_raw(it); clen = sizeof comp;
            if (cmp(raw, n, comp, &clen, wrk) != 0) { printf("compress failed\n"); return 2; }
            n_comp++;
        }
        int muts = rnd() % 4;
        for (int k = 0; k < muts && clen; k++) {
            int kind = rnd() % 4;
            if (kind == 0) comp[rnd() % clen] = (uint8_t)rnd();
            else if (kind == 1) clen = rnd() % (clen + 1);
            else if (kind == 2) comp[rnd() % clen] ^= (uint8_t)(1u << (rnd() % 8));
            else { size_t e = rnd() % 4; while (e--) comp[clen++] = (uint8_t)rnd(); }
        }
        size_t cap = (rnd() % 3 == 0) ? rnd() % (n + 2) : n + rnd() % 3;
        if (rnd() % 4 == 0) cap = RAWMAX;
        size_t l1 = cap, l2 = cap;
        int r1 = ref(comp, clen, o1, &l1, NULL);
        int r2 = plzo_2a_decode(comp, clen, o2, &l2, 1);
#define DIFF(cl) (l1 = cap, l2 = cap, r1 = ref(comp, cl, o1, &l1, NULL), \
        r2 = plzo_2a_decode(comp, cl, o2, &l2, 1), \
        (r1 != r2 || l1 != l2 || memcmp(o1, o2, l1) != 0))
        if (r1 != r2 || l1 != l2 || memcmp(o1, o2, l1)) {
            static uint8_t sv[RAWMAX * 2];
            for (int pass = 0; pass < 3; pass++)
                for (size_t i = 0; i < clen; ) {
                    memcpy(sv, comp, clen);
                    memmove(comp + i, comp + i + 1, clen - i - 1);
                    if (DIFF(clen - 1)) clen--; else { memcpy(comp, sv, clen); i++; }
                }
            (void)DIFF(clen);
            if (bad++ < 12) {
                printf("MISMATCH it=%ld clen=%zu cap=%zu ref=%d/%zu ours=%d/%zu : ",
                       it, clen, cap, r1, l1, r2, l2);
                for (size_t i = 0; i < clen && i < 80; i++) printf("%02x", comp[i]);
                printf("\n");
            }
        }
    }
    printf("2a: %ld iters (%ld compressor, %ld synthetic), %ld mismatches\n",
           iters, n_comp, n_syn, bad);
    return bad != 0;
}
