/* plzo - LZO1X stream post-pass ("optimize") as applied by lzop after
 * LZO1X-999 compression, and the same pass on LZO1Y (lzo1y_optimize; only
 * M2's length field differs, same rules, byte-exact the same way).
 * Written from black-box observation only (see doc/PROVENANCE.md and
 * doc/FORMAT-LZOP.md section 9): the rules below were inferred by diffing
 * streams before and after the reference pass and then verified to be
 * byte-identical on the whole test corpus.
 * SPDX-License-Identifier: MIT
 *
 * The pass never changes the stream length. It replaces some short matches by
 * the literal bytes they produce whenever that costs exactly as many bytes as
 * the match did, so the decoder executes fewer, longer literal copies:
 *
 *   prev = literal run of p bytes (not the very first run of the stream),
 *   next = literal run of q bytes (q = 0: the next item is a match)
 *     M1 (2-byte match after 1..3 literals):  q >= 4 and p+2+q <= 18
 *                                             or p == 1 and q == 0
 *     M3/M4 of length 3 after 1..3 literals:  q >= 4 and p+3+q <= 18
 *     M2 of length 3 after >= 4 literals:     q >= 4 and p+3+q <= 18
 *   prev = a match (no literals in between)
 *     M3/M4 of length 3:                      q == 0, or q >= 4 and 3+q <= 18
 * Items are visited left to right; a merged literal run is the "prev" of the
 * next match.
 */
#include <stdlib.h>
#include "plzo_int.h"

enum { K_LIT, K_M1, K_M1L, K_M2, K_M3, K_M4 };

typedef struct {
    uint8_t kind;
    uint8_t lowidx;     /* byte of the encoding holding the 2 literal bits */
    uint8_t rawlen;     /* encoded length (matches) */
    size_t len;         /* match length or literal count */
    size_t pos;         /* output position */
    size_t raw;         /* offset of the encoding in the stream (matches) */
} item_t;

static int readlen(const uint8_t *c, size_t clen, size_t *ip, size_t base, size_t *out)
{
    size_t z = 0;
    while (*ip < clen && c[*ip] == 0) { (*ip)++; z++; }
    if (*ip >= clen) return -1;
    *out = base + 255 * z + c[(*ip)++];
    return 0;
}

static size_t push_lit(item_t *it, size_t n, size_t pos, size_t len)
{
    if (n && it[n - 1].kind == K_LIT) { it[n - 1].len += len; return n; }
    memset(&it[n], 0, sizeof it[n]);
    it[n].kind = K_LIT; it[n].pos = pos; it[n].len = len;
    return n + 1;
}

static uint8_t *put_run_hdr(uint8_t *o, size_t n)
{
    if (n <= 18) { *o++ = (uint8_t)(n - 3); return o; }
    n -= 18; *o++ = 0;
    while (n > 255) { *o++ = 0; n -= 255; }
    *o++ = (uint8_t)n;
    return o;
}

