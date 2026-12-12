#include <errno.h>
#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cu.h"

static void dump_row(const unsigned char *buf, size_t count, size_t offset, int canonical) {
    size_t i;

    printf("%08zx  ", offset);
    for (i = 0; i < 16; i++) {
        if (i == 8) putchar(' ');
        if (i < count) printf("%02x ", buf[i]);
        else fputs("   ", stdout);
    }
    if (canonical) {
        fputs(" |", stdout);
        for (i = 0; i < count; i++) putchar(buf[i] >= 32 && buf[i] < 127 ? buf[i] : '.');
        putchar('|');
    }
    putchar('\n');
}

int cmd_hexdump(int argc, char **argv) {
    static const struct option options[] = {
        {"canonical", no_argument, NULL, 'C'},
        {"length", required_argument, NULL, 'n'},
        {"skip", required_argument, NULL, 's'},
        {"help", no_argument, NULL, 'h'},
        {0}
    };
    unsigned char buf[16];
    size_t count, offset, skip, limit, value;
    int opt, canonical, c, rc, i;
    const char *path;
    char *end;
    FILE *in;

    count = offset = skip = canonical = rc = 0;
    limit = SIZE_MAX;
    while ((opt = getopt_long(argc, argv, "Cn:s:h", options, NULL)) != -1) {
        if (opt == 'C') canonical = 1;
        else if (opt == 'n' || opt == 's') {
            errno = 0;
            value = strtoul(optarg, &end, 0);
            if (*optarg < '0' || *optarg > '9' || *end || errno) {
                fprintf(stderr, "hexdump: invalid byte count '%s'\n", optarg);
                return 1;
            }
            if (opt == 'n') limit = value;
            else skip = value;
        } else if (opt == 'h') {
            puts("Usage: hexdump [OPTIONS] [FILE]...\n"
                 "Show files as one hexadecimal stream. Use - or omit FILE for standard input.\n"
                 "\n"
                 "  -C, --canonical     Include an ASCII column\n"
                 "  -s, --skip OFFSET   Skip OFFSET bytes before displaying data\n"
                 "  -n, --length COUNT  Display at most COUNT bytes\n"
                 "  -h, --help          Show this help\n"
                 "\n"
                 "Use decimal, hexadecimal (0x prefix) or octal (leading 0) byte counts.\n"
                 "Example: hexdump -C -s 0x10 -n 32 file.bin");
            return 0;
        } else return 1;
    }
    i = optind;
    do {
        path = i < argc ? argv[i] : "-";
        in = !strcmp(path, "-") ? stdin : fopen(path, "r");
        if (!in) {
            perror(path);
            rc = 1;
            continue;
        }
        while (limit && (c = getc_unlocked(in)) != EOF) {
            if (skip) skip--;
            else {
                buf[count++] = c;
                limit--;
            }
            offset++;
            if (count == sizeof(buf)) {
                dump_row(buf, count, offset - count, canonical);
                count = 0;
                if (ferror(stdout)) break;
            }
        }
        if (ferror(in)) {
            perror(path);
            rc = 1;
        }
        if (in != stdin) fclose(in);
    } while (limit && !ferror(stdout) && ++i < argc);
    if (count) dump_row(buf, count, offset - count, canonical);
    if (canonical) printf("%08zx\n", offset);
    return fflush(stdout) || ferror(stdout) || rc;
}
