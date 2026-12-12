#include <ctype.h>
#include <getopt.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cu.h"

static int reverse, numeric, unique, fold, blanks;

struct number {
    const char *integer, *fraction;
    size_t digits, places;
    int sign;
};

static struct number parse_number(const char *s) {
    struct number n;

    while (isblank((unsigned char)*s)) s++;
    n.sign = *s == '-' ? -1 : 1;
    if (*s == '-' || *s == '+') s++;
    while (*s == '0') s++;
    n.integer = s;
    while (isdigit((unsigned char)*s)) s++;
    n.digits = s - n.integer;
    if (*s == '.') s++;
    n.fraction = s;
    while (isdigit((unsigned char)*s)) s++;
    while (s > n.fraction && s[-1] == '0') s--;
    n.places = s - n.fraction;
    if (!n.digits && !n.places) n.sign = 0;
    return n;
}

static int compare_text(const char *x, const char *y, int insensitive) {
    unsigned char a, b;

    while (*x != '\n' && *y != '\n') {
        a = *x++;
        b = *y++;
        if (insensitive) {
            a = tolower(a);
            b = tolower(b);
        }
        if (a != b) return a - b;
    }
    return (*x != '\n') - (*y != '\n');
}

static int compare_keys(const char *x, const char *y) {
    struct number a, b;
    int r;

    if (!numeric) {
        if (blanks) {
            while (isblank((unsigned char)*x)) x++;
            while (isblank((unsigned char)*y)) y++;
        }
        return compare_text(x, y, fold);
    }
    a = parse_number(x);
    b = parse_number(y);
    if (a.sign != b.sign) return a.sign - b.sign;
    r = (a.digits > b.digits) - (a.digits < b.digits);
    if (!r) r = memcmp(a.integer, b.integer, a.digits);
    if (!r) r = memcmp(a.fraction, b.fraction, a.places < b.places ? a.places : b.places);
    if (!r) r = (a.places > b.places) - (a.places < b.places);
    return a.sign * r;
}

static int sort_cmp(const void *a, const void *b) {
    const char *x, *y;
    int r;

    x = *(char *const *)a;
    y = *(char *const *)b;
    r = compare_keys(x, y);
    if (!r && unique) return (x > y) - (x < y);
    if (!r) r = compare_text(x, y, 0);
    return reverse ? -r : r;
}

int cmd_sort(int argc, char **argv) {
    static const struct option options[] = {
        {"reverse", no_argument, NULL, 'r'},
        {"numeric-sort", no_argument, NULL, 'n'},
        {"unique", no_argument, NULL, 'u'},
        {"ignore-case", no_argument, NULL, 'f'},
        {"ignore-leading-blanks", no_argument, NULL, 'b'},
        {"help", no_argument, NULL, 'h'},
        {0}
    };
    char **lines, *buf, *next;
    const char *path;
    FILE *in;
    size_t n, i, start, len, cap, rd, size;
    int opt, file, rc;

    reverse = numeric = unique = fold = blanks = 0;
    while ((opt = getopt_long(argc, argv, "rnufbh", options, NULL)) != -1) {
        if (opt == 'r') reverse = 1;
        else if (opt == 'n') numeric = 1;
        else if (opt == 'u') unique = 1;
        else if (opt == 'f') fold = 1;
        else if (opt == 'b') blanks = 1;
        else if (opt == 'h') {
            puts("Usage: sort [OPTIONS] [FILE]...\n"
                 "Sort all input lines together. Use - or omit FILE to read standard input.\n"
                 "\n"
                 "  -r, --reverse                Reverse the sort order\n"
                 "  -n, --numeric-sort           Compare leading decimal numbers\n"
                 "  -u, --unique                 Keep the first line for each equal key\n"
                 "  -f, --ignore-case            Ignore case\n"
                 "  -b, --ignore-leading-blanks  Skip leading spaces and tabs\n"
                 "  -h, --help                   Show this help");
            return 0;
        } else return 2;
    }

    buf = NULL;
    lines = NULL;
    cap = len = 0;
    rc = 2;
    file = optind;
    do {
        path = file < argc ? argv[file] : "-";
        in = strcmp(path, "-") == 0 ? stdin : fopen(path, "r");
        if (!in) {
            fprintf(stderr, "sort: cannot open '%s'\n", path);
            goto done;
        }
        for (;;) {
            if (cap - len < 2) {
                next = cap > SIZE_MAX / 2 ? NULL : realloc(buf, cap ? cap * 2 : 4096);
                if (!next) {
                    if (in != stdin) fclose(in);
                    goto nomem;
                }
                buf = next;
                cap = cap ? cap * 2 : 4096;
            }
            rd = fread(buf + len, 1, cap - len - 1, in);
            len += rd;
            if (feof(in) || ferror(in)) break;
        }
        if (ferror(in)) {
            fprintf(stderr, "sort: read error on '%s'\n", path);
            if (in != stdin) fclose(in);
            goto done;
        }
        if (in != stdin) fclose(in);
        if (len && buf[len - 1] != '\n') buf[len++] = '\n';
    } while (++file < argc);

    n = 0;
    for (i = 0; i < len; i++) {
        if (buf[i] == '\n') n++;
    }
    if (!n) {
        free(buf);
        return 0;
    }
    if (n > SIZE_MAX / sizeof(*lines)) goto nomem;
    lines = malloc(n * sizeof(*lines));
    if (!lines) goto nomem;
    n = start = 0;
    for (i = 0; i < len; i++) {
        if (buf[i] != '\n') continue;
        lines[n++] = buf + start;
        start = i + 1;
    }
    qsort(lines, n, sizeof(*lines), sort_cmp);
    for (i = 0; i < n; i++) {
        if (unique && i && !compare_keys(lines[i - 1], lines[i])) continue;
        next = memchr(lines[i], '\n', len - (lines[i] - buf));
        size = next - lines[i] + 1;
        if (fwrite(lines[i], 1, size, stdout) != size) break;
    }
    if (fflush(stdout) || ferror(stdout)) fprintf(stderr, "sort: write error\n");
    else rc = 0;
    goto done;

nomem:
    fprintf(stderr, "sort: out of memory\n");
done:
    free(lines);
    free(buf);
    return rc;
}
