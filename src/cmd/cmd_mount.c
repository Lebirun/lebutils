#include <stdlib.h>
#include <getopt.h>
#include <stdio.h>
#include <string.h>
#include <lebirun/syscall.h>
#include "cu.h"

int cmd_mount(int argc, char **argv) {
    static const struct option options[] = {
        {"types", required_argument, NULL, 't'},
        {"options", required_argument, NULL, 'o'},
        {"read-only", no_argument, NULL, 'r'},
        {"read-write", no_argument, NULL, 'w'},
        {"verbose", no_argument, NULL, 'v'},
        {"help", no_argument, NULL, 'h'},
        {0}
    };
    char *source, *target;
    const char *type;
    char *item, *save;
    unsigned long flags;
    int opt, verbose, ret;

    if (argc == 1) return vfs_mounts() < 0;
    type = "auto";
    flags = verbose = 0;
    while ((opt = getopt_long(argc, argv, "t:o:rwvh", options, NULL)) != -1) {
        if (opt == 't') type = optarg;
        else if (opt == 'r') flags |= LEB_MS_RDONLY;
        else if (opt == 'w') flags &= ~LEB_MS_RDONLY;
        else if (opt == 'v') verbose = 1;
        else if (opt == 'o') {
            item = strtok_r(optarg, ",", &save);
            if (!item) {
                fprintf(stderr, "mount: empty options\n");
                return 1;
            }
            while (item) {
                if (!strcmp(item, "ro")) flags |= LEB_MS_RDONLY;
                else if (!strcmp(item, "rw")) flags &= ~LEB_MS_RDONLY;
                else if (strcmp(item, "defaults")) {
                    fprintf(stderr, "mount: unsupported option '%s'\n", item);
                    return 1;
                }
                item = strtok_r(NULL, ",", &save);
            }
        } else if (opt == 'h') {
            puts("Usage: mount\n"
                 "       mount [OPTIONS] DEVICE DIRECTORY\n"
                 "List mounts with no arguments, or mount DEVICE at DIRECTORY.\n"
                 "\n"
                 "  -t, --types TYPE    Select the filesystem type (default auto)\n"
                 "  -o, --options LIST  Use a comma-separated list of options\n"
                 "  -r, --read-only     Mount read-only\n"
                 "  -w, --read-write    Mount read-write\n"
                 "  -v, --verbose       Show mounted paths\n"
                 "  -h, --help          Show this help\n"
                 "\n"
                 "The only options accepted by -o are ro (read-only), rw (read-write)\n"
                 "and defaults (leave the current settings unchanged).\n"
                 "The last ro, rw, -r or -w takes precedence.\n"
                 "\n"
                 "Example: mount -o ro /dev/sda1 /mnt");
            return 0;
        } else return 1;
    }
    if (argc - optind != 2 || !*type) {
        fprintf(stderr, "Usage: mount [OPTIONS] DEVICE DIRECTORY\nTry 'mount --help' for options.\n");
        return 1;
    }
    source = cu_path_abs(argv[optind]);
    target = cu_path_abs(argv[optind + 1]);
    if (!source || !target) {
        free(source);
        free(target);
        fprintf(stderr, "mount: invalid device or mountpoint\n");
        return 1;
    }
    ret = leb_syscall6(LEB_SYSCALL_VFS_MOUNT, (long)source, (long)target, (long)type, flags, 0, 0);
    if (ret < 0) {
        fprintf(stderr, "mount: %s on %s: %s\n", source, target, strerror(-ret));
    } else if (verbose) printf("mounted %s on %s\n", source, target);
    free(source);
    free(target);
    return ret < 0;
}
