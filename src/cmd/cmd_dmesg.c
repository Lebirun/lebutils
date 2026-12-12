#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cu.h"

int cmd_dmesg(int argc, char **argv) {
    static const struct option options[] = {
        {"file", required_argument, NULL, 'F'},
        {"no-time", no_argument, NULL, 't'},
        {"grep", required_argument, NULL, 'g'},
        {"help", no_argument, NULL, 'h'},
        {0}
    };
    const char *path, *pattern, *message, *end;
    char *line;
    size_t cap;
    int opt, no_time, rc;
    FILE *file;

    path = "/proc/kmsg";
    pattern = NULL;
    no_time = 0;
    while ((opt = getopt_long(argc, argv, "F:tg:h", options, NULL)) != -1) {
        if (opt == 'F') path = optarg;
        else if (opt == 't') no_time = 1;
        else if (opt == 'g') pattern = optarg;
        else if (opt == 'h') {
            puts("Usage: dmesg [OPTIONS]\n"
                 "Print kernel messages.\n"
                 "\n"
                 "  -F, --file FILE  Read saved messages from FILE or - for standard input\n"
                 "  -t, --no-time    Omit timestamps\n"
                 "  -g, --grep TEXT  Match literal TEXT, respecting case\n"
                 "  -h, --help       Show this help\n"
                 "\n"
                 "Example: dmesg -t -g USB");
            return 0;
        } else return 1;
    }
    if (optind < argc) {
        fprintf(stderr, "dmesg: unexpected operand '%s'\n", argv[optind]);
        return 1;
    }
    file = !strcmp(path, "-") ? stdin : fopen(path, "r");
    if (!file) {
        perror(path);
        return 1;
    }
    line = NULL;
    cap = 0;
    while (getline(&line, &cap, file) >= 0) {
        message = line;
        if (no_time && *line == '[') {
            end = line + 1 + strspn(line + 1, " 0123456789.");
            if (*end == ']' && end > line + 1) message = end + 1 + (end[1] == ' ');
        }
        if (pattern && !strstr(message, pattern)) continue;
        if (fputs(message, stdout) == EOF) break;
    }
    rc = ferror(file) || fflush(stdout) || ferror(stdout);
    if (rc) fprintf(stderr, "dmesg: input or output error\n");
    free(line);
    if (file != stdin) fclose(file);
    return rc;
}
