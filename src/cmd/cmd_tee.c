#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <getopt.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include "cu.h"

static int open_output(const char *path, int append) {
    struct stat src, dst;
    int fd, error;

    fd = open(path, O_WRONLY | O_CREAT | (append ? O_APPEND : 0), 0666);
    if (fd < 0) return -1;
    if (fstat(fd, &dst)) error = errno;
    else if (!S_ISREG(dst.st_mode)) return fd;
    else if (fstat(STDIN_FILENO, &src)) error = errno;
    else if (S_ISREG(src.st_mode) && src.st_dev == dst.st_dev && src.st_ino == dst.st_ino)
        error = EINVAL;
    else if (!append && dst.st_size && ftruncate(fd, 0)) error = errno;
    else return fd;
    close(fd);
    errno = error;
    return -1;
}

int cmd_tee(int argc, char **argv) {
    static const struct option options[] = {
        {"append", no_argument, NULL, 'a'},
        {"ignore-interrupts", no_argument, NULL, 'i'},
        {"help", no_argument, NULL, 'h'},
        {0}
    };
    char buf[4096];
    int *fds, opt, append, i, rc, count;
    ssize_t n, pos, written;

    append = 0;
    rc = 0;
    while ((opt = getopt_long(argc, argv, "aih", options, NULL)) != -1) {
        if (opt == 'a') append = 1;
        else if (opt == 'i') signal(SIGINT, SIG_IGN);
        else if (opt == 'h') {
            puts("Usage: tee [OPTIONS] [FILE]...\n"
                 "Copy standard input to standard output and each named file.\n"
                 "\n"
                 "  -a, --append             Append to files instead of replacing their contents\n"
                 "  -i, --ignore-interrupts  Ignore interrupt signals\n"
                 "  -h, --help               Show this help");
            return 0;
        } else return 1;
    }
    count = argc - optind + 1;
    fds = calloc(count, sizeof(*fds));
    if (!fds) return 1;
    fds[0] = STDOUT_FILENO;
    if (cu_output_is_input(STDIN_FILENO)) {
        fprintf(stderr, "tee: standard output is the input file\n");
        fds[0] = -1;
        rc = 1;
    }
    for (i = 1; i < count; i++) {
        fds[i] = open_output(argv[optind + i - 1], append);
        if (fds[i] < 0) {
            perror(argv[optind + i - 1]);
            rc = 1;
        }
    }
    for (;;) {
        n = read(STDIN_FILENO, buf, sizeof(buf));
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        for (i = 0; i < count; i++) {
            if (fds[i] < 0) continue;
            pos = 0;
            while (pos < n) {
                written = write(fds[i], buf + pos, n - pos);
                if (written < 0 && errno == EINTR) continue;
                if (written <= 0) {
                    perror(i ? argv[optind + i - 1] : "tee: stdout");
                    if (i) close(fds[i]);
                    fds[i] = -1;
                    rc = 1;
                    break;
                }
                pos += written;
            }
        }
    }
    if (n < 0) {
        perror("tee: stdin");
        rc = 1;
    }
    for (i = 1; i < count; i++) if (fds[i] >= 0 && close(fds[i])) rc = 1;
    free(fds);
    return rc;
}
