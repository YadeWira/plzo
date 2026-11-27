/* SPDX-License-Identifier: MIT
 *
 * plzo7z.c - plzo as a 7-Zip codec plugin.
 *
 * Built into build/plzo7z.so (Linux), plzo7z.dll (Windows) together with the
 * whole C library, so the plugin file is also libplzo (every plzo_* and
 * lzo* function is exported as from libplzo.so). Put it in the "Codecs"
 * folder next to 7-Zip (7z.exe on Windows; 7z and 7z.so on Linux) and the
 * method LZO1X is there:
 *
 *     7z a -m0=LZO1X -mx=1 out.7z files/        (-mx: 1 fast ... 9 best)
 *
 * The method ID 03 7F 70 is in the range 7-Zip's DOC/Methods.txt leaves for
 * experimental methods, until LZO gets an ID of its own. The stream inside
 * the archive is plzo's own framing of LZO1X blocks: doc/FORMAT-7Z.md.
 *
 * 7-Zip's interfaces are C++ classes with only virtual methods (a table of
 * function pointers first in the object), so plain C builds them. On 32-bit
 * Windows they and the exports are __stdcall. IUnknown has no virtual
 * destructor here, and GetModuleProp says so (7-Zip on Linux checks it).
 * The structure follows PJA's pja7z.c.
 */
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "plzo_int.h"

#if defined(_WIN32) && !defined(_WIN64)
#define COMCALL __stdcall
#else
#define COMCALL
#endif
#ifdef _WIN32
#define EXPORT __declspec(dllexport)
#else
#define EXPORT __attribute__((visibility("default")))
#endif

typedef int32_t HRESULT;
#define S_OK ((HRESULT)0)
#define S_FALSE ((HRESULT)1)
#define E_NOTIMPL ((HRESULT)0x80004001u)
#define E_NOINTERFACE ((HRESULT)0x80004002u)
#define E_FAIL ((HRESULT)0x80004005u)
#define E_OUTOFMEMORY ((HRESULT)0x8007000Eu)
#define E_INVALIDARG ((HRESULT)0x80070057u)
#define CLASS_E_CLASSNOTAVAILABLE ((HRESULT)0x80040111u)

typedef struct { uint32_t d1; uint16_t d2, d3; uint8_t d4[8]; } guid_t;

enum { VT_EMPTY = 0, VT_I4 = 3, VT_BSTR = 8, VT_BOOL = 11, VT_UI4 = 19, VT_UI8 = 21 };
typedef struct {
  uint16_t vt, r1, r2, r3;
  union { uint64_t u64; uint32_t u32; int32_t i32; int16_t b; void *p; } v;
} propvariant_t;
typedef uint32_t propid_t;   /* PROPID: ULONG, 32 bits in 7-Zip on every platform */

/* ---------- the method ---------- */

#define METHOD_ID 0x037F70u      /* 03 7F 70: LZO1X */
#define METHOD_NAME "LZO1X"

/* stream format (doc/FORMAT-7Z.md) */
#define FMT_VERSION 0
#define BLOCK_LOG_DEFAULT 18     /* 256 KiB, as lzop */
#define BLOCK_LOG_MIN 12
#define BLOCK_LOG_MAX 26
#define LEVEL_DEFAULT 5

/* {23170F69-40C1-278A-0000-00gg00ss0000}: 7-Zip's interface g, s */
static int is_7zip_iid(const guid_t *g, uint8_t group, uint8_t sub) {
  return g->d1 == 0x23170F69u && g->d2 == 0x40C1 && g->d3 == 0x278A && g->d4[0] == 0 && g->d4[1] == 0
         && g->d4[2] == 0 && g->d4[3] == group && g->d4[4] == 0 && g->d4[5] == sub && g->d4[6] == 0
         && g->d4[7] == 0;
}
static int is_iunknown(const guid_t *g) {
  static const uint8_t d4[8] = {0xC0, 0, 0, 0, 0, 0, 0, 0x46};
  return !g->d1 && !g->d2 && !g->d3 && !memcmp(g->d4, d4, 8);
}
enum { G_CODER = 4, S_CODER = 0x05, S_SET_PROPS = 0x20, S_SET_DEC_PROPS = 0x22, S_WRITE_PROPS = 0x23 };
enum { PID_BLOCK_SIZE = 4, PID_LEVEL = 15 };   /* NCoderPropID::kBlockSize, kLevel */

