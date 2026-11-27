/* plzo - reader/writer for the lzop ".lzo" file container.
 * Written from black-box observation only: the layout and the rules below
 * were obtained by running the lzop 1.04 binary and inspecting its output and
 * error behaviour (see doc/FORMAT-LZOP.md, doc/PROVENANCE.md).
 * SPDX-License-Identifier: MIT
 */
#include <stdlib.h>
#include <string.h>
#include "plzo_lzop.h"
#include "plzo_int.h"

static const uint8_t magic[9] = { 0x89, 'L', 'Z', 'O', 0x00, 0x0d, 0x0a, 0x1a, 0x0a };

/* checksums: plzo_adler32 / plzo_crc32 live in plzo_check.c */

/* ------------------------------------------------------------------ */
/* helpers                                                            */

static uint8_t *put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; return p + 2; }
static uint8_t *put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
    return p + 4;
}
static uint32_t get16(const uint8_t *p) { return (uint32_t)p[0] << 8 | p[1]; }
static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static uint32_t hdr_cksum(uint32_t flags, const uint8_t *p, size_t n)
{
    return (flags & PLZO_LZOP_F_H_CRC32) ? plzo_crc32(0, p, n) : plzo_adler32(1, p, n);
}

/* filter n (1..16): byte delta with stride n, restarted for every block */
static void filter_enc(uint8_t *b, size_t len, unsigned n)
{
    size_t i;
    for (i = len; i-- > n; ) b[i] = (uint8_t)(b[i] - b[i - n]);
}
static void filter_dec(uint8_t *b, size_t len, unsigned n)
{
    size_t i;
    for (i = n; i < len; i++) b[i] = (uint8_t)(b[i] + b[i - n]);
}

const char *plzo_lzop_strerror(int rc)
{
    switch (rc) {
    case PLZO_LZOP_OK: return "ok";
    case PLZO_LZOP_E_NOT_LZOP: return "not a lzop file";
    case PLZO_LZOP_E_HEADER: return "header corrupted";
    case PLZO_LZOP_E_HEADER_CKSUM: return "header corrupted (checksum error)";
    case PLZO_LZOP_E_FLAGS: return "unknown header flags";
    case PLZO_LZOP_E_METHOD: return "unknown compression method";
    case PLZO_LZOP_E_LEVEL: return "unknown compression level";
    case PLZO_LZOP_E_VERSION: return "a newer lzop version is needed";
    case PLZO_LZOP_E_FILTER: return "invalid filter";
    case PLZO_LZOP_E_EOF: return "unexpected end of file";
    case PLZO_LZOP_E_BLOCK_SIZE: return "block too large";
    case PLZO_LZOP_E_CORRUPT: return "lzop file corrupted";
    case PLZO_LZOP_E_CKSUM_C: return "checksum error (compressed data)";
    case PLZO_LZOP_E_CKSUM_D: return "checksum error";
    case PLZO_LZOP_E_READ: return "read error";
    case PLZO_LZOP_E_WRITE: return "write error";
    case PLZO_LZOP_E_NOMEM: return "out of memory";
    case PLZO_LZOP_E_ARG: return "invalid argument";
    default: return "unknown error";
    }
}

/* ------------------------------------------------------------------ */
/* header defaults                                                    */

int plzo_lzop_header_init(plzo_lzop_header *h, int level)
{
    if (!h || level < 1 || level > 9) return PLZO_LZOP_E_ARG;
    memset(h, 0, sizeof *h);
    h->version = PLZO_LZOP_VERSION;
    h->lib_version = PLZO_LZOP_LIB_VERSION;
    if (level == 1) { h->method = PLZO_LZOP_M_LZO1X_1_15; h->level = 1; }
    else if (level <= 6) { h->method = PLZO_LZOP_M_LZO1X_1; h->level = 5; }
    else { h->method = PLZO_LZOP_M_LZO1X_999; h->level = (uint8_t)level; }
    h->flags = PLZO_LZOP_F_OS_UNIX | PLZO_LZOP_F_ADLER32_D;
    return PLZO_LZOP_OK;
}

void plzo_lzop_header_set_name(plzo_lzop_header *h, const char *name)
{
    size_t n = name ? strlen(name) : 0;
    if (n > 255) n = 255;
    memcpy(h->name, name ? name : "", n);
    h->name[n] = 0;
    h->name_len = (uint8_t)n;
}

