#!/usr/bin/env python3
"""gen.py - builds c/plzo_cm.c (lzocm's 5 levels as a C library) from src/L1.c..L5.c.

    python3 tools/cm/gen.py            writes c/plzo_cm.c from src/L*.c and src/tabN.h
    python3 tools/cm/gen.py check      regenerates in memory, compares with c/plzo_cm.c
                                       and recomputes the tables (src/tabN.h): exit 1 on a difference
    python3 tools/cm/gen.py tables     recomputes src/tabN.h (needs gcc and libm; see README.md)

The output depends only on the files in tools/cm/ (no time, no host path, no
environment): gen.py is deterministic. Only "gen.py tables" runs a C compiler
(gcc, -O0, then the level's own init code with libm's exp/log); the tables
are committed, so plzo_cm.c never depends on libm.

How the levels are merged (as in lzocm's merged program, from which this
comes): each level's code stays as it is, in its own section. C has no
namespaces, so every file-scope name a level declares (functions, variables,
typedefs, tags, enum constants; taken from clang's AST) is renamed by a
"#define name lN_name" block before the section and "#undef"d after it, and
every macro the section defines is #undef'd at its end. Each level is
emitted twice: an encoder copy (LZ_ENC 1: the decoder's branches are
constant-folded away) and a decoder copy. A level's read-only tables
(src/tabN.h) are emitted once, before its two copies, renamed lN_t_*.

Small, deliberate changes to the level code made here (same coded bytes):
 - the coders' final flush writes fewer bytes (same decoding):
   L2..L5 (carry-less coder): one byte, ceil(x1 / 2^24), instead of 4;
   L1 (LZMA rc): low rounded up to a multiple of 2^24, so the last 3 bytes are
   0 and are dropped (the decoder reads 0 past the end); LZMA's first byte,
   always 0, is not stored either.
 - c->dec, s->ac.dec, io->dec become LZDEC(...) (constant 0 in encoder copies).
Everything else that differs from lzocm's sources (memory-to-memory streams,
errors unwound to the API call, tables as constants, portable fallbacks of
the AVX2 code) is in src/L*.c itself.
"""
import json, os, re, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
OUT = os.path.join(ROOT, "c", "plzo_cm.c")
# what clang sees before a level's code (the AST pass only; plzo_cm.c includes its own)
AST_INCLUDES = ["stddef.h", "stdint.h", "stdlib.h", "string.h", "immintrin.h"]
SENT = "lzocm_sentinel_"

def read(p):
    with open(p, encoding="utf-8") as f:
        return f.read()

def strip_includes(txt):
    return re.sub(r'(?m)^[ \t]*#[ \t]*include[ \t]*<[^>]*>[ \t]*$', '', txt)

def inline_tab(lv, txt):
    """the level's '#include "tabN.h"' replaced by the file's text"""
    inc = '#include "tab%d.h"' % lv
    assert txt.count(inc) == 1, (lv, inc)
    return txt.replace(inc, read(os.path.join(HERE, "src", "tab%d.h" % lv)))

def cut_main(txt):
    i = txt.find("\n/* ---- standalone program")
    assert i >= 0, "no standalone-program marker"
    return txt[:i + 1]

def ast_decls(code, prelude):
    """top-level decls after the sentinel: list of (kind, name, span, const) with offsets in code"""
    pre = "".join("#include <%s>\n" % h for h in AST_INCLUDES) + prelude + "#define LZDEC(x) (x)\nstatic int %s;\n" % SENT
    full = pre + code
    fd, tmp = tempfile.mkstemp(suffix=".c")
    with os.fdopen(fd, "w") as f:
        f.write(full)
    try:
        out = subprocess.run(["clang", "-fsyntax-only", "-march=haswell", "-w", "-Xclang", "-ast-dump=json", tmp],
                             capture_output=True, text=True)
    finally:
        os.unlink(tmp)
    if out.returncode != 0:
        sys.stderr.write(out.stderr[:4000]); raise SystemExit("clang failed")
    inner = json.loads(out.stdout)["inner"]
    k = next(i for i, d in enumerate(inner) if d.get("name") == SENT)
    res = []
    off0 = len(pre)
    for d in inner[k + 1:]:
        kind = d["kind"]
        if d.get("isImplicit"): continue
        r = d.get("range", {})
        b = r.get("begin", {}).get("offset"); e = r.get("end", {}).get("offset"); tl = r.get("end", {}).get("tokLen", 0)
        span = (b - off0, e + tl - off0) if b is not None and e is not None else None
        nm = d.get("name")
        if kind in ("FunctionDecl", "VarDecl", "TypedefDecl"):
            const = kind == "VarDecl" and d.get("type", {}).get("qualType", "").startswith("const ")
            res.append((kind, nm, span, const))
        elif kind in ("RecordDecl", "EnumDecl"):
            if nm: res.append((kind, nm, span, False))
            if kind == "EnumDecl":
                for c in d.get("inner", []):
                    if c["kind"] == "EnumConstantDecl": res.append(("EnumConstantDecl", c["name"], None, False))
        elif kind in ("StaticAssertDecl", "EmptyDecl", "FileScopeAsmDecl"):
            pass
        else:
            raise SystemExit("unexpected top-level decl kind %s" % kind)
    return res

