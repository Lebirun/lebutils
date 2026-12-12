#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <libgen.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "cu.h"

static int recursive, verbose, overwrite, preserve, links;
static struct stat destination;

static int copy_data(const char *src, const char *dst, mode_t mode) {
    char buf[4096];
    struct stat input, output;
    ssize_t n, pos, written;
    int in, out, error;

    in = open(src, O_RDONLY);
    if (in < 0) return -1;
    out = open(dst, O_WRONLY | O_CREAT | (overwrite == 'n' ? O_EXCL : 0), mode & 0777);
    error = 0;
    if (out < 0 || fstat(in, &input) || fstat(out, &output)) error = errno;
    else if (!S_ISREG(output.st_mode) ||
             (input.st_dev == output.st_dev && input.st_ino == output.st_ino)) error = EINVAL;
    else if (output.st_size && ftruncate(out, 0)) error = errno;
    while (!error) {
        n = read(in, buf, sizeof(buf));
        if (n < 0) error = errno;
        if (n <= 0) break;
        for (pos = 0; pos < n; pos += written) {
            written = write(out, buf + pos, n - pos);
            if (written <= 0) {
                error = written ? errno : EIO;
                break;
            }
        }
    }
    if (out >= 0 && close(out) && !error) error = errno;
    close(in);
    errno = error;
    return error ? -1 : 0;
}

static int inside_source(const char *src, const char *dst, int exists) {
    char *from, *to, *path;
    size_t n;
    int result;

    path = strdup(dst);
    if (!path) return -1;
    from = realpath(src, NULL);
    to = realpath(exists ? dst : dirname(path), NULL);
    result = -1;
    if (from && to) {
        n = strlen(from);
        result = !strncmp(from, to, n) && (n == 1 || !to[n] || to[n] == '/');
    }
    free(path);
    free(from);
    free(to);
    return result;
}

static int copy_one(const char *src, const char *dst, int root) {
    struct stat st, target;
    struct timespec times[2];
    DIR *dir;
    struct dirent *entry;
    char *from, *to, *link;
    int exists, rc;
    mode_t mask;

    if ((links || (recursive && !root) ? lstat(src, &st) : stat(src, &st))) goto fail;
    exists = !lstat(dst, &target);
    if (!exists && errno != ENOENT) goto fail;
    rc = 0;
    if (S_ISDIR(st.st_mode)) {
        if (!recursive) {
            fprintf(stderr, "cp: omitting directory '%s' (use -R)\n", src);
            return 1;
        }
        if (root) {
            rc = inside_source(src, dst, exists);
            if (rc < 0) goto fail;
        }
        if (rc || (!root && st.st_dev == destination.st_dev && st.st_ino == destination.st_ino)) {
            fprintf(stderr, "cp: cannot copy a directory into itself\n");
            return 1;
        }
        if (!exists && (mkdir(dst, (st.st_mode & 0777) | 0700) || lstat(dst, &target))) goto fail;
        if (!S_ISDIR(target.st_mode) ||
            (st.st_dev == target.st_dev && st.st_ino == target.st_ino)) {
            errno = EINVAL;
            goto fail;
        }
        if (root) destination = target;
        dir = opendir(src);
        if (!dir) goto fail;
        for (;;) {
            errno = 0;
            entry = readdir(dir);
            if (!entry) {
                if (errno) {
                    perror(src);
                    rc = 1;
                }
                break;
            }
            if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
            from = cu_join(src, entry->d_name);
            to = cu_join(dst, entry->d_name);
            if (!from || !to) {
                fprintf(stderr, "cp: out of memory\n");
                rc = 1;
            } else rc |= copy_one(from, to, 0);
            free(from);
            free(to);
        }
        closedir(dir);
        if (!exists && (!preserve || rc)) {
            mask = umask(0);
            umask(mask);
            if (chmod(dst, st.st_mode & 0777 & ~mask)) goto fail;
        }
    } else {
        if (exists && (overwrite == 'n' ||
            (overwrite == 'i' && !cu_confirm("cp: overwrite", dst)))) return 0;
        if (S_ISLNK(st.st_mode)) {
            link = cu_readlink(src);
            if (!link) goto fail;
            if (exists && (S_ISDIR(target.st_mode) ||
                (target.st_dev == st.st_dev && target.st_ino == st.st_ino))) {
                free(link);
                errno = EINVAL;
                goto fail;
            }
            rc = exists ? cu_replace_link(link, dst, 1) : symlink(link, dst);
            free(link);
            if (rc) goto fail;
        } else {
            if (!S_ISREG(st.st_mode) || (exists && !S_ISREG(target.st_mode))) {
                errno = EINVAL;
                goto fail;
            }
            if (copy_data(src, dst, st.st_mode)) goto fail;
        }
    }
    if (!rc && preserve && !S_ISLNK(st.st_mode)) {
        times[0] = st.st_atim;
        times[1] = st.st_mtim;
        if (chmod(dst, st.st_mode & 0777) || utimensat(AT_FDCWD, dst, times, 0)) goto fail;
    }
    if (!rc && verbose) printf("'%s' -> '%s'\n", src, dst);
    return rc;

fail:
    fprintf(stderr, "cp: '%s' -> '%s': %s\n", src, dst, strerror(errno));
    return 1;
}

