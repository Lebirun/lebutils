#include <errno.h>
#include <getopt.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cu.h"

static int last_units(FILE *in, size_t count, int bytes) {
    char *buf, *next;
    size_t cap, start, used, units, first;
    int c, new_unit;

    if (!count) return 0;
    buf = NULL;
    cap = start = used = units = 0;
    new_unit = 1;
    while ((c = getc_unlocked(in)) != EOF) {
        if (new_unit && units == count) {
            do {
                used--;
                first = start;
                if (++start == cap) start = 0;
            } while (!bytes && buf[first] != '\n');
        } else if (new_unit) {
            units++;
        }
        if (used == cap) {
            next = cap > SIZE_MAX / 2 ? NULL : realloc(buf, cap ? cap * 2 : 1024);
            if (!next) {
                free(buf);
                fprintf(stderr, "tail: out of memory\n");
                return 1;
            }
            buf = next;
            if (start) memcpy(buf + cap, buf, start);
            cap = cap ? cap * 2 : 1024;
        }
        buf[(start + used) & (cap - 1)] = c;
        used++;
        new_unit = bytes || c == '\n';
    }
    first = cap - start;
    if (first > used) first = used;
    if (first) fwrite(buf + start, 1, first, stdout);
    if (used > first) fwrite(buf, 1, used - first, stdout);
    free(buf);
    return 0;
}

static int slice(int argc, char **argv, int tail) {
    static const struct option options[] = {
        {"lines", required_argument, NULL, 'n'},
        {"bytes", required_argument, NULL, 'c'},
        {"quiet", no_argument, NULL, 'q'},
        {"verbose", no_argument, NULL, 'v'},
        {"help", no_argument, NULL, 'h'},
        {0}
    };
    const char *name, *arg, *path, *label;
    char *end;
    FILE *in;
    size_t count, left;
    int opt, headers, printed, bytes, from, i, c, rc;

    name = tail ? "tail" : "head";
    count = 10;
    headers = -1;
    bytes = from = printed = rc = 0;
    optind = 1;
    for (;;) {
        arg = argv[optind];
        if (optind < argc && arg[0] == '-' && arg[1] >= '0' && arg[1] <= '9') {
            optind++;
            opt = 'n';
            arg++;
        } else {
            opt = getopt_long(argc, argv, "n:c:qvh", options, NULL);
            if (opt == -1) break;
            if (opt == 'h') {
                printf("Usage: %s [-qv] [-n NUM | -c NUM] [FILE]...\n", name);
                printf("Print the %s 10 lines by default. Read stdin for - or no FILE.\n",
                       tail ? "last" : "first");
                puts("\n  -n, --lines NUM   Print NUM lines\n"
                     "  -c, --bytes NUM   Print NUM bytes\n"
                     "  -NUM              Short for -n NUM\n"
                     "  -q, --quiet       Omit file headers\n"
                     "  -v, --verbose     Always print file headers\n"
                     "  -h, --help        Show this help");
                if (tail) puts("\nUse +NUM to start at line or byte NUM, counting from 1.\n"
                               "Example: tail -n +2 file.txt");
                return 0;
            }
            if (opt == 'q' || opt == 'v') {
                headers = opt == 'v';
                continue;
            }
            if (opt != 'n' && opt != 'c') return 1;
            arg = optarg;
        }
        bytes = opt == 'c';
        from = tail && *arg == '+';
        if (from || (tail && *arg == '-')) arg++;
        errno = 0;
        count = strtoul(arg, &end, 10);
        if (*arg < '0' || *arg > '9' || *end || errno == ERANGE) {
            fprintf(stderr, "%s: invalid count '%s'\n", name, arg);
            return 1;
        }
    }

    if (headers < 0) headers = argc - optind > 1;
    i = optind;
    do {
        path = i < argc ? argv[i] : "-";
        in = strcmp(path, "-") == 0 ? stdin : fopen(path, "r");
        if (!in) {
            fprintf(stderr, "%s: cannot open '%s'\n", name, path);
            rc = 1;
            continue;
        }
        if (headers) {
            label = in == stdin ? "standard input" : path;
            printf("%s==> %s <==\n", printed ? "\n" : "", label);
            printed = 1;
        }
        if (tail && !from) {
            rc |= last_units(in, count, bytes);
        } else {
            left = from && count ? count - 1 : count;
            while ((from || left) && (c = getc_unlocked(in)) != EOF) {
                if ((!from || !left) && putchar_unlocked(c) == EOF) break;
                if (left && (bytes || c == '\n')) left--;
            }
        }
        if (ferror(in)) {
            fprintf(stderr, "%s: read error on '%s'\n", name, path);
            rc = 1;
        }
        if (in != stdin) fclose(in);
        if (ferror(stdout)) break;
    } while (++i < argc);
    if (fflush(stdout) || ferror(stdout)) {
        fprintf(stderr, "%s: write error\n", name);
        return 1;
    }
    return rc;
}

#ifdef CONFIG_CMD_HEAD
int cmd_head(int argc, char **argv) {
    return slice(argc, argv, 0);
}
#endif

#ifdef CONFIG_CMD_TAIL
int cmd_tail(int argc, char **argv) {
    return slice(argc, argv, 1);
}
#endif
