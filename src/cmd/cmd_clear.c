#include <stdio.h>
#include <string.h>
#include "cu.h"

int cmd_clear(int argc, char **argv) {
    if (argc == 2 && (!strcmp(argv[1], "-h") || !strcmp(argv[1], "--help"))) {
        puts("Usage: clear [--scrollback]\n"
             "Clear the terminal screen.\n"
             "\n"
             "  --scrollback  Also clear the scrollback history\n"
             "  -h, --help    Show this help");
        return 0;
    }
    if (argc > 2 || (argc == 2 && strcmp(argv[1], "--scrollback"))) {
        fprintf(stderr, "Usage: clear [--scrollback]\n");
        return 1;
    }
    if (argc == 2) fputs("\033[3J", stdout);
    fputs("\033[2J\033[H", stdout);
    return fflush(stdout) || ferror(stdout);
}