/* ---------- the streams 7-Zip hands in ---------- */

typedef struct instream instream_t;
typedef struct {
  HRESULT (COMCALL *QueryInterface)(instream_t *, const guid_t *, void **);
  uint32_t (COMCALL *AddRef)(instream_t *);
  uint32_t (COMCALL *Release)(instream_t *);
  HRESULT (COMCALL *Read)(instream_t *, void *data, uint32_t size, uint32_t *processed);
} instream_vt;
struct instream { const instream_vt *vt; };

typedef struct outstream outstream_t;
typedef struct {
  HRESULT (COMCALL *QueryInterface)(outstream_t *, const guid_t *, void **);
  uint32_t (COMCALL *AddRef)(outstream_t *);
  uint32_t (COMCALL *Release)(outstream_t *);
  HRESULT (COMCALL *Write)(outstream_t *, const void *data, uint32_t size, uint32_t *processed);
} outstream_vt;
struct outstream { const outstream_vt *vt; };

typedef struct progress progress_t;
typedef struct {
  HRESULT (COMCALL *QueryInterface)(progress_t *, const guid_t *, void **);
  uint32_t (COMCALL *AddRef)(progress_t *);
  uint32_t (COMCALL *Release)(progress_t *);
  HRESULT (COMCALL *SetRatioInfo)(progress_t *, const uint64_t *in_size, const uint64_t *out_size);
} progress_vt;
struct progress { const progress_vt *vt; };