def macros_defined(txt):
    return sorted(set(re.findall(r'(?m)^[ \t]*#[ \t]*define[ \t]+([A-Za-z_]\w*)', txt)))

# ---------------------------------------------------------------- level patches
FLUSH_V6 = "static void ac_flush(coder *c) { cm_putc(c->f, (int)(c->x1 >> 24)); cm_putc(c->f, 255); cm_putc(c->f, 255); cm_putc(c->f, 255); }"
FLUSH_V6_NEW = ("/* merged: one byte, b = ceil(x1 / 2^24): b.000... lies in [x1, x2] (the top bytes of x1 and x2 differ),\n"
                " * and the decoder reads 0 past the end */\n"
                "static void ac_flush(coder *c) { cm_putc(c->f, (int)((c->x1 + 0xFFFFFFu) >> 24)); }")
FLUSH_L1 = "static void ac_flush(coder *c) { for (int i = 0; i < 5; i++) ac_shift(c); }"
FLUSH_L1_NEW = ("/* merged: low rounded up to a multiple of 2^24 (still below low + range, range >= 2^24), so the\n"
                " * last 3 bytes are 0; they are not stored, the decoder reads 0 past the end */\n"
                "static void ac_flush(coder *c) { c->low = (c->low + 0xFFFFFFu) & ~(u64)0xFFFFFFu; for (int i = 0; i < 5; i++) ac_shift(c); }")

def patch(lv, txt):
    # the decoder flag: a constant 0 in the encoder copy of a level (LZ_ENC 1), so that the
    # compiler drops the decoder branches there (same model, same output, fewer instructions)
    txt = re.sub(r'\b(c->dec|s->ac\.dec|io->dec)\b(?!\s*=[^=])', r'LZDEC(\1)', txt)
    if lv == 1:
        assert txt.count(FLUSH_L1) == 1; txt = txt.replace(FLUSH_L1, FLUSH_L1_NEW)
    else:
        assert txt.count(FLUSH_V6) == 1, lv; txt = txt.replace(FLUSH_V6, FLUSH_V6_NEW)
    return txt