/* ------------------------------------------------------------------ */
/* writer                                                             */

static size_t read_full(plzo_lzop_read_fn rd, void *ctx, uint8_t *buf, size_t n)
{
    size_t got = 0;
    while (got < n) {
        size_t r = rd(ctx, buf + got, n - got);
        if (r == (size_t)-1) return (size_t)-1;
        if (r == 0) break;
        got += r;
    }
    return got;
}

int plzo_lzop_compress(const plzo_lzop_header *hin,
                       plzo_lzop_read_fn rd, void *rctx,
                       plzo_lzop_write_fn wr, void *wctx)
{
    plzo_lzop_header h;
    uint8_t hb[9 + 64 + 256], *p;
    uint8_t *in = NULL, *flt = NULL, *out = NULL, *wrk = NULL;
    size_t bs = PLZO_LZOP_BLOCK_SIZE, outcap = bs + bs / 16 + 64 + 3;
    int rc = PLZO_LZOP_OK;

    if (!hin || !rd || !wr) return PLZO_LZOP_E_ARG;
    h = *hin;
    if (h.method < 1 || h.method > 3 || h.level > 9) return PLZO_LZOP_E_ARG;
    if (h.method == PLZO_LZOP_M_LZO1X_999 && h.level < 1) return PLZO_LZOP_E_ARG;
    if (h.filter > 16) return PLZO_LZOP_E_ARG;
    /* lzop 1.04 aborts on a C checksum without the matching D checksum */
    if ((h.flags & PLZO_LZOP_F_ADLER32_C) && !(h.flags & PLZO_LZOP_F_ADLER32_D)) return PLZO_LZOP_E_ARG;
    if ((h.flags & PLZO_LZOP_F_CRC32_C) && !(h.flags & PLZO_LZOP_F_CRC32_D)) return PLZO_LZOP_E_ARG;
    if (h.flags & PLZO_LZOP_F_UNKNOWN) return PLZO_LZOP_E_ARG;
    if (!h.version) h.version = PLZO_LZOP_VERSION;
    if (!h.lib_version) h.lib_version = PLZO_LZOP_LIB_VERSION;
    h.flags &= ~(PLZO_LZOP_F_EXTRA_FIELD | PLZO_LZOP_F_FILTER);
    if (h.filter) h.flags |= PLZO_LZOP_F_FILTER;
    if (!h.version_needed) {
        if (h.flags & (PLZO_LZOP_F_H_CRC32 | PLZO_LZOP_F_H_PATH)) h.version_needed = 0x1001;
        else if (h.filter) h.version_needed = 0x0950;
        else h.version_needed = 0x0940;
    }

    /* header */
    p = hb;
    memcpy(p, magic, 9); p += 9;
    p = put16(p, h.version); p = put16(p, h.lib_version); p = put16(p, h.version_needed);
    *p++ = h.method; *p++ = h.level;
    p = put32(p, h.flags);
    if (h.flags & PLZO_LZOP_F_FILTER) p = put32(p, h.filter);
    p = put32(p, h.mode);
    p = put32(p, (uint32_t)h.mtime);
    p = put32(p, (uint32_t)(h.mtime >> 32));
    *p++ = h.name_len;
    memcpy(p, h.name, h.name_len); p += h.name_len;
    p = put32(p, hdr_cksum(h.flags, hb + 9, (size_t)(p - hb) - 9));
    if (wr(wctx, hb, (size_t)(p - hb))) return PLZO_LZOP_E_WRITE;

    in = malloc(bs); flt = h.filter ? malloc(bs) : NULL; out = malloc(outcap);
    wrk = malloc((size_t)2 << 14);
    if (!in || !out || !wrk || (h.filter && !flt)) { rc = PLZO_LZOP_E_NOMEM; goto done; }

    for (;;) {
        uint8_t bh[24], *q = bh;
        const uint8_t *src = in, *data;
        size_t ulen = read_full(rd, rctx, in, bs), clen = outcap;
        int r;
        if (ulen == (size_t)-1) { rc = PLZO_LZOP_E_READ; goto done; }
        if (ulen == 0) break;
        if (h.filter) {
            memcpy(flt, in, ulen); filter_enc(flt, ulen, h.filter); src = flt;
        }
        switch (h.method) {
        case PLZO_LZOP_M_LZO1X_1:
            r = plzo_1x_1_compress_bits(src, ulen, out, &clen, wrk, 14); break;
        case PLZO_LZOP_M_LZO1X_1_15:
            r = plzo_1x_1_compress_bits(src, ulen, out, &clen, wrk, 13); break;
        default:
            r = plzo_1x_999_compress_level(src, ulen, out, &clen, h.level);
            if (r == PLZO_OK && clen < ulen) r = plzo_1x_optimize(out, clen, src, ulen);
            break;
        }
        if (r != PLZO_OK) { rc = r == PLZO_E_OUT_OF_MEMORY ? PLZO_LZOP_E_NOMEM : PLZO_LZOP_E_ARG; goto done; }
        if (clen >= ulen) { clen = ulen; data = src; } else data = out;

        q = put32(q, (uint32_t)ulen); q = put32(q, (uint32_t)clen);
        if (h.flags & PLZO_LZOP_F_ADLER32_D) q = put32(q, plzo_adler32(1, in, ulen));
        if (h.flags & PLZO_LZOP_F_CRC32_D) q = put32(q, plzo_crc32(0, in, ulen));
        if (clen < ulen) {
            if (h.flags & PLZO_LZOP_F_ADLER32_C) q = put32(q, plzo_adler32(1, data, clen));
            if (h.flags & PLZO_LZOP_F_CRC32_C) q = put32(q, plzo_crc32(0, data, clen));
        }
        if (wr(wctx, bh, (size_t)(q - bh)) || wr(wctx, data, clen)) { rc = PLZO_LZOP_E_WRITE; goto done; }
        if (ulen < bs) break;
    }
    {
        static const uint8_t zero[4] = { 0, 0, 0, 0 };
        if (wr(wctx, zero, 4)) rc = PLZO_LZOP_E_WRITE;
    }
done:
    free(in); free(flt); free(out); free(wrk);
    return rc;
}

