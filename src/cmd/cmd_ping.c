#include <arpa/inet.h>
#include <limits.h>
#include <getopt.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <lebirun.h>
#include <lebirun/syscall.h>
#include "cu.h"

int cmd_ping(int argc, char **argv) {
    static const struct option options[] = {
        {"count", required_argument, NULL, 'c'},
        {"timeout", required_argument, NULL, 'W'},
        {"quiet", no_argument, NULL, 'q'},
        {"help", no_argument, NULL, 'h'},
        {0}
    };
    int count, i, timeout, ret, sent, received, quiet, opt, low, high;
    unsigned long long sum;
    struct in_addr addr;
    unsigned int ip;
    const char *target;
    char *end;
    long value;

    count = 4;
    timeout = 3000;
    quiet = sum = high = 0;
    low = INT_MAX;
    while ((opt = getopt_long(argc, argv, "c:W:qh", options, NULL)) != -1) {
        if (opt == 'q') quiet = 1;
        else if (opt == 'c' || opt == 'W') {
            value = strtol(optarg, &end, 10);
            if (*end || value <= 0 || value > INT_MAX / (opt == 'W' ? 1000 : 1)) {
                fprintf(stderr, "ping: -%c requires a positive integer, got '%s'\n", opt, optarg);
                return 1;
            }
            if (opt == 'c') count = value;
            else timeout = value * 1000;
        } else if (opt == 'h') {
            puts("Usage: ping [OPTIONS] IPv4\n"
                 "Send echo requests to a numeric IPv4 address and report round-trip times.\n"
                 "\n"
                 "  -c, --count COUNT      Send COUNT requests (default 4)\n"
                 "  -W, --timeout SECONDS  Wait this long for each reply (default 3)\n"
                 "  -q, --quiet            Print only the final statistics\n"
                 "  -h, --help             Show this help\n"
                 "\n"
                 "Exit status: 0 if at least one reply arrives, 1 otherwise.\n"
                 "Example: ping -c 2 -W 1 127.0.0.1");
            return 0;
        } else return 1;
    }
    if (argc - optind != 1) {
        fprintf(stderr, "Usage: ping [OPTIONS] IPv4\nExample: ping -c 2 127.0.0.1\n"
                        "Try 'ping --help' for available options.\n");
        return 1;
    }
    if (inet_pton(AF_INET, argv[optind], &addr) != 1 || !addr.s_addr) {
        fprintf(stderr, "ping: '%s' is not a usable numeric IPv4 address\n", argv[optind]);
        return 1;
    }
    target = argv[optind];
    ip = ntohl(addr.s_addr);
    if (!quiet) printf("PING %s\n", target);
    sent = 0;
    received = 0;
    for (i = 0; i < count; i++) {
        sent++;
        ret = (int)leb_syscall3(LEB_SYSCALL_NET_PING_ONE, (long)ip, (long)(i + 1), (long)timeout);
        if (ret >= 0) {
            received++;
            if (ret < low) low = ret;
            if (ret > high) high = ret;
            sum += ret;
            if (!quiet) printf("Reply from %s: seq=%d time=%dms\n", target, i + 1, ret);
        } else {
            if (ret == -3) {
                if (!quiet) printf("Send failed for seq %d\n", i + 1);
            } else if (ret == -4) {
                if (!quiet) printf("No network interface for seq %d\n", i + 1);
            } else if (ret == -2) {
                if (!quiet) printf("Interrupted at seq %d\n", i + 1);
                break;
            } else {
                if (!quiet) printf("Request timeout for seq %d\n", i + 1);
            }
        }
        if (i + 1 < count) {
            sleep_ms(1000);
        }
    }

    printf("\n--- %s ping statistics ---\n", target);
    printf("%d packets transmitted, %d received, %d%% packet loss\n",
        sent, received, (int)((sent - received) * 100LL / sent));

    if (received) printf("min/avg/max = %d/%.2f/%d ms\n", low, (double)sum / received, high);
    return (received > 0) ? 0 : 1;
}
