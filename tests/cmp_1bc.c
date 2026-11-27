/* SPDX-License-Identifier: MIT
 * Byte-exact comparison of plzo_1b_compress / plzo_1c_compress (all levels)
 * with lzo1b_N_compress / lzo1c_N_compress of the system liblzo2 (loaded with
 * dlopen, test-only), plus a round trip through plzo's own decoders.
 *   cc -O2 -std=c99 -Ic tests/cmp_1bc.c c/plzo_1bc_c.c c/plzo_1b_d.c \
 *      c/plzo_1c_d.c -ldl -o cmp_1bc
 *   ./cmp_1bc [-l b1,c9,...] [--maxn N] file...   compare files
 *   ./cmp_1bc [-l ...] --fuzz COUNT [SEED]         compare random structured inputs
 * The reference does not initialise its dictionary: its output depends on
 * what the work memory held before.  It is zeroed before every call, which
 * is the case plzo reproduces.
 */
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "plzo_int.h"

typedef int (*lzo_fn)(const uint8_t *, size_t, uint8_t *, size_t *, void *);
#define WRK (1 << 20)
static uint8_t *wrk, *pwrk;
static const int levels[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 99, 999};
#define NL 11
static lzo_fn ref[2][NL];
static int on[2][NL];
static long eq[2][NL], tot, verbose;

static uint64_t rs = 88172645463325252ull;
static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (uint32_t)rs; }

static void check(const uint8_t *in, size_t n, const char *name)
{
    size_t cap = n + n / 8 + 1024, l1, l2, dl;
    uint8_t *o1 = malloc(cap), *o2 = malloc(cap), *dec = malloc(n + 1);
    for (int v = 0; v < 2; v++)
        for (int k = 0; k < NL; k++) {
            if (!on[v][k] || !ref[v][k]) continue;
            l1 = cap; l2 = cap;
            memset(wrk, 0, WRK);
            ref[v][k](in, n, o1, &l1, wrk);
            int r = (v ? plzo_1c_compress : plzo_1b_compress)(in, n, o2, &l2, pwrk, levels[k]);
            if (r != PLZO_OK) { printf("%s lzo1%c_%d: rc %d\n", name, "bc"[v], levels[k], r); continue; }
            dl = n;
            int rt = (v ? plzo_1c_decode : plzo_1b_decode)(o2, l2, dec, &dl, 1);
            if (rt != 0 || dl != n || memcmp(dec, in, n))
                printf("%s lzo1%c_%d: ROUND-TRIP FAILURE\n", name, "bc"[v], levels[k]);
            if (l1 == l2 && !memcmp(o1, o2, l1)) eq[v][k]++;
            else if (verbose) {
                size_t i = 0;
                while (i < l1 && i < l2 && o1[i] == o2[i]) i++;
                printf("lzo1%c_%d %s n=%zu ref=%zu ours=%zu first diff @%zu\n", "bc"[v], levels[k], name, n, l1, l2, i);
                if (getenv("SAVE")) {
                    char fn[96]; snprintf(fn, sizeof fn, "fail_1%c%d_%ld.bin", "bc"[v], levels[k], tot);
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
        if (k < 3 || i < 4) {
            for (size_t j = 0; j < len; j++) b[i + j] = (uint8_t)(rnd() % alpha + (mode == 1 ? 'a' : 0));
        } else if (k < 5) {
            size_t d = 1 + (rnd() % 3 ? rnd() % (i < 300 ? i : 300) : rnd() % i);
            for (size_t j = 0; j < len; j++) b[i + j] = b[i + j - d];
            if (rnd() % 3 == 0 && len) b[i + len - 1] ^= 1;
        } else if (k < 6) {
            memset(b + i, (int)(rnd() & 0xff), len);
        } else {
            size_t d = 1 + rnd() % (i < 70000 ? i : 70000);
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
    int a = 1;
    if (!h) { fprintf(stderr, "liblzo2.so.2 not found\n"); return 2; }
    wrk = malloc(WRK); pwrk = malloc(WRK);
    for (int v = 0; v < 2; v++)
        for (int k = 0; k < NL; k++) {
            char nm[40]; snprintf(nm, sizeof nm, "lzo1%c_%d_compress", "bc"[v], levels[k]);
            ref[v][k] = (lzo_fn)dlsym(h, nm);
            on[v][k] = ref[v][k] != NULL;
        }
    on[1][NL - 1] = 0;   /* lzo1c_999 is plzo_1c_999_compress (cmp_1c2a.c) */
    verbose = getenv("V") != NULL;
    if (argc > 2 && !strcmp(argv[1], "-l")) {
        memset(on, 0, sizeof on);
        for (char *t = strtok(argv[2], ","); t; t = strtok(NULL, ",")) {
            int v = t[0] == 'c', lv = atoi(t + 1);
            for (int k = 0; k < NL; k++)
                if (levels[k] == lv && ref[v][k] && !(v && lv == 999)) on[v][k] = 1;
        }
        a = 3;
    }
    if (argc > a + 1 && !strcmp(argv[a], "--fuzz")) {
        long N = atol(argv[a + 1]);
        size_t cap = 300000;
        uint8_t *in = malloc(cap);
        if (argc > a + 2) rs ^= strtoull(argv[a + 2], NULL, 0) * 0x9E3779B97F4A7C15ull;
        for (long it = 0; it < N; it++) {
            char name[32]; size_t n = gen(in, cap);
            snprintf(name, sizeof name, "fuzz#%ld", it);
            check(in, n, name);
        }
        free(in);
    } else {
        long maxn = -1;
        if (argc > a + 1 && !strcmp(argv[a], "--maxn")) { maxn = atol(argv[a + 1]); a += 2; }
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
    int bad = 0;
    for (int v = 0; v < 2; v++)
        for (int k = 0; k < NL; k++)
            if (on[v][k]) {
                printf("lzo1%c_%d: %ld/%ld identical\n", "bc"[v], levels[k], eq[v][k], tot);
                bad |= eq[v][k] != tot;
            }
    return bad;
}
