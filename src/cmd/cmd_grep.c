#define _GNU_SOURCE
#include <getopt.h>
#include <regex.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include "cu.h"

static int literal_match(const char *line, const char *pattern, size_t length,
                         int fold, regmatch_t *span) {
    const char *match;

    match = fold ? strcasestr(line, pattern) : strstr(line, pattern);
    if (!match) return REG_NOMATCH;
    span->rm_so = match - line;
    span->rm_eo = span->rm_so + length;
    return 0;
}

static void print_matches(const char *line, size_t len, regmatch_t span,
                          const regex_t *regex, const char *pattern,
                          size_t pattern_len, int fold, int exact) {
    size_t cursor, offset, start, end;

    cursor = offset = 0;
    while (span.rm_so >= 0 && span.rm_eo >= span.rm_so &&
           (size_t)span.rm_eo <= len - offset) {
        start = offset + span.rm_so;
        end = offset + span.rm_eo;
        if (start != end) {
            fwrite(line + cursor, 1, start - cursor, stdout);
            fputs("\033[1;31m", stdout);
            fwrite(line + start, 1, end - start, stdout);
            fputs("\033[0m", stdout);
            cursor = end;
        }
        if (exact || !line[end]) break;
        offset = end + (start == end);
        if (regex ? regexec(regex, line + offset, 1, &span, REG_NOTBOL) :
                    literal_match(line + offset, pattern, pattern_len, fold, &span))
            break;
    }
    fwrite(line + cursor, 1, len - cursor, stdout);
}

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
        {"color", optional_argument, NULL, 256},
        {0}
    };
    int fold, invert, numbers, counts, quiet, list, exact, names, mode;
    int opt, i, matched, found, error, status, color;
    const char *pattern, *path, *label, *when = "auto";
    char *line, message[128];
    size_t cap, len, lineno, matches, pattern_len;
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
        else if (opt == 256) when = optarg;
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
                 "  --color[=WHEN]            Highlight matches (auto, always, or never)\n"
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
    pattern_len = strlen(pattern);
    color = cu_color_mode(when, isatty(STDOUT_FILENO));
    if (color < 0) {
        fprintf(stderr, "grep: invalid color mode '%s'\n", when);
        return 2;
    }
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
                span.rm_so = 0;
                span.rm_eo = pattern_len;
            } else {
                matched = !literal_match(line, pattern, pattern_len, fold, &span);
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
            if (color && !invert && (mode != 'F' || pattern_len))
                print_matches(line, len, span, mode == 'F' ? NULL : &regex,
                              pattern, pattern_len, fold, exact);
            else fwrite(line, 1, len, stdout);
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
