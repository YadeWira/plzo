/* SPDX-License-Identifier: MIT
 * The 7-Zip plugin (c/plzo7z.c) driven as 7-Zip drives it, without 7-Zip:
 * in-memory streams, CreateEncoder / CreateDecoder, the coder properties.
 * Round trip of every file at levels 1, 5 and 9 (and small block sizes),
 * then damaged and cut streams and damaged properties: the decoder must
 * return S_OK, S_FALSE (data error) or E_NOTIMPL, never crash.
 *
 *   cc -O1 -g -fsanitize=address,undefined -Ic tests/test_7z.c c/plzo7z.c <lib .c files> -o test_7z
 *   ./test_7z [-fuzz N] file...      (make test-7z does this)
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef int32_t HRESULT;
typedef struct { uint32_t d1; uint16_t d2, d3; uint8_t d4[8]; } guid_t;
typedef struct { uint16_t vt, r1, r2, r3; union { uint64_t u64; uint32_t u32; void *p; } v; } pv_t;
HRESULT GetNumberOfMethods(uint32_t *n);
HRESULT GetMethodProperty(uint32_t index, uint32_t prop, pv_t *v);
HRESULT CreateDecoder(uint32_t index, const guid_t *iid, void **out);
HRESULT CreateEncoder(uint32_t index, const guid_t *iid, void **out);
HRESULT CreateObject(const guid_t *clsid, const guid_t *iid, void **out);

/* ---- in-memory streams ---- */
typedef struct { const void *vt; const uint8_t *p; size_t n, pos; uint32_t chunk; } ins_t;
typedef struct { const void *vt; uint8_t *p; size_t n, cap; } outs_t;
typedef HRESULT (*qi_fn)(void *, const guid_t *, void **);
typedef uint32_t (*ref_fn)(void *);
static HRESULT s_qi(void *s, const guid_t *g, void **o) { (void)s; (void)g; *o = 0; return (HRESULT)0x80004002u; }
static uint32_t s_ref(void *s) { (void)s; return 1; }
static HRESULT in_read(ins_t *s, void *d, uint32_t size, uint32_t *got) {
  size_t k = s->n - s->pos;
  if (k > size) k = size;
  if (s->chunk && k > s->chunk) k = s->chunk;   /* short reads, as a pipe gives */
  memcpy(d, s->p + s->pos, k); s->pos += k;
  if (got) *got = (uint32_t)k;
  return 0;
}
static HRESULT out_write(outs_t *s, const void *d, uint32_t size, uint32_t *done) {
  if (s->n + size > s->cap) {
    size_t c = s->cap ? s->cap : 4096;
    while (c < s->n + size) c *= 2;
    s->p = realloc(s->p, c); s->cap = c;
    if (!s->p) { fprintf(stderr, "out of memory\n"); exit(2); }
  }
  memcpy(s->p + s->n, d, size); s->n += size;
  if (done) *done = size;
  return 0;
}
static const struct { qi_fn q; ref_fn a, r; void *f; } IN_VT = {(qi_fn)s_qi, (ref_fn)s_ref, (ref_fn)s_ref, (void *)in_read},
                                                        OUT_VT = {(qi_fn)s_qi, (ref_fn)s_ref, (ref_fn)s_ref, (void *)out_write};

/* ---- the coder's interfaces ---- */
typedef struct { void *q; uint32_t (*addref)(void *); uint32_t (*release)(void *); void *m; } vt_t;
typedef HRESULT (*code_fn)(void *, void *, void *, const uint64_t *, const uint64_t *, void *);
typedef HRESULT (*setp_fn)(void *, const uint32_t *, const pv_t *, uint32_t);
typedef HRESULT (*setd_fn)(void *, const uint8_t *, uint32_t);
typedef HRESULT (*wp_fn)(void *, void *);
static guid_t iid(uint8_t sub) { guid_t g = {0x23170F69u, 0x40C1, 0x278A, {0, 0, 0, 4, 0, sub, 0, 0}}; return g; }
static void *query(void *obj, uint8_t sub) {
  void *o = 0; guid_t g = iid(sub);
  HRESULT h = ((qi_fn)(*(vt_t **)obj)->q)(obj, &g, &o);
  return h ? 0 : o;
}
static void release(void *obj) { (*(vt_t **)obj)->release(obj); }
static void *method(void *obj) { return (*(vt_t **)obj)->m; }

static long fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; fprintf(stderr, "FAIL: " __VA_ARGS__); fputc('\n', stderr); } } while (0)

