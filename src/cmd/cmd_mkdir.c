#include <errno.h>
#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "cu.h"

static int create_dir(const char *path, mode_t mode, int parents, int verbose, int exact) {
    struct stat st;

    if (!mkdir(path, mode)) {
        if (exact && chmod(path, mode)) {
            perror(path);
            return 1;
        }
        if (verbose) printf("created directory '%s'\n", path);
        return 0;
    }
    if (parents && !stat(path, &st) && S_ISDIR(st.st_mode)) return 0;
    fprintf(stderr, "mkdir: cannot create '%s': %s\n", path, strerror(errno));
    return 1;
}

int cmd_mkdir(int argc, char **argv) {
    static const struct option options[] = {
        {"parents", no_argument, NULL, 'p'},
        {"mode", required_argument, NULL, 'm'},
        {"verbose", no_argument, NULL, 'v'},
        {"help", no_argument, NULL, 'h'},
        {0}
    };
    int parents, verbose, c, rc, error, explicit_mode;
    unsigned long mode;
    char *path, *p, *end;

    mode = 0777;
    parents = verbose = rc = explicit_mode = 0;
    while ((c = getopt_long(argc, argv, "pm:vh", options, NULL)) != -1) {
        if (c == 'p') parents = 1;
        else if (c == 'v') verbose = 1;
        else if (c == 'm') {
            explicit_mode = 1;
            mode = strtoul(optarg, &end, 8);
            if (*optarg < '0' || *optarg > '7' || *end || mode > 07777) {
                fprintf(stderr, "mkdir: invalid mode '%s'\n", optarg);
                return 1;
            }
        } else if (c == 'h') {
            puts("Usage: mkdir [OPTIONS] DIRECTORY...\n"
                 "Create one or more directories.\n"
                 "\n"
                 "  -p, --parents    Create missing parents and accept existing directories\n"
                 "  -m, --mode MODE  Set permissions using an octal mode such as 755\n"
                 "  -v, --verbose    Show each directory created\n"
                 "  -h, --help       Show this help");
            return 0;
        } else return 1;
    }
    if (optind == argc) {
        fprintf(stderr, "mkdir: missing directory\n"
                        "Usage: mkdir [OPTIONS] DIRECTORY...\n"
                        "Try 'mkdir --help' for more information.\n");
        return 1;
    }
    for (; optind < argc; optind++) {
        path = argv[optind];
        error = 0;
        if (parents) {
            for (p = path; *p; p++) {
                if (*p != '/' || p == path || p[-1] == '/' || !p[strspn(p, "/")]) continue;
                *p = '\0';
                error = create_dir(path, 0777, 1, verbose, 0);
                *p = '/';
                if (error) break;
            }
        }
        rc |= error || create_dir(path, mode, parents, verbose, explicit_mode);
    }
    return rc;
}
