#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <getopt.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "cu.h"

static int matches(const char *list, long pid) {
    long value;
    char *end;
    int found;

    if (!list) return 1;
    found = 0;
    for (;;) {
        errno = 0;
        value = strtol(list, &end, 10);
        if (end == list || errno || value < INT_MIN || value > INT_MAX) return -1;
        if (value == pid) found = 1;
        if (!*end) return found;
        if (*end != ',') return -1;
        list = end + 1;
    }
}

int cmd_ps(int argc, char **argv) {
    static const struct option options[] = {
        {"all", no_argument, NULL, 'A'},
        {"pid", required_argument, NULL, 'p'},
        {"ppid", required_argument, NULL, 'P'},
        {"command", required_argument, NULL, 'C'},
        {"no-headers", no_argument, NULL, 'H'},
        {"help", no_argument, NULL, 'h'},
        {0}
    };
    DIR *dir;
    struct dirent *entry;
    FILE *file;
    char *path, *line, *name, *end, *p, state;
    const char *pids, *parents, *command;
    size_t cap;
    long pid, ppid;
    unsigned long vsz, rss;
    int opt, headers, full, rc, field, found;

    pids = parents = command = NULL;
    headers = 1;
    full = rc = found = 0;
    while ((opt = getopt_long(argc, argv, "aeAfp:P:C:Hh", options, NULL)) != -1) {
        if (opt == 'a' || opt == 'e' || opt == 'A') pids = parents = command = NULL;
        else if (opt == 'p') pids = optarg;
        else if (opt == 'P') parents = optarg;
        else if (opt == 'C') command = optarg;
        else if (opt == 'H') headers = 0;
        else if (opt == 'f') full = 1;
        else if (opt == 'h') {
            puts("Usage: ps [OPTIONS] [PIDLIST]\n"
                 "List running processes. Supply comma-separated IDs to filter the list.\n"
                 "\n"
                 "  -a, -e, -A, --all   Clear earlier filters and show all processes\n"
                 "  -p, --pid LIST      Select process IDs\n"
                 "  -P, --ppid LIST     Select parent process IDs\n"
                 "  -C, --command NAME  Match an exact command name\n"
                 "  -f                  Include resident memory in KiB\n"
                 "  -H, --no-headers    Omit column headings\n"
                 "  -h, --help          Show this help\n"
                 "\n"
                 "PIDLIST is shorthand for -p LIST. A process must match all active filters.\n"
                 "Examples\n"
                 "  ps -f 1,2\n"
                 "  ps -P 1 -C sh");
            return 0;
        } else return 1;
    }
    if (!pids && optind < argc) pids = argv[optind++];
    if (optind < argc || matches(pids, 0) < 0 || matches(parents, 0) < 0) {
        fprintf(stderr, "ps: invalid process list\n");
        return 1;
    }
    dir = opendir("/proc");
    if (!dir) {
        perror("ps: /proc");
        return 1;
    }
    if (headers) printf("  PID  PPID ST  VSZ %sCOMMAND\n", full ? "  RSS " : "");
    line = NULL;
    cap = 0;
    for (;;) {
        errno = 0;
        entry = readdir(dir);
        if (!entry) {
            if (errno) rc = 1;
            break;
        }
        pid = strtol(entry->d_name, &end, 10);
        if (end == entry->d_name || *end || !matches(pids, pid)) continue;
        if (asprintf(&path, "/proc/%s/stat", entry->d_name) < 0) {
            rc = 1;
            break;
        }
        file = fopen(path, "r");
        free(path);
        if (!file) continue;
        if (getline(&line, &cap, file) < 0) {
            fclose(file);
            continue;
        }
        fclose(file);
        name = strchr(line, '(');
        end = strrchr(line, ')');
        if (!name || !end || end <= name || end[1] != ' ' || !end[2]) continue;
        *end = '\0';
        name++;
        if (command && strcmp(command, name)) continue;
        state = end[2];
        ppid = strtol(end + 3, &p, 10);
        if (!matches(parents, ppid)) continue;
        for (field = 5; field <= 22; field++) strtoul(p, &p, 10);
        vsz = strtoul(p, &p, 10);
        rss = strtoul(p, NULL, 10);
        printf("%5ld %5ld  %c %4lu ", pid, ppid, state, vsz / 1024);
        if (full) printf("%5lu ", rss * (unsigned long)sysconf(_SC_PAGESIZE) / 1024);
        puts(name);
        found = 1;
    }
    free(line);
    closedir(dir);
    return rc || !found;
}