/* ------------------------------------------------------------------ */
/* reader                                                             */

typedef struct {
    plzo_lzop_read_fn rd; void *ctx;
    uint8_t *hbuf; size_t hlen; /* header bytes after the magic, for the checksum */
} rdr_t;

static int rget(rdr_t *r, uint8_t *buf, size_t n)
{
    size_t got = read_full(r->rd, r->ctx, buf, n);
    if (got == (size_t)-1) return PLZO_LZOP_E_READ;
    if (got != n) return PLZO_LZOP_E_EOF;
    if (r->hbuf) { memcpy(r->hbuf + r->hlen, buf, n); r->hlen += n; }
    return PLZO_LZOP_OK;
}

/* parse a header whose magic has already been consumed */
static int read_header(rdr_t *r, plzo_lzop_header *h)
{
    uint8_t hb[64 + 256], b[8];
    uint32_t ck;
    int rc;

    memset(h, 0, sizeof *h);
    r->hbuf = hb; r->hlen = 0;
#define GET(n) do { if ((rc = rget(r, b, (n))) != 0) return rc; } while (0)
    GET(4);
    h->version = (uint16_t)get16(b); h->lib_version = (uint16_t)get16(b + 2);
    if (h->version < 0x0900) return PLZO_LZOP_E_HEADER;
    if (h->version >= 0x0940) {
        GET(2); h->version_needed = (uint16_t)get16(b);
        if (h->version_needed > PLZO_LZOP_VERSION) return PLZO_LZOP_E_VERSION;
        if (h->version_needed < 0x0900) return PLZO_LZOP_E_HEADER;
    }
    GET(1); h->method = b[0];
    if (h->version >= 0x0940) { GET(1); h->level = b[0]; }
    GET(4); h->flags = get32(b);
    if (h->flags & PLZO_LZOP_F_FILTER) { GET(4); h->filter = get32(b); }
    GET(4); h->mode = get32(b);
    GET(4); h->mtime = get32(b);
    if (h->version >= 0x0940) { GET(4); h->mtime |= (uint64_t)get32(b) << 32; }
    GET(1); h->name_len = b[0];
    if (h->name_len) { if ((rc = rget(r, (uint8_t *)h->name, h->name_len)) != 0) return rc; }
    h->name[h->name_len] = 0;
    ck = hdr_cksum(h->flags, hb, r->hlen);
    r->hbuf = NULL;
    GET(4);
    if (get32(b) != ck) return PLZO_LZOP_E_HEADER_CKSUM;
    if (h->method < 1 || h->method > 3) return PLZO_LZOP_E_METHOD;
    if (h->level > 9) return PLZO_LZOP_E_LEVEL;
    if (h->flags & PLZO_LZOP_F_UNKNOWN) return PLZO_LZOP_E_FLAGS;
    if (h->flags & PLZO_LZOP_F_EXTRA_FIELD) {
        /* u32 length, data, u32 checksum over length+data */
        uint32_t xl, x;
        uint8_t tmp[4096];
        GET(4); xl = get32(b);
        x = (h->flags & PLZO_LZOP_F_H_CRC32) ? plzo_crc32(0, b, 4) : plzo_adler32(1, b, 4);
        h->extra_len = xl;
        while (xl) {
            size_t n = xl < sizeof tmp ? xl : sizeof tmp;
            if ((rc = rget(r, tmp, n)) != 0) return rc;
            x = (h->flags & PLZO_LZOP_F_H_CRC32) ? plzo_crc32(x, tmp, n) : plzo_adler32(x, tmp, n);
            xl -= (uint32_t)n;
        }
        GET(4);
        if (get32(b) != x) return PLZO_LZOP_E_HEADER_CKSUM;
    }
    if ((h->flags & PLZO_LZOP_F_FILTER) && h->filter > 16) return PLZO_LZOP_E_FILTER;
#undef GET
    return PLZO_LZOP_OK;
}