/* reads up to n bytes, fewer only at the end of the stream */
static HRESULT read_full(instream_t *in, uint8_t *p, size_t n, size_t *got) {
  *got = 0;
  while (n) {
    uint32_t ask = n > 0x40000000u ? 0x40000000u : (uint32_t)n, done = 0;
    HRESULT h = in->vt->Read(in, p, ask, &done);
    if (h != S_OK) return h;
    if (!done) break;
    p += done; n -= done; *got += done;
  }
  return S_OK;
}
static HRESULT write_full(outstream_t *out, const uint8_t *p, size_t n) {
  while (n) {
    uint32_t ask = n > 0x40000000u ? 0x40000000u : (uint32_t)n, done = 0;
    HRESULT h = out->vt->Write(out, p, ask, &done);
    if (h != S_OK) return h;
    if (!done) return E_FAIL;
    p += done; n -= done;
  }
  return S_OK;
}
static void put32(uint8_t *p, uint32_t v) {
  p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
static uint32_t get32(const uint8_t *p) {
  return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* ---------- compressing one block: the levels, as lzop's ---------- */

/* worst case of an LZO1X stream of n bytes */
#define LZO1X_BOUND(n) ((n) + (n) / 16 + 64 + 3)

/* level 1: LZO1X-1(15); 2..6: LZO1X-1; 7..9: LZO1X-999 at that level,
   followed by lzo1x_optimize (what lzop -1 ... -9 do) */
static int lzo_compress(const uint8_t *src, size_t n, uint8_t *dst, size_t *dlen, void *wrk, int level) {
  int r;
  if (level <= 1) return plzo_1x_1_compress_bits(src, n, dst, dlen, wrk, 13);
  if (level <= 6) return plzo_1x_1_compress_bits(src, n, dst, dlen, wrk, 14);
  r = plzo_1x_999_compress_level(src, n, dst, dlen, level > 9 ? 9 : level);
  if (r == PLZO_OK && *dlen < n) r = plzo_1x_optimize(dst, *dlen, src, n);
  return r;
}

static int lzo_decompress(const uint8_t *src, size_t n, uint8_t *dst, size_t *dlen) {
#ifdef PLZO_ASM_X64
  int plzo_1x_decode_x64(const uint8_t *src, size_t slen, uint8_t *dst, size_t *dlen);
  return plzo_1x_decode_x64(src, n, dst, dlen);
#else
  return plzo_1x_decode(src, n, dst, dlen, NULL, 0, 1);
#endif
}

/* ---------- the coder ---------- */

typedef struct coder coder_t;
typedef struct {
  HRESULT (COMCALL *QueryInterface)(coder_t *, const guid_t *, void **);
  uint32_t (COMCALL *AddRef)(coder_t *);
  uint32_t (COMCALL *Release)(coder_t *);
  HRESULT (COMCALL *Code)(coder_t *, instream_t *, outstream_t *, const uint64_t *in_size,
                          const uint64_t *out_size, progress_t *);
} coder_vt;
/* the second interfaces: ICompressSetCoderProperties (encoder) or
   ICompressSetDecoderProperties2 (decoder), and ICompressWriteCoderProperties */
typedef struct {
  HRESULT (COMCALL *QueryInterface)(void *, const guid_t *, void **);
  uint32_t (COMCALL *AddRef)(void *);
  uint32_t (COMCALL *Release)(void *);
  HRESULT (COMCALL *SetCoderProperties)(void *, const propid_t *ids, const propvariant_t *props, uint32_t n);
} set_props_vt;
typedef struct {
  HRESULT (COMCALL *QueryInterface)(void *, const guid_t *, void **);
  uint32_t (COMCALL *AddRef)(void *);
  uint32_t (COMCALL *Release)(void *);
  HRESULT (COMCALL *SetDecoderProperties2)(void *, const uint8_t *data, uint32_t size);
} set_dec_props_vt;
typedef struct {
  HRESULT (COMCALL *QueryInterface)(void *, const guid_t *, void **);
  uint32_t (COMCALL *AddRef)(void *);
  uint32_t (COMCALL *Release)(void *);
  HRESULT (COMCALL *WriteCoderProperties)(void *, outstream_t *out);
} write_props_vt;

struct coder {
  const coder_vt *vt;
  const void *props_vt;               /* set_props_vt or set_dec_props_vt, at &c->props_vt */
  const write_props_vt *write_vt;     /* encoder only, at &c->write_vt */
  int32_t refs;
  int encode;
  int level;                          /* encoder: 1..9 */
  int block_log;                      /* encoder: chosen; decoder: from the properties */
  int props_ok;                       /* decoder: properties seen and valid */
};

static coder_t *from_props(void *p) { return (coder_t *)((char *)p - offsetof(coder_t, props_vt)); }
static coder_t *from_write(void *p) { return (coder_t *)((char *)p - offsetof(coder_t, write_vt)); }

static HRESULT COMCALL c_query(coder_t *c, const guid_t *iid, void **out);
/* a plain count, as 7-Zip's own coders keep it: a coder is used by one thread at a time */
static uint32_t COMCALL c_addref(coder_t *c) { return (uint32_t)++c->refs; }
static uint32_t COMCALL c_release(coder_t *c) {
  int32_t n = --c->refs;
  if (!n) free(c);
  return (uint32_t)n;
}

static HRESULT report(progress_t *pr, uint64_t in, uint64_t out) {
  return pr ? pr->vt->SetRatioInfo(pr, &in, &out) : S_OK;
}

static HRESULT encode(coder_t *c, instream_t *in, outstream_t *out, progress_t *pr) {
  size_t bs = (size_t)1 << c->block_log, got;
  uint8_t *buf = malloc(bs), *cbuf = malloc(8 + LZO1X_BOUND(bs));
  void *wrk = malloc((size_t)2 << 14);    /* LZO1X-1: 2^14 16-bit entries */
  uint64_t tin = 0, tout = 0;
  HRESULT h = S_OK;
  if (!buf || !cbuf || !wrk) { h = E_OUTOFMEMORY; goto done; }
  for (;;) {
    h = read_full(in, buf, bs, &got);
    if (h != S_OK) goto done;
    if (!got) break;
    size_t clen = LZO1X_BOUND(got);
    int r = lzo_compress(buf, got, cbuf + 8, &clen, wrk, c->level);
    if (r == PLZO_E_OUT_OF_MEMORY) { h = E_OUTOFMEMORY; goto done; }
    if (r != PLZO_OK) { h = E_FAIL; goto done; }
    put32(cbuf, (uint32_t)got);
    if (clen >= got) { clen = got; memcpy(cbuf + 8, buf, got); }   /* stored */
    put32(cbuf + 4, (uint32_t)clen);
    h = write_full(out, cbuf, 8 + clen);
    if (h != S_OK) goto done;
    tin += got; tout += 8 + clen;
    h = report(pr, tin, tout);
    if (h != S_OK) goto done;
    if (got < bs) break;
  }
  put32(cbuf, 0);    /* the end */
  h = write_full(out, cbuf, 4);
done:
  free(buf); free(cbuf); free(wrk);
  return h;
}

static HRESULT decode(coder_t *c, instream_t *in, outstream_t *out, const uint64_t *out_size,
                      progress_t *pr) {
  if (!c->props_ok) return E_NOTIMPL;    /* a later format version: "Unsupported Method" */
  size_t bs = (size_t)1 << c->block_log, got;
  uint8_t hdr[8], *buf = malloc(bs), *cbuf = malloc(bs);
  uint64_t tin = 0, tout = 0;
  HRESULT h = S_OK;
  if (!buf || !cbuf) { h = E_OUTOFMEMORY; goto done; }
  for (;;) {
    h = read_full(in, hdr, 4, &got);
    if (h != S_OK) goto done;
    if (got != 4) { h = S_FALSE; goto done; }    /* cut short */
    uint32_t ulen = get32(hdr);
    if (!ulen) break;
    h = read_full(in, hdr + 4, 4, &got);
    if (h != S_OK) goto done;
    if (got != 4) { h = S_FALSE; goto done; }
    uint32_t clen = get32(hdr + 4);
    if (ulen > bs || clen > ulen) { h = S_FALSE; goto done; }
    if (out_size && tout + ulen > *out_size) { h = S_FALSE; goto done; }
    h = read_full(in, cbuf, clen, &got);
    if (h != S_OK) goto done;
    if (got != clen) { h = S_FALSE; goto done; }
    const uint8_t *data = cbuf;
    if (clen < ulen) {
      size_t dlen = ulen;
      if (lzo_decompress(cbuf, clen, buf, &dlen) != PLZO_OK || dlen != ulen) { h = S_FALSE; goto done; }
      data = buf;
    }
    h = write_full(out, data, ulen);
    if (h != S_OK) goto done;
    tin += 8 + clen; tout += ulen;
    h = report(pr, tin, tout);
    if (h != S_OK) goto done;
  }
  if (out_size && tout != *out_size) h = S_FALSE;
done:
  free(buf); free(cbuf);
  return h;
}

static HRESULT COMCALL c_code(coder_t *c, instream_t *in, outstream_t *out, const uint64_t *in_size,
                              const uint64_t *out_size, progress_t *progress) {
  (void)in_size;
  if (!in || !out) return E_INVALIDARG;
  return c->encode ? encode(c, in, out, progress) : decode(c, in, out, out_size, progress);
}

/* -mx (kLevel) and -m0=LZO1X:c=<size> (kBlockSize); the rest 7-Zip passes to
   every coder (threads, expected size...) is not for LZO and is ignored */
static int prop_u64(const propvariant_t *v, uint64_t *x) {
  if (v->vt == VT_UI4) { *x = v->v.u32; return 1; }
  if (v->vt == VT_UI8) { *x = v->v.u64; return 1; }
  if (v->vt == VT_I4 && v->v.i32 >= 0) { *x = (uint64_t)v->v.i32; return 1; }
  return 0;
}
static HRESULT COMCALL p_set(void *p, const propid_t *ids, const propvariant_t *props, uint32_t n) {
  coder_t *c = from_props(p);
  for (uint32_t i = 0; i < n; i++) {
    uint64_t x;
    if (ids[i] == PID_LEVEL) {
      if (!prop_u64(&props[i], &x) || x > 9) return E_INVALIDARG;
      c->level = x == 0 ? 1 : (int)x;
    } else if (ids[i] == PID_BLOCK_SIZE) {
      if (!prop_u64(&props[i], &x)) return E_INVALIDARG;
      int lg = BLOCK_LOG_MIN;    /* the next power of two, within the limits */
      while (lg < BLOCK_LOG_MAX && ((uint64_t)1 << lg) < x) lg++;
      c->block_log = lg;
    }
  }
  return S_OK;
}
static HRESULT COMCALL p_set_dec(void *p, const uint8_t *data, uint32_t size) {
  coder_t *c = from_props(p);
  c->props_ok = 0;
  if (size < 2 || !data) return E_NOTIMPL;
  if (data[0] != FMT_VERSION || data[1] < BLOCK_LOG_MIN || data[1] > BLOCK_LOG_MAX) return E_NOTIMPL;
  c->block_log = data[1];
  c->props_ok = 1;
  return S_OK;
}
static HRESULT COMCALL w_write(void *p, outstream_t *out) {
  coder_t *c = from_write(p);
  uint8_t props[2] = {FMT_VERSION, (uint8_t)c->block_log};
  return write_full(out, props, 2);
}
static HRESULT COMCALL p_query(void *p, const guid_t *iid, void **out) { return c_query(from_props(p), iid, out); }
static uint32_t COMCALL p_addref(void *p) { return c_addref(from_props(p)); }
static uint32_t COMCALL p_release(void *p) { return c_release(from_props(p)); }
static HRESULT COMCALL w_query(void *p, const guid_t *iid, void **out) { return c_query(from_write(p), iid, out); }
static uint32_t COMCALL w_addref(void *p) { return c_addref(from_write(p)); }
static uint32_t COMCALL w_release(void *p) { return c_release(from_write(p)); }

static const coder_vt CODER_VT = {c_query, c_addref, c_release, c_code};
static const set_props_vt SET_PROPS_VT = {p_query, p_addref, p_release, p_set};
static const set_dec_props_vt SET_DEC_PROPS_VT = {p_query, p_addref, p_release, p_set_dec};
static const write_props_vt WRITE_PROPS_VT = {w_query, w_addref, w_release, w_write};

static HRESULT COMCALL c_query(coder_t *c, const guid_t *iid, void **out) {
  if (!out) return E_INVALIDARG;
  *out = 0;
  if (!iid) return E_INVALIDARG;
  if (is_iunknown(iid) || is_7zip_iid(iid, G_CODER, S_CODER)) *out = c;
  else if (is_7zip_iid(iid, G_CODER, c->encode ? S_SET_PROPS : S_SET_DEC_PROPS)) *out = &c->props_vt;
  else if (c->encode && is_7zip_iid(iid, G_CODER, S_WRITE_PROPS)) *out = &c->write_vt;
  else return E_NOINTERFACE;
  c_addref(c);
  return S_OK;
}

static HRESULT new_coder(uint32_t index, int encode, const guid_t *iid, void **out) {
  if (!out) return E_INVALIDARG;
  *out = 0;
  if (index != 0) return CLASS_E_CLASSNOTAVAILABLE;
  coder_t *c = calloc(1, sizeof *c);
  if (!c) return E_OUTOFMEMORY;
  c->vt = &CODER_VT;
  c->props_vt = encode ? (const void *)&SET_PROPS_VT : (const void *)&SET_DEC_PROPS_VT;
  c->write_vt = &WRITE_PROPS_VT;
  c->refs = 1; c->encode = encode;
  c->level = LEVEL_DEFAULT; c->block_log = BLOCK_LOG_DEFAULT;
  HRESULT r = c_query(c, iid, out);
  c_release(c);
  return r;
}

/* ---------- the exports ---------- */

/* a BSTR the way this platform's 7-Zip frees it: Windows' SysAllocStringByteLen;
   elsewhere 7-Zip's own (CPP/Common/MyWindows.cpp): from malloc, a 32-bit byte
   count, the bytes, and a zero wchar */
#ifdef _WIN32
__declspec(dllimport) void *__stdcall SysAllocStringByteLen(const char *s, unsigned len);
static void *make_bstr(const void *bytes, uint32_t len) { return SysAllocStringByteLen(bytes, len); }
#else
static void *make_bstr(const void *bytes, uint32_t len) {
  uint8_t *p = malloc((size_t)len + 4 + sizeof(wchar_t));
  if (!p) return 0;
  memcpy(p, &len, 4);
  if (len) memcpy(p + 4, bytes, len);
  memset(p + 4 + len, 0, sizeof(wchar_t));
  return p + 4;
}
#endif
static void set_bstr(propvariant_t *v, const void *bytes, uint32_t len) {
  void *b = make_bstr(bytes, len);
  if (b) { v->vt = VT_BSTR; v->v.p = b; }
}
static void class_id(uint16_t data3, guid_t *g) {
  g->d1 = 0x23170F69u; g->d2 = 0x40C1; g->d3 = data3;
  for (int k = 0; k < 8; k++) g->d4[k] = (uint8_t)((uint64_t)METHOD_ID >> (8 * k));
}

enum { P_ID, P_NAME, P_DECODER, P_ENCODER, P_PACK_STREAMS, P_UNPACK_STREAMS, P_DESCRIPTION,
       P_DECODER_ASSIGNED, P_ENCODER_ASSIGNED, P_DIGEST_SIZE, P_IS_FILTER };

EXPORT HRESULT COMCALL GetNumberOfMethods(uint32_t *n) {
  if (!n) return E_INVALIDARG;
  *n = 1;
  return S_OK;
}

EXPORT HRESULT COMCALL GetMethodProperty(uint32_t index, propid_t prop, propvariant_t *v) {
  if (!v || index != 0) return E_INVALIDARG;
  v->vt = VT_EMPTY;
  guid_t g;
  switch (prop) {
    case P_ID: v->vt = VT_UI8; v->v.u64 = METHOD_ID; break;
    case P_NAME: {
      static const char name[] = METHOD_NAME;
      wchar_t w[sizeof name];
      for (unsigned k = 0; k < sizeof name; k++) w[k] = (wchar_t)name[k];
      set_bstr(v, w, (uint32_t)(sizeof w[0] * (sizeof name - 1)));
      break;
    }
    case P_DECODER: class_id(0x2790, &g); set_bstr(v, &g, sizeof g); break;
    case P_ENCODER: class_id(0x2791, &g); set_bstr(v, &g, sizeof g); break;
    case P_DECODER_ASSIGNED: case P_ENCODER_ASSIGNED: v->vt = VT_BOOL; v->v.b = -1; break;
    case P_IS_FILTER: v->vt = VT_BOOL; v->v.b = 0; break;
    default: break;
  }
  return S_OK;
}

EXPORT HRESULT COMCALL CreateDecoder(uint32_t index, const guid_t *iid, void **out) {
  return new_coder(index, 0, iid, out);
}
EXPORT HRESULT COMCALL CreateEncoder(uint32_t index, const guid_t *iid, void **out) {
  return new_coder(index, 1, iid, out);
}
EXPORT HRESULT COMCALL CreateObject(const guid_t *clsid, const guid_t *iid, void **out) {
  if (out) *out = 0;
  if (!clsid) return E_INVALIDARG;
  guid_t d, e;
  class_id(0x2790, &d); class_id(0x2791, &e);
  if (!memcmp(clsid, &d, sizeof d)) return new_coder(0, 0, iid, out);
  if (!memcmp(clsid, &e, sizeof e)) return new_coder(0, 1, iid, out);
  return CLASS_E_CLASSNOTAVAILABLE;
}

enum { M_INTERFACE_TYPE = 0, M_VERSION = 1 };
EXPORT HRESULT COMCALL GetModuleProp(propid_t prop, propvariant_t *v) {
  if (!v) return E_INVALIDARG;
  v->vt = VT_EMPTY;
  if (prop == M_INTERFACE_TYPE) { v->vt = VT_UI4; v->v.u32 = 0; }   /* no virtual destructor */
  else if (prop == M_VERSION) { v->vt = VT_UI4; v->v.u32 = 1; }     /* plugin 0.1 */
  return S_OK;
}
