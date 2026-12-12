#include <stdio.h>
#include <string.h>
#include "cu.h"
#include "about.h"

static void cu_print_help(void) {
    puts("Lebirun " LEBUTILS_BANNER "\n"
         "Usage: lebu COMMAND [ARG]...\n\n"
         "  -h, --help     List available commands\n"
         "  -V, --version  Print the lebutils version\n\n"
         "Commands");
    cu_print_commands();
    puts("\nRun 'lebu COMMAND --help' for details, for example 'lebu ls --help'.");
}

int cu_main(int argc, char **argv) {
    const char *applet;

    if (argc < 1 || !argv) return 1;
    applet = cu_basename(argv[0]);

    if (!applet || !*applet) return 1;

    if (strcmp(applet, cu_name_lebu) == 0 ||
        strcmp(applet, cu_name_lebu_bin) == 0) {
        if (argc < 2) {
            cu_print_help();
            return 1;
        }
        if (strcmp(argv[1], cu_option_help) == 0 ||
            strcmp(argv[1], cu_option_help_short) == 0) {
            cu_print_help();
            return 0;
        }
        if (strcmp(argv[1], "--version") == 0 || strcmp(argv[1], "-V") == 0) {
            puts(LEBUTILS_VERSION);
            return 0;
        }
        return cu_dispatch(argc - 1, argv + 1);
    }

    if (strcmp(applet, cu_option_help) == 0 ||
        strcmp(applet, cu_option_help_short) == 0) {
        cu_print_help();
        return 0;
    }

    return cu_dispatch(argc, argv);
}
