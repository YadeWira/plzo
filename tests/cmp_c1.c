/* compare plzo lzo1x_1* output with liblzo2 byte for byte over files/random data */
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
typedef int (*lzo_fn)(const uint8_t*, size_t, uint8_t*, size_t*, void*);
int plzo_1x_1_compress_bits(const uint8_t*, size_t, uint8_t*, size_t*, void*, unsigned);
static uint8_t wrk1[1<<22], wrk2[1<<22];
int main(int argc, char **argv)
{
    void *h = dlopen("liblzo2.so.2", RTLD_NOW);
    const char *names[] = {"lzo1x_1_compress","lzo1x_1_11_compress","lzo1x_1_12_compress","lzo1x_1_15_compress"};
    unsigned bits[] = {14, 11, 12, 13};
    long eq[4] = {0}, tot = 0;
    if (argc > 2 && !strcmp(argv[1], "--fuzz")) {
        long N = atol(argv[2]); uint64_t rs = 99;
        uint8_t *in = malloc(300000), *o1 = malloc(400000), *o2 = malloc(400000);
        for (long it = 0; it < N; it++) {
#define R() (rs ^= rs << 13, rs ^= rs >> 7, rs ^= rs << 17, (uint32_t)rs)
            size_t n = it < 300 ? (size_t)it : R() % (it % 10 ? 3000 : 300000);
            int mode = R() % 5;
            for (size_t i = 0; i < n; i++)
                in[i] = mode == 0 ? R() : mode == 1 ? "ab"[R() % 2] : mode == 2 ? 0 :
                        mode == 3 ? (i > 70 && R() % 4 ? in[i - 1 - R() % 70] : R()) :
                        (i > 30000 && R() % 8 ? in[i - 16000 - R() % 30000] : R() % 7);
            tot++;
            for (int k = 0; k < 4; k++) {
                size_t l1 = 0, l2 = 0;
                ((lzo_fn)dlsym(h, names[k]))(in, n, o1, &l1, wrk1);
                plzo_1x_1_compress_bits(in, n, o2, &l2, wrk2, bits[k]);
                if (l1 == l2 && !memcmp(o1, o2, l1)) eq[k]++;
                else if (getenv("V")) printf("%s it=%ld n=%zu mode=%d\n", names[k], it, n, mode);
            }
        }
        argc = 0;
    }
    for (int a = 1; a < argc; a++) {
        FILE *f = fopen(argv[a], "rb"); if (!f) continue;
        fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
        if (n > (32<<20)) n = 32<<20;
        uint8_t *in = malloc(n + 1), *o1 = malloc(n + n/8 + 1024), *o2 = malloc(n + n/8 + 1024);
        if (fread(in, 1, n, f) != (size_t)n) n = 0; fclose(f);
        tot++;
        for (int k = 0; k < 4; k++) {
            size_t l1 = 0, l2 = 0;
            ((lzo_fn)dlsym(h, names[k]))(in, n, o1, &l1, wrk1);
            plzo_1x_1_compress_bits(in, n, o2, &l2, wrk2, bits[k]);
            if (l1 == l2 && !memcmp(o1, o2, l1)) eq[k]++;
            else if (getenv("V")) {
                size_t i = 0; while (i < l1 && i < l2 && o1[i] == o2[i]) i++;
                printf("%s %s: n=%ld ref=%zu ours=%zu first diff at %zu\n", names[k], argv[a], n, l1, l2, i);
            }
        }
        free(in); free(o1); free(o2);
    }
    for (int k = 0; k < 4; k++) printf("%-22s %ld/%ld identical\n", names[k], eq[k], tot);
    return 0;
}
