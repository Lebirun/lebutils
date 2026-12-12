#include <dirent.h>
#include <errno.h>
#include <fnmatch.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "cu.h"

static const char *pattern, *pathname;
static int name_flags, path_flags, empty, zero, depth_first, quit, finished;
static unsigned long minimum, maximum = ULONG_MAX;
static mode_t type;

static int find_walk(const char *path, unsigned long depth) {
    struct stat st;
    struct dirent *entry;
    DIR *dir;
    char *child;
    int match, descend, rc;

    if (lstat(path, &st)) {
        perror(path);
        return 1;
    }
    match = depth >= minimum && (!type || (st.st_mode & S_IFMT) == type) &&
            (!pattern || !fnmatch(pattern, cu_basename(path), name_flags)) &&
            (!pathname || !fnmatch(pathname, path, path_flags));
    descend = S_ISDIR(st.st_mode) && depth < maximum;
    if (empty && !S_ISDIR(st.st_mode)) match &= S_ISREG(st.st_mode) && !st.st_size;
    rc = 0;
    if (match && !depth_first && !(empty && S_ISDIR(st.st_mode))) {
        printf("%s%c", path, zero ? 0 : '\n');
        if (quit) finished = 1;
        match = 0;
    }
    if (!finished && (descend || (match && empty && S_ISDIR(st.st_mode)))) {
        dir = opendir(path);
        if (!dir) {
            perror(path);
            return 1;
        }
        while (!finished) {
            errno = 0;
            entry = readdir(dir);
            if (!entry) {
                if (errno) {
                    perror(path);
                    rc = 1;
                    if (empty) match = 0;
                }
                break;
            }
            if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
            if (empty) match = 0;
            if (!descend) break;
            child = cu_join(path, entry->d_name);
            if (!child) {
                fprintf(stderr, "find: out of memory\n");
                rc = 1;
                break;
            }
            rc |= find_walk(child, depth + 1);
            free(child);
        }
        closedir(dir);
    }
    if (!finished && match) {
        printf("%s%c", path, zero ? 0 : '\n');
        if (quit) finished = 1;
    }
    return rc;
}

int cmd_find(int argc, char **argv) {
    static const mode_t types[] = {S_IFREG, S_IFDIR, S_IFLNK, S_IFIFO, S_IFCHR, S_IFBLK, S_IFSOCK};
    const char *letters, *arg, *value, *pos;
    char *end;
    unsigned long depth;
    int i, paths, rc, literal;

    letters = "fdlpcbs";
    paths = literal = 0;
    for (i = 1; i < argc; i++) {
        arg = argv[i];
        if (literal || *arg != '-' || !arg[1]) argv[++paths] = argv[i];
        else if (!strcmp(arg, "--")) literal = 1;
        else if (!strcmp(arg, "-h") || !strcmp(arg, "--help")) {
            puts("Usage: find [PATH]... [TESTS] [ACTIONS]\n"
                 "Search from PATH (default .) and print entries that pass every test.\n"
                 "\n"
                 "  -name GLOB    Match the entry name\n"
                 "  -iname GLOB   Match the name ignoring case\n"
                 "  -path GLOB    Match the full path\n"
                 "  -ipath GLOB   Match the path ignoring case\n"
                 "  -type TYPE    Select files (f), directories (d), links (l), pipes (p),\n"
                 "                character devices (c), block devices (b) or sockets (s)\n"
                 "  -empty        Match empty files or directories\n"
                 "  -mindepth N   Skip matches above level N (starting paths are level 0)\n"
                 "  -maxdepth N   Descend at most N levels\n"
                 "  -depth        Visit directory contents before the directory\n"
                 "  -print        Print each matching path on its own line (default)\n"
                 "  -print0       End each path with a NUL byte\n"
                 "  -quit         Stop after the first match\n"
                 "  -h, --help    Show this help\n"
                 "\n"
                 "Example: find . -type f -name '*.c'");
            return 0;
        } else if (!strcmp(arg, "-empty")) empty = 1;
        else if (!strcmp(arg, "-depth")) depth_first = 1;
        else if (!strcmp(arg, "-print")) zero = 0;
        else if (!strcmp(arg, "-print0")) zero = 1;
        else if (!strcmp(arg, "-quit")) quit = 1;
        else {
            if (++i == argc) goto invalid;
            value = argv[i];
            if (!strcmp(arg, "-name") || !strcmp(arg, "-iname")) {
                pattern = value;
                name_flags = arg[1] == 'i' ? FNM_CASEFOLD : 0;
            } else if (!strcmp(arg, "-path") || !strcmp(arg, "-ipath")) {
                pathname = value;
                path_flags = arg[1] == 'i' ? FNM_CASEFOLD : 0;
            } else if (!strcmp(arg, "-type")) {
                pos = strchr(letters, *value);
                if (!pos || !*value || value[1]) goto invalid;
                type = types[pos - letters];
            } else if (!strcmp(arg, "-mindepth") || !strcmp(arg, "-maxdepth")) {
                errno = 0;
                depth = strtoul(value, &end, 10);
                if (*value < '0' || *value > '9' || *end || errno) goto invalid;
                if (arg[2] == 'i') minimum = depth;
                else maximum = depth;
            } else goto invalid;
        }
    }
    rc = paths ? 0 : find_walk(".", 0);
    for (i = 1; i <= paths && !finished; i++) rc |= find_walk(argv[i], 0);
    if (fflush(stdout) || ferror(stdout)) return 1;
    return rc;

invalid:
    fprintf(stderr, "find: invalid or incomplete expression '%s'\n", arg);
    return 1;
}
