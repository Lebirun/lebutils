#include <errno.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "cu.h"

static const char *const signals[] = {
    "0", "HUP", "INT", "QUIT", "ILL", "TRAP", "ABRT", "BUS", "FPE", "KILL", "USR1",
    "SEGV", "USR2", "PIPE", "ALRM", "TERM", "STKFLT", "CHLD", "CONT", "STOP", "TSTP",
    "TTIN", "TTOU", "URG", "XCPU", "XFSZ", "VTALRM", "PROF", "WINCH", "IO", "PWR", "SYS"
};

static int signal_number(const char *name) {
    char *end;
    long n;
    size_t i;

    if (!strncasecmp(name, "SIG", 3)) name += 3;
    for (i = 1; i < sizeof(signals) / sizeof(*signals); i++) {
        if (!strcasecmp(name, signals[i])) return i;
    }
    n = strtol(name, &end, 10);
    if (end == name || *end || n < 0 || n >= _NSIG) return -1;
    return n;
}

int cmd_kill(int argc, char **argv) {
    int sig, i, rc;
    size_t j;
    long pid;
    char *end;

    sig = SIGTERM;
    i = 1;
    if (argc > 1 && (!strcmp(argv[1], "-h") || !strcmp(argv[1], "--help"))) {
        puts("Usage: kill [-s SIGNAL|-SIGNAL] [--] PID...\n"
             "       kill -l [SIGNAL]\n"
             "Send a signal to one or more processes. Use -- before negative PIDs.\n"
             "\n"
             "  -s, --signal SIGNAL  Choose a signal by name or number (default TERM)\n"
             "  -l, --list [SIGNAL]  List signals or convert between names and numbers\n"
             "  -h, --help           Show this help");
        return 0;
    }
    if (argc > 1 && (!strcmp(argv[1], "-l") || !strcmp(argv[1], "--list"))) {
        if (argc == 2) {
            for (j = 1; j < sizeof(signals) / sizeof(*signals); j++)
                printf("%zu) %s%c", j, signals[j], j % 6 ? ' ' : '\n');
            putchar('\n');
            return 0;
        }
        sig = signal_number(argv[2]);
        if (argc != 3 || sig < 0 || (size_t)sig >= sizeof(signals) / sizeof(*signals)) goto invalid;
        if (*argv[2] >= '0' && *argv[2] <= '9') puts(signals[sig]);
        else printf("%d\n", sig);
        return 0;
    }
    if (i < argc && (!strcmp(argv[i], "-s") || !strcmp(argv[i], "--signal"))) {
        if (++i == argc) goto invalid;
        sig = signal_number(argv[i++]);
    } else if (i < argc && *argv[i] == '-' && strcmp(argv[i], "--")) {
        sig = signal_number(argv[i++] + 1);
    }
    if (i < argc && !strcmp(argv[i], "--")) i++;
    if (sig < 0 || i == argc) goto invalid;
    rc = 0;
    for (; i < argc; i++) {
        errno = 0;
        pid = strtol(argv[i], &end, 10);
        if (errno || end == argv[i] || *end || pid < INT_MIN || pid > INT_MAX) {
            fprintf(stderr, "kill: invalid PID '%s'\n", argv[i]);
            rc = 1;
        } else if (kill(pid, sig)) {
            fprintf(stderr, "kill: %ld: %s\n", pid, strerror(errno));
            rc = 1;
        }
    }
    return rc;

invalid:
    fprintf(stderr, "kill: invalid signal or missing PID\n"
                    "Usage: kill [-s SIGNAL|-SIGNAL] [--] PID...\n"
                    "Try 'kill --help' for more information.\n");
    return 1;
}
