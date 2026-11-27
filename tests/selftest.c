/* plzo portable self-test: every compressor x deterministic inputs, round trip
 * through the plzo decoders, and one digest of all compressed bytes so that
 * builds on different platforms can be compared. No external libraries.
 * SPDX-License-Identifier: MIT */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "plzo_int.h"
#ifdef PLZO_ASM_X64
int plzo_1x_decode_x64(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen);
#endif

static uint32_t rs;
static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return rs; }
static void gen(uint8_t *d, size_t n, int kind)
{
    for (size_t i = 0; i < n; i++) {
        switch (kind) {
        case 0: d[i] = (uint8_t)rnd(); break;
        case 1: d[i] = (i > 40 && rnd() % 4) ? d[i - 1 - rnd() % 40] : (uint8_t)(rnd() % 26 + 'a'); break;
        case 2: d[i] = (uint8_t)(i / 300); break;
        default: d[i] = (i > 20000 && rnd() % 8) ? d[i - 10000 - rnd() % 9000] : (uint8_t)(rnd() % 7); break;
        }
    }
}

typedef int (*dec_t)(const uint8_t *, size_t, uint8_t *, size_t *);
static int d1x(const uint8_t *s, size_t n, uint8_t *d, size_t *l) { return plzo_1x_decode(s, n, d, l, NULL, 0, 1); }
static int d1y(const uint8_t *s, size_t n, uint8_t *d, size_t *l) { return plzo_1y_decode(s, n, d, l, NULL, 0, 1); }
static int d1b(const uint8_t *s, size_t n, uint8_t *d, size_t *l) { return plzo_1b_decode(s, n, d, l, 1); }
static int d1c(const uint8_t *s, size_t n, uint8_t *d, size_t *l) { return plzo_1c_decode(s, n, d, l, 1); }
static int d1f(const uint8_t *s, size_t n, uint8_t *d, size_t *l) { return plzo_1f_decode(s, n, d, l, 1); }
static int d1(const uint8_t *s, size_t n, uint8_t *d, size_t *l) { return plzo_1_decode(s, n, d, l, 1); }
static int d1a(const uint8_t *s, size_t n, uint8_t *d, size_t *l) { return plzo_1a_decode(s, n, d, l, 1); }
static int d2a(const uint8_t *s, size_t n, uint8_t *d, size_t *l) { return plzo_2a_decode(s, n, d, l, 1); }

static uint8_t wrk[1 << 20];
static int comp(int id, const uint8_t *s, size_t n, uint8_t *d, size_t *l, dec_t *dec, const char **name)
{
    static char nb[32];
    if (id < 4) { static const unsigned b[4] = {14, 11, 12, 13}; sprintf(nb, "1x_1[%u]", b[id]); *name = nb; *dec = d1x;
                  return plzo_1x_1_compress_bits(s, n, d, l, wrk, b[id]); }
    if (id == 4) { *name = "1y_1"; *dec = d1y; return plzo_1y_1_compress(s, n, d, l, wrk); }
    if (id < 14) { sprintf(nb, "1x_999/%d", id - 4); *name = nb; *dec = d1x; return plzo_1x_999_compress_level(s, n, d, l, id - 4); }
    if (id == 14) { *name = "1y_999/8"; *dec = d1y; return plzo_1y_999_compress_level(s, n, d, l, 8); }
    if (id == 15) { *name = "1c_999"; *dec = d1c; return plzo_1c_999_compress(s, n, d, l); }
    if (id == 16) { *name = "2a_999"; *dec = d2a; return plzo_2a_999_compress(s, n, d, l); }
    if (id < 28) { static const int lv[11] = {1,2,3,4,5,6,7,8,9,99,999}; sprintf(nb, "1b/%d", lv[id - 17]); *name = nb; *dec = d1b;
                   memset(wrk, 0, sizeof wrk); return plzo_1b_compress(s, n, d, l, wrk, lv[id - 17]); }
    if (id < 38) { static const int lv[10] = {1,2,3,4,5,6,7,8,9,99}; sprintf(nb, "1c/%d", lv[id - 28]); *name = nb; *dec = d1c;
                   memset(wrk, 0, sizeof wrk); return plzo_1c_compress(s, n, d, l, wrk, lv[id - 28]); }
    memset(wrk, 0, sizeof wrk);
    switch (id) {
    case 38: *name = "1"; *dec = d1; return plzo_1_compress(s, n, d, l, wrk);
    case 39: *name = "1_99"; *dec = d1; return plzo_1_99_compress(s, n, d, l, wrk);
    case 40: *name = "1a"; *dec = d1a; return plzo_1a_compress(s, n, d, l, wrk);
    case 41: *name = "1a_99"; *dec = d1a; return plzo_1a_99_compress(s, n, d, l, wrk);
    case 42: *name = "1f_1"; *dec = d1f; return plzo_1f_1_compress(s, n, d, l, wrk);
    case 43: *name = "1f_999"; *dec = d1f; return plzo_1f_999_compress(s, n, d, l, wrk);
    }
    return -999;
}

int main(void)
{
    static const size_t sizes[] = {0, 1, 5, 31, 32, 100, 4096, 70000, 200000};
    size_t maxn = 200000;
    uint8_t *in = malloc(maxn), *c = malloc(maxn * 2 + 1024), *o = malloc(maxn + 64);
    uint32_t digest = 1; int fails = 0, runs = 0;
    for (int id = 0; id < 44; id++) {
        const char *name = "?"; dec_t dec = NULL; uint32_t dg = 1;
        for (int kind = 0; kind < 4; kind++)
            for (size_t si = 0; si < sizeof sizes / sizeof *sizes; si++) {
                size_t n = sizes[si], cl = maxn * 2 + 1024, ol = n;
                rs = 2463534242u + (uint32_t)(kind * 977 + si * 31);
                gen(in, n, kind);
                int r = comp(id, in, n, c, &cl, &dec, &name);
                int rd = dec(c, cl, o, &ol);
                runs++;
                if (r != 0 || rd != 0 || ol != n || memcmp(in, o, n)) {
                    fails++; printf("FAIL %s kind=%d n=%zu rc=%d drc=%d\n", name, kind, n, r, rd);
                }
#ifdef PLZO_ASM_X64
                if (dec == d1x) {   /* the assembly decoder must agree with C, also on truncated input */
                    size_t l2 = n, l3 = n, cut = cl ? cl - 1 - (cl > 7 ? cl % 7 : 0) : 0;
                    int ra = plzo_1x_decode_x64(c, cl, o, &l2);
                    if (ra != 0 || l2 != n || memcmp(in, o, n)) { fails++; printf("ASM FAIL %s n=%zu\n", name, n); }
                    ra = plzo_1x_decode_x64(c, cut, o, &l2); l3 = n;
                    if (ra != plzo_1x_decode(c, cut, o + 0, &l3, NULL, 0, 1) || l2 != l3) { fails++; printf("ASM TRUNC FAIL %s n=%zu\n", name, n); }
                }
#endif
                dg = plzo_crc32(dg, c, cl);
            }
        printf("%-10s %08x\n", name, (unsigned)dg);
        digest = plzo_crc32(digest, &dg, 4);
    }
    printf("selftest: %d runs, %d failures, digest %08x\n", runs, fails, (unsigned)digest);
    return fails != 0;
}
