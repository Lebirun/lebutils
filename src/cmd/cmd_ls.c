#include <fcntl.h>
#include <getopt.h>
#include <dirent.h>
#include <sys/ioctl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <pwd.h>
#include <grp.h>
#include <time.h>
#include <errno.h>
#include "cu.h"


typedef struct {
    char *name;
    struct stat *st;
} ls_entry_t;

static int all, format, human, numeric, inode, classify, reverse, order, dirs, recursive;
static int printed;

static void ls_human(char *buf, unsigned long long size) {
    const char *units = "KMGTPE";
    double v = (double)size;
    int u = 0;
    if (size < 1024) {
        sprintf(buf, "%llu", size);
        return;
    }
    v /= 1024;
    while (v >= 1024 && u < 5) {
        v /= 1024;
        u++;
    }
    if (v >= 100)
        sprintf(buf, "%.0f%c", v, units[u]);
    else
        sprintf(buf, "%.1f%c", v, units[u]);
}

static void ls_perms(char *buf, mode_t mode) {
    buf[0] = S_ISDIR(mode) ? 'd' : S_ISLNK(mode) ? 'l' : S_ISCHR(mode) ? 'c' :
             S_ISBLK(mode) ? 'b' : S_ISFIFO(mode) ? 'p' : S_ISSOCK(mode) ? 's' : '-';
    buf[1] = (mode & S_IRUSR) ? 'r' : '-';
    buf[2] = (mode & S_IWUSR) ? 'w' : '-';
    buf[3] = (mode & S_ISUID) ? ((mode & S_IXUSR) ? 's' : 'S') : ((mode & S_IXUSR) ? 'x' : '-');
    buf[4] = (mode & S_IRGRP) ? 'r' : '-';
    buf[5] = (mode & S_IWGRP) ? 'w' : '-';
    buf[6] = (mode & S_ISGID) ? ((mode & S_IXGRP) ? 's' : 'S') : ((mode & S_IXGRP) ? 'x' : '-');
    buf[7] = (mode & S_IROTH) ? 'r' : '-';
    buf[8] = (mode & S_IWOTH) ? 'w' : '-';
    buf[9] = (mode & S_ISVTX) ? ((mode & S_IXOTH) ? 't' : 'T') : ((mode & S_IXOTH) ? 'x' : '-');
    buf[10] = '\0';
}

static void ls_time(char *buf, size_t bufsz, time_t then, time_t now) {
    struct tm *tm;
    double diff;
    tm = localtime(&then);
    if (!tm) {
        snprintf(buf, bufsz, "-- --- ----");
        return;
    }
    diff = difftime(now, then);
    if (diff < 0) diff = -diff;
    if (diff < 15552000)
        strftime(buf, bufsz, "%b %e %H:%M", tm);
    else
        strftime(buf, bufsz, "%b %e  %Y", tm);
}

static const char *ls_owner(uid_t uid, char *buf, size_t bufsz) {
    struct passwd *pw;
    pw = getpwuid(uid);
    if (pw && pw->pw_name) return pw->pw_name;
    snprintf(buf, bufsz, "%u", (unsigned)uid);
    return buf;
}

static const char *ls_group(gid_t gid, char *buf, size_t bufsz) {
    struct group *gr;
    gr = getgrgid(gid);
    if (gr && gr->gr_name) return gr->gr_name;
    snprintf(buf, bufsz, "%u", (unsigned)gid);
    return buf;
}

static int compare(const void *left, const void *right) {
    const ls_entry_t *a, *b;
    int r;

    a = left;
    b = right;
    r = 0;
    if (order == 'S') r = (b->st->st_size > a->st->st_size) - (b->st->st_size < a->st->st_size);
    if (order == 't') r = (b->st->st_mtime > a->st->st_mtime) - (b->st->st_mtime < a->st->st_mtime);
    if (!r) r = strcmp(a->name, b->name);
    return reverse ? -r : r;
}

