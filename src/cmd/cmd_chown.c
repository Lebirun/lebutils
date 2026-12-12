#include <errno.h>
#include <ftw.h>
#include <getopt.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <pwd.h>
#include <grp.h>
#include "cu.h"

static int verbose, changes, failed;
static uid_t owner = (uid_t)-1;
static gid_t group = (gid_t)-1;

static int parse_owner(char *arg) {
    struct passwd *pw;
    struct group *gr;
    char *part, *end;
    unsigned long id;

    part = strchr(arg, ':');
    if (part) *part++ = '\0';
    pw = NULL;
    if (*arg) {
        if (*arg >= '0' && *arg <= '9' && !arg[strspn(arg, "0123456789")]) {
            id = strtoul(arg, &end, 10);
            if (*end || id >= (uid_t)-1) return 1;
            owner = id;
        } else {
            pw = getpwnam(arg);
            if (!pw) return 1;
            owner = pw->pw_uid;
        }
    }
    if (part && *part) {
        if (*part >= '0' && *part <= '9' && !part[strspn(part, "0123456789")]) {
            id = strtoul(part, &end, 10);
            if (*end || id >= (gid_t)-1) return 1;
            group = id;
        } else {
            gr = getgrnam(part);
            if (!gr) return 1;
            group = gr->gr_gid;
        }
    } else if (part) {
        if (!pw && owner != (uid_t)-1) pw = getpwuid(owner);
        if (!pw) return 1;
        group = pw->pw_gid;
    }
    return owner == (uid_t)-1 && group == (gid_t)-1;
}

static int apply(const char *path, const struct stat *st, int type, struct FTW *info) {
    int changed;

    if (type == FTW_SL && info) return 0;
    if (type == FTW_NS || type == FTW_DNR) {
        fprintf(stderr, "chown: cannot access '%s'\n", path);
        failed = 1;
        return 0;
    }
    changed = (owner != (uid_t)-1 && owner != st->st_uid) ||
              (group != (gid_t)-1 && group != st->st_gid);
    if (chown(path, owner, group)) {
        perror(path);
        failed = 1;
    } else if (verbose || (changes && changed)) {
        printf("%s '%s'\n", changed ? "changed" : "retained", path);
    }
    return 0;
}

int cmd_chown(int argc, char **argv) {
    static const struct option options[] = {
        {"recursive", no_argument, NULL, 'R'},
        {"verbose", no_argument, NULL, 'v'},
        {"changes", no_argument, NULL, 'c'},
        {"reference", required_argument, NULL, 'r'},
        {"help", no_argument, NULL, 'h'},
        {0}
    };
    struct stat st;
    const char *ref;
    int c, recursive;

    ref = NULL;
    recursive = 0;
    while ((c = getopt_long(argc, argv, "+Rvch", options, NULL)) != -1) {
        if (c == 'R') recursive = 1;
        else if (c == 'v') verbose = 1;
        else if (c == 'c') changes = 1;
        else if (c == 'r') ref = optarg;
        else if (c == 'h') {
            puts("Usage: chown [OPTIONS] OWNER[:GROUP] FILE...\n"
                 "       chown [OPTIONS] --reference REF FILE...\n"
                 "Change file ownership using names or numeric IDs.\n"
                 "\n"
                 "  --reference REF  Copy owner and group from REF\n"
                 "  -R, --recursive  Apply to directories and their contents\n"
                 "  -v, --verbose    Show each processed path\n"
                 "  -c, --changes    Show only paths that changed\n"
                 "  -h, --help       Show this help\n"
                 "\n"
                 "  OWNER        Change only the owner\n"
                 "  OWNER:GROUP  Set both owner and group\n"
                 "  OWNER:       Set the owner and use that user's primary group\n"
                 "  :GROUP       Change only the group\n"
                 "\n"
                 "Example: chown :staff report.txt");
            return 0;
        } else return 1;
    }
    if (argc - optind < (ref ? 1 : 2)) {
        fprintf(stderr, "chown: missing operand\n"
                        "Usage: chown [OPTIONS] OWNER[:GROUP] FILE...\n"
                        "Try 'chown --help' for more information.\n");
        return 1;
    }
    if (ref) {
        if (stat(ref, &st)) {
            perror(ref);
            return 1;
        }
        owner = st.st_uid;
        group = st.st_gid;
    } else if (parse_owner(argv[optind++])) {
        fprintf(stderr, "chown: invalid owner or group\n");
        return 1;
    }
    for (; optind < argc; optind++) {
        if (recursive) {
            if (!nftw(argv[optind], apply, INT_MAX, FTW_PHYS | FTW_DEPTH)) continue;
        } else if (!stat(argv[optind], &st)) {
            apply(argv[optind], &st, FTW_F, NULL);
            continue;
        }
        perror(argv[optind]);
        failed = 1;
    }
    return failed;
}
