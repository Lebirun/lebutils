#include <getopt.h>
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "cu.h"

#define FILE_HDR_SZ 264

struct file_magic {
    const unsigned char *magic;
    int len;
    const char *desc;
};

static const unsigned char mag_elf[] = {0x7f, 'E', 'L', 'F'};
static const unsigned char mag_png[] = {0x89, 'P', 'N', 'G'};
static const unsigned char mag_gz[]  = {0x1f, 0x8b};
static const unsigned char mag_bz2[] = {'B', 'Z', 'h'};
static const unsigned char mag_xz[]  = {0xfd, '7', 'z', 'X', 'Z'};
static const unsigned char mag_zip[] = {'P', 'K', 0x03, 0x04};
static const unsigned char mag_pdf[] = {'%', 'P', 'D', 'F'};
static const unsigned char mag_sh[]  = {'#', '!'};
static const unsigned char mag_sqsh[] = {'h', 's', 'q', 's'};
static const unsigned char mag_tar[] = {'u', 's', 't', 'a', 'r'};

static const struct file_magic magics[] = {
    {mag_elf,  4, "ELF executable"},
    {mag_png,  4, "PNG image"},
    {mag_gz,   2, "gzip compressed data"},
    {mag_bz2,  3, "bzip2 compressed data"},
    {mag_xz,   5, "XZ compressed data"},
    {mag_zip,  4, "Zip archive"},
    {mag_pdf,  4, "PDF document"},
    {mag_sh,   2, "script"},
    {mag_sqsh, 4, "Squashfs filesystem"},
    {NULL, 0, NULL}
};

static int is_text(const unsigned char *buf, int len) {
    int i;

    for (i = 0; i < len; i++) {
        if (buf[i] == 0) return 0;
        if (buf[i] < 0x20 && buf[i] != '\n' && buf[i] != '\r' && buf[i] != '\t' && buf[i] != 0x1b) {
            return 0;
        }
    }
    return 1;
}

static const char *identify(const char *path, int follow) {
    struct stat st;
    unsigned char hdr[FILE_HDR_SZ];
    int fd, j;
    ssize_t rd;

    fd = STDIN_FILENO;
    if (strcmp(path, "-")) {
        if (follow ? stat(path, &st) : lstat(path, &st)) return NULL;
        if (S_ISDIR(st.st_mode)) return "directory";
        if (S_ISLNK(st.st_mode)) return "symbolic link";
        if (S_ISFIFO(st.st_mode)) return "fifo";
        if (S_ISCHR(st.st_mode)) return "character device";
        if (S_ISBLK(st.st_mode)) return "block device";
        if (S_ISSOCK(st.st_mode)) return "socket";
        fd = open(path, O_RDONLY);
        if (fd < 0) return NULL;
    }
    rd = read(fd, hdr, sizeof(hdr));
    if (strcmp(path, "-")) close(fd);
    if (rd < 0) return NULL;
    if (!rd) return "empty";
    for (j = 0; magics[j].magic; j++) {
        if (rd >= magics[j].len && !memcmp(hdr, magics[j].magic, magics[j].len))
            return magics[j].desc;
    }
    if (rd >= 262 && !memcmp(hdr + 257, mag_tar, 5)) return "tar archive";
    if (rd >= 3 && !memcmp(hdr, "\xff\xd8\xff", 3)) return "JPEG image";
    if (rd >= 6 && (!memcmp(hdr, "GIF89a", 6) || !memcmp(hdr, "GIF87a", 6))) return "GIF image";
    if (rd >= 12 && !memcmp(hdr, "RIFF", 4) && !memcmp(hdr + 8, "WAVE", 4)) return "WAVE audio";
    if (!is_text(hdr, rd)) return "data";
    for (j = 0; j < rd; j++) if (hdr[j] >= 128) return "text";
    return "ASCII text";
}

int cmd_file(int argc, char **argv) {
    static const struct option options[] = {
        {"brief", no_argument, NULL, 'b'},
        {"dereference", no_argument, NULL, 'L'},
        {"no-dereference", no_argument, NULL, 'P'},
        {"separator", required_argument, NULL, 'F'},
        {"help", no_argument, NULL, 'h'},
        {0}
    };
    int brief, follow, opt, rc;
    const char *desc, *sep;

    brief = follow = rc = 0;
    sep = ":";
    while ((opt = getopt_long(argc, argv, "bLPF:h", options, NULL)) != -1) {
        if (opt == 'b') brief = 1;
        else if (opt == 'L' || opt == 'P') follow = opt == 'L';
        else if (opt == 'F') sep = optarg;
        else if (opt == 'h') {
            puts("Usage: file [OPTIONS] FILE...\n"
                 "Identify file types. Use - to read standard input.\n"
                 "\n"
                 "  -b, --brief           Omit filenames\n"
                 "  -L, --dereference     Follow symbolic links\n"
                 "  -P, --no-dereference  Identify symbolic links themselves\n"
                 "  -F, --separator TEXT  Separate filenames and types with TEXT\n"
                 "  -h, --help            Show this help");
            return 0;
        } else return 1;
    }
    if (optind == argc) {
        fprintf(stderr, "file: missing operand\n"
                        "Usage: file [OPTIONS] FILE...\n"
                        "Try 'file --help' for more information.\n");
        return 1;
    }
    for (; optind < argc; optind++) {
        desc = identify(argv[optind], follow);
        if (!desc) {
            perror(argv[optind]);
            rc = 1;
            continue;
        }
        if (!brief) printf("%s%s ", argv[optind], sep);
        puts(desc);
    }
    return rc;
}
