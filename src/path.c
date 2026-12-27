#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <lebirun/syscall.h>
#include "cu.h"

char *cu_path_abs(const char *in) {
    char *cwd, *path, *part, *end;
    size_t len, n;

    if (!in || !*in) {
        errno = EINVAL;
        return NULL;
    }
    if (*in == '/') path = strdup(in);
    else {
        cwd = getcwd(NULL, 0);
        if (!cwd) return NULL;
        path = cu_join(cwd, in);
        free(cwd);
    }
    if (!path) return NULL;
    len = 1;
    part = path;
    while (*part) {
        while (*part == '/') part++;
        end = part + strcspn(part, "/");
        n = end - part;
        if (n == 2 && !memcmp(part, "..", 2)) {
            while (len > 1 && path[len - 1] != '/') len--;
            if (len > 1) len--;
        } else if (n && !(n == 1 && *part == '.')) {
            if (len > 1) path[len++] = '/';
            memmove(path + len, part, n);
            len += n;
        }
        part = end;
    }
    path[len] = '\0';
    return path;
}

char *cu_join(const char *dir, const char *name) {
    char *result;
    size_t len, n;

    len = strlen(dir);
    n = strlen(name);
    if (len > SIZE_MAX - n - 2) return NULL;
    result = malloc(len + n + 2);
    if (!result) return NULL;
    memcpy(result, dir, len);
    if (len && dir[len - 1] != '/') result[len++] = '/';
    memcpy(result + len, name, n + 1);
    return result;
}

char *cu_readlinkat(int dirfd, const char *path) {
    char *buf;
    size_t cap;
    ssize_t n;

    for (cap = 128; cap <= SIZE_MAX / 2; cap *= 2) {
        buf = malloc(cap + 1);
        if (!buf) return NULL;
        n = readlinkat(dirfd, path, buf, cap);
        if (n >= 0 && (size_t)n < cap) {
            buf[n] = '\0';
            return buf;
        }
        free(buf);
        if (n < 0) return NULL;
    }
    errno = ENOMEM;
    return NULL;
}

char *cu_readlink(const char *path) {
    return cu_readlinkat(AT_FDCWD, path);
}

int cu_replace_link(const char *src, const char *dst, int symbolic) {
    char *tmp;
    int fd, error;

    if (asprintf(&tmp, "%s.XXXXXX", dst) < 0) return -1;
    fd = mkstemp(tmp);
    if (fd < 0) {
        free(tmp);
        return -1;
    }
    close(fd);
    error = 0;
    if (unlink(tmp) || (symbolic ? symlink(src, tmp) : link(src, tmp))) error = errno;
    else if (rename(tmp, dst)) {
        error = errno;
        unlink(tmp);
    }
    free(tmp);
    errno = error;
    return error ? -1 : 0;
}

#if defined(CONFIG_CMD_CAT) || defined(CONFIG_CMD_TEE)
int cu_output_is_input(int fd) {
    struct stat input, output;

    return !fstat(STDOUT_FILENO, &output) && S_ISREG(output.st_mode) &&
           !fstat(fd, &input) && S_ISREG(input.st_mode) &&
           input.st_dev == output.st_dev && input.st_ino == output.st_ino;
}
#endif

int cu_confirm(const char *action, const char *path) {
    int answer, c;

    fprintf(stderr, "%s '%s'? [y/N] ", action, path);
    answer = c = getchar();
    while (c != '\n' && c != EOF) c = getchar();
    return answer == 'y' || answer == 'Y';
}

int cu_targets(const char *cmd, int count, char **args, const char *dir,
               int direct, int (*apply)(const char *, const char *)) {
    const char *dst;
    char *base, *path;
    struct stat st;
    size_t len;
    int i, rc, directory;

    if (count < (dir ? 1 : 2) || (direct && (dir || count != 2))) {
        if (direct && dir) fprintf(stderr, "%s: cannot combine -t and -T\n", cmd);
        else if (direct) fprintf(stderr, "%s: -T requires one source and one destination\n", cmd);
        else if (!count) fprintf(stderr, "%s: missing source\n", cmd);
        else fprintf(stderr, "%s: missing destination after '%s'\n", cmd, args[0]);
        fprintf(stderr, "Try '%s --help' for usage.\n", cmd);
        return 1;
    }
    dst = dir ? dir : args[--count];
    if (!*dst) {
        fprintf(stderr, "%s: empty destination\n", cmd);
        return 1;
    }
    directory = !direct && !stat(dst, &st) && S_ISDIR(st.st_mode);
    if (!directory) {
        if (!dir && count == 1 && *args[0]) return apply(args[0], dst);
        fprintf(stderr, "%s: '%s' is not a directory\n", cmd, dst);
        return 1;
    }
    rc = 0;
    for (i = 0; i < count; i++) {
        if (!*args[i]) {
            fprintf(stderr, "%s: empty source\n", cmd);
            rc = 1;
            continue;
        }
        base = strdup(args[i]);
        if (!base) return 1;
        len = strlen(base);
        while (len && base[len - 1] == '/') base[--len] = '\0';
        path = cu_join(dst, cu_basename(base));
        free(base);
        if (!path) return 1;
        rc |= apply(args[i], path);
        free(path);
    }
    return rc;
}

int net_ready(void) {
    netinfo_user_t info;

    memset(&info, 0, sizeof(info));
    if ((int)leb_syscall1(LEB_SYSCALL_NET_GETINFO, (long)&info) < 0)
        return 0;
    return info.link_up && info.ipv4 != 0;
}

#if defined(CONFIG_CMD_PASSWD) || defined(CONFIG_CMD_USERDEL)
int cu_update_record(const char *path, const char *name, const char *hash) {
    struct stat st;
    FILE *in, *out;
    char *tmp, *line, *tail;
    size_t cap, length;
    ssize_t n;
    int fd, changed, error;

    in = fopen(path, "r");
    if (!in) return -1;
    if (fstat(fileno(in), &st) || asprintf(&tmp, "%s.XXXXXX", path) < 0) {
        fclose(in);
        return -1;
    }
    fd = mkstemp(tmp);
    if (fd < 0) {
        free(tmp);
        fclose(in);
        return -1;
    }
    out = fdopen(fd, "w");
    if (!out) {
        close(fd);
        unlink(tmp);
        free(tmp);
        fclose(in);
        return -1;
    }
    line = NULL;
    cap = changed = error = 0;
    length = strlen(name);
    while ((n = getline(&line, &cap, in)) >= 0) {
        if ((size_t)n > length && line[length] == ':' && !memcmp(line, name, length)) {
            if (hash) {
                tail = strchr(line + length + 1, ':');
                if (!tail || changed || fprintf(out, "%s:%s%s", name, hash, tail) < 0) {
                    error = 1;
                    break;
                }
            }
            changed = 1;
        } else if (fwrite(line, 1, n, out) != (size_t)n) {
            error = 1;
            break;
        }
    }
    if (ferror(in) || !feof(in) || fflush(out)) error = 1;
    if (!error && changed && (fchown(fd, st.st_uid, st.st_gid) || fchmod(fd, st.st_mode & 0777))) error = 1;
    if (fclose(out)) error = 1;
    fclose(in);
    free(line);
    if (!error && changed && rename(tmp, path)) error = 1;
    if (error || !changed) unlink(tmp);
    free(tmp);
    return error ? -1 : changed;
}
#endif