static int copy_root(const char *src, const char *dst) {
    return copy_one(src, dst, 1);
}

int cmd_cp(int argc, char **argv) {
    static const struct option options[] = {
        {"preserve", no_argument, NULL, 'p'},
        {"recursive", no_argument, NULL, 'R'},
        {"no-clobber", no_argument, NULL, 'n'},
        {"interactive", no_argument, NULL, 'i'},
        {"force", no_argument, NULL, 'f'},
        {"verbose", no_argument, NULL, 'v'},
        {"no-dereference", no_argument, NULL, 'P'},
        {"target-directory", required_argument, NULL, 't'},
        {"no-target-directory", no_argument, NULL, 'T'},
        {"help", no_argument, NULL, 'h'},
        {0}
    };
    int c, direct;
    const char *dir;

    dir = NULL;
    direct = 0;
    while ((c = getopt_long(argc, argv, "rRnifvpPt:Th", options, NULL)) != -1) {
        if (c == 'r' || c == 'R') recursive = 1;
        else if (c == 'n' || c == 'i' || c == 'f') overwrite = c;
        else if (c == 'v') verbose = 1;
        else if (c == 'p') preserve = 1;
        else if (c == 'P') links = 1;
        else if (c == 't') dir = optarg;
        else if (c == 'T') direct = 1;
        else if (c == 'h') {
            puts("Usage: cp [OPTIONS] SOURCE... DEST\n"
                 "       cp [OPTIONS] -t DIR SOURCE...\n"
                 "Copy files to DEST. Multiple sources require a destination directory.\n"
                 "\n"
                 "  -r, -R, --recursive         Copy directories recursively\n"
                 "  -p, --preserve              Preserve permissions and timestamps\n"
                 "  -P, --no-dereference        Copy symbolic links as links\n"
                 "  -n, --no-clobber            Skip existing destinations\n"
                 "  -i, --interactive           Ask before replacing an existing file\n"
                 "  -f, --force                 Replace existing files without prompting\n"
                 "  -t, --target-directory DIR  Copy all sources into DIR\n"
                 "  -T, --no-target-directory   Treat DEST as a literal path\n"
                 "  -v, --verbose               Show each copy\n"
                 "  -h, --help                  Show this help\n"
                 "\n"
                 "With -R, links inside directories are copied as links. Use -P to do the\n"
                 "same for links named on the command line.\n"
                 "Example: cp -Rp src backup");
            return 0;
        } else return 1;
    }
    return cu_targets("cp", argc - optind, argv + optind, dir, direct, copy_root);
}
