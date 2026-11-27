"""Black-box oracle around the system liblzo2 (used ONLY for testing).

plzo never links liblzo, never reads its source. This module lets tests
compress/decompress with the reference library to prove interchangeability.
"""
import ctypes, ctypes.util, os

_lib = ctypes.CDLL(os.environ.get("PLZO_ORACLE", "liblzo2.so.2"))
_WRK = ctypes.create_string_buffer(8 << 20)

COMPRESSORS = {}
for name in dir(_lib) if False else []:
    pass

def _fn(name):
    f = getattr(_lib, name)
    f.restype = ctypes.c_int
    return f

def compress(func, data, wrk=_WRK):
    src = ctypes.create_string_buffer(bytes(data), len(data) or 1)
    cap = len(data) + len(data) // 8 + 256
    dst = ctypes.create_string_buffer(cap)
    dlen = ctypes.c_size_t(cap)
    r = _fn(func)(src, ctypes.c_size_t(len(data)), dst, ctypes.byref(dlen), wrk)
    if r != 0:
        raise RuntimeError(f"{func} -> {r}")
    return dst.raw[: dlen.value]

def decompress(func, data, outlen, slack=0):
    src = ctypes.create_string_buffer(bytes(data), len(data) or 1)
    cap = outlen + slack
    dst = ctypes.create_string_buffer(cap or 1)
    dlen = ctypes.c_size_t(cap)
    r = _fn(func)(src, ctypes.c_size_t(len(data)), dst, ctypes.byref(dlen), None)
    return r, dst.raw[: dlen.value]

def has(name):
    try:
        getattr(_lib, name); return True
    except AttributeError:
        return False

def compress_level(func, data, level, dict_=b""):
    """lzo1x_999_compress_level(src, len, dst, &dlen, wrk, dict, dict_len, cb, level)"""
    src = ctypes.create_string_buffer(bytes(data), len(data) or 1)
    cap = len(data) + len(data) // 8 + 256
    dst = ctypes.create_string_buffer(cap)
    dlen = ctypes.c_size_t(cap)
    d = ctypes.create_string_buffer(bytes(dict_), len(dict_) or 1) if dict_ else None
    f = _fn(func)
    r = f(src, ctypes.c_size_t(len(data)), dst, ctypes.byref(dlen), _WRK,
          d, ctypes.c_size_t(len(dict_)), None, ctypes.c_int(level))
    if r != 0:
        raise RuntimeError(f"{func} -> {r}")
    return dst.raw[: dlen.value]