static void show(const char *dir, const char *name, const struct stat *st) {
    char perms[11], size[32], date[32], user[32], group[32];
    char *path, *link;

    if (inode) printf("%lu ", (unsigned long)st->st_ino);
    if (format == 'l') {
        ls_perms(perms, st->st_mode);
        ls_time(date, sizeof(date), st->st_mtime, time(NULL));
        if (human) ls_human(size, st->st_size);
        else snprintf(size, sizeof(size), "%lld", (long long)st->st_size);
        printf("%s %3lu ", perms, (unsigned long)st->st_nlink);
        if (numeric) printf("%u %u ", st->st_uid, st->st_gid);
        else printf("%s %s ", ls_owner(st->st_uid, user, sizeof(user)),
                    ls_group(st->st_gid, group, sizeof(group)));
        printf("%8s %s ", size, date);
    }
    fputs(name, stdout);
    if (classify) {
        if (S_ISDIR(st->st_mode)) putchar('/');
        else if (classify == 'F') {
            if (S_ISLNK(st->st_mode)) putchar('@');
            else if (S_ISFIFO(st->st_mode)) putchar('|');
            else if (S_ISSOCK(st->st_mode)) putchar('=');
            else if (S_ISREG(st->st_mode) && (st->st_mode & 0111)) putchar('*');
        }
    }
    if (format == 'l' && S_ISLNK(st->st_mode)) {
        path = dir ? cu_join(dir, name) : strdup(name);
        link = path ? cu_readlink(path) : NULL;
        if (link) printf(" -> %s", link);
        free(link);
        free(path);
    }
}

static int list_dir(const char *path, int header) {
    DIR *dir;
    struct dirent *entry;
    ls_entry_t *list, *grown;
    struct stat *st;
    struct winsize window;
    size_t count, cap, width, cols, len, i, pending;
    unsigned long long total;
    int need, rc, dots, fd;
    char *child, size[32];
    const char *name;

    dir = opendir(path);
    if (!dir) {
        perror(path);
        return 1;
    }
    fd = dirfd(dir);
    if (fd < 0) {
        perror(path);
        closedir(dir);
        return 1;
    }
    if (header) printf("%s%s:\n", printed ? "\n" : "", path);
    printed = 1;
    list = NULL;
    count = cap = total = rc = 0;
    width = 1;
    need = format == 'l' || classify || inode || recursive || order == 'S' || order == 't';
    dots = all == 'a' ? 2 : 0;
    for (;;) {
        if (dots) name = --dots ? "." : "..";
        else {
            errno = 0;
            entry = readdir(dir);
            if (!entry) {
                if (errno) {
                    perror(path);
                    rc = 1;
                }
                break;
            }
            name = entry->d_name;
            if ((!all && *name == '.') || !strcmp(name, ".") || !strcmp(name, "..")) continue;
        }
        if (count == cap) {
            if (cap > SIZE_MAX / 2 / sizeof(*list)) goto nomem;
            cap = cap ? cap * 2 : 16;
            grown = realloc(list, cap * sizeof(*list));
            if (!grown) goto nomem;
            list = grown;
        }
        st = NULL;
        if (need) {
            st = malloc(sizeof(*st));
            if (!st) goto nomem;
            if (fstatat(fd, name, st, AT_SYMLINK_NOFOLLOW)) {
                perror(name);
                free(st);
                rc = 1;
                continue;
            }
            total += st->st_blocks;
        }
        list[count].name = strdup(name);
        if (!list[count].name) {
            free(st);
            goto nomem;
        }
        list[count++].st = st;
        len = strlen(name) + 2;
        if (len > width) width = len;
    }
    closedir(dir);
    if (count && order != 'U') qsort(list, count, sizeof(*list), compare);
    if (format == 'l') {
        if (human) {
            ls_human(size, total * 512);
            printf("total %s\n", size);
        } else printf("total %llu\n", (total + 1) / 2);
    }
    cols = 1;
    if (format == 'C' && !classify && !inode) {
        if (ioctl(1, TIOCGWINSZ, &window) || !window.ws_col) window.ws_col = 80;
        cols = window.ws_col / width;
        if (!cols) cols = 1;
    }
    pending = 0;
    for (i = 0; i < count; i++) {
        name = list[i].name;
        st = list[i].st;
        show(path, name, st);
        if ((i + 1) % cols == 0 || i + 1 == count) putchar('\n');
        else printf("%*s", (int)(width - strlen(name)), "");
        if (recursive && st && S_ISDIR(st->st_mode) && strcmp(name, ".") && strcmp(name, "..")) {
            list[pending].name = list[i].name;
            list[pending++].st = NULL;
        } else free(list[i].name);
        free(st);
    }
    count = pending;
    for (i = 0; i < count; i++) {
        child = cu_join(path, list[i].name);
        if (!child) {
            fprintf(stderr, "ls: out of memory\n");
            rc = 1;
            break;
        }
        rc |= list_dir(child, 1);
        free(child);
    }
    goto done;

nomem:
    closedir(dir);
    fprintf(stderr, "ls: out of memory\n");
    rc = 1;
done:
    for (i = 0; i < count; i++) {
        free(list[i].name);
        free(list[i].st);
    }
    free(list);
    return rc;
}

