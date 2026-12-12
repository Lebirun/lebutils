#include <errno.h>
#include <getopt.h>
#include <pwd.h>
#include <grp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "cu.h"

static int private_group(const char *name, uid_t uid, gid_t gid) {
    struct group *gr;
    struct passwd *pw;
    int shared;

    gr = getgrnam(name);
    if (!gr || gr->gr_gid != gid || (gr->gr_mem && gr->gr_mem[0])) return 0;
    setpwent();
    errno = 0;
    while ((pw = getpwent()))
        if (pw->pw_gid == gid && pw->pw_uid != uid) break;
    shared = pw != NULL || errno;
    endpwent();
    return !shared;
}

int cmd_userdel(int argc, char **argv) {
    static const struct option options[] = {
        {"remove", no_argument, NULL, 'r'},
        {"dry-run", no_argument, NULL, 'n'},
        {"help", no_argument, NULL, 'h'},
        {0}
    };
    struct passwd *pw;
    struct stat st;
    const char *name;
    char *home;
    int opt, remove_home, dry, rc, remove_group;

    remove_home = dry = rc = 0;
    while ((opt = getopt_long(argc, argv, "rnh", options, NULL)) != -1) {
        if (opt == 'r') remove_home = 1;
        else if (opt == 'n') dry = 1;
        else if (opt == 'h') {
            puts("Usage: userdel [OPTIONS] USER\n"
                 "Delete a user account. Keep the home directory by default.\n"
                 "\n"
                 "  -r, --remove   Also remove the home directory\n"
                 "  -n, --dry-run  Preview changes without writing them\n"
                 "  -h, --help     Show this help");
            return 0;
        } else return 1;
    }
    if (argc - optind != 1 || getuid()) {
        fprintf(stderr, "userdel: requires root and one username\n"
                        "Usage: userdel [OPTIONS] USER\n"
                        "Try 'userdel --help' for more information.\n");
        return 1;
    }
    name = argv[optind];
    pw = getpwnam(name);
    if (!pw || !pw->pw_uid || !strcmp(name, "root")) {
        fprintf(stderr, "userdel: unknown or protected account '%s'\n", name);
        return 1;
    }
    home = NULL;
    if (remove_home) {
        if (*pw->pw_dir != '/' || !(home = cu_path_abs(pw->pw_dir)) ||
            !strcmp(home, "/") || !strcmp(home, "/root") ||
            (lstat(home, &st) ? errno != ENOENT : !S_ISDIR(st.st_mode) || st.st_uid != pw->pw_uid)) {
            fprintf(stderr, "userdel: refusing to remove home '%s'\n", pw->pw_dir);
            free(home);
            return 1;
        }
    }
    remove_group = private_group(name, pw->pw_uid, pw->pw_gid);
    if (dry) {
        printf("Would remove account '%s'\n", name);
        if (remove_group) printf("Would remove group '%s'\n", name);
        if (home) printf("Would remove home '%s'\n", home);
    } else if (cu_update_record("/etc/passwd", name, NULL) != 1) {
        fprintf(stderr, "userdel: cannot update /etc/passwd\n");
        rc = 1;
    } else {
        if (cu_update_record("/etc/shadow", name, NULL) < 0) {
            fprintf(stderr, "userdel: cannot update /etc/shadow\n");
            rc = 1;
        }
        if (remove_group && cu_update_record("/etc/group", name, NULL) < 0) {
            fprintf(stderr, "userdel: cannot update /etc/group\n");
            rc = 1;
        }
        if (home) rc |= cu_remove_tree(home);
        printf("userdel: user '%s' deleted\n", name);
    }
    free(home);
    return rc;
}
