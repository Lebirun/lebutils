#include <getopt.h>
#include <stdio.h>
#include <string.h>
#include <sys/utsname.h>
#include "cu.h"

int cmd_uname(int argc, char **argv) {
    static const struct option options[] = {
        {"all", no_argument, NULL, 'a'},
        {"kernel-name", no_argument, NULL, 's'},
        {"nodename", no_argument, NULL, 'n'},
        {"kernel-release", no_argument, NULL, 'r'},
        {"kernel-version", no_argument, NULL, 'v'},
        {"machine", no_argument, NULL, 'm'},
        {"operating-system", no_argument, NULL, 'o'},
        {"help", no_argument, NULL, 'h'},
        {0}
    };
    struct utsname name;
    const char *fields[] = {name.sysname, name.nodename, name.release, name.version, name.machine, name.sysname};
    const char *keys, *p, *sep;
    unsigned mask, i;
    int opt;

    keys = "snrvmo";
    mask = 0;
    while ((opt = getopt_long(argc, argv, "asnrvmoh", options, NULL)) != -1) {
        if (opt == 'a') mask |= 31;
        else if (opt == 'h') {
            puts("Usage: uname [OPTIONS]\n"
                 "Print system information. With no options, print the kernel name.\n"
                 "\n"
                 "  -a, --all               Print all fields\n"
                 "  -s, --kernel-name       Print the kernel name\n"
                 "  -n, --nodename          Print the network hostname\n"
                 "  -r, --kernel-release    Print the kernel release\n"
                 "  -v, --kernel-version    Print the kernel version\n"
                 "  -m, --machine           Print the machine architecture\n"
                 "  -o, --operating-system  Print the operating system name\n"
                 "  -h, --help              Show this help");
            return 0;
        } else {
            p = strchr(keys, opt);
            if (!p) return 1;
            mask |= 1u << (p - keys);
        }
    }
    if (optind < argc) {
        fprintf(stderr, "uname: unexpected operand '%s'\n", argv[optind]);
        return 1;
    }
    if (uname(&name)) {
        perror("uname");
        return 1;
    }
    if (!mask) mask = 1;
    sep = "";
    for (i = 0; keys[i]; i++) {
        if (!(mask & (1u << i))) continue;
        printf("%s%s", sep, fields[i]);
        sep = " ";
    }
    putchar('\n');
    return 0;
}
