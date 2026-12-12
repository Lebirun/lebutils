#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <lebirun/syscall.h>
#include "cu.h"

static int modules(int argc, char **argv, const char *cmd, int probe, int unload) {
    static const struct option options[] = {
        {"remove", no_argument, NULL, 'r'},
        {"verbose", no_argument, NULL, 'v'},
        {"dry-run", no_argument, NULL, 'n'},
        {"quiet", no_argument, NULL, 'q'},
        {"help", no_argument, NULL, 'h'},
        {0}
    };
    int opt, dry, verbose, quiet, rc, status;
    const char *name, *action;
    char *path;

    dry = verbose = quiet = rc = 0;
    while ((opt = getopt_long(argc, argv, "rvnqh", options, NULL)) != -1) {
        if (opt == 'r' && probe) unload = 1;
        else if (opt == 'v') verbose = 1;
        else if (opt == 'n') dry = 1;
        else if (opt == 'q') quiet = 1;
        else if (opt == 'h') {
            printf("Usage: %s [OPTIONS] %s...\n", cmd, probe || unload ? "NAME" : "PATH");
            puts(probe ? "Load modules by name from /lib/lke.\n" :
                 unload ? "Unload modules by name.\n" : "Load modules from file paths.\n");
            if (probe) puts("  -r, --remove   Unload modules by name");
            puts("  -v, --verbose  Show each operation\n"
                 "  -n, --dry-run  Preview operations without making changes\n"
                 "  -q, --quiet    Suppress operation errors\n"
                 "  -h, --help     Show this help");
            return 0;
        } else {
            if (opt == 'r') fprintf(stderr, "%s: -r is only valid for modprobe\n", cmd);
            return 1;
        }
    }
    if (optind == argc) {
        fprintf(stderr, "%s: missing module\nTry '%s --help' for usage.\n", cmd, cmd);
        return 1;
    }
    if (!dry && getuid()) {
        fprintf(stderr, "%s: requires root\n", cmd);
        return 1;
    }
    action = unload ? "unload" : "load";
    for (; optind < argc; optind++) {
        name = argv[optind];
        path = NULL;
        if (!*name || ((probe || unload) && strchr(name, '/'))) {
            fprintf(stderr, "%s: invalid module '%s'\n", cmd, name);
            rc = 1;
            continue;
        }
        if (!unload) {
            if (probe) {
                if (asprintf(&path, "/lib/lke/%s.lke", name) < 0) return 1;
            } else {
                path = realpath(name, NULL);
                if (!path) {
                    if (!quiet) perror(name);
                    rc = 1;
                    continue;
                }
            }
            name = path;
        }
        if (verbose || dry) printf("%s %s\n", action, name);
        if (!dry) {
            status = leb_syscall1(unload ? LEB_SYSCALL_LKE_UNLOAD : LEB_SYSCALL_LKE_LOAD, (long)name);
            if (status < 0) {
                if (!quiet) fprintf(stderr, "%s: cannot %s '%s' (%d)\n", cmd, action, name, status);
                rc = 1;
            }
        }
        free(path);
    }
    return rc;
}

#ifdef CONFIG_CMD_INSMOD
int cmd_insmod(int argc, char **argv) {
    return modules(argc, argv, "insmod", 0, 0);
}
#endif

#ifdef CONFIG_CMD_RMMOD
int cmd_rmmod(int argc, char **argv) {
    return modules(argc, argv, "rmmod", 0, 1);
}
#endif

#ifdef CONFIG_CMD_MODPROBE
int cmd_modprobe(int argc, char **argv) {
    return modules(argc, argv, "modprobe", 1, 0);
}
#endif
