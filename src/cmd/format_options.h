#ifndef LEBUTILS_FORMAT_OPTIONS_H
#define LEBUTILS_FORMAT_OPTIONS_H

#include <getopt.h>
#include <stdio.h>
#include <string.h>

static int format_options(int argc, char **argv, size_t limit, const char **path,
                          const char **label, int *dry) {
    static const struct option options[] = {
        {"label", required_argument, NULL, 'L'},
        {"dry-run", no_argument, NULL, 'n'},
        {"help", no_argument, NULL, 'h'},
        {0}
    };
    int opt;

    *dry = 0;
    *label = "";
    *path = NULL;
    while ((opt = getopt_long(argc, argv, "L:nh", options, NULL)) != -1) {
        if (opt == 'L') *label = optarg;
        else if (opt == 'n') *dry = 1;
        else if (opt == 'h') {
            printf("Usage: %s [-n] [-L LABEL] DEVICE\n", argv[0]);
            puts("Create a filesystem on DEVICE. Existing data may be lost.\n");
            printf("  -L, --label LABEL  Set the volume label (up to %zu bytes)\n", limit);
            puts("  -n, --dry-run      Calculate the layout without writing");
            puts("  -h, --help         Show this help");
            return 0;
        } else return 1;
    }
    if (argc - optind != 1 || !*argv[optind]) {
        fprintf(stderr, "%s: expected one device\nTry '%s --help' for usage.\n", argv[0], argv[0]);
        return 1;
    }
    if (strlen(*label) > limit) {
        fprintf(stderr, "%s: label exceeds %zu bytes\n", argv[0], limit);
        return 1;
    }
    *path = argv[optind];
    return 0;
}

#endif
