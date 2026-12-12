#include <stdlib.h>
#include <getopt.h>
#include <stdio.h>
#include <string.h>
#include <lebirun/syscall.h>
#include "cu.h"

int cmd_umount(int argc, char **argv) {
    static const struct option options[] = {
        {"verbose", no_argument, NULL, 'v'},
        {"help", no_argument, NULL, 'h'},
        {0}
    };
    char *path;
    int opt, ret, verbose, rc;

    verbose = rc = 0;
    while ((opt = getopt_long(argc, argv, "vh", options, NULL)) != -1) {
        if (opt == 'v') verbose = 1;
        else if (opt == 'h') {
            puts("Usage: umount [OPTIONS] MOUNTPOINT...\n"
                 "Unmount filesystems in the order given.\n"
                 "\n"
                 "  -v, --verbose  Show each unmounted path\n"
                 "  -h, --help     Show this help");
            return 0;
        } else return 1;
    }
    if (optind == argc) {
        fprintf(stderr, "umount: missing mountpoint\n"
                        "Usage: umount [OPTIONS] MOUNTPOINT...\n"
                        "Try 'umount --help' for more information.\n");
        return 1;
    }
    for (; optind < argc; optind++) {
        path = cu_path_abs(argv[optind]);
        if (!path) {
            fprintf(stderr, "umount: invalid path '%s'\n", argv[optind]);
            rc = 1;
            continue;
        }
        ret = leb_syscall1(LEB_SYSCALL_VFS_UMOUNT, (long)path);
        if (ret < 0) {
            fprintf(stderr, "umount: %s: %s\n", path, strerror(-ret));
            rc = 1;
        } else if (verbose) printf("unmounted %s\n", path);
        free(path);
    }
    return rc;
}
