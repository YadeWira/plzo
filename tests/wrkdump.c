/* plzo - what a liblzo2 compressor leaves in the caller's work memory: after
 * one call with zeroed work memory, every non-zero pointer-sized word that
 * points into the input is printed as "slot position" (slot = word index,
 * position = pointer - input).  Black-box: only the buffer the caller owns
 * is read, after the call returns (doc/PROVENANCE.md).  Test-only: liblzo2
 * is loaded with dlopen and never linked into plzo.
 *   cc -O2 tests/wrkdump.c -ldl -o wrkdump
 *   ./wrkdump lzo1b_9_compress FILE [workbytes] | sort -k2n
 * Used to find the dictionary rules of doc/COMPRESSOR-1B-1C.md.
 * SPDX-License-Identifier: MIT */
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
typedef int (*fn)(const uint8_t*, size_t, uint8_t*, size_t*, void*);
int main(int argc, char **argv)
{
    void *h = dlopen("liblzo2.so.2", RTLD_NOW);
    fn f;
    if (argc < 3 || !h) { fprintf(stderr, "usage: wrkdump FUNC FILE [workbytes]\n"); return 2; }
    f = (fn)dlsym(h, argv[1]);
    FILE *fp = fopen(argv[2], "rb");
    if (!fp) { perror(argv[2]); return 2; }
    size_t W = argc > 3 ? strtoul(argv[3], 0, 0) : (1 << 20);
    static uint8_t in[1 << 20], out[1 << 21];
    size_t n = fread(in, 1, sizeof in, fp), ol = sizeof out;
    uint8_t *wrk = calloc(1, W + 64);
    if (!f) { fprintf(stderr, "no %s\n", argv[1]); return 1; }
    f(in, n, out, &ol, wrk);
    fprintf(stderr, "n=%zu out=%zu\n", n, ol);
    for (size_t i = 0; i + 8 <= W; i += 8) {
        uint64_t v; memcpy(&v, wrk + i, 8);
        if (!v) continue;
        if (v >= (uint64_t)(uintptr_t)in && v < (uint64_t)(uintptr_t)(in + n + 16))
            printf("%zu %llu\n", i / 8, (unsigned long long)(v - (uint64_t)(uintptr_t)in));
        else printf("%zu ?%llx\n", i / 8, (unsigned long long)v);
    }
    return 0;
}
