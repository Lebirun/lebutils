#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "cu.h"

int cmd_pwd(int argc, char **argv) {
    static const struct option options[] = {
        {"logical", no_argument, NULL, 'L'},
        {"physical", no_argument, NULL, 'P'},
        {"help", no_argument, NULL, 'h'},
        {0}
    };
    struct stat saved, current;
    int opt, logical;
    char *path;

    logical = 0;
    while ((opt = getopt_long(argc, argv, "LPh", options, NULL)) != -1) {
        if (opt == 'L' || opt == 'P') logical = opt == 'L';
        else if (opt == 'h') {
            puts("Usage: pwd [OPTIONS]\n"
                 "Print the current working directory.\n"
                 "\n"
                 "  -L, --logical   Use PWD if it names the current directory\n"
                 "  -P, --physical  Resolve symbolic links (default)\n"
                 "  -h, --help      Show this help");
            return 0;
        } else return 1;
    }
    if (optind < argc) {
        fprintf(stderr, "pwd: unexpected argument '%s'\n", argv[optind]);
        return 1;
    }
    path = getenv("PWD");
    if (logical && path && *path == '/' && !strstr(path, "/./") && !strstr(path, "/../") &&
        strcmp(cu_basename(path), ".") && strcmp(cu_basename(path), "..") &&
        !stat(path, &saved) && !stat(".", &current) &&
        saved.st_dev == current.st_dev && saved.st_ino == current.st_ino) {
        puts(path);
        return 0;
    }
    path = getcwd(NULL, 0);
    if (!path) {
        perror("pwd");
        return 1;
    }
    puts(path);
    free(path);
    return 0;
}
