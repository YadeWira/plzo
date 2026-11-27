/* plzo - reader/writer for the lzop ".lzo" file container.
 * Written from black-box observation only (see doc/FORMAT-LZOP.md and
 * doc/PROVENANCE.md).
 * SPDX-License-Identifier: MIT
 */
#ifndef PLZO_LZOP_H
#define PLZO_LZOP_H
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- header flag bits (32-bit "flags" field) ---- */
#define PLZO_LZOP_F_ADLER32_D   0x00000001u /* adler32 of uncompressed block  */
#define PLZO_LZOP_F_ADLER32_C   0x00000002u /* adler32 of compressed block    */
#define PLZO_LZOP_F_STDIN       0x00000004u /* input was stdin (informational) */
#define PLZO_LZOP_F_STDOUT      0x00000008u /* output was stdout (informational) */
#define PLZO_LZOP_F_EXTRA_FIELD 0x00000040u /* header extra field present     */
#define PLZO_LZOP_F_CRC32_D     0x00000100u /* crc32 of uncompressed block    */
#define PLZO_LZOP_F_CRC32_C     0x00000200u /* crc32 of compressed block      */
#define PLZO_LZOP_F_MULTIPART   0x00000400u /* one of several members on stdout */
#define PLZO_LZOP_F_FILTER      0x00000800u /* 32-bit filter field present    */
#define PLZO_LZOP_F_H_CRC32     0x00001000u /* header checksum is crc32, not adler32 */
#define PLZO_LZOP_F_H_PATH      0x00002000u /* name holds a relative path     */
#define PLZO_LZOP_F_UNKNOWN     0x000fc000u /* lzop 1.04 rejects these        */
#define PLZO_LZOP_F_CHARSET     0x00f00000u /* ignored by lzop 1.04           */
#define PLZO_LZOP_F_OS_MASK     0xff000000u
#define PLZO_LZOP_F_OS_UNIX     0x03000000u /* what lzop on Unix writes       */

/* ---- methods ---- */
#define PLZO_LZOP_M_LZO1X_1     1   /* lzop -2 .. -6 (header level 5)     */
#define PLZO_LZOP_M_LZO1X_1_15  2   /* lzop -1       (header level 1)     */
#define PLZO_LZOP_M_LZO1X_999   3   /* lzop -7 .. -9 (header level 7..9)  */

#define PLZO_LZOP_BLOCK_SIZE    262144u  /* lzop block size and reader limit */
#define PLZO_LZOP_VERSION       0x1040u  /* lzop 1.04 */
#define PLZO_LZOP_LIB_VERSION   0x20a0u  /* LZO 2.10 */

/* ---- result codes ---- */
#define PLZO_LZOP_OK               0
#define PLZO_LZOP_E_NOT_LZOP     (-1)  /* bad magic                          */
#define PLZO_LZOP_E_HEADER       (-2)  /* header field out of range          */
#define PLZO_LZOP_E_HEADER_CKSUM (-3)  /* header / extra-field checksum      */
#define PLZO_LZOP_E_FLAGS        (-4)  /* unknown header flags               */
#define PLZO_LZOP_E_METHOD       (-5)  /* unknown compression method         */
#define PLZO_LZOP_E_LEVEL        (-6)  /* unknown compression level          */
#define PLZO_LZOP_E_VERSION      (-7)  /* needs a newer lzop                 */
#define PLZO_LZOP_E_FILTER       (-8)  /* invalid filter                     */
#define PLZO_LZOP_E_EOF          (-9)  /* unexpected end of file             */
#define PLZO_LZOP_E_BLOCK_SIZE  (-10)  /* block larger than PLZO_LZOP_BLOCK_SIZE */
#define PLZO_LZOP_E_CORRUPT     (-11)  /* bad block lengths / LZO data       */
#define PLZO_LZOP_E_CKSUM_C     (-12)  /* compressed-data checksum mismatch  */
#define PLZO_LZOP_E_CKSUM_D     (-13)  /* uncompressed-data checksum mismatch */
#define PLZO_LZOP_E_READ        (-14)
#define PLZO_LZOP_E_WRITE       (-15)
#define PLZO_LZOP_E_NOMEM       (-16)
#define PLZO_LZOP_E_ARG         (-17)