# ---------------------------------------------------------------- per-level glue
GLUE_ENC = r'''
/* ---- level %(L)d: compress buf[0..n) into cmx's output ---- */
static void lzocm_l%(L)d%(P)s_comp(cm_ctx *cmx, const u8 *buf, u64 n) {
    ST *s = cm_malloc(cmx, sizeof *s); st_init(s, cmx%(STARG)s);
    IO io = { 0 };
    ins_t *Lst = malloc(sizeof(ins_t) * MAXBLOCK); u8 *tmp = malloc(MAXBLOCK);
    io.buf = (u8 *)buf; io.n = n; io.cap = n + 1; io.x = cmx;   /* the encoder never writes io.buf */
    ac_init(&s->ac, cmx, 0);
    driver(s, &io, Lst, tmp);
    ac_flush(&s->ac);
    if (!cmx->o) cmx->o = cm_malloc(cmx, 1);
}
'''
GLUE_DEC = r'''
/* ---- level %(L)d: decompress n bytes from cmx's input; the result in cmx->res ---- */
static void lzocm_l%(L)d_decomp(cm_ctx *cmx, u64 n) {
    ST *s = cm_malloc(cmx, sizeof *s); st_init(s, cmx%(STARG)s);
    IO io = { 0 };
    io.n = n; io.dec = 1; io.x = cmx;
    ac_init(&s->ac, cmx, 1);
    driver(s, &io, NULL, NULL);
    if (io.pos != n) cm_fail(cmx, PLZO_CM_E_CORRUPT);   /* decoded size */
    if (!io.buf) io.buf = cm_malloc(cmx, 1);   /* an empty result is a block too */
    cmx->res = io.buf;
}
'''
GLUE_L1_ENC = r'''
/* ---- level 1: compress buf[0..n) into cmx's output; the coder works on its own buffer ---- */
static void lzocm_l1%(P)s_comp(cm_ctx *cmx, const u8 *buf, u64 n) {
    ST *s = cm_malloc(cmx, sizeof *s); st_init(s, cmx);
    IO io = { 0 };
    ins_t *Lst = malloc(sizeof(ins_t) * MAXBLOCK); u8 *tmp = malloc(MAXBLOCK);
    io.buf = (u8 *)buf; io.n = n; io.cap = n + 1; io.x = cmx;   /* the encoder never writes io.buf */
    /* a start, not a bound: ac_put grows it (n / 2 up front was memory plzo_cm_memory did not count) */
    size_t cap = n / 2 + 4096 < (1u << 20) ? (size_t)(n / 2 + 4096) : (size_t)1 << 20;
    ac_init(&s->ac, cmx, malloc(cap), cap, 0, 0);
    driver(s, &io, Lst, tmp);
    ac_flush(&s->ac);
    /* LZMA's first byte is always 0 (the decoder shifts it out of its 32-bit code): not stored;
     * trailing zeros neither (the decoder reads 0 past the end) */
    size_t e = s->ac.pos;
    if (s->ac.buf[0] != 0) cm_fail(cmx, PLZO_CM_E_ARG);   /* cannot happen */
    while (e > 1 && s->ac.buf[e - 1] == 0 && s->ac.pos - e < 32) e--;   /* at most 32: the decoder pads AC_PAD (64) zeros */
    memmove(s->ac.buf, s->ac.buf + 1, e - 1);
    cmx->o = s->ac.buf; cmx->on = e - 1;
}
'''
GLUE_L1_DEC = r'''
/* ---- level 1: decompress n bytes from cmx's input; the coded data is read as if followed by
 * AC_PAD zeros (the encoder drops at most 32 trailing zeros; reaching the end of the padding is
 * an error) ---- */
static void lzocm_l1_decomp(cm_ctx *cmx, u64 n) {
    ST *s = cm_malloc(cmx, sizeof *s); st_init(s, cmx);
    IO io = { 0 };
    io.n = n; io.dec = 1; io.x = cmx;
    ac_init(&s->ac, cmx, (u8 *)cmx->i, cmx->in, AC_PAD, 1);
    driver(s, &io, NULL, NULL);
    if (io.pos != n) cm_fail(cmx, PLZO_CM_E_CORRUPT);   /* decoded size */
    if (!io.buf) io.buf = cm_malloc(cmx, 1);   /* an empty result is a block too */
    cmx->res = io.buf;
}
'''
# what a level allocates for itself, in MiB, rounded up: the compressor's peak (the decompressor's is
# 199 MiB less), measured on x86-64 (432,460,888 / 484,434,032 / 544,416,384 / 546,232,064 /
# 961,119,488 bytes; the same sizes with any input, a little less on 32-bit). Remeasure after
# changing a level's tables or buffers: the cm_ctx keeps the peak of the blocks it allocated.
MEM_MB = {1: 432, 2: 462, 3: 520, 4: 521, 5: 917}
STARG = {1: "", 2: ", TB", 3: ", 22", 4: ", CMBITS", 5: ", CMBITS"}

def level_tables(tabtxt):
    """names of the tables a tabN.h defines"""
    return re.findall(r'(?m)^static const [A-Za-z_0-9 ]+?\b([A-Za-z_]\w*)\s*(?:\[[^=]*\])?\s*(?:__attribute__\(\(.*?\)\)\s*)?=', tabtxt)

