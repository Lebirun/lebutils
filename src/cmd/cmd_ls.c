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
    union {
        struct stat *st;
        mode_t mode;
    } info;
} ls_entry_t;

_Static_assert(sizeof(ls_entry_t) == sizeof(char *) + sizeof(struct stat *),
               "ls entries must fit two pointers");

static int all, format, human, numeric, inode, classify, reverse, order, dirs, recursive;
static int printed;
static int color;
static time_t listing_time;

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
    static uid_t last_uid;
    static const char *name;
    static int cached;
    struct passwd *pw;

    if (!cached || last_uid != uid) {
        pw = getpwuid(uid);
        name = pw ? pw->pw_name : NULL;
        last_uid = uid;
        cached = 1;
    }
    if (name) return name;
    snprintf(buf, bufsz, "%u", (unsigned)uid);
    return buf;
}

static const char *ls_group(gid_t gid, char *buf, size_t bufsz) {
    static gid_t last_gid;
    static const char *name;
    static int cached;
    struct group *gr;

    if (!cached || last_gid != gid) {
        gr = getgrgid(gid);
        name = gr ? gr->gr_name : NULL;
        last_gid = gid;
        cached = 1;
    }
    if (name) return name;
    snprintf(buf, bufsz, "%u", (unsigned)gid);
    return buf;
}

static int compare(const void *left, const void *right) {
    const ls_entry_t *a, *b;
    int r;

    a = left;
    b = right;
    r = 0;
    if (order == 'S') r = (b->info.st->st_size > a->info.st->st_size) -
                        (b->info.st->st_size < a->info.st->st_size);
    if (order == 't') r = (b->info.st->st_mtime > a->info.st->st_mtime) -
                        (b->info.st->st_mtime < a->info.st->st_mtime);
    if (!r) r = strcmp(a->name, b->name);
    return reverse ? -r : r;
}

static const char *ls_name_color(mode_t mode) {
    if (S_ISDIR(mode)) return "\033[1;34m";
    if (S_ISLNK(mode)) return "\033[1;36m";
    if (S_ISREG(mode) && (mode & 0111)) return "\033[1;32m";
    if (S_ISSOCK(mode)) return "\033[1;35m";
    if (S_ISFIFO(mode) || S_ISCHR(mode) || S_ISBLK(mode)) return "\033[33m";
    return NULL;
}

static void show(int fd, const char *name, const struct stat *st, mode_t mode) {
    char perms[11], size[32], date[32], user[32], group[32];
    char target[128], *link;
    const char *style;
    ssize_t length;

    if (st) mode = st->st_mode;
    if (inode) printf("%lu ", (unsigned long)st->st_ino);
    if (format == 'l') {
        ls_perms(perms, st->st_mode);
        ls_time(date, sizeof(date), st->st_mtime, listing_time);
        if (human) ls_human(size, st->st_size);
        else snprintf(size, sizeof(size), "%lld", (long long)st->st_size);
        printf("%s %3lu ", perms, (unsigned long)st->st_nlink);
        if (numeric) printf("%u %u ", st->st_uid, st->st_gid);
        else printf("%s %s ", ls_owner(st->st_uid, user, sizeof(user)),
                    ls_group(st->st_gid, group, sizeof(group)));
        printf("%8s %s ", size, date);
    }
    style = color ? ls_name_color(mode) : NULL;
    if (style) fputs(style, stdout);
    fputs(name, stdout);
    if (style) fputs("\033[0m", stdout);
    if (classify) {
        if (S_ISDIR(mode)) putchar('/');
        else if (classify == 'F') {
            if (S_ISLNK(mode)) putchar('@');
            else if (S_ISFIFO(mode)) putchar('|');
            else if (S_ISSOCK(mode)) putchar('=');
            else if (S_ISREG(mode) && (mode & 0111)) putchar('*');
        }
    }
    if (format == 'l' && S_ISLNK(mode)) {
        length = readlinkat(fd, name, target, sizeof(target));
        if (length >= 0 && (size_t)length < sizeof(target)) {
            fputs(" -> ", stdout);
            fwrite(target, 1, (size_t)length, stdout);
        } else if (length >= 0) {
            link = cu_readlinkat(fd, name);
            if (link) printf(" -> %s", link);
            free(link);
        }
    }
}

static int list_dir(const char *path, int header) {
    DIR *dir;
    struct dirent *entry;
    ls_entry_t *list, *grown;
    struct stat *st;
    struct stat colors;
    struct winsize window;
    size_t count, cap, width, cols, len, i, pending;
    unsigned long long total;
    int need, rc, dots, fd;
    mode_t mode;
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
        if (dots) {
            name = --dots ? "." : "..";
            mode = S_IFDIR;
        } else {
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
            mode = DTTOIF(entry->d_type);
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
        } else if (color && (!mode || S_ISREG(mode)) &&
                   !fstatat(fd, name, &colors, AT_SYMLINK_NOFOLLOW)) {
            mode = colors.st_mode;
        }
        list[count].name = strdup(name);
        if (!list[count].name) {
            free(st);
            goto nomem;
        }
        if (need) list[count].info.st = st;
        else list[count].info.mode = mode;
        count++;
        len = strlen(name) + 2;
        if (len > width) width = len;
    }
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
        st = need ? list[i].info.st : NULL;
        mode = need ? 0 : list[i].info.mode;
        show(fd, name, st, mode);
        if ((i + 1) % cols == 0 || i + 1 == count) putchar('\n');
        else printf("%*s", (int)(width - strlen(name)), "");
        if (recursive && st && S_ISDIR(st->st_mode) && strcmp(name, ".") && strcmp(name, "..")) {
            list[pending].name = list[i].name;
            list[pending++].info.st = NULL;
        } else free(list[i].name);
        free(st);
    }
    closedir(dir);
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
        if (need) free(list[i].info.st);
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
        {"color", optional_argument, NULL, 257},
        {0}
    };
    struct stat st;
    const char *when = "auto";
    int opt, rc, i, terminal;

    terminal = isatty(STDOUT_FILENO);
    format = terminal ? 'C' : '1';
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
        else if (opt == 257) when = optarg;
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
                 "  --color[=WHEN]         Color names (auto, always, or never)\n"
                 "  --help                 Show this help\n"
                 "\n"
                 "-F marks directories /, links @, executables *, pipes | and sockets =.");
            return 0;
        } else return 1;
    }
    color = cu_color_mode(when, terminal);
    if (color < 0) {
        fprintf(stderr, "ls: invalid color mode '%s'\n", when);
        return 1;
    }
    if (format == 'l') listing_time = time(NULL);
    setvbuf(stdout, NULL, _IOFBF, BUFSIZ);
    rc = 0;
    for (i = optind; i < argc; i++) {
        if (lstat(argv[i], &st)) {
            perror(argv[i]);
            rc = 1;
        } else if (!dirs && S_ISDIR(st.st_mode)) {
            rc |= list_dir(argv[i], recursive || argc - optind > 1);
        } else {
            show(AT_FDCWD, argv[i], &st, 0);
            putchar('\n');
            printed = 1;
        }
    }
    if (optind == argc) rc = list_dir(".", recursive);
    return fflush(stdout) || ferror(stdout) || rc;
}