/* warnings reported by the reader (bit set) */
#define PLZO_LZOP_W_TRAILING    1u  /* non-zero bytes after the last member */
#define PLZO_LZOP_W_MULTIPART   2u  /* more than one member, or MULTIPART flag */

/* reader options */
#define PLZO_LZOP_O_SINGLE      1u  /* stop after the first member           */
#define PLZO_LZOP_O_NO_DCHECK   2u  /* do not fail on uncompressed-data checksum
                                       mismatch (lzop -d -F behaviour)       */

typedef struct {
    uint16_t version;          /* writer: 0 -> PLZO_LZOP_VERSION */
    uint16_t lib_version;      /* writer: 0 -> PLZO_LZOP_LIB_VERSION */
    uint16_t version_needed;   /* writer: 0 -> computed like lzop */
    uint8_t  method;           /* PLZO_LZOP_M_* */
    uint8_t  level;            /* header level byte; for LZO1X-999 also the
                                  compression level (1..9) */
    uint32_t flags;            /* PLZO_LZOP_F_* */
    uint32_t filter;           /* 0 = none, 1..16 = byte delta of that stride */
    uint32_t mode;             /* st_mode of the original file (0 for stdin) */
    uint64_t mtime;            /* seconds since the epoch (low/high 32 bits) */
    uint8_t  name_len;
    char     name[256];        /* not NUL-terminated in the file; NUL added here */
    uint32_t extra_len;        /* reader: size of the (skipped) extra field */
} plzo_lzop_header;

/* I/O callbacks. read returns the number of bytes read (short only at EOF),
   or (size_t)-1 on error. write returns 0 on success. */
typedef size_t (*plzo_lzop_read_fn)(void *ctx, void *buf, size_t n);
typedef int (*plzo_lzop_write_fn)(void *ctx, const void *buf, size_t n);

/* Fill *h with what `lzop -<level>` (1..9) would write for a regular file:
   method/level, flags = OS_UNIX | ADLER32_D, no name, mode 0, mtime 0. */
int plzo_lzop_header_init(plzo_lzop_header *h, int level);
/* Set the stored name (truncated to 255 bytes). */
void plzo_lzop_header_set_name(plzo_lzop_header *h, const char *name);

/* Write one complete member (header, blocks, end marker) compressing all data
   produced by rd. */
int plzo_lzop_compress(const plzo_lzop_header *h,
                       plzo_lzop_read_fn rd, void *rctx,
                       plzo_lzop_write_fn wr, void *wctx);

/* Read every member (or one with PLZO_LZOP_O_SINGLE), verifying all present
   checksums, and write the uncompressed data to wr (wr == NULL: test only).
   first: optional, receives the first member's header. members/warnings:
   optional outputs. */
int plzo_lzop_decompress(plzo_lzop_read_fn rd, void *rctx,
                         plzo_lzop_write_fn wr, void *wctx, unsigned opts,
                         plzo_lzop_header *first, unsigned *members,
                         unsigned *warnings);

/* FILE* conveniences. */
int plzo_lzop_compress_file(FILE *in, FILE *out, const plzo_lzop_header *h);
int plzo_lzop_decompress_file(FILE *in, FILE *out, unsigned opts,
                              plzo_lzop_header *first, unsigned *members,
                              unsigned *warnings);

const char *plzo_lzop_strerror(int rc);

/* Checksums as used by the container (adler32 starts at 1, crc32 at 0). */
uint32_t plzo_adler32(uint32_t adler, const void *buf, size_t len);
uint32_t plzo_crc32(uint32_t crc, const void *buf, size_t len);

#ifdef __cplusplus
}
#endif
#endif
