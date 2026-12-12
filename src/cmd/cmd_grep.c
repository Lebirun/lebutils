#define _GNU_SOURCE
#include <getopt.h>
#include <regex.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "cu.h"

int cmd_grep(int argc, char **argv) {
    static const struct option options[] = {
        {"help", no_argument, NULL, 'h'},
        {"ignore-case", no_argument, NULL, 'i'},
        {"invert-match", no_argument, NULL, 'v'},
        {"line-number", no_argument, NULL, 'n'},
        {"count", no_argument, NULL, 'c'},
        {"quiet", no_argument, NULL, 'q'},
        {"files-with-matches", no_argument, NULL, 'l'},
        {"line-regexp", no_argument, NULL, 'x'},
        {"fixed-strings", no_argument, NULL, 'F'},
        {"extended-regexp", no_argument, NULL, 'E'},
        {"basic-regexp", no_argument, NULL, 'G'},
        {"with-filename", no_argument, NULL, 'H'},
        {"no-filename", no_argument, NULL, 'N'},
        {0}
    };
    int fold, invert, numbers, counts, quiet, list, exact, names, mode;
    int opt, i, matched, found, error, status;
    const char *pattern, *path, *label;
    char *line, message[128];
    size_t cap, len, lineno, matches;
    ssize_t n;
    FILE *in;
    regex_t regex;
    regmatch_t span;

    fold = invert = numbers = counts = quiet = list = exact = 0;
    names = -1;
    mode = 'F';
    while ((opt = getopt_long(argc, argv, "hivncqlxFEGHN", options, NULL)) != -1) {
        if (opt == 'i') fold = 1;
        else if (opt == 'v') invert = 1;
        else if (opt == 'n') numbers = 1;
        else if (opt == 'c') counts = 1;
        else if (opt == 'q') quiet = 1;
        else if (opt == 'l') list = 1;
        else if (opt == 'x') exact = 1;
        else if (opt == 'H' || opt == 'N') names = opt == 'H';
        else if (opt == 'F' || opt == 'E' || opt == 'G') mode = opt;
        else if (opt == 'h') {
            puts("Usage: grep [OPTIONS] PATTERN [FILE]...\n"
                 "Print matching lines. Read standard input for - or when no files are given.\n"
                 "\n"
                 "  -F, --fixed-strings       Match literal text (default)\n"
                 "  -G, --basic-regexp        Use a basic regular expression\n"
                 "  -E, --extended-regexp     Use an extended regular expression\n"
                 "  -x, --line-regexp         Require a whole-line match\n"
                 "  -i, --ignore-case         Ignore case\n"
                 "  -v, --invert-match        Select lines that do not match\n"
                 "  -n, --line-number         Show line numbers starting at 1\n"
                 "  -H, --with-filename       Always prefix lines with the filename\n"
                 "  -N, --no-filename         Omit filename prefixes\n"
                 "  -c, --count               Count selected lines per file\n"
                 "  -l, --files-with-matches  Print names of files with a selected line\n"
                 "  -q, --quiet               Stop at the first match without printing it\n"
                 "  -h, --help                Show this help\n"
                 "\n"
                 "Use -- before a pattern starting with -, as in grep -- -v file.txt\n"
                 "Example: grep -Ein '^(warn|error)' log.txt\n"
                 "Exit status: 0 for a match, 1 for no match, 2 for an error.");
            return 0;
        } else return 2;
    }
    if (optind == argc) {
        fprintf(stderr, "grep: missing pattern\n"
                        "Usage: grep [OPTIONS] PATTERN [FILE]...\n"
                        "Try 'grep --help' for more information.\n");
        return 2;
    }
    pattern = argv[optind++];
    if (mode != 'F') {
        status = regcomp(&regex, pattern, (mode == 'E' ? REG_EXTENDED : 0) |
                        (fold ? REG_ICASE : 0));
        if (status) {
            regerror(status, &regex, message, sizeof(message));
            fprintf(stderr, "grep: %s\n", message);
            return 2;
        }
    }
    if (names < 0) names = argc - optind > 1;
    line = NULL;
    cap = found = error = 0;
    i = optind;
    do {
        path = i < argc ? argv[i] : "-";
        in = strcmp(path, "-") == 0 ? stdin : fopen(path, "r");
        if (!in) {
            fprintf(stderr, "grep: cannot open '%s'\n", path);
            error = 1;
            continue;
        }
        label = in == stdin ? "(standard input)" : path;
        lineno = matches = 0;
        while ((n = getline(&line, &cap, in)) >= 0) {
            lineno++;
            len = n;
            if (len && line[len - 1] == '\n') line[--len] = '\0';
            if (mode != 'F') {
                status = regexec(&regex, line, 1, &span, 0);
                if (status && status != REG_NOMATCH) {
                    regerror(status, &regex, message, sizeof(message));
                    fprintf(stderr, "grep: %s\n", message);
                    error = 1;
                    break;
                }
                matched = !status && (!exact || (!span.rm_so && (size_t)span.rm_eo == len));
            } else if (exact) {
                matched = (fold ? strcasecmp(line, pattern) : strcmp(line, pattern)) == 0;
            } else {
                matched = (fold ? strcasestr(line, pattern) : strstr(line, pattern)) != NULL;
            }
            if (matched == invert) continue;
            found = 1;
            matches++;
            if (quiet) break;
            if (list) {
                puts(label);
                break;
            }
            if (counts) continue;
            if (names) printf("%s:", label);
            if (numbers) printf("%zu:", lineno);
            fwrite(line, 1, len, stdout);
            if (putchar('\n') == EOF) break;
        }
        if (ferror(in) || (n < 0 && !feof(in))) {
            fprintf(stderr, "grep: read error on '%s'\n", path);
            error = 1;
        }
        if (in != stdin) fclose(in);
        if (quiet && found) break;
        if (counts && !quiet && !list) {
            if (names) printf("%s:", label);
            printf("%zu\n", matches);
        }
        if (ferror(stdout)) break;
    } while (++i < argc);
    free(line);
    if (mode != 'F') regfree(&regex);
    if (fflush(stdout) || ferror(stdout)) {
        fprintf(stderr, "grep: write error\n");
        return 2;
    }
    if (quiet && found) return 0;
    return error ? 2 : !found;
}