def generate():
    out = [HEADER, RUNTIME]
    ENCP = {}
    out.append(LEVEL_PRAGMAS)
    only = [int(v) for v in os.environ.get("GEN_LEVELS", "1,2,3,4,5").split(",")]   # development only
    for lv in range(1, 6):
        if lv not in only:
            out.append("static void lzocm_l%de_comp(cm_ctx *x, const u8 *b, u64 n) { (void)b; (void)n; cm_fail(x, PLZO_CM_E_ARG); }\n"
                       "static void lzocm_l%d_decomp(cm_ctx *x, u64 n) { (void)n; cm_fail(x, PLZO_CM_E_ARG); }\n" % (lv, lv))
            continue
        raw = read(os.path.join(HERE, "src", "L%d.c" % lv))
        tabtxt = read(os.path.join(HERE, "src", "tab%d.h" % lv))
        tabs = level_tables(tabtxt)
        code = patch(lv, cut_main(strip_includes(inline_tab(lv, raw))))
        decls = ast_decls(code, RUNTIME_DECL)
        # the tables: cut from the level's code, emitted once (renamed lN_t_*)
        cuts = []
        for kind, nm, span, const in decls:
            if nm in tabs and kind == "VarDecl":
                b, e = span
                e = code.index(";", e - 1) + 1
                cuts.append((b, e))
        assert len(cuts) == len(tabs), (lv, len(cuts), tabs)
        cuts.sort()
        for b, e in reversed(cuts):
            code = code[:b] + code[e:]
        names, seen = [], set()
        for kind, nm, span, const in decls:
            if nm is None or nm in seen or nm in tabs: continue
            seen.add(nm); names.append(nm)
        macs = macros_defined(code)
        clash = set(names) & set(macs)
        assert not clash, (lv, clash)
        out.append("\n/* " + "=" * 70 + "\n * LEVEL %d, read-only tables (src/tab%d.h, made by gen.py tables), renamed l%d_t_*\n * " % (lv, lv, lv) + "=" * 70 + " */\n")
        out.append("".join("#define %s l%d_t_%s\n" % (n, lv, n) for n in tabs))
        out.append(tabtxt.strip() + "\n")
        out.append("".join("#undef %s\n" % n for n in tabs))
        for P, enc in (("e", 1), ("", 0)):
            what = {1: "encoder copy (LZ_ENC 1: no decoder branches)", 0: "decoder copy"}[enc]
            out.append("\n/* " + "=" * 70 + "\n * LEVEL %d, %s\n * src/L%d.c, %d file-scope names renamed to l%d%s_*\n * " % (lv, what, lv, len(names), lv, P) + "=" * 70 + " */\n")
            out.append("".join('#pragma push_macro("%s")\n' % m for m in macs))
            out.append("#define LZ_ENC %d\n#define LZDEC(x) (LZ_ENC == 1 ? 0 : (x))\n" % enc)
            out.append("".join("#define %s l%d_t_%s\n" % (n, lv, n) for n in tabs))
            out.append("".join("#define %s l%d%s_%s\n" % (n, lv, P, n) for n in names))
            out.append(code)
            if enc == 1: out.append((GLUE_L1_ENC if lv == 1 else GLUE_ENC) % dict(L=lv, P=P, STARG=STARG[lv]))
            else: out.append((GLUE_L1_DEC if lv == 1 else GLUE_DEC) % dict(L=lv, STARG=STARG[lv]))
            out.append("/* end of level %d (%s): its names and macros are released */\n" % (lv, what))
            out.append("".join("#undef %s\n" % n for n in tabs + names))
            out.append("".join('#undef %s\n#pragma pop_macro("%s")\n' % (m, m) for m in macs))
            out.append("#undef LZ_ENC\n#undef LZDEC\n")
        ENCP[lv] = "e"
    out.append("\n#pragma GCC diagnostic pop\n")
    out.append("\n/* the levels' entry points */\n")
    out.append("static void (*const comp_tab[5])(cm_ctx *, const u8 *, u64) = { %s };\n" % ", ".join("lzocm_l%de_comp" % l for l in range(1, 6)))
    out.append("static void (*const decomp_tab[5])(cm_ctx *, u64) = { %s };\n" % ", ".join("lzocm_l%d_decomp" % l for l in range(1, 6)))
    out.append(API.replace("%(MEM)s", ", ".join("(size_t)%du << 20" % MEM_MB[l] for l in range(1, 6))))
    return "".join(out)

# ---------------------------------------------------------------- tables (gen.py tables)
TABGEN_MAIN = r'''
#include <stdio.h>
static void cm_tab_begin(const char *decl) { printf("%s = {", decl); }
static void cm_tab_val(size_t i, long long v) { printf("%s%s%lld", i ? "," : "", i % 16 ? " " : "\n    ", v); }
#define CM_DUMP(T, name, decl) do { const T *p_ = (const T *)(const void *)&name; size_t n_ = sizeof name / sizeof(T); \
    cm_tab_begin(decl); for (size_t i_ = 0; i_ < n_; i_++) cm_tab_val(i_, (long long)p_[i_]); printf("\n};\n"); } while (0)
#define CM_DUMP1(T, name, decl) printf("%s = %lld;\n", decl, (long long)name)
int main(void) {
    printf("/* tab%(L)d.h - level %(L)d's read-only tables: made by tools/cm/gen.py tables (do not edit).\n"
           " * Computed once by the level's own initialisation code (src/L%(L)d.c, CM_TABGEN), some of it\n"
           " * with libm's exp() and log(); kept as constants so that the coded bytes never depend on\n"
           " * the platform's floating point. SPDX-License-Identifier: MIT */\n");
    CM_TABGEN_INIT();
    CM_TABGEN_LIST(CM_DUMP, CM_DUMP1);
    return 0;
}
'''

