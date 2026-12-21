#include <string.h>
#include <sys/sysinfo.h>
#include <unistd.h>
#include "cu.h"

#define UNIT_BYTES 4
#define UNIT_KB 0
#define UNIT_MB 1
#define UNIT_GB 2
#define UNIT_HUMAN 3

static void free_write_all(int fd, const char *data, size_t size) {
    ssize_t written;

    while (size > 0) {
        written = write(fd, data, size);
        if (written <= 0) return;
        data += written;
        size -= (size_t)written;
    }
}

static char *free_append(char *out, const char *text) {
    while (*text) *out++ = *text++;
    return out;
}

static char *free_append_uint(char *out, unsigned long long value,
                              unsigned int width, int zero_pad) {
    char digits[21];
    unsigned int length;
    unsigned int padding;

    length = 0;
    do {
        digits[length++] = (char)('0' + value % 10);
        value /= 10;
    } while (value);
    padding = width > length ? width - length : 0;
    while (padding--) *out++ = zero_pad ? '0' : ' ';
    while (length) *out++ = digits[--length];
    return out;
}

static char *free_append_scaled(char *out, unsigned long long value,
                                unsigned int divisor, unsigned int width,
                                unsigned int decimals, const char *suffix) {
    unsigned long long integer;
    unsigned int fraction;
    unsigned int scale;

    if (!divisor) return free_append(free_append_uint(out, value * 1024, width, 0), suffix);
    integer = value / divisor;
    scale = decimals == 1 ? 10 : 100;
    fraction = (value % divisor) * scale / divisor;
    out = free_append_uint(out, integer, width, 0);
    if (decimals) {
        *out++ = '.';
        out = free_append_uint(out, fraction, decimals, 1);
    }
    return free_append(out, suffix);
}

int cmd_free(int argc, char **argv) {
    int unit_mode;
    static const char help[] =
        "Usage: free [OPTIONS]\n"
        "Show physical memory reported by the kernel.\n"
        "\n"
        "  total     Physical memory reported by the kernel\n"
        "  used      Total minus free\n"
        "  all used  Same count as used\n"
        "  free      Memory in unallocated pages\n"
        "\n"
        "  -b, --bytes      Show bytes\n"
        "  -k, --kibi       Show KiB (default)\n"
        "  -m, -M, --mebi   Show MiB\n"
        "  -g, -G, --gibi   Show GiB\n"
        "  -h, --human      Choose units based on total memory\n"
        "  -?, --help       Show this help\n";
    struct sysinfo info;
    unsigned long long mem_total;
    unsigned long long mem_free;
    unsigned long long mem_used;
    int i;
    const char *p;
    char out[256];
    char *out_end;
    unsigned int divisor;
    unsigned int width;
    unsigned int decimals;
    const char *prefix;
    const char *suffix;
    const char *last_suffix;

    unit_mode = UNIT_KB;

    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-?")) {
            free_write_all(1, help, sizeof(help) - 1);
            return 0;
        }
        if (!strcmp(argv[i], "--bytes")) unit_mode = UNIT_BYTES;
        else if (!strcmp(argv[i], "--kibi")) unit_mode = UNIT_KB;
        else if (!strcmp(argv[i], "--mebi")) unit_mode = UNIT_MB;
        else if (!strcmp(argv[i], "--gibi")) unit_mode = UNIT_GB;
        else if (!strcmp(argv[i], "--human")) unit_mode = UNIT_HUMAN;
        else if (!strcmp(argv[i], "--") && i + 1 == argc) break;
        else {
            if (argv[i][0] != '-' || !argv[i][1]) goto invalid;
            for (p = argv[i] + 1; *p; p++) {
                if (*p == 'b') unit_mode = UNIT_BYTES;
                else if (*p == 'k') unit_mode = UNIT_KB;
                else if (*p == 'h') unit_mode = UNIT_HUMAN;
                else if (*p == 'm' || *p == 'M') unit_mode = UNIT_MB;
                else if (*p == 'g' || *p == 'G') unit_mode = UNIT_GB;
                else goto invalid;
            }
        }
    }

    if (sysinfo(&info) != 0) {
        free_write_all(2, "free: cannot read memory counters\n",
                       sizeof("free: cannot read memory counters\n") - 1);
        return 1;
    }
    mem_total = (unsigned long long)info.totalram * info.mem_unit / 1024;
    mem_free = (unsigned long long)info.freeram * info.mem_unit / 1024;
    mem_used = mem_total > mem_free ? mem_total - mem_free : 0;

    free_write_all(1, "                 total         used     all used         free\n",
                   sizeof("                 total         used     all used         free\n") - 1);

    divisor = 1;
    width = 8;
    decimals = 0;
    prefix = "Mem:       ";
    suffix = " KB  ";
    last_suffix = " KB";
    if (unit_mode == UNIT_BYTES) {
        divisor = 0;
        width = 10;
        prefix = "Mem:      ";
        suffix = " B ";
        last_suffix = " B";
    } else if (unit_mode == UNIT_MB ||
        (unit_mode == UNIT_HUMAN && mem_total < 1048576)) {
        divisor = 1024;
        width = 6;
        decimals = unit_mode == UNIT_HUMAN ? 1 : 2;
        prefix = unit_mode == UNIT_HUMAN ? "Mem:       " : "Mem:      ";
        suffix = unit_mode == UNIT_HUMAN ? " MB  " : " MB ";
        last_suffix = " MB";
    } else if (unit_mode == UNIT_GB || unit_mode == UNIT_HUMAN) {
        divisor = 1048576;
        width = 5;
        decimals = 2;
        suffix = " GB  ";
        last_suffix = " GB";
    }
    out_end = free_append(out, prefix);
    out_end = free_append_scaled(out_end, mem_total, divisor, width,
                                 decimals, suffix);
    out_end = free_append_scaled(out_end, mem_used, divisor, width,
                                 decimals, suffix);
    out_end = free_append_scaled(out_end, mem_used, divisor, width,
                                 decimals, suffix);
    out_end = free_append_scaled(out_end, mem_free, divisor, width,
                                 decimals, last_suffix);
    *out_end++ = '\n';
    free_write_all(1, out, (size_t)(out_end - out));

    return 0;

invalid:
    free_write_all(2, help, sizeof(help) - 1);
    return 1;
}
