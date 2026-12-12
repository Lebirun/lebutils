#include <elf.h>
#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "cu.h"

static const char *field;
static int zero;

static void display(const char *key, const char *value) {
    if (field && strcmp(field, key)) return;
    if (!field) printf("%s:%*s", key, strlen(key) < 11 ? 11 - (int)strlen(key) : 1, "");
    printf("%s%c", value, zero ? 0 : '\n');
}

static int read_section(FILE *file, const Elf64_Ehdr *header, size_t index, Elf64_Shdr *section) {
    if (fseeko(file, header->e_shoff + index * sizeof(*section), SEEK_SET)) return 1;
    return fread(section, sizeof(*section), 1, file) != 1;
}

static int inspect(const char *path) {
    FILE *file;
    struct stat st;
    Elf64_Ehdr header;
    Elf64_Shdr names, section;
    char name[sizeof(".lke_info")], *data, *entry, *end, *sep;
    size_t i, length;
    int result;

    file = fopen(path, "r");
    if (!file) {
        perror(path);
        return 1;
    }
    result = 1;
    data = NULL;
    if (fstat(fileno(file), &st) || st.st_size < 0 ||
        fread(&header, sizeof(header), 1, file) != 1) goto done;
    length = st.st_size;
    if (memcmp(header.e_ident, ELFMAG, SELFMAG) || header.e_ident[EI_CLASS] != ELFCLASS64 ||
        header.e_type != ET_REL || header.e_shentsize != sizeof(section) ||
        header.e_shstrndx >= header.e_shnum || header.e_shoff > length ||
        header.e_shnum > (length - header.e_shoff) / sizeof(section)) goto done;
    if (read_section(file, &header, header.e_shstrndx, &names) ||
        names.sh_offset > length || names.sh_size > length - names.sh_offset) goto done;

    display("filename", path);
    if (!field || strcmp(field, "filename")) {
        for (i = 0; i < header.e_shnum; i++) {
            if (read_section(file, &header, i, &section)) goto done;
            if (section.sh_type != SHT_PROGBITS || section.sh_name > names.sh_size ||
                names.sh_size - section.sh_name < sizeof(name)) continue;
            if (fseeko(file, names.sh_offset + section.sh_name, SEEK_SET) ||
                fread(name, 1, sizeof(name), file) != sizeof(name)) goto done;
            if (memcmp(name, ".lke_info", sizeof(name))) continue;
            if (section.sh_offset > length || section.sh_size > length - section.sh_offset) goto done;
            data = malloc(section.sh_size + 1);
            if (!data || fseeko(file, section.sh_offset, SEEK_SET) ||
                fread(data, 1, section.sh_size, file) != section.sh_size) goto done;
            end = data + section.sh_size;
            *end = '\0';
            for (entry = data; entry < end; entry += strlen(entry) + 1) {
                sep = strchr(entry, '=');
                if (!sep) continue;
                *sep = '\0';
                display(entry, sep + 1);
                *sep = '=';
            }
            break;
        }
        if (!data && !field) puts("(no module metadata found)");
    }
    result = 0;
done:
    if (result) fprintf(stderr, "modinfo: cannot read module '%s'\n", path);
    free(data);
    fclose(file);
    return result;
}

int cmd_modinfo(int argc, char **argv) {
    static const struct option options[] = {
        {"field", required_argument, NULL, 'F'},
        {"filename", no_argument, NULL, 'n'},
        {"null", no_argument, NULL, '0'},
        {"help", no_argument, NULL, 'h'},
        {0}
    };
    int opt, rc;
    char *path;
    const char *arg;

    while ((opt = getopt_long(argc, argv, "F:n0h", options, NULL)) != -1) {
        if (opt == 'F') field = optarg;
        else if (opt == 'n') field = "filename";
        else if (opt == '0') zero = 1;
        else if (opt == 'h') {
            puts("Usage: modinfo [OPTIONS] MODULE...\n"
                 "Show metadata for a module. A bare name looks up /lib/lke/NAME.lke.\n"
                 "Use a path or a filename ending in .lke to read a file directly.\n"
                 "\n"
                 "  -F, --field FIELD  Print only the named field\n"
                 "  -n, --filename     Print only the module filename\n"
                 "  -0, --null         End each value with a NUL byte\n"
                 "  -h, --help         Show this help\n"
                 "\n"
                 "Run without -F to see the available fields. Use the exact name before\n"
                 "the colon with -F. A missing field produces no output.\n"
                 "\n"
                 "Examples\n"
                 "  modinfo e1000\n"
                 "  modinfo -F description e1000");
            return 0;
        } else return 1;
    }
    if (optind == argc) {
        fprintf(stderr, "modinfo: missing module\n"
                        "Usage: modinfo [OPTIONS] MODULE...\n"
                        "Try 'modinfo --help' for more information.\n");
        return 1;
    }
    rc = 0;
    for (; optind < argc; optind++) {
        arg = argv[optind];
        if (strchr(arg, '/') || *arg == '.' || (strlen(arg) >= 4 && !strcmp(arg + strlen(arg) - 4, ".lke"))) {
            path = realpath(arg, NULL);
            if (!path) {
                perror(arg);
                rc = 1;
                continue;
            }
        } else if (asprintf(&path, "/lib/lke/%s.lke", arg) < 0) return 1;
        rc |= inspect(path);
        free(path);
    }
    return rc;
}
