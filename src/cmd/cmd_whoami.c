#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <pwd.h>
#include "cu.h"

int cmd_whoami(int argc, char **argv) {
    uid_t uid;
    struct passwd *pw;

    if (argc > 1 && (strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0)) {
        puts("Usage: whoami\n"
             "Print the effective username, or the numeric ID if it has no name.\n\n"
             "  -h, --help  Show this help");
        return 0;
    }

    if (argc > 1 && (argc != 2 || strcmp(argv[1], "--"))) {
        fprintf(stderr, "whoami: unexpected operand '%s'\n", argv[1]);
        return 1;
    }
    uid = geteuid();
    pw = getpwuid(uid);
    if (pw) {
        puts(pw->pw_name);
    } else {
        printf("%u\n", (unsigned)uid);
    }
    return 0;
}
