#include <errno.h>
#include <ftw.h>
#include <getopt.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include "cu.h"

static int verbose, changes, failed;
static const char *expression;
static mode_t mask, reference_mode;

static int parse_mode(mode_t old, mode_t *result) {
    const char *p;
    char *end;
    unsigned long number;
    mode_t mode, who, bits, copy;
    char op;

    p = expression;
    if (!p) {
        *result = reference_mode;
        return 0;
    }
    if (*p >= '0' && *p <= '7') {
        number = strtoul(p, &end, 8);
        if (*end || number > 07777) return 1;
        *result = number;
        return 0;
    }
    mode = old & 07777;
    for (;;) {
        who = 0;
        while (*p && strchr("ugoa", *p)) {
            if (*p == 'u') who |= 04700;
            if (*p == 'g') who |= 02070;
            if (*p == 'o') who |= 01007;
            if (*p == 'a') who |= 07777;
            p++;
        }
        if (!who) who = 07777 & ~mask;
        do {
            if (!*p || !strchr("+-=", *p)) return 1;
            op = *p++;
            bits = 0;
            if (*p && strchr("ugo", *p)) {
                copy = (mode >> (*p == 'u' ? 6 : *p == 'g' ? 3 : 0)) & 7;
                bits = copy * 0111;
                p++;
            } else {
                while (*p && strchr("rwxXst", *p)) {
                    if (*p == 'r') bits |= 0444;
                    if (*p == 'w') bits |= 0222;
                    if (*p == 'x' || (*p == 'X' && (S_ISDIR(old) || (mode & 0111)))) bits |= 0111;
                    if (*p == 's') bits |= 06000;
                    if (*p == 't') bits |= 01000;
                    p++;
                }
            }
            if (op == '=') mode &= ~who;
            if (op == '-') mode &= ~(bits & who);
            else mode |= bits & who;
        } while (*p && strchr("+-=", *p));
        if (!*p) break;
        if (*p++ != ',') return 1;
    }
    *result = mode;
    return 0;
}

static int apply(const char *path, const struct stat *st, int type, struct FTW *info) {
    mode_t mode;
    int changed;

    if (type == FTW_SL && info) return 0;
    if (type == FTW_NS || type == FTW_DNR) {
        fprintf(stderr, "chmod: cannot access '%s'\n", path);
        failed = 1;
        return 0;
    }
    if (parse_mode(st->st_mode, &mode)) return 1;
    changed = (st->st_mode & 07777) != mode;
    if (chmod(path, mode)) {
        perror(path);
        failed = 1;
    } else if (verbose || (changes && changed)) {
        printf("%s '%s' to %04o\n", changed ? "changed" : "retained", path, mode);
    }
    return 0;
}

int cmd_chmod(int argc, char **argv) {
    static const struct option options[] = {
        {"recursive", no_argument, NULL, 'R'},
        {"verbose", no_argument, NULL, 'v'},
        {"changes", no_argument, NULL, 'c'},
        {"reference", required_argument, NULL, 'r'},
        {"help", no_argument, NULL, 'h'},
        {0}
    };
    struct stat st;
    const char *ref;
    mode_t test;
    int c, recursive;

    ref = NULL;
    recursive = 0;
    while (optind < argc) {
        if (argv[optind][0] == '-' && argv[optind][1] &&
            strchr("rwxXst", argv[optind][1]) && !strchr(argv[optind], '/')) break;
        c = getopt_long(argc, argv, "+Rvch", options, NULL);
        if (c == -1) break;
        if (c == 'R') recursive = 1;
        else if (c == 'v') verbose = 1;
        else if (c == 'c') changes = 1;
        else if (c == 'r') ref = optarg;
        else if (c == 'h') {
            puts("Usage: chmod [OPTIONS] MODE FILE...\n"
                 "       chmod [OPTIONS] --reference REF FILE...\n"
                 "Change file permissions using an octal or symbolic mode.\n"
                 "\n"
                 "  --reference REF  Copy permissions from REF\n"
                 "  -R, --recursive  Apply to directories and their contents\n"
                 "  -v, --verbose    Show each processed path\n"
                 "  -c, --changes    Show only paths that changed\n"
                 "  -h, --help       Show this help\n"
                 "\n"
                 "Octal: use one digit each for owner, group and others.\n"
                 "  Add 4 for read, 2 for write and 1 for execute. For example, 640 gives\n"
                 "  the owner read/write access, the group read access and others none.\n"
                 "\n"
                 "Symbolic: combine rules with commas, as in u+x,go-w.\n"
                 "  u owner, g group, o others, a all. Omit this part to respect the umask.\n"
                 "  + adds permissions, - removes them and = replaces them.\n"
                 "  r read, w write, x execute, X execute on directories or executable files\n"
                 "\n"
                 "Examples\n"
                 "  chmod 640 notes.txt\n"
                 "  chmod u+x script.sh\n"
                 "  chmod -R go=rX docs");
            return 0;
        } else return 1;
    }
    if (argc - optind < (ref ? 1 : 2)) {
        fprintf(stderr, "chmod: missing operand\n"
                        "Usage: chmod [OPTIONS] MODE FILE...\n"
                        "Try 'chmod --help' for more information.\n");
        return 1;
    }
    if (ref) {
        if (stat(ref, &st)) {
            perror(ref);
            return 1;
        }
        reference_mode = st.st_mode & 07777;
    } else {
        expression = argv[optind++];
        mask = umask(0);
        umask(mask);
        if (parse_mode(0, &test)) {
            fprintf(stderr, "chmod: invalid mode '%s'\n", expression);
            return 1;
        }
    }
    for (; optind < argc; optind++) {
        if (recursive) {
            if (!nftw(argv[optind], apply, INT_MAX, FTW_PHYS | FTW_DEPTH)) continue;
        } else if (!stat(argv[optind], &st)) {
            apply(argv[optind], &st, FTW_F, NULL);
            continue;
        }
        perror(argv[optind]);
        failed = 1;
    }
    return failed;
}
