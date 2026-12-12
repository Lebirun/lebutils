#include <getopt.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "cu.h"

static int cat_copy(FILE *in) {
    char buf[4096];
    ssize_t n;

    while ((n = read(fileno(in), buf, sizeof(buf))) > 0) {
        if (fwrite(buf, 1, n, stdout) != (size_t)n || fflush(stdout)) return 1;
    }
    return n < 0;
}

int cmd_cat(int argc, char **argv) {
    static const struct option options[] = {
        {"number", no_argument, NULL, 'n'},
        {"number-nonblank", no_argument, NULL, 'b'},
        {"squeeze-blank", no_argument, NULL, 's'},
        {"show-ends", no_argument, NULL, 'E'},
        {"show-tabs", no_argument, NULL, 'T'},
        {"help", no_argument, NULL, 'h'},
        {0}
    };
    int number, nonblank, squeeze, ends, tabs, start, blank, c, i, rc, error;
    unsigned long line;
    const char *path;
    FILE *in;

    number = nonblank = squeeze = ends = tabs = blank = rc = 0;
    start = line = 1;
    while ((c = getopt_long(argc, argv, "nbsETh", options, NULL)) != -1) {
        if (c == 'n') number = 1;
        else if (c == 'b') nonblank = 1;
        else if (c == 's') squeeze = 1;
        else if (c == 'E') ends = 1;
        else if (c == 'T') tabs = 1;
        else if (c == 'h') {
            puts("Usage: cat [OPTIONS] [FILE]...\n"
                 "Copy files to standard output. Use - or omit FILE to read standard input.\n"
                 "\n"
                 "  -n, --number           Number all lines\n"
                 "  -b, --number-nonblank  Number only nonempty lines, overriding -n\n"
                 "  -s, --squeeze-blank    Replace consecutive empty lines with one\n"
                 "  -E, --show-ends        Mark line endings with $\n"
                 "  -T, --show-tabs        Display tabs as ^I\n"
                 "  -h, --help             Show this help");
            return 0;
        } else return 1;
    }

    i = optind;
    do {
        path = i < argc ? argv[i] : "-";
        in = strcmp(path, "-") == 0 ? stdin : fopen(path, "r");
        if (!in) {
            fprintf(stderr, "cat: cannot open '%s'\n", path);
            rc = 1;
            continue;
        }
        if (cu_output_is_input(fileno(in))) {
            fprintf(stderr, "cat: %s is the output file\n", path);
            if (in != stdin) fclose(in);
            rc = 1;
            continue;
        }
        if (!number && !nonblank && !squeeze && !ends && !tabs) {
            error = cat_copy(in);
        } else {
            while ((c = getc_unlocked(in)) != EOF) {
                if (start) {
                    if (squeeze && blank && c == '\n') continue;
                    blank = c == '\n';
                    if (nonblank ? !blank : number) printf("%6lu\t", line++);
                }
                start = c == '\n';
                if (ends && start) putchar('$');
                if (tabs && c == '\t') fputs("^I", stdout);
                else if (putchar_unlocked(c) == EOF) break;
            }
            error = ferror(in);
        }
        if (in != stdin) fclose(in);
        if (ferror(stdout)) break;
        if (error) {
            fprintf(stderr, "cat: read error on '%s'\n", path);
            rc = 1;
        }
    } while (++i < argc);
    if (fflush(stdout) || ferror(stdout)) {
        fprintf(stderr, "cat: write error\n");
        return 1;
    }
    return rc;
}
