/* byte-exact comparison of plzo lzo1x_999 levels with liblzo2 (dlopen, test-only) */
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
typedef int (*lvl_fn)(const uint8_t*, size_t, uint8_t*, size_t*, void*, const uint8_t*, size_t, void*, int);
int plzo_1x_999_compress_level(const uint8_t*, size_t, uint8_t*, size_t*, int);
static uint8_t wrk[1 << 24];
int main(int argc, char **argv)
{
    void *h = dlopen("liblzo2.so.2", RTLD_NOW);
    lvl_fn ref = (lvl_fn)dlsym(h, "lzo1x_999_compress_level");
    int lo = atoi(argv[1]), hi = atoi(argv[2]); long maxn = atol(argv[3]);
    long eq[10] = {0}, tot = 0;
    for (int a = 4; a < argc; a++) {
        FILE *f = fopen(argv[a], "rb"); if (!f) continue;
        uint8_t *in = malloc(maxn + 1); long n = (long)fread(in, 1, maxn, f); fclose(f);
        uint8_t *o1 = malloc(n + n / 8 + 1024), *o2 = malloc(n + n / 8 + 1024);
        tot++;
        for (int lv = lo; lv <= hi; lv++) {
            size_t l1 = n + n / 8 + 1024, l2 = 0;
            ref(in, n, o1, &l1, wrk, NULL, 0, NULL, lv);
            plzo_1x_999_compress_level(in, n, o2, &l2, lv);
            if (l1 == l2 && !memcmp(o1, o2, l1)) eq[lv]++;
            else if (getenv("V")) {
                size_t i = 0; while (i < l1 && i < l2 && o1[i] == o2[i]) i++;
                printf("L%d %s n=%ld ref=%zu ours=%zu diff@%zu\n", lv, argv[a], n, l1, l2, i);
            }
        }
        free(in); free(o1); free(o2);
    }
    for (int lv = lo; lv <= hi; lv++) printf("level %d: %ld/%ld identical\n", lv, eq[lv], tot);
    return 0;
}
