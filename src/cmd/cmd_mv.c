#define _GNU_SOURCE
#include <fcntl.h>
#include <errno.h>
#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "cu.h"

static int verbose, overwrite, update;

static int mv_one(const char *src, const char *dst) {
    struct stat input, output;
    int exists;

    if (lstat(src, &input)) goto fail;
    exists = !lstat(dst, &output);
    if (!exists && errno != ENOENT) goto fail;
    if (exists) {
        if (overwrite == 'n' || (update && input.st_mtime <= output.st_mtime)) return 0;
        if (overwrite == 'i' && !cu_confirm("mv: replace", dst)) return 0;
    }
    if (overwrite == 'n' || (overwrite == 'i' && !exists)) {
        if (renameat2(AT_FDCWD, src, AT_FDCWD, dst, RENAME_NOREPLACE)) {
            if (overwrite == 'n' && errno == EEXIST) return 0;
            goto fail;
        }
    } else if (rename(src, dst)) goto fail;
    if (verbose) printf("'%s' -> '%s'\n", src, dst);
    return 0;

fail:
    fprintf(stderr, "mv: '%s' -> '%s': %s\n", src, dst, strerror(errno));
    return 1;
}

int cmd_mv(int argc, char **argv) {
    static const struct option options[] = {
        {"update", no_argument, NULL, 'u'},
        {"no-clobber", no_argument, NULL, 'n'},
        {"interactive", no_argument, NULL, 'i'},
        {"force", no_argument, NULL, 'f'},
        {"verbose", no_argument, NULL, 'v'},
        {"target-directory", required_argument, NULL, 't'},
        {"no-target-directory", no_argument, NULL, 'T'},
        {"help", no_argument, NULL, 'h'},
        {0}
    };
    int c, direct;
    const char *dir;

    dir = NULL;
    direct = 0;
    while ((c = getopt_long(argc, argv, "unifvt:Th", options, NULL)) != -1) {
        if (c == 'u') update = 1;
        else if (c == 'n' || c == 'i' || c == 'f') overwrite = c;
        else if (c == 'v') verbose = 1;
        else if (c == 't') dir = optarg;
        else if (c == 'T') direct = 1;
        else if (c == 'h') {
            puts("Usage: mv [OPTIONS] SOURCE... DEST\n"
                 "       mv [OPTIONS] -t DIR SOURCE...\n"
                 "Move files to DEST. Multiple sources require a destination directory.\n"
                 "\n"
                 "  -u, --update                Skip destinations as new as or newer than SOURCE\n"
                 "  -n, --no-clobber            Skip existing destinations\n"
                 "  -i, --interactive           Ask before replacing an existing file\n"
                 "  -f, --force                 Replace existing files without prompting\n"
                 "  -t, --target-directory DIR  Move all sources into DIR\n"
                 "  -T, --no-target-directory   Treat DEST as a literal path\n"
                 "  -v, --verbose               Show each move\n"
                 "  -h, --help                  Show this help\n"
                 "\n"
                 "Use -T to rename a single path. Use -t to give the destination first.\n"
                 "Example: mv -n -t archive report.txt notes.txt");
            return 0;
        } else return 1;
    }
    return cu_targets("mv", argc - optind, argv + optind, dir, direct, mv_one);
}
