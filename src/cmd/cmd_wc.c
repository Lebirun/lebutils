#include <getopt.h>
#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include "cu.h"

enum { WC_LINES, WC_WORDS, WC_CHARS, WC_BYTES, WC_MAXLEN, WC_N };

static int wc_show[WC_N];
static unsigned long wc_total[WC_N];
static int only_total, single;

static void wc_print(const unsigned long *n, const char *name) {
    const char *sep;
    int i;

    sep = "";
    for (i = 0; i < WC_N; i++) {
        if (!wc_show[i]) continue;
        if (single) printf("%lu", n[i]);
        else printf("%s%7lu", sep, n[i]);
        sep = " ";
    }
    if (name) printf(" %s", name);
    putchar('\n');
}

static int wc_file(const char *path, const char *name) {
    FILE *f;
    unsigned long n[WC_N] = {0};
    unsigned long col;
    char buf[1024];
    size_t rd, i;
    int inword, error;
    unsigned char c;

    f = strcmp(path, "-") == 0 ? stdin : fopen(path, "r");
    if (!f) {
        fprintf(stderr, "wc: cannot open '%s'\n", path);
        return 1;
    }
    inword = 0;
    col = 0;
    while (!feof(f) && !ferror(f) && (rd = fread(buf, 1, sizeof(buf), f)) > 0) {
        n[WC_BYTES] += rd;
        for (i = 0; i < rd; i++) {
            c = (unsigned char)buf[i];
            if ((c & 0xc0) != 0x80) n[WC_CHARS]++;
            if (isspace(c)) inword = 0;
            else if (!inword) {
                inword = 1;
                n[WC_WORDS]++;
            }
            if (c == '\n' || c == '\r' || c == '\f') {
                if (c == '\n') n[WC_LINES]++;
                if (col > n[WC_MAXLEN]) n[WC_MAXLEN] = col;
                col = 0;
            } else if (c == '\t') {
                col = (col / 8 + 1) * 8;
            } else if ((c & 0xc0) != 0x80 && (c >= 0x80 || isprint(c))) {
                col++;
            }
        }
    }
    if (col > n[WC_MAXLEN]) n[WC_MAXLEN] = col;
    error = ferror(f);
    if (error) fprintf(stderr, "wc: read error on '%s'\n", path);
    if (f != stdin) fclose(f);
    for (i = 0; i < WC_MAXLEN; i++) wc_total[i] += n[i];
    if (n[WC_MAXLEN] > wc_total[WC_MAXLEN]) wc_total[WC_MAXLEN] = n[WC_MAXLEN];
    if (!only_total) wc_print(n, name);
    return error != 0;
}

int cmd_wc(int argc, char **argv) {
    static const struct option options[] = {
        {"bytes", no_argument, NULL, 'c'},
        {"chars", no_argument, NULL, 'm'},
        {"lines", no_argument, NULL, 'l'},
        {"words", no_argument, NULL, 'w'},
        {"max-line-length", no_argument, NULL, 'L'},
        {"total", required_argument, NULL, 't'},
        {"help", no_argument, NULL, 'h'},
        {0}
    };
    int opt, i, files, rc, total, fields;

    total = -1;
    only_total = 0;
    while ((opt = getopt_long(argc, argv, "clmwLh", options, NULL)) != -1) {
        if (opt == 'l') wc_show[WC_LINES] = 1;
        else if (opt == 'w') wc_show[WC_WORDS] = 1;
        else if (opt == 'm') wc_show[WC_CHARS] = 1;
        else if (opt == 'c') wc_show[WC_BYTES] = 1;
        else if (opt == 'L') wc_show[WC_MAXLEN] = 1;
        else if (opt == 't') {
            only_total = strcmp(optarg, "only") == 0;
            if (only_total || strcmp(optarg, "always") == 0) total = 1;
            else if (strcmp(optarg, "never") == 0) total = 0;
            else if (strcmp(optarg, "auto") == 0) total = -1;
            else {
                fprintf(stderr, "wc: invalid total mode '%s'\n", optarg);
                return 1;
            }
        } else if (opt == 'h') {
            puts("Usage: wc [OPTIONS] [FILE]...\n"
                 "Count lines, words and bytes by default. Use - or omit FILE for stdin.\n"
                 "\n"
                 "  -l, --lines            Count newline characters\n"
                 "  -w, --words            Count words\n"
                 "  -c, --bytes            Count bytes\n"
                 "  -m, --chars            Count characters\n"
                 "  -L, --max-line-length  Show the maximum display width\n"
                 "  --total WHEN           Use auto (multiple files), always, only or never\n"
                 "  -h, --help             Show this help");
            return 0;
        } else return 1;
    }
    fields = 0;
    for (i = 0; i < WC_N; i++) fields += wc_show[i];
    if (!fields) wc_show[WC_LINES] = wc_show[WC_WORDS] = wc_show[WC_BYTES] = 1;
    files = argc - optind;
    single = fields == 1 && (files < 2 || only_total);
    rc = files ? 0 : wc_file("-", NULL);
    for (i = optind; i < argc; i++) rc |= wc_file(argv[i], argv[i]);
    if (total == 1 || (total < 0 && files > 1)) wc_print(wc_total, only_total ? NULL : "total");
    if (fflush(stdout) || ferror(stdout)) {
        fprintf(stderr, "wc: write error\n");
        return 1;
    }
    return rc;
}