/* encodes; *props gets the coder properties */
static HRESULT encode(const uint8_t *d, size_t n, int level, uint32_t block, outs_t *o, uint8_t props[16], size_t *np) {
  guid_t g = iid(5); void *c = 0;
  if (CreateEncoder(0, &g, &c)) return -1;
  void *sp = query(c, 0x20), *wp = query(c, 0x23);
  uint32_t ids[2] = {15, 4}; pv_t v[2];
  memset(v, 0, sizeof v); v[0].vt = 19; v[0].v.u32 = (uint32_t)level; v[1].vt = 19; v[1].v.u32 = block;
  HRESULT h = ((setp_fn)method(sp))(sp, ids, v, block ? 2 : 1);
  if (!h) {
    outs_t po = {&OUT_VT, 0, 0, 0};
    h = ((wp_fn)method(wp))(wp, &po);
    *np = po.n; if (po.n <= 16) memcpy(props, po.p, po.n);
    free(po.p);
  }
  ins_t in = {&IN_VT, d, n, 0, 7777};
  if (!h) h = ((code_fn)method(c))(c, &in, o, 0, 0, 0);
  release(sp); release(wp); release(c);
  return h;
}
static HRESULT decode(const uint8_t *s, size_t n, const uint8_t *props, size_t np, const uint64_t *size, outs_t *o) {
  guid_t g = iid(5); void *c = 0;
  if (CreateDecoder(0, &g, &c)) return -1;
  void *dp = query(c, 0x22);
  HRESULT h = ((setd_fn)method(dp))(dp, props, (uint32_t)np);
  ins_t in = {&IN_VT, s, n, 0, 0};
  if (!h) h = ((code_fn)method(c))(c, &in, o, 0, size, 0);
  release(dp); release(c);
  return h;
}

static uint64_t rng = 88172645463325252ull;
static uint64_t rnd(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return rng; }

int main(int argc, char **argv) {
  long files = 0, trips = 0, damaged = 0, nfuzz = 200;
  int a = 1;
  if (a + 1 < argc && !strcmp(argv[a], "-fuzz")) { nfuzz = atol(argv[a + 1]); a += 2; }
  /* the method as 7-Zip sees it */
  uint32_t nm = 0; pv_t v;
  CHECK(!GetNumberOfMethods(&nm) && nm == 1, "GetNumberOfMethods");
  memset(&v, 0, sizeof v);
  CHECK(!GetMethodProperty(0, 0, &v) && v.vt == 21 && v.v.u64 == 0x037F70, "method ID");
  { guid_t cls = {0x23170F69u, 0x40C1, 0x2791, {0x70, 0x7F, 0x03, 0, 0, 0, 0, 0}}, g = iid(5); void *c = 0;
    CHECK(!CreateObject(&cls, &g, &c) && c, "CreateObject (encoder)"); if (c) release(c);
    cls.d4[0] = 0x71; c = 0;
    CHECK(CreateObject(&cls, &g, &c) && !c, "CreateObject (another ID)"); }

  for (; a < argc; a++) {
    FILE *f = fopen(argv[a], "rb");
    if (!f) { perror(argv[a]); return 2; }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *d = malloc(n ? n : 1);
    if (fread(d, 1, n, f) != (size_t)n) { perror(argv[a]); return 2; }
    fclose(f);
    files++;
    static const struct { int level; uint32_t block; } runs[] = {{1, 0}, {5, 0}, {9, 0}, {5, 4096}};
    outs_t keep = {&OUT_VT, 0, 0, 0}; uint8_t kprops[16]; size_t knp = 0;
    for (unsigned r = 0; r < sizeof runs / sizeof runs[0]; r++) {
      outs_t enc = {&OUT_VT, 0, 0, 0}, dec = {&OUT_VT, 0, 0, 0};
      uint8_t props[16]; size_t np = 0; uint64_t size = (uint64_t)n;
      HRESULT h = encode(d, n, runs[r].level, runs[r].block, &enc, props, &np);
      CHECK(!h && np == 2, "%s: encode level %d: %08x", argv[a], runs[r].level, (unsigned)h);
      h = decode(enc.p, enc.n, props, np, &size, &dec);
      CHECK(!h && dec.n == (size_t)n && (!n || !memcmp(dec.p, d, n)), "%s: round trip level %d: %08x", argv[a],
            runs[r].level, (unsigned)h);
      trips++;
      free(dec.p);
      if (r == 3) { keep = enc; memcpy(kprops, props, np); knp = np; } else free(enc.p);
    }
    /* damage: flipped bits, overwritten bytes, cut streams, other properties */
    for (long k = 0; k < nfuzz && keep.n; k++) {
      uint8_t *s = malloc(keep.n), props[2] = {kprops[0], kprops[1]};
      size_t len = keep.n;
      memcpy(s, keep.p, len);
      switch (rnd() % 5) {
        case 0: s[rnd() % len] ^= (uint8_t)(1u << (rnd() % 8)); break;
        case 1: for (int j = 0, m = 1 + rnd() % 8; j < m; j++) s[rnd() % len] = (uint8_t)rnd(); break;
        case 2: len = rnd() % len; break;
        case 3: s[rnd() % (len < 16 ? len : 16)] = (uint8_t)rnd(); break;   /* the first block's header */
        case 4: props[rnd() % 2] = (uint8_t)rnd(); break;
      }
      outs_t dec = {&OUT_VT, 0, 0, 0};
      uint64_t size = (uint64_t)n;
      HRESULT h = decode(s, len, props, knp, rnd() % 2 ? &size : 0, &dec);
      CHECK(h == 0 || h == 1 || h == (HRESULT)0x80004001u, "%s: damaged stream %ld: %08x", argv[a], k, (unsigned)h);
      damaged++;
      free(dec.p); free(s);
    }
    free(keep.p); free(d);
  }
  printf("7z plugin: %ld files, %ld round trips, %ld damaged streams, %ld failures\n", files, trips, damaged, fails);
  return fails ? 1 : 0;
}
