#include <errno.h>
#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "cu.h"

static int verbose, overwrite, symbolic;

static int ln_one(const char *src, const char *dst) {
    struct stat input, output;
    int exists, source_exists;

    source_exists = !lstat(src, &input);
    if (!symbolic && !source_exists) goto fail;
    exists = !lstat(dst, &output);
    if (!exists && errno != ENOENT) goto fail;
    if (exists) {
        if (!overwrite) {
            errno = EEXIST;
            goto fail;
        }
        if (S_ISDIR(output.st_mode) || !strcmp(src, dst) ||
            (source_exists && input.st_dev == output.st_dev && input.st_ino == output.st_ino)) {
            errno = EINVAL;
            goto fail;
        }
        if (overwrite == 'i' && !cu_confirm("ln: replace", dst)) return 0;
    }
    if (!exists) {
        if (symbolic ? symlink(src, dst) : link(src, dst)) goto fail;
    } else if (cu_replace_link(src, dst, symbolic)) goto fail;
    if (verbose) printf("'%s' -> '%s'\n", src, dst);
    return 0;

fail:
    fprintf(stderr, "ln: '%s' -> '%s': %s\n", src, dst, strerror(errno));
    return 1;
}

int cmd_ln(int argc, char **argv) {
    static const struct option options[] = {
        {"symbolic", no_argument, NULL, 's'},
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
    while ((c = getopt_long(argc, argv, "sifvt:Th", options, NULL)) != -1) {
        if (c == 's') symbolic = 1;
        else if (c == 'i' || c == 'f') overwrite = c;
        else if (c == 'v') verbose = 1;
        else if (c == 't') dir = optarg;
        else if (c == 'T') direct = 1;
        else if (c == 'h') {
            puts("Usage: ln [OPTIONS] SOURCE [DEST]\n"
                 "       ln [OPTIONS] SOURCE... DIRECTORY\n"
                 "       ln [OPTIONS] -t DIR SOURCE...\n"
                 "Create hard links by default. Omit DEST to link in the current directory.\n"
                 "\n"
                 "  -s, --symbolic              Create symbolic links instead of hard links\n"
                 "  -i, --interactive           Ask before replacing an existing file\n"
                 "  -f, --force                 Replace existing files without prompting\n"
                 "  -t, --target-directory DIR  Link all sources into DIR\n"
                 "  -T, --no-target-directory   Treat DEST as a literal path\n"
                 "  -v, --verbose               Show each link created\n"
                 "  -h, --help                  Show this help\n"
                 "\n"
                 "A relative symbolic link is resolved from the directory containing the link.\n"
                 "Example: ln -s ../notes.txt docs/notes.txt");
            return 0;
        } else return 1;
    }
    if (!dir && argc - optind == 1) dir = ".";
    return cu_targets("ln", argc - optind, argv + optind, dir, direct, ln_one);
}