def nest(txt):
    """the dumper's flat initialisers of arrays of 2 or more dimensions, nested ({ } per row)"""
    def fmt(vals, dims):
        if len(dims) == 1:
            return "{" + ",".join(("\n    " if i % 16 == 0 else " ") + v for i, v in enumerate(vals)) + "\n}" if dims[0] > 16 else \
                   "{ " + ", ".join(vals) + " }"
        k = len(vals) // dims[0]
        rows = [fmt(vals[i * k:(i + 1) * k], dims[1:]) for i in range(dims[0])]
        if len(dims) == 2 and dims[1] <= 16:
            return "{\n" + ",\n".join("    " + r for r in rows) + "\n}"
        return "{\n" + ",\n".join(rows) + "\n}"
    def one(m):
        decl, body = m.group(1), m.group(2)
        dims = [int(d) for d in re.findall(r'\[(\d+)\]', decl.split("__attribute__")[0])]
        vals = [v.strip() for v in body.replace("\n", " ").split(",") if v.strip()]
        n = 1
        for d in dims: n *= d
        assert n == len(vals), (decl, n, len(vals))
        return decl + " = " + fmt(vals, dims) + ";"
    return re.sub(r'(?ms)^(static const [^=\n]*\[[^=\n]*?) = \{(.*?)\n\};', one, txt)

def make_tables(lv):
    raw = read(os.path.join(HERE, "src", "L%d.c" % lv))
    code = cut_main(strip_includes(raw))
    src = "#define CM_TABGEN 1\n#include <stdio.h>\n#include <math.h>\n" + RUNTIME + code + TABGEN_MAIN.replace("%(L)d", str(lv))
    d = tempfile.mkdtemp()
    try:
        c = os.path.join(d, "t.c"); x = os.path.join(d, "t")
        with open(c, "w") as f:
            f.write(src)
        r = subprocess.run(["gcc", "-O0", "-w", "-mno-avx2", "-ffp-contract=off", "-I", os.path.join(ROOT, "c"), c, "-o", x, "-lm"], capture_output=True, text=True)
        if r.returncode != 0:
            sys.stderr.write(r.stderr[:4000]); raise SystemExit("tables: level %d does not build" % lv)
        r = subprocess.run([x], capture_output=True, text=True, check=True)
        return nest(r.stdout)
    finally:
        for fn in os.listdir(d): os.unlink(os.path.join(d, fn))
        os.rmdir(d)

HEADER = r'''/* plzo_cm.c - lzocm, a context-mixing recompressor of lzop (.lzo) files, as a
 * reentrant, portable C library (API: plzo_cm.h). 5 levels.
 *
 * GENERATED by tools/cm/gen.py from tools/cm/src/L1.c..L5.c and tab1.h..tab5.h:
 * do not edit; see tools/cm/README.md (how to regenerate and check it).
 *
 * An lzop file is compressed as it is (no LZO recompression): the LZO1X stream
 * of each lzop block is parsed and coded as symbols with a binary context-mixing
 * coder; everything outside parseable blocks is coded as raw bytes, so ANY input
 * round-trips byte for byte. The stream is the levels' coded body only: no
 * header, no size, no checksum (the caller keeps the size, the level and a hash).
 *
 * Portability: the coded bytes are the same on every platform and with every
 * compiler option. No floating point and no libm (the tables that came from
 * exp() and log() are constants, src/tabN.h); every AVX2 path (chosen at
 * compile time, __AVX2__) has a portable C fallback that gives the same
 * integers. From the C library only memcpy, memmove, memset, malloc, calloc,
 * realloc and free are used; no other OS call, no global or static state that
 * changes (calls run in parallel on threads). Errors deep inside a level
 * unwind to the API call (setjmp/longjmp, one jump buffer per call), which
 * frees every block that call allocated.
 *
 * SPDX-License-Identifier: MIT
 */
'''

# what the AST pass needs to know of the runtime (declarations only)
RUNTIME_DECL = r'''
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef struct cm_ctx cm_ctx;
void cm_fail(cm_ctx *x, int code);
void *cm_malloc(cm_ctx *x, u64 n); void *cm_calloc(cm_ctx *x, u64 n, u64 m); void *cm_realloc(cm_ctx *x, void *p, u64 n); void cm_free(cm_ctx *x, void *p);
void cm_putc(cm_ctx *x, int b); int cm_getc(cm_ctx *x);
int cm_popcount32(u32 x); int cm_popcount64(u64 x);
int cm_dotn(const int *x, const int *w, int n); int cm_dot8(const int *x, const int *w);
void cm_updn(const int *x, int *w, int err, int n); void cm_upd8(const int *x, int *w, int err);
#define CM_EOF (-1)
#define PLZO_CM_E_CORRUPT (-1)
#define PLZO_CM_E_NOMEM (-2)
#define PLZO_CM_E_LIMIT (-3)
#define PLZO_CM_E_ARG (-4)
#define malloc(n) cm_malloc(cmx, (n))
#define calloc(n, m) cm_calloc(cmx, (n), (m))
#define realloc(p, n) cm_realloc(cmx, (p), (n))
#define free(p) cm_free(cmx, (p))
'''

