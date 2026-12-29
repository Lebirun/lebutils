#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cu.h"

#define MAX_DIMENSION 16384u
#define MAX_REFRESH_RATE 200u

enum {
    CAP_CUR_WIDTH = 0,
    CAP_CUR_HEIGHT,
    CAP_BPP,
    CAP_PITCH,
    CAP_COLS,
    CAP_ROWS,
    CAP_FONT_WIDTH,
    CAP_FONT_HEIGHT,
    CAP_MAX_WIDTH,
    CAP_MAX_HEIGHT,
    CAP_MAX_PITCH,
    CAP_VRAM_BYTES,
    CAP_FLAGS,
    CAP_REFRESH_RATE,
    CAP_MODE_COUNT,
    CAP_PALETTE_COLORS,
    CAP_FIRST_MODE = 16,
};

static void print_usage(void) {
    puts("Usage: cres WIDTH HEIGHT [HZ] [--bpp BPP]\n"
         "       cres WIDTHxHEIGHT[@HZ] [--bpp BPP]\n"
         "       cres info\n"
         "Set the display resolution in pixels and optionally the refresh rate in Hz.\n"
         "\n"
         "  -b, --bpp BPP Select 1 (monochrome), 4 (16 colors), 8 (256 colors),\n"
         "                or a true-color depth of 15, 16, 24, or 32 bpp\n"
         "                Palette modes use an 8-bit framebuffer\n"
         "  info, --info  Show the current display mode\n"
         "  -h, --help    Show this help\n"
         "\n"
         "Example: cres 1024x768 --bpp 8");
}

static int parse_positive(const char *input, const char *label, unsigned int limit, unsigned int *out) {
    char *endptr = NULL;
    long value = strtol(input, &endptr, 10);
    if (*input == '\0' || *endptr != '\0' || value <= 0 || (unsigned long)value > limit) {
        fprintf(stderr, "Invalid %s '%s' (must be 1..%u)\n", label, input, limit);
        return -1;
    }
    *out = (unsigned int)value;
    return 0;
}

static int parse_depth(const char *input, unsigned int *bpp) {
    if (parse_positive(input, "color depth", 32, bpp)) return -1;

    switch (*bpp) {
        case 1:
        case 4:
        case 8:
        case 15:
        case 16:
        case 24:
        case 32:
            return 0;
        default:
            fputs("Color depth must be 1, 4, 8, 15, 16, 24, or 32\n", stderr);
            return -1;
    }
}

static int run_info(void) {
    unsigned int caps[64];
    unsigned int font_w, font_h, hw_w, hw_h;
    int rc;
    const char *driver_name;

    memset(caps, 0, sizeof(caps));
    rc = fb_getcaps(caps, sizeof(caps) / sizeof(caps[0]));
    if (rc != 0) {
        fprintf(stderr, "Failed to query framebuffer caps (%d)\n", rc);
        return 1;
    }

    font_w = caps[CAP_FONT_WIDTH] ? caps[CAP_FONT_WIDTH] : 8;
    font_h = caps[CAP_FONT_HEIGHT] ? caps[CAP_FONT_HEIGHT] : 16;
    hw_w = caps[CAP_MAX_WIDTH] ? caps[CAP_MAX_WIDTH] : caps[CAP_CUR_WIDTH];
    hw_h = caps[CAP_MAX_HEIGHT] ? caps[CAP_MAX_HEIGHT] : caps[CAP_CUR_HEIGHT];

    printf("Current resolution   : %ux%u @ %uHz\n", caps[CAP_CUR_WIDTH], caps[CAP_CUR_HEIGHT], caps[CAP_REFRESH_RATE]);
    printf("Color depth          : %u bpp", caps[CAP_BPP]);
    if (caps[CAP_PALETTE_COLORS])
        printf(" (%u-color palette)", caps[CAP_PALETTE_COLORS]);
    putchar('\n');
    printf("Text layout          : %u cols x %u rows (font %ux%u)\n", caps[CAP_COLS], caps[CAP_ROWS], font_w, font_h);
    printf("Hardware ceiling     : %ux%u (pitch %u bytes)\n", hw_w, hw_h, caps[CAP_MAX_PITCH]);
    printf("Framebuffer memory   : %u bytes\n", caps[CAP_VRAM_BYTES]);

    if (caps[CAP_FLAGS] & 1u) {
        if (caps[CAP_FLAGS] & 2u)
            driver_name = "BGA";
        else if (caps[CAP_FLAGS] & 4u)
            driver_name = "Cirrus";
        else
            driver_name = "VESA/Generic";
        printf("Graphics driver      : %s\n", driver_name);
    }

    return 0;
}

