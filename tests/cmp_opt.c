/* plzo - byte-exact comparison of plzo_1x_optimize with liblzo2's post-pass on
 * liblzo2 LZO1X-999 output (dlopen, test-only; the oracle is never linked into
 * plzo). Written from black-box observation only. SPDX-License-Identifier: MIT
 * usage: cmp_opt BLOCKSIZE FILE...   (each file split in BLOCKSIZE blocks,
 * levels 7..9, like lzop -7..-9; Y=1 in the environment checks LZO1Y) */
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
typedef int (*lvl_fn)(const uint8_t*, size_t, uint8_t*, size_t*, void*, const uint8_t*, size_t, void*, int);
typedef int (*opt_fn)(uint8_t*, size_t, uint8_t*, size_t*, void*);
int plzo_1x_optimize(uint8_t *c, size_t clen, const uint8_t *orig, size_t olen);
int plzo_1y_optimize(uint8_t *c, size_t clen, const uint8_t *orig, size_t olen);
static uint8_t wrk[1 << 24];
int main(int argc, char **argv)
{
    void *h = dlopen("liblzo2.so.2", RTLD_NOW);
    lvl_fn ref; opt_fn ropt;
    long bs, eq = 0, tot = 0, chg = 0;
    int a, lv;
    if (!h || argc < 3) return 1;
    int y = getenv("Y") && *getenv("Y") == '1';
    ref = (lvl_fn)dlsym(h, y ? "lzo1y_999_compress_level" : "lzo1x_999_compress_level");
    ropt = (opt_fn)dlsym(h, y ? "lzo1y_optimize" : "lzo1x_optimize");
    bs = atol(argv[1]);
    for (a = 2; a < argc; a++) {
        FILE *f = fopen(argv[a], "rb");
        uint8_t *in = malloc(bs), *c = malloc(bs + bs / 8 + 1024), *r = malloc(bs + bs / 8 + 1024), *tmp = malloc(bs);
        size_t n;
        if (!f) continue;
        while ((n = fread(in, 1, bs, f)) > 0) {
            for (lv = 7; lv <= 9; lv++) {
                size_t cl = 0, tl = n;
                ref(in, n, c, &cl, wrk, NULL, 0, NULL, lv);
                memcpy(r, c, cl);
                ropt(r, cl, tmp, &tl, NULL);
                if (memcmp(r, c, cl)) chg++;
                (y ? plzo_1y_optimize : plzo_1x_optimize)(c, cl, in, n);
                tot++;
                if (!memcmp(r, c, cl)) eq++;
                else if (getenv("V")) printf("diff L%d %s\n", lv, argv[a]);
            }
            if (n < (size_t)bs) break;
        }
        fclose(f); free(in); free(c); free(r); free(tmp);
    }
    printf("optimize: %ld/%ld blocks identical (%ld changed by the pass)\n", eq, tot, chg);
    return eq == tot ? 0 : 1;
}
