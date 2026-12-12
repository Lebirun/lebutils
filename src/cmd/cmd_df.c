#include <getopt.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <sys/statvfs.h>
#include "cu.h"

#define UNIT_KB 0
#define UNIT_MB 1
#define UNIT_GB 2
#define UNIT_HUMAN 3

static unsigned long long blocks_to_kb(unsigned long long blocks, unsigned long frsize)
{
    unsigned long long scale;

    if (frsize >= 1024) {
        scale = frsize / 1024;
        if (scale == 0) scale = 1;
        return blocks * scale;
    }

    return (blocks * (unsigned long long)frsize + 1023ULL) / 1024ULL;
}

static void fmt_human(char *out, int outsz, unsigned long long kb)
{
    unsigned long long i;
    unsigned long long d;

    if (kb >= 1073741824ULL) {
        i = kb / 1073741824ULL;
        d = (kb % 1073741824ULL) * 100ULL / 1073741824ULL;
        snprintf(out, outsz, "%llu.%02llu TB", i, d);
    } else if (kb >= 1048576ULL) {
        i = kb / 1048576ULL;
        d = (kb % 1048576ULL) * 100ULL / 1048576ULL;
        snprintf(out, outsz, "%llu.%02llu GB", i, d);
    } else if (kb >= 1024ULL) {
        i = kb / 1024ULL;
        d = (kb % 1024ULL) * 10ULL / 1024ULL;
        snprintf(out, outsz, "%llu.%llu MB", i, d);
    } else {
        snprintf(out, outsz, "%llu KB", kb);
    }
}

static void print_usage(void)
{
    puts("Usage: df [OPTIONS] [FILE]...\n"
         "Show disk usage for mounted filesystems or those containing FILE.\n"
         "\n"
         "  -a, --all             Include SquashFS mounts in the listing\n"
         "  -h, --human-readable  Choose units automatically\n"
         "  -k                    Show KiB (default)\n"
         "  -m, -M                Show MiB\n"
         "  -G                    Show GiB\n"
         "  --help                Show this help");
}

static void print_row(const char *device, const char *mountpoint, int unit_mode,
                      unsigned long long size_kb,
                      unsigned long long used_kb,
                      unsigned long long avail_kb)
{
    unsigned long long use_pct;
    unsigned long long s_i;
    unsigned long long s_d;
    unsigned long long u_i;
    unsigned long long u_d;
    unsigned long long a_i;
    unsigned long long a_d;
    char s_buf[32];
    char u_buf[32];
    char a_buf[32];

    use_pct = size_kb ? (used_kb * 100ULL / size_kb) : 0;

    switch (unit_mode) {
    case UNIT_MB:
        s_i = size_kb / 1024ULL;
        s_d = (size_kb % 1024ULL) * 100ULL / 1024ULL;
        u_i = used_kb / 1024ULL;
        u_d = (used_kb % 1024ULL) * 100ULL / 1024ULL;
        a_i = avail_kb / 1024ULL;
        a_d = (avail_kb % 1024ULL) * 100ULL / 1024ULL;
        printf("%-15s %5llu.%02llu MB %5llu.%02llu MB %5llu.%02llu MB %4llu%%  %s\n",
               device, s_i, s_d, u_i, u_d, a_i, a_d, use_pct, mountpoint);
        break;
    case UNIT_GB:
        s_i = size_kb / 1048576ULL;
        s_d = (size_kb % 1048576ULL) * 100ULL / 1048576ULL;
        u_i = used_kb / 1048576ULL;
        u_d = (used_kb % 1048576ULL) * 100ULL / 1048576ULL;
        a_i = avail_kb / 1048576ULL;
        a_d = (avail_kb % 1048576ULL) * 100ULL / 1048576ULL;
        printf("%-15s %5llu.%02llu GB %5llu.%02llu GB %5llu.%02llu GB %5llu%%  %s\n",
               device, s_i, s_d, u_i, u_d, a_i, a_d, use_pct, mountpoint);
        break;
    case UNIT_HUMAN:
        fmt_human(s_buf, sizeof(s_buf), size_kb);
        fmt_human(u_buf, sizeof(u_buf), used_kb);
        fmt_human(a_buf, sizeof(a_buf), avail_kb);
        printf("%-15s %10s %10s %10s %5llu%%  %s\n",
               device, s_buf, u_buf, a_buf, use_pct, mountpoint);
        break;
    default:
        printf("%-15s %10llu %10llu %10llu %5llu%%  %s\n",
               device, size_kb, used_kb, avail_kb, use_pct, mountpoint);
        break;
    }
}

static int print_statvfs_path(const char *device, const char *mountpoint,
                              int unit_mode)
{
    struct statvfs stfs;
    unsigned long long size_kb;
    unsigned long long used_kb;
    unsigned long long avail_kb;

    if (statvfs(mountpoint, &stfs) != 0 ||
        stfs.f_frsize == 0 || stfs.f_blocks == 0) {
        return -1;
    }

    size_kb = blocks_to_kb((unsigned long long)stfs.f_blocks, stfs.f_frsize);
    avail_kb = blocks_to_kb((unsigned long long)stfs.f_bavail, stfs.f_frsize);
    used_kb = 0;
    if (avail_kb <= size_kb) {
        used_kb = size_kb - avail_kb;
    }

    print_row(device, mountpoint, unit_mode, size_kb, used_kb, avail_kb);
    return 0;
}

int cmd_df(int argc, char **argv) {
    static const struct option options[] = {
        {"all", no_argument, NULL, 'a'},
        {"human-readable", no_argument, NULL, 'h'},
        {"help", no_argument, NULL, 256},
        {0}
    };
    int opt, unit, all, rc;
    const char *headers[] = {"1K-blocks", "MB-blocks", "GB-blocks", "Size"};
    FILE *mounts;
    char *line, *device, *path, *type, *save;
    size_t cap;

    unit = UNIT_KB;
    all = rc = 0;
    while ((opt = getopt_long(argc, argv, "ahkMmG", options, NULL)) != -1) {
        if (opt == 'a') all = 1;
        else if (opt == 'h') unit = UNIT_HUMAN;
        else if (opt == 'k') unit = UNIT_KB;
        else if (opt == 'M' || opt == 'm') unit = UNIT_MB;
        else if (opt == 'G') unit = UNIT_GB;
        else if (opt == 256) {
            print_usage();
            return 0;
        } else return 1;
    }
    printf("%-15s %10s %10s %10s %6s %s\n", "Filesystem", headers[unit],
           "Used", "Available", "Use%", "Mounted on");
    if (optind < argc) {
        for (; optind < argc; optind++) {
            path = argv[optind];
            if (print_statvfs_path(path, path, unit)) {
                fprintf(stderr, "df: cannot get usage for '%s'\n", path);
                rc = 1;
            }
        }
        return rc;
    }
    mounts = fopen("/proc/mounts", "r");
    if (!mounts) {
        perror("df: /proc/mounts");
        return 1;
    }
    line = NULL;
    cap = 0;
    while (getline(&line, &cap, mounts) >= 0) {
        device = strtok_r(line, " \t\n", &save);
        path = strtok_r(NULL, " \t\n", &save);
        type = strtok_r(NULL, " \t\n", &save);
        if (!device || !path || !type || (!all && !strcmp(type, "squashfs"))) continue;
        if (print_statvfs_path(device, path, unit)) print_row(device, path, unit, 0, 0, 0);
    }
    if (ferror(mounts)) {
        perror("df: /proc/mounts");
        rc = 1;
    }
    free(line);
    fclose(mounts);
    return rc;
}
