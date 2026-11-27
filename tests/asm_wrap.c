/* adapter so tests/fuzz_dec.c can drive the assembly decoder as "plzo_1x_decode" */
#include <stddef.h>
#include <stdint.h>
int plzo_1x_decode_x64(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen);
int plzo_1x_decode(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen,
                   const uint8_t *dict, size_t dictlen, int safe)
{ (void)dict; (void)dictlen; (void)safe; return plzo_1x_decode_x64(src, slen, dst, dlen); }
int plzo_1y_decode(const uint8_t *s, size_t n, uint8_t *d, size_t *l, const uint8_t *a, size_t b, int c) { (void)s;(void)n;(void)d;(void)l;(void)a;(void)b;(void)c; return -1; }
int plzo_1z_decode(const uint8_t *s, size_t n, uint8_t *d, size_t *l, const uint8_t *a, size_t b, int c) { (void)s;(void)n;(void)d;(void)l;(void)a;(void)b;(void)c; return -1; }
