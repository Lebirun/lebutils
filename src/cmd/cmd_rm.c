#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "cu.h"

static int recursive, empty_dirs, prompt, verbose;
static struct stat root;

static int remove_one(int parent, const char *name, const char *path) {
    struct stat st, opened;
    DIR *dir;
    struct dirent *entry;
    char *names, *grown, *child;
    size_t len, cap, n, pos;
    int fd, directory, rc;

    if (fstatat(parent, name, &st, AT_SYMLINK_NOFOLLOW)) goto fail;
    directory = S_ISDIR(st.st_mode);
    if (directory && recursive && st.st_dev == root.st_dev && st.st_ino == root.st_ino) {
        fprintf(stderr, "rm: refusing to remove the root directory\n");
        return 1;
    }
    if (directory && !recursive && !empty_dirs) {
        errno = EISDIR;
        goto fail;
    }
    if (prompt == 'i' && !cu_confirm("rm: remove", path)) return 0;
    if (directory && recursive) {
        fd = openat(parent, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW);
        if (fd < 0) goto fail;
        if (fstat(fd, &opened) || opened.st_dev != st.st_dev || opened.st_ino != st.st_ino) {
            close(fd);
            fprintf(stderr, "rm: directory changed '%s'\n", path);
            return 1;
        }
        dir = fdopendir(fd);
        if (!dir) {
            close(fd);
            goto fail;
        }
        names = NULL;
        len = cap = rc = 0;
        for (;;) {
            errno = 0;
            entry = readdir(dir);
            if (!entry) {
                if (errno) rc = 1;
                break;
            }
            if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
            n = strlen(entry->d_name) + 1;
            if (n > cap - len) {
                if (len > SIZE_MAX / 2 - n) {
                    rc = 1;
                    break;
                }
                cap = (len + n) * 2;
                grown = realloc(names, cap);
                if (!grown) {
                    rc = 1;
                    break;
                }
                names = grown;
            }
            memcpy(names + len, entry->d_name, n);
            len += n;
        }
        if (rc) fprintf(stderr, "rm: cannot read directory '%s'\n", path);
        else {
            for (pos = 0; pos < len; pos += strlen(names + pos) + 1) {
                child = cu_join(path, names + pos);
                if (!child) {
                    fprintf(stderr, "rm: out of memory\n");
                    rc = 1;
                    break;
                }
                rc |= remove_one(fd, names + pos, child);
                free(child);
            }
        }
        free(names);
        closedir(dir);
        if (rc) return 1;
    }
    if (unlinkat(parent, name, directory ? AT_REMOVEDIR : 0)) goto fail;
    if (verbose) printf("removed '%s'\n", path);
    return 0;

fail:
    if (prompt == 'f' && errno == ENOENT) return 0;
    fprintf(stderr, "rm: cannot remove '%s': %s\n", path, strerror(errno));
    return 1;
}

int cu_remove_tree(const char *path) {
    if (stat("/", &root)) {
        perror("/");
        return 1;
    }
    recursive = 1;
    prompt = 'f';
    return remove_one(AT_FDCWD, path, path);
}

#ifdef CONFIG_CMD_RM
int cmd_rm(int argc, char **argv) {
    static const struct option options[] = {
        {"recursive", no_argument, NULL, 'r'},
        {"force", no_argument, NULL, 'f'},
        {"interactive", no_argument, NULL, 'i'},
        {"dir", no_argument, NULL, 'd'},
        {"verbose", no_argument, NULL, 'v'},
        {"help", no_argument, NULL, 'h'},
        {0}
    };
    int c, rc;
    const char *base;
    char *path;
    size_t len;

    while ((c = getopt_long(argc, argv, "rRfidvh", options, NULL)) != -1) {
        if (c == 'r' || c == 'R') recursive = 1;
        else if (c == 'f' || c == 'i') prompt = c;
        else if (c == 'd') empty_dirs = 1;
        else if (c == 'v') verbose = 1;
        else if (c == 'h') {
            puts("Usage: rm [OPTIONS] FILE...\n"
                 "Remove files. Use -- before names starting with a dash.\n"
                 "\n"
                 "  -R, -r, --recursive  Remove directories and their contents\n"
                 "  -d, --dir            Remove empty directories\n"
                 "  -i, --interactive    Ask before each removal\n"
                 "  -f, --force          Ignore missing files and skip prompts\n"
                 "  -v, --verbose        Show each removed path\n"
                 "  -h, --help           Show this help");
            return 0;
        } else return 1;
    }
    if (optind == argc && prompt != 'f') {
        fprintf(stderr, "rm: missing operand\n"
                        "Usage: rm [OPTIONS] FILE...\n"
                        "Try 'rm --help' for more information.\n");
        return 1;
    }
    if (recursive && stat("/", &root)) {
        perror("rm: /");
        return 1;
    }
    rc = 0;
    for (; optind < argc; optind++) {
        path = argv[optind];
        len = strlen(path);
        while (len > 1 && path[len - 1] == '/') path[--len] = '\0';
        base = cu_basename(path);
        if (!*base || !strcmp(base, ".") || !strcmp(base, "..")) {
            fprintf(stderr, "rm: refusing to remove '%s'\n", path);
            rc = 1;
        } else rc |= remove_one(AT_FDCWD, path, path);
    }
    return rc;
}

#endif
