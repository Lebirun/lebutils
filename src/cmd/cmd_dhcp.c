#include <getopt.h>
#include <stdio.h>
#include <lebirun/syscall.h>
#include "cu.h"

int cmd_dhcp(int argc, char **argv) {
    static const struct option options[] = {
        {"status", no_argument, NULL, 's'},
        {"background", no_argument, NULL, 'b'},
        {"quiet", no_argument, NULL, 'q'},
        {"help", no_argument, NULL, 'h'},
        {0}
    };
    int opt, status, background, quiet, check;

    background = quiet = check = 0;
    while ((opt = getopt_long(argc, argv, "sbqh", options, NULL)) != -1) {
        if (opt == 's') check = 1;
        else if (opt == 'b') background = 1;
        else if (opt == 'q') quiet = 1;
        else if (opt == 'h') {
            puts("Usage: dhcp [-q] [-s | -b]\n"
                 "Keep an active IPv4 lease or request one and wait for the result.\n"
                 "\n"
                 "  -b, --background  Start the request and return immediately\n"
                 "  -s, --status      Check the current lease without requesting one\n"
                 "  -q, --quiet       Suppress status messages\n"
                 "  -h, --help        Show this help\n"
                 "\n"
                 "Use dhcp -qs to check silently. It exits 0 for an active lease and 1\n"
                 "if there is no lease or the check fails.");
            return 0;
        } else return 1;
    }
    if (optind < argc || (background && check)) {
        fprintf(stderr, "Usage: dhcp [-q] [-s|-b]\n");
        return 1;
    }
    status = leb_syscall1(LEB_SYSCALL_NET_DHCP, 0);
    if (status < 0) {
        fprintf(stderr, "dhcp: cannot get lease status\n");
        return 1;
    }
    if (check || status == 1) {
        if (!quiet) puts(status ? "DHCP lease active" : "No active DHCP lease");
        return !status;
    }
    if (!quiet) puts("Requesting IP address via DHCP...");
    if (leb_syscall1(LEB_SYSCALL_NET_DHCP, background ? 1 : 2) < 0) {
        fprintf(stderr, "dhcp: request failed\n");
        return 1;
    }
    if (!quiet) puts(background ? "DHCP request started" : "DHCP configuration successful");
    return 0;
}
