#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include "cu.h"

int cmd_chroot(int argc, char **argv) {
    char *shell[3], **args;
    const char *dir;
    int pos, error;

    pos = 1;
    dir = "/";
    if (argc > 1 && (!strcmp(argv[1], "--help") || !strcmp(argv[1], "-h"))) {
        puts("Usage: chroot [OPTIONS] [--] NEWROOT [COMMAND [ARG]...]\n"
             "Run COMMAND with NEWROOT as /. Omit COMMAND to start an interactive shell.\n"
             "\n"
             "  -C, --chdir DIR  Start in absolute path DIR inside NEWROOT (default /)\n"
             "  -h, --help       Show this help");
        return 0;
    }
    if (pos < argc && (!strcmp(argv[pos], "-C") || !strcmp(argv[pos], "--chdir"))) {
        if (++pos >= argc || *argv[pos] != '/') {
            fprintf(stderr, "chroot: expected an absolute working directory\n");
            return 125;
        }
        dir = argv[pos++];
    }
    if (pos < argc && !strcmp(argv[pos], "--")) pos++;
    else if (pos < argc && *argv[pos] == '-') {
        fprintf(stderr, "chroot: invalid option '%s'\n", argv[pos]);
        return 125;
    }
    if (pos == argc) {
        fprintf(stderr, "chroot: missing new root\n"
                        "Usage: chroot [OPTIONS] [--] NEWROOT [COMMAND [ARG]...]\n"
                        "Try 'chroot --help' for more information.\n");
        return 125;
    }
    if (chroot(argv[pos])) {
        perror(argv[pos]);
        return 125;
    }
    if (chdir(dir)) {
        perror(dir);
        return 125;
    }
    pos++;
    if (pos < argc) args = argv + pos;
    else {
        shell[0] = getenv("SHELL");
        if (!shell[0] || !*shell[0]) shell[0] = "/bin/sh";
        shell[1] = "-i";
        shell[2] = NULL;
        args = shell;
    }
    execvp(args[0], args);
    error = errno;
    fprintf(stderr, "chroot: cannot run '%s': %s\n", args[0], strerror(error));
    return error == ENOENT ? 127 : 126;
}