static int read_blocks(rdr_t *r, const plzo_lzop_header *h, uint8_t *ub, uint8_t *cb,
                       plzo_lzop_write_fn wr, void *wctx, unsigned opts)
{
    uint8_t b[16];
    int rc;
    for (;;) {
        uint32_t ulen, clen, aD = 0, cD = 0, aC = 0, cC = 0;
        if ((rc = rget(r, b, 4)) != 0) return rc;
        ulen = get32(b);
        if (ulen == 0) return PLZO_LZOP_OK;
        if (ulen > PLZO_LZOP_BLOCK_SIZE) return PLZO_LZOP_E_BLOCK_SIZE;
        if ((rc = rget(r, b, 4)) != 0) return rc;
        clen = get32(b);
        if (clen == 0 || clen > ulen) return PLZO_LZOP_E_CORRUPT;
        if (h->flags & PLZO_LZOP_F_ADLER32_D) { if ((rc = rget(r, b, 4)) != 0) return rc; aD = get32(b); }
        if (h->flags & PLZO_LZOP_F_CRC32_D) { if ((rc = rget(r, b, 4)) != 0) return rc; cD = get32(b); }
        if (clen < ulen) {
            if (h->flags & PLZO_LZOP_F_ADLER32_C) { if ((rc = rget(r, b, 4)) != 0) return rc; aC = get32(b); }
            if (h->flags & PLZO_LZOP_F_CRC32_C) { if ((rc = rget(r, b, 4)) != 0) return rc; cC = get32(b); }
        }
        if (clen < ulen) {
            size_t dlen = ulen;
            if ((rc = rget(r, cb, clen)) != 0) return rc;
            if ((h->flags & PLZO_LZOP_F_ADLER32_C) && plzo_adler32(1, cb, clen) != aC) return PLZO_LZOP_E_CKSUM_C;
            if ((h->flags & PLZO_LZOP_F_CRC32_C) && plzo_crc32(0, cb, clen) != cC) return PLZO_LZOP_E_CKSUM_C;
            if (plzo_1x_decode(cb, clen, ub, &dlen, NULL, 0, 1) != PLZO_OK || dlen != ulen)
                return PLZO_LZOP_E_CORRUPT;
        } else if ((rc = rget(r, ub, ulen)) != 0) return rc;
        if ((h->flags & PLZO_LZOP_F_FILTER) && h->filter) filter_dec(ub, ulen, h->filter);
        if (!(opts & PLZO_LZOP_O_NO_DCHECK)) {
            if ((h->flags & PLZO_LZOP_F_ADLER32_D) && plzo_adler32(1, ub, ulen) != aD) return PLZO_LZOP_E_CKSUM_D;
            if ((h->flags & PLZO_LZOP_F_CRC32_D) && plzo_crc32(0, ub, ulen) != cD) return PLZO_LZOP_E_CKSUM_D;
        }
        if (wr && wr(wctx, ub, ulen)) return PLZO_LZOP_E_WRITE;
    }
}

