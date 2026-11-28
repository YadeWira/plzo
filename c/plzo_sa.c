/* plzo - "-sa" transform: undo the LZO compression inside a file so that the
 * data can be modelled, and rebuild the file byte for byte.
 *
 * Format of the transformed stream (EXPERIMENTAL, version 0; doc/FORMAT-SA.md):
 *   "PZ" u8 version(0) u8 kind
 *   kind 1 = lzop file, then a sequence of records, each starting with a tag:
 *     1 MEMBER   u16 hlen, hlen bytes: the member's magic + header (+ extra),
 *                verbatim. Method and level for the blocks come from it.
 *     2 BLOCK    u32 ulen, u8 nck, nck*4 checksum bytes verbatim, then ulen
 *                bytes: the block's data as the LZO stream decodes it
 *                (filtered, if the member has a filter). The decoder
 *                recompresses them with the member's method/level and checks
 *                that the result is smaller than ulen (else it is a stored
 *                block, written as is).
 *     3 RAW      u32 n, n bytes copied verbatim (a block that plzo does not
 *                rebuild exactly, a stored block, the end marker, padding,
 *                anything after the members).
 *     0 END
 * All integers little-endian.
 * SPDX-License-Identifier: MIT
 */
#include <stdlib.h>
#include "plzo_int.h"

#define LZOP_BLOCK 262144u

static const uint8_t lzop_magic[9] = { 0x89, 'L', 'Z', 'O', 0x00, 0x0d, 0x0a, 0x1a, 0x0a };

static uint32_t be16(const uint8_t *p) { return (uint32_t)p[0] << 8 | p[1]; }
static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }

typedef struct { uint8_t *p; size_t n, cap; int oom; } buf_t;
static void put(buf_t *b, const void *s, size_t n)
{
    if (b->oom) return;
    if (b->n + n > b->cap) {
        size_t c = b->cap ? b->cap : 4096;
        while (c < b->n + n) c *= 2;
        uint8_t *q = realloc(b->p, c);
        if (!q) { b->oom = 1; return; }
        b->p = q; b->cap = c;
    }
    memcpy(b->p + b->n, s, n); b->n += n;
}
static void put8(buf_t *b, unsigned v) { uint8_t c = (uint8_t)v; put(b, &c, 1); }
static void put16(buf_t *b, uint32_t v) { uint8_t c[2] = { (uint8_t)v, (uint8_t)(v >> 8) }; put(b, c, 2); }
static void put32(buf_t *b, uint32_t v) { uint8_t c[4] = { (uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24) }; put(b, c, 4); }

/* parse a member header at in[0..n): returns its length (magic..checksum,
   plus the extra field) or 0 if it is not one plzo understands. */
static size_t lzop_header(const uint8_t *in, size_t n, uint8_t *method, uint8_t *level, uint32_t *flags)
{
    size_t i = 9;
    uint32_t version;
    if (n < 9 + 16 || memcmp(in, lzop_magic, 9)) return 0;
    version = be16(in + i); i += 2;
    if (version < 0x0900) return 0;
    i += 2;                                     /* lib version */
    if (version >= 0x0940) i += 2;              /* version needed */
    if (i + 2 > n) return 0;
    *method = in[i++];
    *level = version >= 0x0940 ? in[i++] : 0;
    if (i + 4 > n) return 0;
    *flags = be32(in + i); i += 4;
    if (*flags & 0x800) i += 4;                 /* filter */
    i += 4 + 4;                                 /* mode, mtime low */
    if (version >= 0x0940) i += 4;              /* mtime high */
    if (i + 1 > n) return 0;
    i += 1 + in[i];                             /* name */
    i += 4;                                     /* header checksum */
    if (i > n) return 0;
    if (*flags & 0x40) {                        /* extra field */
        uint32_t el;
        if (i + 4 > n) return 0;
        el = be32(in + i);
        if (el > n - i - 4 || n - i - 4 - el < 4) return 0;
        i += 4 + el + 4;
    }
    return i;
}