RUNTIME = r'''
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>   /* malloc, calloc, realloc, free: nothing else */
#include <string.h>   /* memcpy, memmove, memset: nothing else */
#if defined(__AVX2__) || defined(__SSE4_1__)
#include <immintrin.h>   /* the levels' AVX2 (and level 3's SSE4.1) code; each has a portable fallback */
#endif
#include "plzo_cm.h"

typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;

/* ================================================================================
 * runtime: one cm_ctx per API call (nothing global)
 * ================================================================================ */
/* the call's jump buffer: GCC's (and clang's on x86) builtins need no C library; elsewhere
 * <setjmp.h> (or -DPLZO_CM_STD_SETJMP) */
#if !defined(PLZO_CM_STD_SETJMP) && (defined(__GNUC__) && !defined(__clang__) || defined(__clang__) && (defined(__x86_64__) || defined(__i386__)))
typedef void *cm_jmp[5];
#define CM_SETJMP(b) __builtin_setjmp(b)
#define CM_LONGJMP(b) __builtin_longjmp(b, 1)
#else
#include <setjmp.h>
typedef jmp_buf cm_jmp;
#define CM_SETJMP(b) setjmp(b)
#define CM_LONGJMP(b) longjmp(b, 1)
#endif

/* every block a call allocates is on its list (freed when the call ends, also on an error);
 * blocks are zeroed and 64-byte aligned (the levels' AVX2 loads and their own alignment) */
typedef struct cm_blk { struct cm_blk *prev, *next; void *raw; u64 size; } cm_blk;
typedef struct cm_ctx {
    cm_jmp jb; int err;
    cm_blk *blocks; u64 cur, peak;      /* bytes allocated now and at most (the levels' own) */
    u8 *o; size_t on, ocap;             /* the encoder's output */
    const u8 *i; size_t ipos, in;       /* the decoder's input */
    u8 *res;                            /* the decoder's output */
} cm_ctx;
#define CM_ALIGN 64
#define CM_OVER (sizeof(cm_blk) + CM_ALIGN - 1)

static __attribute__((noreturn, cold, noinline)) void cm_fail(cm_ctx *x, int code) { x->err = code; CM_LONGJMP(x->jb); }
static inline cm_blk *cm_hdr(void *p) { return (cm_blk *)p - 1; }
static void *cm_place(cm_ctx *x, void *raw, u64 n) {   /* the user block inside raw, linked first */
    u8 *u = (u8 *)(((uintptr_t)raw + sizeof(cm_blk) + CM_ALIGN - 1) & ~(uintptr_t)(CM_ALIGN - 1));
    cm_blk *h = cm_hdr(u);
    h->raw = raw; h->size = n; h->prev = NULL; h->next = x->blocks;
    if (x->blocks) x->blocks->prev = h;
    x->blocks = h;
    x->cur += n; if (x->cur > x->peak) x->peak = x->cur;
    return u;
}
static void cm_unlink(cm_ctx *x, cm_blk *h) {
    if (h->prev) h->prev->next = h->next; else x->blocks = h->next;
    if (h->next) h->next->prev = h->prev;
    x->cur -= h->size;
}
static __attribute__((noinline)) void *cm_calloc(cm_ctx *x, u64 n, u64 m) {
    if (n > SIZE_MAX || m > SIZE_MAX || (m && (size_t)n > (SIZE_MAX - CM_OVER) / (size_t)m)) cm_fail(x, PLZO_CM_E_NOMEM);
    void *raw = calloc(1, (size_t)n * (size_t)m + CM_OVER);
    if (!raw) cm_fail(x, PLZO_CM_E_NOMEM);
    return cm_place(x, raw, n * m);
}
static void *cm_malloc(cm_ctx *x, u64 n) { return cm_calloc(x, n, 1); }
static __attribute__((noinline)) void *cm_realloc(cm_ctx *x, void *p, u64 n) {   /* the new part is not zeroed */
    if (!p) return cm_calloc(x, n, 1);
    if (n > (u64)SIZE_MAX - CM_OVER) cm_fail(x, PLZO_CM_E_NOMEM);
    cm_blk *h = cm_hdr(p); cm_blk *pv = h->prev, *nx = h->next; void *oraw = h->raw; u64 on = h->size;
    size_t off = (size_t)((u8 *)p - (u8 *)oraw);
    void *raw = realloc(oraw, (size_t)n + CM_OVER);
    if (!raw) cm_fail(x, PLZO_CM_E_NOMEM);   /* the old block is still on the list */
    u8 *u = (u8 *)(((uintptr_t)raw + sizeof(cm_blk) + CM_ALIGN - 1) & ~(uintptr_t)(CM_ALIGN - 1));
    if ((size_t)(u - (u8 *)raw) != off) memmove(u, (u8 *)raw + off, (size_t)(on < n ? on : n));
    h = cm_hdr(u); h->raw = raw; h->size = n; h->prev = pv; h->next = nx;
    if (pv) pv->next = h; else x->blocks = h;
    if (nx) nx->prev = h;
    x->cur = x->cur - on + n; if (x->cur > x->peak) x->peak = x->cur;
    return u;
}
static __attribute__((unused)) void cm_free(cm_ctx *x, void *p) { if (p) { cm_blk *h = cm_hdr(p); cm_unlink(x, h); free(h->raw); } }
static void cm_free_all(cm_ctx *x) { while (x->blocks) { cm_blk *h = x->blocks; x->blocks = h->next; free(h->raw); } x->cur = 0; }
/* a block that leaves the call (the result): off the list, freed by plzo_cm_free */
static void cm_detach(cm_ctx *x, void *p) { cm_unlink(x, cm_hdr(p)); }

/* the coders' byte streams (memory to memory) */
#define CM_EOF (-1)
static __attribute__((noinline)) void cm_grow(cm_ctx *x) {
    size_t nc = x->ocap ? x->ocap * 2 : 4096;
    if (nc < x->ocap) cm_fail(x, PLZO_CM_E_NOMEM);
    x->o = cm_realloc(x, x->o, nc); x->ocap = nc;
}
static inline void cm_putc(cm_ctx *x, int b) { if (__builtin_expect(x->on == x->ocap, 0)) cm_grow(x); x->o[x->on++] = (u8)b; }
static inline int cm_getc(cm_ctx *x) { return __builtin_expect(x->ipos < x->in, 1) ? x->i[x->ipos++] : CM_EOF; }

/* the AVX2 mixers' arithmetic in portable C (the fallbacks of the levels' AVX2 code): int32 lanes
 * whose products and sums wrap (vpmulld, vpaddd), arithmetic right shifts (vpsrad) */
static inline __attribute__((unused)) int cm_dotn(const int *x, const int *w, int n) {
    u32 a = 0;
    for (int i = 0; i < n; i++) a += (u32)x[i] * (u32)(w[i] >> 8);
    return (int)a >> 8;
}
static inline __attribute__((unused)) int cm_dot8(const int *x, const int *w) { return cm_dotn(x, w, 8); }
static inline __attribute__((unused)) void cm_updn(const int *x, int *w, int err, int n) {
    for (int i = 0; i < n; i++) w[i] = (int)((u32)w[i] + (u32)((int)((u32)x[i] * (u32)err + 0x8000u) >> 16));
}
static inline __attribute__((unused)) void cm_upd8(const int *x, int *w, int err) { cm_updn(x, w, err, 8); }

/* population counts: an instruction where the target has one (else GCC calls libgcc), else SWAR */
#if defined(__POPCNT__) || defined(__aarch64__) || defined(__ARM_NEON)
static inline __attribute__((unused)) int cm_popcount32(u32 x) { return __builtin_popcount(x); }
static inline __attribute__((unused)) int cm_popcount64(u64 x) { return __builtin_popcountll(x); }
#else
static inline __attribute__((unused)) int cm_popcount64(u64 x) {
    x = x - (x >> 1 & 0x5555555555555555ull); x = (x & 0x3333333333333333ull) + (x >> 2 & 0x3333333333333333ull);
    x = (x + (x >> 4)) & 0x0F0F0F0F0F0F0F0Full; return (int)((x * 0x0101010101010101ull) >> 56);
}
static inline __attribute__((unused)) int cm_popcount32(u32 x) { return cm_popcount64(x); }
#endif

/* the levels allocate through the call's context: cmx in scope (st_init's argument, IO's x, ...) */
#define malloc(n) cm_malloc(cmx, (n))
#define calloc(n, m) cm_calloc(cmx, (n), (m))
#define realloc(p, n) cm_realloc(cmx, (p), (n))
#define free(p) cm_free(cmx, (p))
'''

