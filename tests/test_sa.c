/* -sa transform round trip on files: encode, decode, compare; counts blocks rebuilt */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "plzo_int.h"
int main(int argc, char **argv)
{
    long ok = 0, bad = 0; size_t trb = 0, tbl = 0, tin = 0, tout = 0;
    for (int a = 1; a < argc; a++) {
        FILE *f = fopen(argv[a], "rb"); if (!f) continue;
        fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
        uint8_t *in = malloc(n + 1); if (fread(in, 1, n, f) != (size_t)n) n = 0; fclose(f);
        uint8_t *t; size_t tl, rb, bl, dl;
        int det = plzo_sa_lzop_detect(in, n, 0xfffu);
        int r = plzo_sa_lzop_encode(in, n, &t, &tl, &rb, &bl, 0xfffu);
        uint8_t *back = malloc(n + 1);
        int d = plzo_sa_lzop_decode(t, tl, back, n + 1, &dl);
        if (r == 0 && d == 0 && dl == (size_t)n && !memcmp(in, back, n)) ok++; else { bad++; printf("FAIL %s r=%d d=%d\n", argv[a], r, d); }
        if (getenv("V")) printf("%-60s detect=%d blocks %zu/%zu  %ld -> %zu\n", argv[a], det, rb, bl, n, tl);
        trb += rb; tbl += bl; tin += n; tout += tl;
        free(in); free(t); free(back);
    }
    printf("round trip: %ld ok, %ld failed; blocks rebuilt %zu/%zu; bytes %zu -> %zu\n", ok, bad, trb, tbl, tin, tout);
    return bad != 0;
}
