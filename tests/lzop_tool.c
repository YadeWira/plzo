/* plzo - minimal lzop-compatible command line driver used by test_lzop.sh.
 * Written from black-box observation only. SPDX-License-Identifier: MIT
 *
 *   lzop_tool c [-1..-9] [--crc32] [-F] [--filter=N] [--or-flags=X]
 *               [--name S] [--mtime T] [--mode M] [--stat FILE] IN OUT
 *   lzop_tool d [-F] IN OUT        (OUT "-" = stdout)
 *   lzop_tool t IN
 *   lzop_tool h IN                 (print first header)
 * --stat FILE fills name (basename), mtime and mode the way lzop does for a
 * regular file. Exit: 0 ok, 1 error, 2 warning.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "../c/plzo_lzop.h"

static int usage(void)
{
    fprintf(stderr, "usage: lzop_tool c|d|t|h [options] IN [OUT]\n");
    return 1;
}

int main(int argc, char **argv)
{
    plzo_lzop_header h;
    int i, level = 3, crc = 0, nock = 0, rc;
    unsigned filter = 0, orflags = 0, opts = 0, members = 0, warn = 0;
    const char *name = NULL, *statf = NULL, *in = NULL, *out = NULL;
    long long mtime = -1;
    long mode = -1;
    char cmd;
    FILE *fi, *fo = NULL;

    if (argc < 3) return usage();
    cmd = argv[1][0];
    for (i = 2; i < argc; i++) {
        const char *a = argv[i];
        if (a[0] == '-' && a[1] >= '1' && a[1] <= '9' && !a[2]) level = a[1] - '0';
        else if (!strcmp(a, "--crc32")) crc = 1;
        else if (!strcmp(a, "-F")) { nock = 1; opts |= PLZO_LZOP_O_NO_DCHECK; }
        else if (!strncmp(a, "--filter=", 9)) filter = (unsigned)strtoul(a + 9, NULL, 0);
        else if (!strncmp(a, "--or-flags=", 11)) orflags = (unsigned)strtoul(a + 11, NULL, 0);
        else if (!strcmp(a, "--name") && i + 1 < argc) name = argv[++i];
        else if (!strcmp(a, "--mtime") && i + 1 < argc) mtime = strtoll(argv[++i], NULL, 0);
        else if (!strcmp(a, "--mode") && i + 1 < argc) mode = strtol(argv[++i], NULL, 0);
        else if (!strcmp(a, "--stat") && i + 1 < argc) statf = argv[++i];
        else if (!in) in = a;
        else if (!out) out = a;
        else return usage();
    }
    if (!in) return usage();
    fi = strcmp(in, "-") ? fopen(in, "rb") : stdin;
    if (!fi) { perror(in); return 1; }

    if (cmd == 'c') {
        if (!out) return usage();
        plzo_lzop_header_init(&h, level);
        if (crc) h.flags = (h.flags & ~PLZO_LZOP_F_ADLER32_D) | PLZO_LZOP_F_CRC32_D | PLZO_LZOP_F_H_CRC32;
        if (nock) h.flags &= ~(PLZO_LZOP_F_ADLER32_D | PLZO_LZOP_F_CRC32_D);
        h.flags |= orflags;
        h.filter = filter;
        if (statf) {
            struct stat st;
            const char *b = strrchr(statf, '/');
            if (stat(statf, &st)) { perror(statf); return 1; }
            plzo_lzop_header_set_name(&h, b ? b + 1 : statf);
            h.mode = (uint32_t)st.st_mode;
            h.mtime = st.st_mtime < 0 ? 0 : (uint64_t)st.st_mtime;
        }
        if (name) plzo_lzop_header_set_name(&h, name);
        if (mtime >= 0) h.mtime = (uint64_t)mtime;
        if (mode >= 0) h.mode = (uint32_t)mode;
        fo = strcmp(out, "-") ? fopen(out, "wb") : stdout;
        if (!fo) { perror(out); return 1; }
        rc = plzo_lzop_compress_file(fi, fo, &h);
    } else if (cmd == 'd' || cmd == 't' || cmd == 'h') {
        if (cmd == 'd') {
            if (!out) return usage();
            fo = strcmp(out, "-") ? fopen(out, "wb") : stdout;
            if (!fo) { perror(out); return 1; }
        }
        rc = plzo_lzop_decompress_file(fi, fo, opts, &h, &members, &warn);
        if (cmd == 'h' && rc == 0)
            printf("version=%04x lib=%04x need=%04x method=%u level=%u flags=%08x filter=%u "
                   "mode=%o mtime=%llu name=%s members=%u\n",
                   h.version, h.lib_version, h.version_needed, h.method, h.level, h.flags,
                   h.filter, h.mode, (unsigned long long)h.mtime, h.name, members);
    } else return usage();

    if (fo && fo != stdout && fclose(fo)) rc = PLZO_LZOP_E_WRITE;
    if (fi != stdin) fclose(fi);
    if (rc) { fprintf(stderr, "lzop_tool: %s: %s\n", in, plzo_lzop_strerror(rc)); return 1; }
    if (warn) {
        if (warn & PLZO_LZOP_W_TRAILING) fprintf(stderr, "lzop_tool: %s: warning: trailing garbage\n", in);
        if (warn & PLZO_LZOP_W_MULTIPART) fprintf(stderr, "lzop_tool: %s: warning: multipart archive\n", in);
        return 2;
    }
    return 0;
}
