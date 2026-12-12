#include <arpa/inet.h>
#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <lebirun.h>
#include <lebirun/syscall.h>
#include "cu.h"

static void dns_print_ip(unsigned long long ip) {
    printf("%u.%u.%u.%u",
           (unsigned int)((ip >> 24) & 0xff),
           (unsigned int)((ip >> 16) & 0xff),
           (unsigned int)((ip >> 8) & 0xff),
           (unsigned int)(ip & 0xff));
}

static void dns_print_ip6(unsigned char *ip) {
    int i;

    for (i = 0; i < 16; i += 2) {
        if (i) putchar(':');
        printf("%x", (ip[i] << 8) | ip[i + 1]);
    }
}

static int dns_show(int family, int plain) {
    unsigned int servers[16];
    unsigned char servers6[8][16];
    int count;
    int count6;
    int i;

    count = 0;
    count6 = 0;
    if (family != 6 && (int)leb_syscall3(LEB_SYSCALL_NET_DNS_GET, (long)servers, (long)&count, 16) < 0) {
        fprintf(stderr, "dns: cannot get DNS servers\n");
        return 1;
    }
    if (family != 4 && (int)leb_syscall3(LEB_SYSCALL_NET_DNS6_GET, (long)servers6, (long)&count6, 8) < 0) {
        fprintf(stderr, "dns: cannot get DNS servers\n");
        return 1;
    }
    if (count < 0) count = 0;
    if (count > 16) count = 16;
    if (count6 < 0) count6 = 0;
    if (count6 > 8) count6 = 8;
    if (count == 0 && count6 == 0) {
        if (!plain) puts("(none)");
        return 0;
    }
    for (i = 0; i < count; i++) {
        if (!plain) printf("%s", count6 ? "DNS (IPv4): " : "DNS: ");
        dns_print_ip(servers[i]);
        putchar('\n');
    }
    for (i = 0; i < count6; i++) {
        if (!plain) printf("DNS (IPv6): ");
        dns_print_ip6(servers6[i]);
        putchar('\n');
    }
    return 0;
}

int cmd_dns(int argc, char **argv) {
    unsigned int *addrs4;
    unsigned char (*addrs6)[16];
    struct in_addr ip;
    static const struct option options[] = {
        {"plain", no_argument, NULL, 'p'},
        {"help", no_argument, NULL, 'h'},
        {0}
    };
    int family, plain, opt;
    unsigned char ip6[16];
    int n4;
    int n6;
    int i;
    int z;

    family = plain = 0;
    while ((opt = getopt_long(argc, argv, "46ph", options, NULL)) != -1) {
        if (opt == '4' || opt == '6') family = opt - '0';
        else if (opt == 'p') plain = 1;
        else if (opt == 'h') {
            puts("Usage: dns [-4 | -6] [-p] [ADDRESS]...\n"
                 "Show DNS servers. Supplying addresses replaces servers for each given family.\n"
                 "\n"
                 "  -4           Select IPv4 servers\n"
                 "  -6           Select IPv6 servers\n"
                 "  -p, --plain  Print one address per line without labels\n"
                 "  -h, --help   Show this help\n"
                 "\n"
                 "To list IPv4 servers without labels, run dns -4 -p.");
            return 0;
        } else return 1;
    }
    if (optind == argc) return dns_show(family, plain);
    addrs4 = (unsigned int *)malloc((unsigned int)(argc - 1) * sizeof(*addrs4));
    addrs6 = malloc((unsigned int)(argc - 1) * sizeof(*addrs6));
    if (!addrs4 || !addrs6) {
        fprintf(stderr, "dns: out of memory\n");
        free(addrs4);
        free(addrs6);
        return 1;
    }
    n4 = 0;
    n6 = 0;
    for (i = optind; i < argc; i++) {
        if (family != 6 && inet_pton(AF_INET, argv[i], &ip) == 1 && ip.s_addr) {
            addrs4[n4++] = ntohl(ip.s_addr);
        } else if (family != 4 && inet_pton(AF_INET6, argv[i], ip6) == 1) {
            for (z = 0; z < 16 && !ip6[z]; z++) ;
            if (z == 16) {
                fprintf(stderr, "dns: invalid IP address '%s'\n", argv[i]);
                free(addrs4);
                free(addrs6);
                return 1;
            }
            memcpy(addrs6[n6++], ip6, 16);
        } else {
            fprintf(stderr, "dns: invalid IP address '%s'\n", argv[i]);
            free(addrs4);
            free(addrs6);
            return 1;
        }
    }

    if (n4 > 0 && (int)leb_syscall3(LEB_SYSCALL_NET_DNS_SET, (long)addrs4, 0, (long)n4) < 0) {
        fprintf(stderr, "dns: failed to set DNS servers\n");
        free(addrs4);
        free(addrs6);
        return 1;
    }
    if (n6 > 0 && (int)leb_syscall3(LEB_SYSCALL_NET_DNS6_SET, (long)addrs6, 0, (long)n6) < 0) {
        fprintf(stderr, "dns: failed to set DNS servers\n");
        free(addrs4);
        free(addrs6);
        return 1;
    }
    free(addrs4);
    free(addrs6);
    return 0;
}