/* compress a block the way lzop does for this method/level */
static int lzop_block_compress(const uint8_t *d, size_t n, uint8_t *out, size_t *olen,
                               uint8_t method, uint8_t level, void *wrk)
{
    int r;
    switch (method) {
    case 1: return plzo_1x_1_compress_bits(d, n, out, olen, wrk, 14);
    case 2: return plzo_1x_1_compress_bits(d, n, out, olen, wrk, 13);
    case 3:
        if (level < 1 || level > 9) return PLZO_E_ERROR;
        r = plzo_1x_999_compress_level(d, n, out, olen, level);
        if (r == PLZO_OK) r = plzo_1x_optimize(out, *olen, d, n);
        return r;
    }
    return PLZO_E_ERROR;
}

/* the methods/levels the ZPAQL decoder rebuilds (detect only offers what it can) */
int plzo_sa_method_covered(uint8_t method, uint8_t level, unsigned covered_mask)
{
    unsigned bit = method == 1 ? 1u : method == 2 ? 2u : (method == 3 && level >= 1 && level <= 9) ? 4u << (level - 1) : 0;
    return (bit & covered_mask) != 0;
}

/* Encode. Returns PLZO_OK and the transformed stream in *out (malloc'd).
   *rebuilt / *blocks: compressed blocks rebuilt exactly / seen. covered_mask:
   which methods may be rebuilt (bit0 method 1, bit1 method 2, bit2.. 999 levels 1..9). */
int plzo_sa_lzop_encode(const uint8_t *in, size_t n, uint8_t **out, size_t *outlen,
                        size_t *rebuilt, size_t *blocks, unsigned covered_mask)
{
    buf_t b = { 0 };
    size_t i = 0, raw_start = 0;
    uint8_t *dec = malloc(LZOP_BLOCK), *re = malloc(LZOP_BLOCK + LZOP_BLOCK / 16 + 128);
    static const size_t WRK = 1u << 16;
    void *wrk = malloc(WRK);
    int rc = PLZO_OK;
    *rebuilt = *blocks = 0;
    if (!dec || !re || !wrk) { rc = PLZO_E_OUT_OF_MEMORY; goto done; }
    put(&b, "PZ", 2); put8(&b, 0); put8(&b, 1);

#define FLUSH_RAW(upto) do { if ((upto) > raw_start) { put8(&b, 3); put32(&b, (uint32_t)((upto) - raw_start)); \
        put(&b, in + raw_start, (upto) - raw_start); } raw_start = (upto); } while (0)

    while (i < n) {
        uint8_t method, level; uint32_t flags;
        size_t hl = lzop_header(in + i, n - i, &method, &level, &flags), j;
        int nck_d, nck_c, cover;
        if (!hl) break;                         /* not a member: the rest is raw */
        FLUSH_RAW(i);
        put8(&b, 1); put16(&b, (uint32_t)hl); put(&b, in + i, hl);
        i += hl; raw_start = i;
        nck_d = ((flags & 0x1) != 0) + ((flags & 0x100) != 0);
        nck_c = ((flags & 0x2) != 0) + ((flags & 0x200) != 0);
        cover = plzo_sa_method_covered(method, level, covered_mask);
        for (;;) {                              /* blocks */
            uint32_t ulen, clen; size_t hdr, nck;
            if (n - i < 4) { i = n; break; }    /* truncated: raw */
            ulen = be32(in + i);
            if (ulen == 0) { i += 4; break; }   /* end of member, kept raw */
            if (n - i < 8) { i = n; break; }
            clen = be32(in + i + 4);
            if (ulen > LZOP_BLOCK || clen == 0 || clen > ulen) { i = n; break; }
            nck = nck_d + (clen < ulen ? nck_c : 0);
            hdr = 8 + 4 * nck;
            if (n - i < hdr || n - i - hdr < clen) { i = n; break; }
            j = i + hdr;
            if (clen < ulen) {
                size_t dl = ulen, rl = LZOP_BLOCK + LZOP_BLOCK / 16 + 128;
                (*blocks)++;
                if (cover && plzo_1x_decode(in + j, clen, dec, &dl, NULL, 0, 1) == PLZO_OK && dl == ulen &&
                    lzop_block_compress(dec, ulen, re, &rl, method, level, wrk) == PLZO_OK &&
                    rl == clen && !memcmp(re, in + j, clen)) {
                    FLUSH_RAW(i);
                    put8(&b, 2); put32(&b, ulen); put8(&b, (unsigned)nck);
                    put(&b, in + i + 8, 4 * nck);
                    put(&b, dec, ulen);
                    (*rebuilt)++;
                    i = j + clen; raw_start = i;
                    continue;
                }
            }
            i = j + clen;                       /* stored or not rebuilt: raw */
        }
    }
    FLUSH_RAW(n);
    put8(&b, 0);