int plzo_lzop_decompress(plzo_lzop_read_fn rd, void *rctx,
                         plzo_lzop_write_fn wr, void *wctx, unsigned opts,
                         plzo_lzop_header *first, unsigned *members,
                         unsigned *warnings)
{
    rdr_t r;
    plzo_lzop_header h;
    uint8_t mb[9], *ub = NULL, *cb = NULL;
    unsigned nmem = 0, warn = 0;
    size_t got;
    int rc;

    if (!rd) return PLZO_LZOP_E_ARG;
    r.rd = rd; r.ctx = rctx; r.hbuf = NULL; r.hlen = 0;
    ub = malloc(PLZO_LZOP_BLOCK_SIZE); cb = malloc(PLZO_LZOP_BLOCK_SIZE);
    if (!ub || !cb) { rc = PLZO_LZOP_E_NOMEM; goto done; }

    got = read_full(rd, rctx, mb, 9);
    if (got == (size_t)-1) { rc = PLZO_LZOP_E_READ; goto done; }
    if (got != 9 || memcmp(mb, magic, 9)) { rc = PLZO_LZOP_E_NOT_LZOP; goto done; }
    for (;;) {
        if ((rc = read_header(&r, &h)) != 0) goto done;
        if (nmem == 0 && first) *first = h;
        if (h.flags & PLZO_LZOP_F_MULTIPART) warn |= PLZO_LZOP_W_MULTIPART;
        nmem++;
        if ((rc = read_blocks(&r, &h, ub, cb, wr, wctx, opts)) != 0) goto done;
        if (opts & PLZO_LZOP_O_SINGLE) break;
        /* what follows: nothing, another member, zero padding or garbage */
        got = read_full(rd, rctx, mb, 9);
        if (got == (size_t)-1) { rc = PLZO_LZOP_E_READ; goto done; }
        if (got == 9 && !memcmp(mb, magic, 9)) { warn |= PLZO_LZOP_W_MULTIPART; continue; }
        {
            size_t i;
            int nz = 0;
            for (i = 0; i < got; i++) nz |= mb[i];
            while (!nz && got == 9) {
                got = read_full(rd, rctx, mb, 9);
                if (got == (size_t)-1) { rc = PLZO_LZOP_E_READ; goto done; }
                for (i = 0; i < got; i++) nz |= mb[i];
            }
            if (nz) warn |= PLZO_LZOP_W_TRAILING;
        }
        break;
    }
    rc = PLZO_LZOP_OK;
done:
    free(ub); free(cb);
    if (members) *members = nmem;
    if (warnings) *warnings = warn;
    return rc;
}

/* ------------------------------------------------------------------ */
/* FILE* wrappers                                                     */

static size_t file_read(void *ctx, void *buf, size_t n)
{
    size_t r = fread(buf, 1, n, (FILE *)ctx);
    if (r < n && ferror((FILE *)ctx)) return (size_t)-1;
    return r;
}

static int file_write(void *ctx, const void *buf, size_t n)
{
    return fwrite(buf, 1, n, (FILE *)ctx) == n ? 0 : -1;
}

int plzo_lzop_compress_file(FILE *in, FILE *out, const plzo_lzop_header *h)
{
    if (!in || !out) return PLZO_LZOP_E_ARG;
    return plzo_lzop_compress(h, file_read, in, file_write, out);
}

int plzo_lzop_decompress_file(FILE *in, FILE *out, unsigned opts,
                              plzo_lzop_header *first, unsigned *members,
                              unsigned *warnings)
{
    if (!in) return PLZO_LZOP_E_ARG;
    return plzo_lzop_decompress(file_read, in, out ? file_write : NULL, out, opts,
                                first, members, warnings);
}
