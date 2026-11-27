/* SPDX-License-Identifier: MIT
 * Byte-exact comparison of plzo_1c_999_compress / plzo_2a_999_compress with
 * lzo1c_999_compress / lzo2a_999_compress of the system liblzo2 (loaded with
 * dlopen, test-only). Also round-trips through plzo's own decoders.
 *   cc -O2 -std=c99 -Ic tests/cmp_1c2a.c c/plzo_1c_999.c c/plzo_2a_999.c \
 *      c/plzo_1c_d.c c/plzo_2a_d.c -ldl -o cmp_1c2a
 *   ./cmp_1c2a [--maxn N] file...      compare files (first N bytes, default all)
 *   ./cmp_1c2a --fuzz COUNT [SEED]     compare random structured inputs
 */
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "plzo_int.h"
int plzo_1c_999_compress(const uint8_t *, size_t, uint8_t *, size_t *);
int plzo_2a_999_compress(const uint8_t *, size_t, uint8_t *, size_t *);

typedef int (*lzo_fn)(const uint8_t *, size_t, uint8_t *, size_t *, void *);
static uint8_t wrk[1 << 23];
static lzo_fn ref1c, ref2a;
static long eq[2], tot;

static uint64_t rs = 88172645463325252ull;
static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (uint32_t)rs; }

static void check(const uint8_t *in, size_t n, const char *name)
{
    size_t cap = n + n / 8 + 1024, l1, l2, dl;
    uint8_t *o1 = malloc(cap), *o2 = malloc(cap), *dec = malloc(n + 1);
    for (int f = 0; f < 2; f++) {
        l1 = cap; l2 = cap;
        (f ? ref2a : ref1c)(in, n, o1, &l1, wrk);
        (f ? plzo_2a_999_compress : plzo_1c_999_compress)(in, n, o2, &l2);
        dl = n;
        int rt = (f ? plzo_2a_decode : plzo_1c_decode)(o2, l2, dec, &dl, 1);
        if (rt != 0 || dl != n || memcmp(dec, in, n)) printf("%s %s: ROUND-TRIP FAILURE\n", f ? "2a" : "1c", name);
        if (l1 == l2 && !memcmp(o1, o2, l1)) eq[f]++;
        else {
            size_t i = 0;
            while (i < l1 && i < l2 && o1[i] == o2[i]) i++;
            printf("%s %s n=%zu ref=%zu ours=%zu first diff @%zu\n", f ? "2a" : "1c", name, n, l1, l2, i);
            if (getenv("SAVE")) {
                char fn[64]; snprintf(fn, sizeof fn, "fail_%s_%ld.bin", f ? "2a" : "1c", tot);
                FILE *o = fopen(fn, "wb"); if (o) { fwrite(in, 1, n, o); fclose(o); }
            }
        }
    }
    tot++;
    free(o1); free(o2); free(dec);
}

/* structured random input: mixtures of noise, small alphabets, runs and copies */
static size_t gen(uint8_t *b, size_t cap)
{
    size_t n = rnd() % 5 == 0 ? rnd() % 64 : rnd() % 4 == 0 ? rnd() % cap : rnd() % 20000;
    unsigned mode = rnd() % 6, alpha = 1 + rnd() % (rnd() % 2 ? 4 : 256);
    size_t i = 0;
    while (i < n) {
        unsigned k = rnd() % 8;
        size_t len = 1 + rnd() % (k == 0 ? 3000 : 40);
        if (i + len > n) len = n - i;
        if (k < 3 || i < 4) {               /* fresh bytes */
            for (size_t j = 0; j < len; j++) b[i + j] = (uint8_t)(rnd() % alpha + (mode == 1 ? 'a' : 0));
        } else if (k < 5) {                 /* copy from a nearby or far place */
            size_t d = 1 + (rnd() % 3 ? rnd() % (i < 300 ? i : 300) : rnd() % i);
            for (size_t j = 0; j < len; j++) b[i + j] = b[i + j - d];
            if (rnd() % 3 == 0 && len) b[i + len - 1] ^= 1;
        } else if (k < 6) {                 /* run of one byte */
            memset(b + i, (int)(rnd() & 0xff), len);
        } else {                            /* copy a short known key, many candidates */
            size_t d = 1 + rnd() % (i < 16384 ? i : 16384);
            size_t l = 3 + rnd() % 3; if (l > len) l = len;
            for (size_t j = 0; j < l; j++) b[i + j] = b[i + j - d];
            len = l;
        }
        i += len;
    }
    return n;
}

int main(int argc, char **argv)
{
    void *h = dlopen("liblzo2.so.2", RTLD_NOW);
    if (!h) { fprintf(stderr, "liblzo2.so.2 not found\n"); return 2; }
    ref1c = (lzo_fn)dlsym(h, "lzo1c_999_compress");
    ref2a = (lzo_fn)dlsym(h, "lzo2a_999_compress");
    if (argc > 2 && !strcmp(argv[1], "--fuzz")) {
        long N = atol(argv[2]);
        size_t cap = 300000;
        uint8_t *in = malloc(cap);
        if (argc > 3) rs ^= strtoull(argv[3], NULL, 0) * 0x9E3779B97F4A7C15ull;
        for (long it = 0; it < N; it++) {
            char name[32]; size_t n = gen(in, cap);
            snprintf(name, sizeof name, "fuzz#%ld", it);
            check(in, n, name);
        }
        free(in);
    } else {
        long maxn = -1; int a = 1;
        if (argc > 2 && !strcmp(argv[1], "--maxn")) { maxn = atol(argv[2]); a = 3; }
        for (; a < argc; a++) {
            FILE *f = fopen(argv[a], "rb"); if (!f) continue;
            fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
            if (maxn >= 0 && n > maxn) n = maxn;
            uint8_t *in = malloc((size_t)n + 1);
            n = (long)fread(in, 1, (size_t)n, f); fclose(f);
            check(in, (size_t)n, argv[a]);
            free(in);
        }
    }
    printf("lzo1c_999: %ld/%ld identical\nlzo2a_999: %ld/%ld identical\n", eq[0], tot, eq[1], tot);
    return eq[0] != tot || eq[1] != tot;
}