int cmd_cres(int argc, char **argv) {
    unsigned int width, height, refresh, bpp;
    unsigned int caps[64];
    const char *args[3], *height_arg, *rate_arg;
    char *mode, *separator;
    int i, count, result;

    if (argc < 2 || strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0) {
        print_usage();
        return (argc < 2) ? 1 : 0;
    }

    if (argc == 2 && (!strcmp(argv[1], "info") || !strcmp(argv[1], "--info"))) return run_info();
    count = 0;
    bpp = 0;
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-b") || !strcmp(argv[i], "--bpp")) {
            if (bpp || ++i == argc) {
                print_usage();
                return 1;
            }
            if (parse_depth(argv[i], &bpp)) return 1;
        } else {
            if (count == 3) {
                print_usage();
                return 1;
            }
            args[count++] = argv[i];
        }
    }

    if (!count || (count == 1 && !strchr(args[0], 'x'))) {
        print_usage();
        return 1;
    }
    mode = strdup(args[0]);
    if (!mode) return 1;
    if (count == 1) {
        separator = strchr(mode, 'x');
        *separator++ = '\0';
        height_arg = separator;
        separator = strchr(separator, '@');
        if (separator) *separator++ = '\0';
        rate_arg = separator;
    } else {
        height_arg = args[1];
        rate_arg = count == 3 ? args[2] : NULL;
    }
    refresh = 60;
    result = parse_positive(mode, "width", MAX_DIMENSION, &width) ||
             parse_positive(height_arg, "height", MAX_DIMENSION, &height) ||
             (rate_arg && parse_positive(rate_arg, "refresh rate", MAX_REFRESH_RATE, &refresh));
    free(mode);
    if (result) return 1;
    printf("Setting resolution to %ux%u @ %uHz", width, height, refresh);
    if (bpp && bpp <= 8) printf(", %u-color palette", 1u << bpp);
    else if (bpp) printf(", %u bpp", bpp);
    putchar('\n');
    if (!fb_getcaps(caps, sizeof(caps) / sizeof(*caps)) && (caps[CAP_FLAGS] & 4u))
        puts("Cirrus VGA may have limited resolution support.");
    result = bpp ? fb_set_mode_bpp(width, height, refresh, bpp) :
                   fb_set_mode(width, height, refresh);

    switch (result) {
        case 0:
            return 0;
        case -2:
            fprintf(stderr, "Error: Resolution exceeds supported range\n");
            return 1;
        case -3:
            fprintf(stderr, "Error: Framebuffer not initialized\n");
            return 1;
        case -4:
            fprintf(stderr, "Error: Resolution exceeds physical framebuffer size\n");
            return 1;
        case -5:
            fprintf(stderr, "Error: Not enough framebuffer memory for requested mode\n");
            return 1;
        case -6:
            fprintf(stderr, "Error: Internal framebuffer state invalid\n");
            return 1;
        case -EOPNOTSUPP:
            fprintf(stderr, "Error: Framebuffer does not support %ux%u with --bpp %u\n", width, height, bpp);
            return 1;
        default:
            fprintf(stderr, "Error: Failed to change display mode (error code: %d)\n", result);
            return 1;
    }
}
