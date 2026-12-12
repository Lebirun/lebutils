#include <getopt.h>
#include <lebirun/syscall.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "cu.h"

static char *lsmod_get_names(int *size_out) {
    char *names;
    int required;
    int actual;

    required = (int)leb_syscall2(LEB_SYSCALL_LKE_LIST, 0, 0);
    if (required <= 0) {
        *size_out = required;
        return NULL;
    }
    for (;;) {
        names = (char *)malloc((size_t)required);
        if (!names) {
            *size_out = -12;
            return NULL;
        }
        actual = (int)leb_syscall2(LEB_SYSCALL_LKE_LIST, (long)names, required);
        if (actual <= required) {
            if (actual < 0) {
                free(names);
                names = NULL;
            }
            *size_out = actual;
            return names;
        }
        free(names);
        required = actual;
    }
}

int cmd_lsmod(int argc, char **argv) {
    static const struct option options[] = {
        {"no-headers", no_argument, NULL, 'H'},
        {"null", no_argument, NULL, '0'},
        {"help", no_argument, NULL, 'h'},
        {0}
    };
    int opt, headers, zero, list_size;
    char *list;
    size_t pos;

    headers = 1;
    zero = 0;
    while ((opt = getopt_long(argc, argv, "H0h", options, NULL)) != -1) {
        if (opt == 'H') headers = 0;
        else if (opt == '0') zero = 1;
        else if (opt == 'h') {
            puts("Usage: lsmod [OPTIONS]\n"
                 "List loaded kernel modules.\n"
                 "\n"
                 "  -H, --no-headers  Omit column headings\n"
                 "  -0, --null        Print only names, each followed by a NUL byte\n"
                 "  -h, --help        Show this help");
            return 0;
        } else return 1;
    }
    if (optind < argc) {
        fprintf(stderr, "lsmod: unexpected operand '%s'\n", argv[optind]);
        return 1;
    }
    list = lsmod_get_names(&list_size);
    if (list_size < 0) {
        fprintf(stderr, "lsmod: list failed (%d)\n", list_size);
        return 1;
    }
    if (headers && !zero) puts(list_size ? "Module" : "No modules loaded.");
    for (pos = 0; pos < (size_t)list_size; pos += strlen(list + pos) + 1)
        printf("%s%c", list + pos, zero ? 0 : '\n');
    free(list);
    return 0;
}
