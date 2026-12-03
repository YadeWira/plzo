/* plzo - the assembly LZO1X decoder (PLZO_1X_ASM: asm/plzo_1x_d_x64.S or
 * asm/plzo_1x_d_a64.S) against the C one (plzo_1x_decode): same return code,
 * same output length, same bytes, on valid, truncated and damaged streams
 * with exact, short and random output capacities. No external library, so it
 * also runs as a static binary under qemu-user.
 *   asm_diff [-n FUZZ] [FILE...]   (files: LZO1X-1 and LZO1X-999 7/9 streams,
 *                                   whole, cut to 1 MB; FUZZ: random cases)
 * SPDX-License-Identifier: MIT */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "plzo_int.h"

#ifndef PLZO_1X_ASM
#  error "build with -DPLZO_ASM_X64 or -DPLZO_ASM_A64"
#endif

static uint64_t rs = 0x9e3779b97f4a7c15ull;
static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (uint32_t)rs; }

static long cases, bad;
static uint8_t *oa, *oc;

/* one stream, one capacity: both decoders into buffers filled alike */
static void one(const uint8_t *c, size_t cl, size_t cap, const char *what)
{
    size_t la = cap, lc = cap;
    int ra, rc;
    memset(oa, 0xa5, cap + 64); memset(oc, 0xa5, cap + 64);
    ra = PLZO_1X_ASM(c, cl, oa, &la);
    rc = plzo_1x_decode(c, cl, oc, &lc, NULL, 0, 1);
    cases++;
    if (ra != rc || la != lc || memcmp(oa, oc, la) || memcmp(oa + cap, oc + cap, 64)) {
        if (bad++ < 10)
            printf("DIFF %s: clen %zu cap %zu: asm rc %d len %zu, C rc %d len %zu\n",
                   what, cl, cap, ra, la, rc, lc);
    }
}

/* a valid stream of n bytes, then its variants */
static void stream(const uint8_t *c, size_t cl, size_t n, const char *what, uint8_t *tmp)
{
    int k;
    one(c, cl, n, what);                         /* exact */
    if (n) one(c, cl, n - 1, what);              /* one byte short */
    one(c, cl, n + 100, what);                   /* room to spare */
    one(c, cl, rnd() % (n + 1), what);           /* anywhere */
    for (k = 0; k < 4 && cl; k++)                /* cut short */
        one(c, rnd() % cl, n, what);
    for (k = 0; k < 6 && cl; k++) {              /* damaged */
        int m, muts = 1 + rnd() % 3;
        memcpy(tmp, c, cl);
        for (m = 0; m < muts; m++) tmp[rnd() % cl] = (uint8_t)rnd();
        one(tmp, cl, k & 1 ? n : rnd() % (n + 64), what);
    }
}

int main(int argc, char **argv)
{
    long fuzz = 0, files = 0, it;
    size_t maxn = 1 << 20, cap = maxn + maxn / 8 + 1024;
    uint8_t *in = malloc(maxn), *c = malloc(cap), *tmp = malloc(cap);
    static uint8_t wrk[1 << 16];
    int a, lv;
    oa = malloc(maxn + 256); oc = malloc(maxn + 256);
    if (!in || !c || !tmp || !oa || !oc) return 2;
    for (a = 1; a < argc; a++) {
        FILE *f;
        size_t n, cl;
        if (!strcmp(argv[a], "-n") && a + 1 < argc) { fuzz = atol(argv[++a]); continue; }
        f = fopen(argv[a], "rb");
        if (!f) continue;
        n = fread(in, 1, maxn, f); fclose(f);
        files++;
        cl = cap; plzo_1x_1_compress_bits(in, n, c, &cl, wrk, 14);
        stream(c, cl, n, "lzo1x_1", tmp);
        for (lv = 7; lv <= 9; lv += 2) {
            cl = cap; plzo_1x_999_compress_level(in, n, c, &cl, lv);
            stream(c, cl, n, "lzo1x_999", tmp);
        }
    }
    for (it = 0; it < fuzz; it++) {
        size_t n = rnd() % (it % 8 ? 600 : 70000), i, cl = cap;
        int mode = rnd() % 5;
        for (i = 0; i < n; i++)
            in[i] = mode == 0 ? (uint8_t)rnd() : mode == 1 ? (uint8_t)"abcab"[rnd() % 5]
                  : mode == 2 ? (uint8_t)(i / 97) : mode == 3 ? 0
                  : (i && rnd() % 8 ? in[i - 1 - rnd() % (i < 3000 ? i : 3000)] : (uint8_t)rnd());
        if (rnd() & 1) plzo_1x_1_compress_bits(in, n, c, &cl, wrk, 14);
        else plzo_1x_999_compress_level(in, n, c, &cl, 1 + rnd() % 9);
        stream(c, cl, n, "fuzz", tmp);
        if (it % 16 == 0) {                      /* pure noise as a stream */
            size_t m = rnd() % 300;
            for (i = 0; i < m; i++) tmp[i] = (uint8_t)rnd();
            one(tmp, m, rnd() % 2000, "noise");
        }
    }
    printf("asm_diff: %ld files, %ld fuzz inputs, %ld cases, %ld differ\n", files, fuzz, cases, bad);
    return bad != 0;
}