int cmd_ls(int argc, char **argv) {
    static const struct option options[] = {
        {"all", no_argument, NULL, 'a'},
        {"almost-all", no_argument, NULL, 'A'},
        {"directory", no_argument, NULL, 'd'},
        {"human-readable", no_argument, NULL, 'h'},
        {"inode", no_argument, NULL, 'i'},
        {"numeric-uid-gid", no_argument, NULL, 'n'},
        {"classify", no_argument, NULL, 'F'},
        {"reverse", no_argument, NULL, 'r'},
        {"recursive", no_argument, NULL, 'R'},
        {"help", no_argument, NULL, 256},
        {0}
    };
    struct stat st;
    int opt, rc, i;

    format = isatty(1) ? 'C' : '1';
    while ((opt = getopt_long(argc, argv, "aAdlh1CniFprRStU", options, NULL)) != -1) {
        if (opt == 'a' || opt == 'A') all = opt;
        else if (opt == 'l' || opt == '1' || opt == 'C') format = opt;
        else if (opt == 'd') dirs = 1;
        else if (opt == 'h') human = 1;
        else if (opt == 'n') {
            numeric = 1;
            format = 'l';
        } else if (opt == 'i') inode = 1;
        else if (opt == 'F' || opt == 'p') classify = opt;
        else if (opt == 'r') reverse = 1;
        else if (opt == 'R') recursive = 1;
        else if (opt == 'S' || opt == 't' || opt == 'U') order = opt;
        else if (opt == 256) {
            puts("Usage: ls [OPTIONS] [FILE]...\n"
                 "List files and directory contents. The default is the current directory.\n"
                 "\n"
                 "  -a, --all              Include hidden entries, even . and ..\n"
                 "  -A, --almost-all       Include hidden entries except . and ..\n"
                 "  -d, --directory        List directories without showing their contents\n"
                 "  -R, --recursive        Descend into subdirectories\n"
                 "  -l                     Show permissions, owner, size and time\n"
                 "  -h, --human-readable   Show sizes in readable units with -l\n"
                 "  -n, --numeric-uid-gid  Use numeric user and group IDs\n"
                 "  -i, --inode            Show inode numbers\n"
                 "  -1                     Print one entry per line\n"
                 "  -C                     Arrange entries in columns\n"
                 "  -F, --classify         Append a file type indicator\n"
                 "  -p                     Append / to directory names\n"
                 "  -S                     Sort by size, largest first\n"
                 "  -t                     Sort by modification time, newest first\n"
                 "  -U                     Keep directory order\n"
                 "  -r, --reverse          Reverse the sort order\n"
                 "  --help                 Show this help\n"
                 "\n"
                 "-F marks directories /, links @, executables *, pipes | and sockets =.");
            return 0;
        } else return 1;
    }
    rc = 0;
    for (i = optind; i < argc; i++) {
        if (lstat(argv[i], &st)) {
            perror(argv[i]);
            rc = 1;
        } else if (!dirs && S_ISDIR(st.st_mode)) {
            rc |= list_dir(argv[i], recursive || argc - optind > 1);
        } else {
            show(NULL, argv[i], &st);
            putchar('\n');
            printed = 1;
        }
    }
    if (optind == argc) rc = list_dir(".", recursive);
    return fflush(stdout) || ferror(stdout) || rc;
}