/* y: 0 for LZO1X, 1 for LZO1Y (only M2's length field differs) */
static int optimize(int y, uint8_t *c, size_t clen, const uint8_t *orig, size_t olen)
{
    item_t *it, *ot;
    size_t n = 0, m = 0, ip = 0, op = 0, eos = 0, i, k;
    unsigned state = 0;
    uint8_t *tmp, *o;
    int found_eos = 0, rc = PLZO_E_ERROR;

    if (clen < 3) return PLZO_OK;
    it = malloc(sizeof *it * (clen + 1));
    ot = malloc(sizeof *ot * (clen + 1));
    tmp = malloc(clen + 16);
    if (!it || !ot || !tmp) { rc = PLZO_E_OUT_OF_MEMORY; goto done; }

    /* ---- parse ---- */
    if (c[0] > 17) {
        size_t t = c[0] - 17u;
        n = push_lit(it, n, 0, t); ip = 1 + t; op = t; state = t < 4 ? (unsigned)t : 4;
    }
    while (ip < clen) {
        size_t st = ip, len, lits, t = c[ip++];
        uint8_t kind, lowidx;
        if (t < 16 && state == 0) {
            size_t r = t;
            if (t == 0 && readlen(c, clen, &ip, 15, &r)) goto done;
            r += 3;
            n = push_lit(it, n, op, r); ip += r; op += r; state = 4;
            continue;
        }
        if (t < 16) {
            ip++; lowidx = 0;
            if (state == 4) { kind = K_M1L; len = 3; } else { kind = K_M1; len = 2; }
        } else if (t >= 64) {
            ip++; lowidx = 0; kind = K_M2; len = y ? (t >> 4) - 1 : (t >> 5) + 1;
        } else if (t >= 32) {
            len = t & 31; kind = K_M3;
            if (len == 0 && readlen(c, clen, &ip, 31, &len)) goto done;
            lowidx = (uint8_t)(ip - st); ip += 2; len += 2;
        } else {
            size_t off;
            len = t & 7; kind = K_M4;
            if (len == 0 && readlen(c, clen, &ip, 7, &len)) goto done;
            if (ip + 2 > clen) goto done;
            off = ((t & 8) << 11) + ((c[ip] | (size_t)c[ip + 1] << 8) >> 2);
            lowidx = (uint8_t)(ip - st); ip += 2;
            if (off == 0) { eos = st; found_eos = 1; break; }
            len += 2;
        }
        if (ip > clen || ip - st > 255) goto done;
        memset(&it[n], 0, sizeof it[n]);
        it[n].kind = kind; it[n].lowidx = lowidx; it[n].rawlen = (uint8_t)(ip - st);
        it[n].len = len; it[n].pos = op; it[n].raw = st;
        n++; op += len;
        lits = c[st + lowidx] & 3;
        if (lits) { n = push_lit(it, n, op, lits); ip += lits; op += lits; }
        state = (unsigned)lits;
    }
    if (!found_eos || op != olen) goto done;

    /* ---- rewrite ---- */
    for (i = 0; i < n; ) {
        item_t *cur = &it[i];
        size_t q;
        if (cur->kind == K_LIT) { m = push_lit(ot, m, cur->pos, cur->len); i++; continue; }
        q = (i + 1 < n && it[i + 1].kind == K_LIT) ? it[i + 1].len : 0;
        if (m && ot[m - 1].kind != K_LIT) {
            if ((cur->kind == K_M3 || cur->kind == K_M4) && cur->len == 3) {
                if (q == 0) { m = push_lit(ot, m, cur->pos, 3); i++; continue; }
                if (q >= 4 && 3 + q <= 18) { m = push_lit(ot, m, cur->pos, 3 + q); i += 2; continue; }
            }
        } else if (m > 1) {
            size_t p = ot[m - 1].len;
            int doit = 0;
            if (cur->kind == K_M1)
                doit = (p >= 1 && p <= 3 && q >= 4 && p + 2 + q <= 18) || (p == 1 && q == 0);
            else if ((cur->kind == K_M3 || cur->kind == K_M4) && cur->len == 3)
                doit = p >= 1 && p <= 3 && q >= 4 && p + 3 + q <= 18;
            else if (cur->kind == K_M2 && cur->len == 3)
                doit = p >= 4 && q >= 4 && p + 3 + q <= 18;
            if (doit) { ot[m - 1].len += cur->len + q; i += q ? 2 : 1; continue; }
        }
        ot[m++] = *cur; i++;
    }

    /* ---- encode ---- */
    o = tmp;
    {
        size_t lastlow = 0;
        for (k = 0; k < m; k++) {
            item_t *x = &ot[k];
            if (x->kind == K_LIT) {
                if (k == 0 && x->len <= 238) *o++ = (uint8_t)(17 + x->len);
                else if (k > 0 && x->len <= 3) tmp[lastlow] |= (uint8_t)x->len;
                else o = put_run_hdr(o, x->len);
                if ((size_t)(o - tmp) + x->len > clen) goto done;
                memcpy(o, orig + x->pos, x->len); o += x->len;
            } else {
                if ((size_t)(o - tmp) + x->rawlen > clen) goto done;
                memcpy(o, c + x->raw, x->rawlen);
                lastlow = (size_t)(o - tmp) + x->lowidx;
                tmp[lastlow] &= (uint8_t)~3u;
                o += x->rawlen;
            }
        }
    }
    if ((size_t)(o - tmp) + (clen - eos) != clen) goto done;
    memcpy(o, c + eos, clen - eos);
    memcpy(c, tmp, clen);
    rc = PLZO_OK;
done:
    free(it); free(ot); free(tmp);
    return rc;
}

int plzo_1x_optimize(uint8_t *c, size_t clen, const uint8_t *orig, size_t olen)
{ return optimize(0, c, clen, orig, olen); }

int plzo_1y_optimize(uint8_t *c, size_t clen, const uint8_t *orig, size_t olen)
{ return optimize(1, c, clen, orig, olen); }
