/* Differential fuzzer: plzo decoders vs system liblzo2 (dlopen, test-only). */
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "../c/plzo_int.h"

typedef int (*lzo_fn)(const uint8_t*, size_t, uint8_t*, size_t*, void*);
typedef int (*our_fn)(const uint8_t*, size_t, uint8_t*, size_t*, const uint8_t*, size_t, int);

static uint64_t rs = 88172645463325252ull;
static uint32_t rnd(void){ rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (uint32_t)rs; }

/* generate a plausible-ish stream: valid compressed data, then mutate */
int main(int argc, char **argv)
{
    const char *v = argc > 1 ? argv[1] : "x";
    long iters = argc > 2 ? atol(argv[2]) : 100000;
    void *h = dlopen("liblzo2.so.2", RTLD_NOW);
    char name[64];
    snprintf(name, sizeof name, "lzo1%s_decompress_safe", v); lzo_fn ref = (lzo_fn)dlsym(h, name);
    snprintf(name, sizeof name, "lzo1%s_999_compress", v); lzo_fn cmp = (lzo_fn)dlsym(h, name);
    snprintf(name, sizeof name, "lzo1%s_1_compress", v); lzo_fn cmp1 = (lzo_fn)dlsym(h, name);
    our_fn ours = v[0]=='x' ? plzo_1x_decode : v[0]=='y' ? plzo_1y_decode : plzo_1z_decode;
    static uint8_t raw[70000], comp[90000], o1[80000], o2[80000];
    static uint8_t wrk[1<<20];
    long bad = 0;
    for (long it = 0; it < iters; it++) {
        size_t n = rnd() % (it % 8 ? 300 : 20000);
        int mode = rnd() % 4;
        for (size_t i = 0; i < n; i++)
            raw[i] = mode == 0 ? rnd() : mode == 1 ? "abcab"[rnd() % 5] : mode == 2 ? (uint8_t)(i / 97) : (rnd() % 8 ? raw[i ? i - 1 - rnd() % (i < 40000 ? i : 40000) % (i ? i : 1) : 0] : rnd());
        size_t clen = sizeof comp;
        lzo_fn c = (cmp1 && (rnd() & 1)) ? cmp1 : cmp;
        c(raw, n, comp, &clen, wrk);
        int muts = rnd() % 4;
        for (int k = 0; k < muts && clen; k++) {
            int kind = rnd() % 3;
            if (kind == 0) comp[rnd() % clen] = rnd();
            else if (kind == 1) clen = rnd() % (clen + 1);
            else comp[rnd() % clen] ^= 1u << (rnd() % 8);
        }
        size_t cap = (rnd() % 3 == 0) ? rnd() % (n + 2) : n + rnd() % 3;
        size_t l1 = cap, l2 = cap;
        memset(o1, 0xAA, cap + 8); memset(o2, 0xAA, cap + 8);
        int r1 = ref(comp, clen, o1, &l1, NULL);
        int r2 = ours(comp, clen, o2, &l2, NULL, 0, 1);
#define DIFF(cl) (l1 = cap, l2 = cap, r1 = ref(comp, cl, o1, &l1, NULL), r2 = ours(comp, cl, o2, &l2, NULL, 0, 1), (r1 != r2 || l1 != l2 || memcmp(o1, o2, l1)))
        if (r1 != r2 || l1 != l2 || memcmp(o1, o2, l1)) {
            /* shrink: drop bytes while still mismatching */
            for (int pass = 0; pass < 3; pass++)
              for (size_t i = 0; i < clen; ) {
                uint8_t sv[90000]; memcpy(sv, comp, clen);
                memmove(comp + i, comp + i + 1, clen - i - 1);
                if (DIFF(clen - 1)) clen--; else { memcpy(comp, sv, clen); i++; }
              }
            DIFF(clen);
            if (bad++ < 12) {
                printf("  min clen=%zu cap=%zu ref=%d/%zu ours=%d/%zu : ", clen, cap, r1, l1, r2, l2);
                for (size_t i = 0; i < clen && i < 80; i++) printf("%02x", comp[i]); printf("\n");
                printf("MISMATCH it=%ld n=%zu clen=%zu cap=%zu ref=%d/%zu ours=%d/%zu\n", it, n, clen, cap, r1, l1, r2, l2);
                char fn[64]; snprintf(fn, sizeof fn, "fail_%s_%ld.bin", v, bad);
                FILE *f = fopen(fn, "wb"); fwrite(comp, 1, clen, f); fclose(f);
            }
        }
    }
    printf("%s: %ld iters, %ld mismatches\n", v, iters, bad);
    return bad != 0;
}
