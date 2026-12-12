#include <getopt.h>
#include <stdio.h>
#include <string.h>
#include <sys/utsname.h>
#include "cu.h"

int cmd_hostname(int argc, char **argv) {
    static const struct option options[] = {
        {"short", no_argument, NULL, 's'},
        {"domain", no_argument, NULL, 'd'},
        {"help", no_argument, NULL, 'h'},
        {0}
    };
    struct utsname name;
    int opt, mode;
    char *dot;

    mode = 0;
    while ((opt = getopt_long(argc, argv, "sdh", options, NULL)) != -1) {
        if (opt == 's' || opt == 'd') mode = opt;
        else if (opt == 'h') {
            puts("Usage: hostname [OPTIONS]\n"
                 "Print the system hostname.\n"
                 "\n"
                 "  -s, --short   Print only the name before the first dot\n"
                 "  -d, --domain  Print only the domain after the first dot\n"
                 "  -h, --help    Show this help");
            return 0;
        } else return 1;
    }
    if (optind < argc) {
        fprintf(stderr, "hostname: setting the hostname is unsupported\n");
        return 1;
    }
    if (uname(&name)) {
        perror("hostname");
        return 1;
    }
    dot = strchr(name.nodename, '.');
    if (dot && mode == 's') *dot = '\0';
    puts(mode == 'd' ? (dot ? dot + 1 : "") : name.nodename);
    return 0;
}