# the level code is kept as it is: warnings about its style (and GCC's two known false
# "maybe uninitialized", L2's bk[] and L5's type) are not shown for it
LEVEL_PRAGMAS = r'''
/* the levels' code is kept as lzocm has it: its style warnings are not shown (GCC's "maybe
 * uninitialized" on level 2's bk[] and level 5's type are known false positives) */
#pragma GCC diagnostic push
#ifdef __clang__
#pragma clang diagnostic ignored "-Wunknown-warning-option"
#endif
#pragma GCC diagnostic ignored "-Wmisleading-indentation"
#pragma GCC diagnostic ignored "-Wmaybe-uninitialized"
#pragma GCC diagnostic ignored "-Wdangling-else"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-variable"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
'''

API = r'''
/* ================================================================================
 * API (plzo_cm.h)
 * ================================================================================ */
#undef malloc
#undef calloc
#undef realloc
#undef free

/* what a level allocates for itself at most (state, tables, block buffers: the compressor's peak,
 * measured on x86-64); the input and the output (and, decoding, the output's growth by doubling)
 * come on top */
static const size_t cm_mem[5] = { %(MEM)s };
size_t plzo_cm_memory(int level) { return level >= 1 && level <= 5 ? cm_mem[level - 1] : 0; }

void plzo_cm_free(void *p) { if (p) free(cm_hdr(p)->raw); }

static __attribute__((noinline)) int cm_too_big(u64 n) { return n > PLZO_CM_MAX_INPUT; }   /* (a 32-bit size_t never is) */

/* the setjmp is in a function of its own, with nothing after it that the jump could clobber */
static __attribute__((noinline)) int cm_run_comp(cm_ctx *x, const u8 *in, u64 n, int level) {
    if (CM_SETJMP(x->jb)) return x->err;
    comp_tab[level - 1](x, in, n);
    return 0;
}
static __attribute__((noinline)) int cm_run_decomp(cm_ctx *x, u64 n, int level) {
    if (CM_SETJMP(x->jb)) return x->err;
    decomp_tab[level - 1](x, n);
    return 0;
}

int plzo_cm_compress(const unsigned char *in, size_t n, int level, unsigned char **out, size_t *outn) {
    if (out) *out = NULL;
    if (outn) *outn = 0;
    if (!out || !outn || (!in && n) || level < 1 || level > 5) return PLZO_CM_E_ARG;
    if (cm_too_big(n)) return PLZO_CM_E_LIMIT;
    cm_ctx x; memset(&x, 0, sizeof x);
    static const u8 none[1] = { 0 };
    int r = cm_run_comp(&x, n ? in : none, n, level);
    if (r == 0) { cm_detach(&x, x.o); *out = x.o; *outn = x.on; }
    cm_free_all(&x);
    return r;
}

int plzo_cm_decompress(const unsigned char *in, size_t n, int level, unsigned long long orig, unsigned char **out, size_t *outn) {
    if (out) *out = NULL;
    if (outn) *outn = 0;
    if (!out || !outn || (!in && n) || level < 1 || level > 5) return PLZO_CM_E_ARG;
    if (orig > PLZO_CM_MAX_INPUT || orig > (unsigned long long)SIZE_MAX) return PLZO_CM_E_LIMIT;
    cm_ctx x; memset(&x, 0, sizeof x);
    static const u8 none[1] = { 0 };
    x.i = n ? in : none; x.in = n;
    int r = cm_run_decomp(&x, orig, level);
    if (r == 0) { cm_detach(&x, x.res); *out = x.res; *outn = (size_t)orig; }
    cm_free_all(&x);
    return r;
}
'''

def main():
    mode = sys.argv[1] if len(sys.argv) > 1 else "gen"
    if mode == "tables":
        for lv in range(1, 6):
            t = make_tables(lv)
            with open(os.path.join(HERE, "src", "tab%d.h" % lv), "w") as f:
                f.write(t)
            print("src/tab%d.h: %d bytes" % (lv, len(t)))
        return
    if mode == "check":
        bad = 0
        for lv in range(1, 6):
            if make_tables(lv) != read(os.path.join(HERE, "src", "tab%d.h" % lv)):
                print("src/tab%d.h differs from what the level computes" % lv); bad = 1
        if generate() != read(OUT):
            print("c/plzo_cm.c differs from what gen.py makes"); bad = 1
        print("check: " + ("DIFFERENCES" if bad else "ok (tables and c/plzo_cm.c up to date)"))
        sys.exit(bad)
    if mode != "gen":
        raise SystemExit(__doc__)
    txt = generate()
    with open(OUT, "w") as f:
        f.write(txt)
    print("wrote c/plzo_cm.c (%d bytes)" % len(txt))

if __name__ == "__main__":
    main()