#undef FLUSH_RAW
    if (b.oom) { rc = PLZO_E_OUT_OF_MEMORY; free(b.p); b.p = NULL; b.n = 0; }
done:
    free(dec); free(re); free(wrk);
    *out = b.p; *outlen = b.n;
    return rc;
}

static uint32_t le16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

/* Decode into dst (capacity cap). PLZO_E_ERROR on any inconsistency. */
int plzo_sa_lzop_decode(const uint8_t *t, size_t tn, uint8_t *dst, size_t cap, size_t *dlen)
{
    size_t i = 4, o = 0;
    uint8_t method = 0, level = 0;
    uint8_t *re = malloc(LZOP_BLOCK + LZOP_BLOCK / 16 + 128);
    void *wrk = malloc(1u << 16);
    int rc = PLZO_E_ERROR;
#define NEED(k) do { if (tn - i < (size_t)(k)) goto done; } while (0)
#define OUT(s, k) do { if (cap - o < (size_t)(k)) goto done; memcpy(dst + o, (s), (k)); o += (k); } while (0)
    if (!re || !wrk) { rc = PLZO_E_OUT_OF_MEMORY; goto done; }
    if (tn < 5 || t[0] != 'P' || t[1] != 'Z' || t[2] != 0 || t[3] != 1) goto done;
    for (;;) {
        NEED(1);
        switch (t[i++]) {
        case 0:
            if (i != tn) goto done;
            rc = PLZO_OK; goto done;
        case 1: {
            uint32_t hl, flags; size_t got;
            NEED(2); hl = le16(t + i); i += 2;
            NEED(hl);
            got = lzop_header(t + i, hl, &method, &level, &flags);
            if (got != hl) goto done;
            OUT(t + i, hl); i += hl;
            break;
        }
        case 2: {
            uint32_t ulen; unsigned nck; size_t rl = LZOP_BLOCK + LZOP_BLOCK / 16 + 128;
            uint8_t h[8];
            NEED(5); ulen = le32(t + i); nck = t[i + 4]; i += 5;
            if (ulen == 0 || ulen > LZOP_BLOCK || nck > 4) goto done;
            NEED(4 * nck + (size_t)ulen);
            if (lzop_block_compress(t + i + 4 * nck, ulen, re, &rl, method, level, wrk) != PLZO_OK || rl >= ulen)
                goto done;
            h[0] = (uint8_t)(ulen >> 24); h[1] = (uint8_t)(ulen >> 16); h[2] = (uint8_t)(ulen >> 8); h[3] = (uint8_t)ulen;
            h[4] = (uint8_t)(rl >> 24); h[5] = (uint8_t)(rl >> 16); h[6] = (uint8_t)(rl >> 8); h[7] = (uint8_t)rl;
            OUT(h, 8); OUT(t + i, 4 * nck); OUT(re, rl);
            i += 4 * nck + ulen;
            break;
        }
        case 3: {
            uint32_t k;
            NEED(4); k = le32(t + i); i += 4;
            NEED(k); OUT(t + i, k); i += k;
            break;
        }
        default: goto done;
        }
    }
done:
#undef NEED
#undef OUT
    free(re); free(wrk);
    *dlen = o;
    return rc;
}

/* detect: 1 = an lzop file with at least one block rebuilt exactly,
   2 = an lzop file but nothing to gain, 0 = not lzop. */
int plzo_sa_lzop_detect(const uint8_t *in, size_t n, unsigned covered_mask)
{
    uint8_t m, l; uint32_t f;
    uint8_t *t; size_t tl, rb, bl; int r;
    if (!lzop_header(in, n, &m, &l, &f)) return 0;
    r = plzo_sa_lzop_encode(in, n, &t, &tl, &rb, &bl, covered_mask);
    free(t);
    return r == PLZO_OK && rb > 0 ? 1 : 2;
}
