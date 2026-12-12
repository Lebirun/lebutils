#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "cu.h"

int cmd_touch(int argc, char **argv) {
    static const struct option options[] = {
        {"access-time", no_argument, NULL, 'a'},
        {"modification-time", no_argument, NULL, 'm'},
        {"no-create", no_argument, NULL, 'c'},
        {"reference", required_argument, NULL, 'r'},
        {"help", no_argument, NULL, 'h'},
        {0}
    };
    struct timespec times[2] = {{0, UTIME_NOW}, {0, UTIME_NOW}};
    struct stat st;
    int access_time, modify, no_create, c, fd, rc;
    const char *path;

    access_time = modify = no_create = rc = 0;
    while ((c = getopt_long(argc, argv, "amcr:h", options, NULL)) != -1) {
        if (c == 'a') access_time = 1;
        else if (c == 'm') modify = 1;
        else if (c == 'c') no_create = 1;
        else if (c == 'r') {
            if (stat(optarg, &st)) {
                perror(optarg);
                return 1;
            }
            times[0] = st.st_atim;
            times[1] = st.st_mtim;
        } else if (c == 'h') {
            puts("Usage: touch [OPTIONS] FILE...\n"
                 "Set access and modification times to the current time. Create missing files.\n"
                 "\n"
                 "  -a, --access-time        Update only the access time\n"
                 "  -m, --modification-time  Update only the modification time\n"
                 "  -c, --no-create          Skip missing files\n"
                 "  -r, --reference FILE     Copy timestamps from FILE\n"
                 "  -h, --help               Show this help");
            return 0;
        } else return 1;
    }
    if (optind == argc) {
        fprintf(stderr, "touch: missing operand\n"
                        "Usage: touch [OPTIONS] FILE...\n"
                        "Try 'touch --help' for more information.\n");
        return 1;
    }
    if (access_time && !modify) times[1].tv_nsec = UTIME_OMIT;
    if (modify && !access_time) times[0].tv_nsec = UTIME_OMIT;
    for (; optind < argc; optind++) {
        path = argv[optind];
        if (!utimensat(AT_FDCWD, path, times, 0)) continue;
        if (errno == ENOENT) {
            if (no_create) continue;
            fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0666);
            if (fd >= 0) {
                if (!close(fd) && !utimensat(AT_FDCWD, path, times, 0)) continue;
            }
        }
        fprintf(stderr, "touch: '%s': %s\n", path, strerror(errno));
        rc = 1;
    }
    return rc;
}
