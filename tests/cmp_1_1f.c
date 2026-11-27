/* SPDX-License-Identifier: MIT
 * Written from black-box observation only (test harness; liblzo2 is loaded
 * at run time for comparison and never linked into plzo).
 * Byte-exact comparison of plzo's LZO1 / LZO1A / LZO1F compressors with
 * lzo1_compress, lzo1a_compress, lzo1_99_compress, lzo1a_99_compress,
 * lzo1f_1_compress and lzo1f_999_compress of the system liblzo2 (loaded with
 * dlopen, test-only). Every plzo stream is also round-tripped through plzo's
 * own decoders.
 *   cc -O2 -std=c99 -Ic tests/cmp_1_1f.c c/plzo_1_c.c c/plzo_1f_c.c \
 *      c/plzo_1_d.c c/plzo_1f_d.c -ldl -o cmp_1_1f
 *   ./cmp_1_1f [--only NAME] [--maxn N] file...   compare files
 *   ./cmp_1_1f [--only NAME] --fuzz COUNT [SEED]  compare random structured inputs
 * The reference lzo1f_1_compress does not initialise its dictionary: its
 * output depends on the previous contents of the work memory. It is called
 * here with zero-filled work memory, which is what plzo reproduces.
 */
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "plzo_int.h"

typedef int (*lzo_fn)(const uint8_t *, size_t, uint8_t *, size_t *, void *);
typedef int (*dec_fn)(const uint8_t *, size_t, uint8_t *, size_t *, int);

static struct {
    const char *name, *ref_name;
    lzo_fn mine;
    dec_fn dec;
    lzo_fn ref;
    long eq, tot;
} F[] = {
    { "lzo1",     "lzo1_compress",      plzo_1_compress,      plzo_1_decode,  0, 0, 0 },
    { "lzo1a",    "lzo1a_compress",     plzo_1a_compress,     plzo_1a_decode, 0, 0, 0 },
    { "lzo1_99",  "lzo1_99_compress",   plzo_1_99_compress,   plzo_1_decode,  0, 0, 0 },
    { "lzo1a_99", "lzo1a_99_compress",  plzo_1a_99_compress,  plzo_1a_decode, 0, 0, 0 },
    { "lzo1f_1",  "lzo1f_1_compress",   plzo_1f_1_compress,   plzo_1f_decode, 0, 0, 0 },
    { "lzo1f_999","lzo1f_999_compress", plzo_1f_999_compress, plzo_1f_decode, 0, 0, 0 },
};
#define NF ((int)(sizeof F / sizeof F[0]))

static uint8_t *wrk;
static const char *only;
static int verbose;

static uint64_t rs = 88172645463325252ull;
static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (uint32_t)rs; }

static void check(const uint8_t *in, size_t n, const char *name)
{
    size_t cap = n + n / 8 + 1024, l1, l2, dl;
    uint8_t *o1 = malloc(cap), *o2 = malloc(cap), *dec = malloc(n + 1);
    int f;
    for (f = 0; f < NF; f++) {
        if (only && strcmp(only, F[f].name)) continue;
        l1 = cap; l2 = cap;
        memset(wrk, 0, 8u << 20);
        F[f].ref(in, n, o1, &l1, wrk);
        memset(wrk, 0xa5, 8u << 20);           /* plzo must not depend on it */
        F[f].mine(in, n, o2, &l2, wrk);
        dl = n;
        if (F[f].dec(o2, l2, dec, &dl, 1) != 0 || dl != n || memcmp(dec, in, n))
            printf("%s %s: ROUND-TRIP FAILURE\n", F[f].name, name);
        F[f].tot++;
        if (l1 == l2 && !memcmp(o1, o2, l1)) F[f].eq++;
        else if (verbose) {
            size_t i = 0;
            while (i < l1 && i < l2 && o1[i] == o2[i]) i++;
            printf("%s %s n=%zu ref=%zu ours=%zu first diff @%zu\n", F[f].name, name, n, l1, l2, i);
        }
    }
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
        size_t len = 1 + rnd() % (k == 0 ? 3000 : 40), j;
        if (i + len > n) len = n - i;
        if (k < 3 || i < 4) {
            for (j = 0; j < len; j++) b[i + j] = (uint8_t)(rnd() % alpha + (mode == 1 ? 'a' : 0));
        } else if (k < 5) {
            size_t d = 1 + (rnd() % 3 ? rnd() % (i < 300 ? i : 300) : rnd() % i);
            for (j = 0; j < len; j++) b[i + j] = b[i + j - d];
            if (rnd() % 3 == 0 && len) b[i + len - 1] ^= 1;
        } else if (k < 6) {
            memset(b + i, (int)(rnd() & 0xff), len);
        } else {
            size_t d = 1 + rnd() % (i < 16384 ? i : 16384);
            size_t l = 3 + rnd() % 3; if (l > len) l = len;
            for (j = 0; j < l; j++) b[i + j] = b[i + j - d];
            len = l;
        }
        i += len;
    }
    return n;
}

int main(int argc, char **argv)
{
    void *h = dlopen("liblzo2.so.2", RTLD_NOW);
    int a = 1, f, bad = 0;
    long maxn = -1;
    if (!h) { fprintf(stderr, "liblzo2.so.2 not found\n"); return 2; }
    for (f = 0; f < NF; f++) F[f].ref = (lzo_fn)dlsym(h, F[f].ref_name);
    wrk = malloc(8u << 20);
    verbose = getenv("V") != NULL;
    for (;;) {
        if (a + 1 < argc && !strcmp(argv[a], "--only")) { only = argv[a + 1]; a += 2; }
        else if (a + 1 < argc && !strcmp(argv[a], "--maxn")) { maxn = atol(argv[a + 1]); a += 2; }
        else break;
    }
    if (a + 1 < argc && !strcmp(argv[a], "--fuzz")) {
        long N = atol(argv[a + 1]), it;
        size_t cap = 300000;
        uint8_t *in = malloc(cap);
        if (a + 2 < argc) rs ^= strtoull(argv[a + 2], NULL, 0) * 0x9E3779B97F4A7C15ull;
        for (it = 0; it < N; it++) {
            char name[32]; size_t n = gen(in, cap);
            snprintf(name, sizeof name, "fuzz#%ld", it);
            check(in, n, name);
        }
        free(in);
    } else {
        for (; a < argc; a++) {
            FILE *fp = fopen(argv[a], "rb");
            long n; uint8_t *in;
            if (!fp) continue;
            fseek(fp, 0, SEEK_END); n = ftell(fp); fseek(fp, 0, SEEK_SET);
            if (maxn >= 0 && n > maxn) n = maxn;
            in = malloc((size_t)n + 1);
            n = (long)fread(in, 1, (size_t)n, fp); fclose(fp);
            check(in, (size_t)n, argv[a]);
            free(in);
        }
    }
    for (f = 0; f < NF; f++) {
        if (only && strcmp(only, F[f].name)) continue;
        printf("%-10s %ld/%ld identical\n", F[f].name, F[f].eq, F[f].tot);
        if (F[f].eq != F[f].tot) bad = 1;
    }
    free(wrk);
    return bad;
}
