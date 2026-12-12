#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "cu.h"

static void expand(char *text) {
    char *start, saved;
    const char *value;
    int brace;

    while (*text) {
        if (*text != '$') {
            putchar(*text++);
            continue;
        }
        text++;
        if (*text == '$') {
            putchar(*text++);
            continue;
        }
        brace = *text == '{';
        if (brace) text++;
        start = text;
        if (brace) {
            while (*text && *text != '}') text++;
            if (!*text) {
                fputs(start - 2, stdout);
                return;
            }
        } else {
            while (isalnum((unsigned char)*text) || *text == '_') text++;
            if (start == text) {
                putchar('$');
                continue;
            }
        }
        saved = *text;
        *text = '\0';
        value = getenv(start);
        *text = saved;
        if (brace) text++;
        if (value) fputs(value, stdout);
    }
}

static int escapes(const char *p) {
    const char *keys, *pos;
    int base, count, value, digit;

    keys = "abefnrtv\\";
    while (*p) {
        if (*p != '\\' || !p[1]) {
            putchar(*p++);
            continue;
        }
        p++;
        if (*p == 'c') return 1;
        pos = strchr(keys, *p);
        if (pos) putchar("\a\b\033\f\n\r\t\v\\"[pos - keys]);
        else if (*p == '0' || (*p == 'x' && isxdigit((unsigned char)p[1]))) {
            base = *p == '0' ? 8 : 16;
            count = base == 8 ? 3 : 2;
            value = 0;
            while (count-- && isxdigit((unsigned char)p[1])) {
                digit = tolower((unsigned char)p[1]);
                digit = digit >= 'a' ? digit - 'a' + 10 : digit - '0';
                if (digit >= base) break;
                value = value * base + digit;
                p++;
            }
            putchar(value & 255);
        } else {
            putchar('\\');
            putchar(*p);
        }
        p++;
    }
    return 0;
}

int cmd_echo(int argc, char **argv) {
    int newline, interpret, i, start;
    const char *p;

    if (argc == 2 && !strcmp(argv[1], "--help")) {
        puts("Usage: echo [-neE] [STRING]...\n"
             "Print the strings separated by spaces.\n"
             "\n"
             "  -n      Omit the final newline\n"
             "  -e      Interpret backslash escapes\n"
             "  -E      Print backslashes literally (default)\n"
             "  --help  Show this help when used alone\n"
             "\n"
             "Escapes: \\a \\b \\e \\f \\n \\r \\t \\v \\\\ \\0NNN (octal) \\xHH (hex)\n"
             "Use \\c to stop output immediately.");
        return 0;
    }
    newline = 1;
    interpret = 0;
    for (i = 1; i < argc; i++) {
        p = argv[i];
        if (!strcmp(p, "--")) {
            i++;
            break;
        }
        if (*p++ != '-' || !*p || p[strspn(p, "neE")]) break;
        for (; *p; p++) {
            if (*p == 'n') newline = 0;
            else interpret = *p == 'e';
        }
    }
    start = i;
    for (; i < argc; i++) {
        if (i != start) putchar(' ');
        if (!interpret) expand(argv[i]);
        else if (escapes(argv[i])) {
            newline = 0;
            break;
        }
    }
    if (newline) putchar('\n');
    return fflush(stdout) || ferror(stdout);
}
