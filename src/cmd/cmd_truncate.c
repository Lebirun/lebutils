#include <errno.h>
#include <getopt.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <limits.h>
#include "cu.h"

static int truncate_parse_size(const char *text, off_t current, off_t *result)
{
    unsigned long long value;
    unsigned long long multiplier;
    const char *p;
    char operation;

    if (!text || !*text || !result) return -1;

    operation = '=';
    p = text;
    if (*p == '+' || *p == '-') operation = *p++;
    if (*p < '0' || *p > '9') return -1;

    value = 0;
    while (*p >= '0' && *p <= '9') {
        if (value > (ULLONG_MAX - (unsigned long long)(*p - '0')) / 10ULL)
            return -1;
        value = value * 10ULL + (unsigned long long)(*p - '0');
        p++;
    }

    multiplier = 1;
    if (*p) {
        if (p[1] != '\0') return -1;
        if (*p == 'K' || *p == 'k') multiplier = 1024ULL;
        else if (*p == 'M' || *p == 'm') multiplier = 1024ULL * 1024ULL;
        else if (*p == 'G' || *p == 'g') multiplier = 1024ULL * 1024ULL * 1024ULL;
        else if (*p == 'T' || *p == 't') multiplier = 1ULL << 40;
        else return -1;
    }

    if (value > ULLONG_MAX / multiplier) return -1;
    value *= multiplier;
    if (value > (unsigned long long)LLONG_MAX) return -1;

    if (operation == '+') {
        if (current < 0 || value > (unsigned long long)(LLONG_MAX - current)) return -1;
        *result = current + (off_t)value;
    } else if (operation == '-') {
        if (current < 0 || value > (unsigned long long)current) *result = 0;
        else *result = current - (off_t)value;
    } else {
        *result = (off_t)value;
    }
    return 0;
}

int cmd_truncate(int argc, char **argv) {
    static const struct option options[] = {
        {"no-create", no_argument, NULL, 'c'},
        {"size", required_argument, NULL, 's'},
        {"reference", required_argument, NULL, 'r'},
        {"help", no_argument, NULL, 'h'},
        {0}
    };
    struct stat st;
    const char *size_text, *ref, *path;
    off_t size, base;
    int c, no_create, fd, rc;

    no_create = rc = 0;
    size_text = ref = NULL;
    base = 0;
    while ((c = getopt_long(argc, argv, "cs:r:h", options, NULL)) != -1) {
        if (c == 'c') no_create = 1;
        else if (c == 's') size_text = optarg;
        else if (c == 'r') ref = optarg;
        else if (c == 'h') {
            puts("Usage: truncate [OPTIONS] -s SIZE FILE...\n"
                 "       truncate [OPTIONS] -r REF [-s SIZE] FILE...\n"
                 "Set file lengths using -s or -r. Shrinking a file discards trailing data.\n"
                 "\n"
                 "  -s, --size SIZE      Set or adjust the length in bytes\n"
                 "  -r, --reference REF  Use the length of REF as the starting size\n"
                 "  -c, --no-create      Skip missing files\n"
                 "  -h, --help           Show this help\n"
                 "\n"
                 "K, M, G and T multiply by powers of 1024. Use + or - to adjust the\n"
                 "current size, or the size of REF when using -r. Missing files are\n"
                 "created unless you use -c.\n"
                 "\n"
                 "Examples\n"
                 "  truncate -s 1M disk.img\n"
                 "  truncate -s +4K disk.img");
            return 0;
        } else return 1;
    }
    if ((!ref && !size_text) || optind == argc) {
        fprintf(stderr, "truncate: missing size or file operand\n"
                        "Usage: truncate [OPTIONS] -s SIZE FILE...\n"
                        "       truncate [OPTIONS] -r REF [-s SIZE] FILE...\n"
                        "Try 'truncate --help' for more information.\n");
        return 1;
    }
    if (ref) {
        if (stat(ref, &st)) {
            perror(ref);
            return 1;
        }
        base = st.st_size;
    }
    if (size_text && (truncate_parse_size(size_text, base, &size) ||
        (ref && *size_text != '+' && *size_text != '-'))) {
        fprintf(stderr, "truncate: invalid size '%s'\n", size_text);
        return 1;
    }
    for (; optind < argc; optind++) {
        path = argv[optind];
        fd = open(path, O_WRONLY | (no_create ? 0 : O_CREAT), 0666);
        if (fd < 0) {
            if (no_create && errno == ENOENT) continue;
            perror(path);
            rc = 1;
            continue;
        }
        size = base;
        if (fstat(fd, &st)) {
            perror(path);
            rc = 1;
        } else if (size_text && truncate_parse_size(size_text, ref ? base : st.st_size, &size)) {
            fprintf(stderr, "truncate: invalid size for '%s'\n", path);
            rc = 1;
        } else if (ftruncate(fd, size)) {
            perror(path);
            rc = 1;
        }
        if (close(fd)) rc = 1;
    }
    return rc;
}
