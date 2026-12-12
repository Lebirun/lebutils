#define _GNU_SOURCE
#include <search.h>
#include <getopt.h>
#include <sys/file.h>
#include <stdio.h>
#include <ctype.h>
#include <strings.h>
#include <sys/statvfs.h>
#include <time.h>
#include <dirent.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <limits.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <lebirun.h>
#include <lebirun/syscall.h>
#include "cu.h"

#define LEBPKG_CONF_DIR    "/etc/lebpkg"
#define LEBPKG_REPO_DIR    "/etc/lebpkg/repo"
#define LEBPKG_DB_DIR      "/etc/lebpkg/installed"
#define LEBPKG_IDX_DIR     "/etc/lebpkg/index"
#define MAX_URL_LEN        512
#define MAX_LINE_LEN       256
#define MAX_REPOS          8
#define MAX_CATEGORIES     16
#define LPKG_MAGIC         "LPKG"
#define LPKG_VERSION       1

typedef struct {
    const char *url;
    uint64_t *out_buffer;
    uint64_t *out_size;
    int *status_code;
    int max_redirects;
    uint8_t *headers_buf;
    uint64_t headers_buf_size;
    uint64_t *out_headers_len;
} __attribute__((packed)) http_get_alloc_req_t;

typedef struct {
    char name[64];
    char version[32];
    char description[128];
    char author[64];
    char license[32];
    char depends[128];
    char arch[16];
    char category[32];
    char sha256[65];
    char *file;
    uint64_t size, installed_size;
    int repo;
} pkg_entry_t;

typedef struct {
    char base_url[MAX_URL_LEN];
    char ver[32];
    char scope[32];
} repo_t;

typedef int (*pkg_visitor_t)(pkg_entry_t *pkg, void *context);

static int quiet, assume_yes;

static int version_rank(const char *p) {
    if (*p == '~') return -3;
    if (*p == '-' && !isdigit((unsigned char)p[1])) return -2;
    if (isalpha((unsigned char)*p)) return -1;
    if (!*p || *p == '+') return 0;
    return (unsigned char)*p;
}

static int version_cmp(const char *left, const char *right) {
    const char *a, *b;
    size_t n, m;
    int diff;

    if (*left == 'v' && isdigit((unsigned char)left[1])) left++;
    if (*right == 'v' && isdigit((unsigned char)right[1])) right++;
    for (;;) {
        if (isdigit((unsigned char)*left) && isdigit((unsigned char)*right)) {
            a = left + strspn(left, "0");
            b = right + strspn(right, "0");
            n = strspn(a, "0123456789");
            m = strspn(b, "0123456789");
            if (n != m) return n > m ? 1 : -1;
            diff = memcmp(a, b, n);
            if (diff) return diff;
            left = a + n;
            right = b + m;
        } else {
            diff = version_rank(left) - version_rank(right);
            if (diff) return diff;
            if (!*left || *left == '+') return 0;
            if (*left != *right) return (unsigned char)*left - (unsigned char)*right;
            left++;
            right++;
        }
    }
}

static int valid_package(const char *name) {
    return *name && *name != '-' && *name != '.' && !strpbrk(name, "/\r\n \t,<>!=()") &&
           strlen(name) < sizeof(((pkg_entry_t *)0)->name);
}

typedef struct {
    char name[sizeof(((pkg_entry_t *)0)->name)];
    char op[3];
    char version[sizeof(((pkg_entry_t *)0)->version)];
} requirement_t;

static int satisfies(const char *version, const requirement_t *dep) {
    int diff;

    if (!*dep->op) return 1;
    if (!*version || !strcmp(version, "unknown")) return 0;
    diff = version_cmp(version, dep->version);
    if (*dep->op == '!') return diff != 0;
    if (*dep->op == '=') return diff == 0;
    if (!diff) return dep->op[1] == '=';
    return *dep->op == '<' ? diff < 0 : diff > 0;
}

static int visit_all_index_pkgs(pkg_visitor_t visitor, void *context);
static int get_installed_version(const char *pkg, char *ver, int ver_size);

static pkg_entry_t *catalog;
static size_t catalog_count, catalog_capacity;
static int catalog_status;

static int cache_entry(pkg_entry_t *entry, void *context) {
    pkg_entry_t *items;
    size_t capacity;

    (void)context;
    if (catalog_count == catalog_capacity) {
        capacity = catalog_capacity ? catalog_capacity * 2 : 8;
        if (capacity > SIZE_MAX / sizeof(*items)) return -1;
        items = realloc(catalog, capacity * sizeof(*items));
        if (!items) return -1;
        catalog = items;
        catalog_capacity = capacity;
    }
    catalog[catalog_count++] = *entry;
    entry->file = NULL;
    return 0;
}

static int entry_order(const void *x, const void *y) {
    const pkg_entry_t *a = x, *b = y;
    int diff;

    diff = strcmp(a->name, b->name);
    if (!diff) diff = version_cmp(b->version, a->version);
    return diff ? diff : a->repo - b->repo;
}

static int load_catalog(void) {
    if (!catalog_status) {
        catalog_status = visit_all_index_pkgs(cache_entry, NULL) < 0 ? -1 : 1;
        if (catalog_count > 1) qsort(catalog, catalog_count, sizeof(*catalog), entry_order);
    }
    return catalog_status;
}

static int lookup_pkg_entry(const char *pkg, pkg_entry_t *out, const requirement_t *dep) {
    size_t lo, hi, mid;

    if (load_catalog() < 0) return -2;
    lo = 0;
    hi = catalog_count;
    while (lo < hi) {
        mid = lo + (hi - lo) / 2;
        if (strcmp(catalog[mid].name, pkg) < 0) lo = mid + 1;
        else hi = mid;
    }
    if (lo == catalog_count || strcmp(catalog[lo].name, pkg)) return -1;
    if (dep) {
        mid = lo;
        while (mid < catalog_count && !strcmp(catalog[mid].name, pkg)) {
            if (satisfies(catalog[mid].version, dep)) {
                lo = mid;
                break;
            }
            mid++;
        }
    }
    *out = catalog[lo];
    return 0;
}

static int valid_digest(const char *hash) {
    return strlen(hash) == 64 && strspn(hash, "0123456789abcdefABCDEF") == 64;
}

static int digest_matches(const void *data, size_t size, const char *expected) {
    struct {
        int operation;
        const void *input;
        size_t input_len;
        const void *key;
        size_t key_len;
        unsigned char *output;
        size_t output_len;
    } request = {0};
    unsigned char hash[32] = {0};
    char hex[65];
    size_t i;

    request.input = data;
    request.input_len = size;
    request.output = hash;
    request.output_len = sizeof(hash);
    if (leb_syscall1(LEB_SYSCALL_CRYPTO, (long)&request) < 0) return 0;
    for (i = 0; i < sizeof(hash); i++) snprintf(hex + i * 2, 3, "%02x", hash[i]);
    return !strcasecmp(hex, expected);
}

static int confirm_yn(const char *prompt) {
    int c, yes;

    printf("%s [Y/n] ", prompt);
    fflush(stdout);
    c = getchar();
    yes = c == '\n' || c == 'Y' || c == 'y';
    while (c != '\n' && c != EOF) c = getchar();
    return yes;
}

static void print_usage(FILE *out) {
    fputs("Usage: lebpkg COMMAND [OPTIONS] [ARG]...\n"
          "Manage packages and the package index.\n"
          "\n"
          "  list                 Show installed and available versions\n"
          "  search TERM...       Find packages and show which are installed\n"
          "  info PACKAGE...      Show metadata and installed files\n"
          "  update               Refresh changed repository indexes\n"
          "  install PACKAGE...   Install packages and missing dependencies\n"
          "  install -f FILE...   Install local .lpkg files\n"
          "  remove PACKAGE...    Remove packages if no remaining package needs them\n"
          "  upgrade [PACKAGE]... Upgrade named packages or all installed packages\n"
          "\n"
          "  -f, --file     Use local archives with install\n"
          "  -n, --dry-run  Preview install, upgrade or removal without downloading\n"
          "  -y, --yes      Skip the batch confirmation prompt\n"
          "  -q, --quiet    Suppress progress or print only names for list and search\n"
          "  -h, --help     Show this help\n"
          "\n"
          "Changes require root. Use -n to preview as a regular user.\n"
          "Examples\n"
          "  lebpkg install -n editor tools\n"
          "  lebpkg install -f ./one.lpkg ./two.lpkg\n"
          "  lebpkg upgrade -y editor\n", out);
}

static int http_get_alloc(const char *url, uint8_t **out_buf, uint64_t *out_size,
                          int *status) {
    http_get_alloc_req_t req;
    uint64_t buf_addr;
    struct timespec start, end;
    double elapsed;
    int result;

    if (!net_ready()) {
        fprintf(stderr, "lebpkg: network not configured\n");
        return -1;
    }
    buf_addr = 0;
    req.url = url;
    req.out_buffer = &buf_addr;
    req.out_size = out_size;
    req.status_code = status;
    req.max_redirects = 5;
    req.headers_buf = NULL;
    req.headers_buf_size = 0;
    req.out_headers_len = NULL;
    if (!quiet) {
        printf("Fetching %s ... ", url);
        fflush(stdout);
    }
    if (clock_gettime(CLOCK_MONOTONIC, &start)) start.tv_sec = -1;
    result = (int)leb_syscall1(LEB_SYSCALL_NET_HTTP_GET_ALLOC, (long)&req);
    if (result < 0 || *status != 200 || !buf_addr || !*out_size) {
        if (!quiet) puts("failed");
        if (*status) fprintf(stderr, "lebpkg: %s: HTTP %d, download failed or empty\n", url, *status);
        else fprintf(stderr, "lebpkg: no HTTP response from %s (error %d)\n", url, result);
        if (buf_addr && *out_size) munmap((void *)buf_addr, *out_size);
        return -1;
    }
    if (!quiet) {
        printf("%llu bytes", (unsigned long long)*out_size);
        if (start.tv_sec >= 0 && !clock_gettime(CLOCK_MONOTONIC, &end)) {
            elapsed = end.tv_sec - start.tv_sec + (end.tv_nsec - start.tv_nsec) / 1e9;
            if (elapsed > 0) printf(" (%llu KiB/s)", (unsigned long long)(*out_size / 1024.0 / elapsed));
        }
        putchar('\n');
    }
    *out_buf = (uint8_t *)buf_addr;
    return 0;
}

static int read_file_contents(const char *path, char *buf, unsigned int bufsz) {
    int fd;
    int rd;
    unsigned int total;

    fd = vfs_open(path, 0);
    if (fd < 0) return -1;
    total = 0;
    while (total < bufsz - 1) {
        rd = vfs_read_fd(fd, buf + total, bufsz - 1 - total);
        if (rd <= 0) break;
        total += rd;
    }
    buf[total] = '\0';
    vfs_close_fd(fd);
    return (int)total;
}

static int parse_db_version(const char *buf, char *ver, int ver_size) {
    const char *p;
    int len;

    ver[0] = '\0';
    p = buf;
    while (*p) {
        if (strncmp(p, "VERSION:", 8) == 0) {
            p += 8;
            break;
        }
        if (strncmp(p, "Version:", 8) == 0) {
            p += 8;
            while (*p == ' ' || *p == '\t') p++;
            break;
        }
        while (*p && *p != '\n') p++;
        if (*p == '\n') p++;
    }
    if (!*p) return -1;
    len = 0;
    while (p[len] && p[len] != '\n' && p[len] != '\r' && len < ver_size - 1) len++;
    if (len <= 0) return -1;
    memcpy(ver, p, (size_t)len);
    ver[len] = '\0';
    return 0;
}

static int read_u16(const uint8_t *p) {
    return p[0] | (p[1] << 8);
}

static uint32_t read_u32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static const char *skip_ws(const char *p) {
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
    return p;
}

static const char *parse_json_string(const char *p, char *out, int maxlen) {
    int i;

    if (*p != '"') return NULL;
    p++;
    i = 0;
    while (*p && *p != '"') {
        if (*p == '\\' && *(p + 1)) {
            p++;
            if (*p == 'n' && i < maxlen - 1) out[i++] = '\n';
            else if (*p == 't' && i < maxlen - 1) out[i++] = '\t';
            else if (*p == '\\' && i < maxlen - 1) out[i++] = '\\';
            else if (*p == '"' && i < maxlen - 1) out[i++] = '"';
            else if (i < maxlen - 1) out[i++] = *p;
            p++;
        } else {
            if (i < maxlen - 1) out[i++] = *p;
            p++;
        }
    }
    out[i] = '\0';
    return *p == '"' ? p + 1 : NULL;
}

static const char *skip_json_value(const char *p) {
    int depth;

    p = skip_ws(p);
    if (*p == '"') {
        p++;
        while (*p && *p != '"') {
            if (*p == '\\' && *(p + 1)) p++;
            p++;
        }
        if (*p == '"') p++;
        return p;
    }
    if (*p == '[' || *p == '{') {
        depth = 1;
        p++;
        while (*p && depth > 0) {
            if (*p == '[' || *p == '{') depth++;
            else if (*p == ']' || *p == '}') depth--;
            else if (*p == '"') {
                p++;
                while (*p && *p != '"') {
                    if (*p == '\\' && *(p + 1)) p++;
                    p++;
                }
            }
            if (*p) p++;
        }
        return p;
    }
    while (*p && *p != ',' && *p != '}' && *p != ']') p++;
    return p;
}

static const char *parse_pkg_object(const char *p, pkg_entry_t *pkg) {
    char key[64], tmp[sizeof(pkg->depends)], *end;
    const char *file = NULL;
    size_t doff, tlen, file_len = 0, name_len;
    uint64_t bytes;
    int quoted;

    memset(pkg, 0, sizeof(*pkg));
    p = skip_ws(p);
    if (*p != '{') return NULL;
    p++;
    p = skip_ws(p);
    while (*p && *p != '}') {
        p = skip_ws(p);
        if (*p == ',') { p++; p = skip_ws(p); }
        if (*p == '}') break;

        p = parse_json_string(p, key, sizeof(key));
        if (!p) return NULL;

        p = skip_ws(p);
        if (*p != ':') return NULL;
        p++;
        p = skip_ws(p);

        if (!strcmp(key, "file")) {
            if (file || *p != '"') return NULL;
            file = ++p;
            while (isalnum((unsigned char)*p) || (*p && strchr("-._~+@", *p))) p++;
            file_len = p - file;
            if (*p != '"' || !file_len || (file_len == 1 && *file == '.') ||
                (file_len == 2 && !memcmp(file, "..", 2))) {
                fprintf(stderr, "lebpkg: expected a single URL-safe package filename\n");
                return NULL;
            }
            p++;
        } else if (!strcmp(key, "sha256")) {
            if (*p != '"' || strcspn(p + 1, "\"") != 64) return NULL;
            p = parse_json_string(p, pkg->sha256, sizeof(pkg->sha256));
            if (!p || !valid_digest(pkg->sha256)) return NULL;
        } else if (!strcmp(key, "size") || !strcmp(key, "download_size") ||
                   !strcmp(key, "installed_size")) {
            quoted = *p == '"';
            if (quoted) p++;
            if (!isdigit((unsigned char)*p)) return NULL;
            errno = 0;
            bytes = strtoull(p, &end, 10);
            if (errno || (quoted && *end != '"')) return NULL;
            p = end + quoted;
            if (*key == 'i') pkg->installed_size = bytes;
            else pkg->size = bytes;
        } else if (*p == '"') {
            if ((!strcmp(key, "depends") && strcspn(p + 1, "\"") >= sizeof(pkg->depends)) ||
                (!strcmp(key, "name") && strcspn(p + 1, "\"") >= sizeof(pkg->name)) ||
                (!strcmp(key, "version") && strcspn(p + 1, "\"") >= sizeof(pkg->version))) return NULL;
            if (strcmp(key, "name") == 0)
                p = parse_json_string(p, pkg->name, sizeof(pkg->name));
            else if (strcmp(key, "version") == 0)
                p = parse_json_string(p, pkg->version, sizeof(pkg->version));
            else if (strcmp(key, "description") == 0)
                p = parse_json_string(p, pkg->description, sizeof(pkg->description));
            else if (strcmp(key, "author") == 0)
                p = parse_json_string(p, pkg->author, sizeof(pkg->author));
            else if (strcmp(key, "license") == 0)
                p = parse_json_string(p, pkg->license, sizeof(pkg->license));
            else if (strcmp(key, "depends") == 0)
                p = parse_json_string(p, pkg->depends, sizeof(pkg->depends));
            else if (strcmp(key, "arch") == 0)
                p = parse_json_string(p, pkg->arch, sizeof(pkg->arch));
            else if (strcmp(key, "category") == 0)
                p = parse_json_string(p, pkg->category, sizeof(pkg->category));
            else
                p = skip_json_value(p);
        } else if (*p == '[' && strcmp(key, "depends") == 0) {
            doff = 0;
            pkg->depends[0] = '\0';
            p++;
            p = skip_ws(p);
            while (*p && *p != ']') {
                if (*p == ',') { p++; p = skip_ws(p); }
                if (*p == ']') break;
                if (*p == '"') {
                    if (strcspn(p + 1, "\"") >= sizeof(tmp)) return NULL;
                    p = parse_json_string(p, tmp, sizeof(tmp));
                    if (!p) return NULL;
                    if (tmp[0]) {
                        tlen = strlen(tmp);
                        if (doff + !!doff + tlen >= sizeof(pkg->depends)) return NULL;
                        if (doff) pkg->depends[doff++] = ',';
                        memcpy(pkg->depends + doff, tmp, tlen);
                        doff += tlen;
                    }
                } else {
                    return NULL;
                }
                p = skip_ws(p);
            }
            pkg->depends[doff] = '\0';
            if (*p == ']') p++;
        } else {
            p = skip_json_value(p);
        }

        if (!p) return NULL;
        p = skip_ws(p);
    }
    pkg->description[strcspn(pkg->description, "\r\n")] = '\0';
    if (strpbrk(pkg->category, "\r\n") || strpbrk(pkg->license, "\r\n")) return NULL;
    if (*p != '}' || !valid_package(pkg->name) || strpbrk(pkg->version, "\r\n") ||
        strpbrk(pkg->depends, "\r\n")) return NULL;
    name_len = strlen(pkg->name);
    if (file && (file_len != name_len + 5 || memcmp(file, pkg->name, name_len) ||
                 memcmp(file + name_len, ".lpkg", 5))) {
        pkg->file = strndup(file, file_len);
        if (!pkg->file) return NULL;
    }
    return p + 1;
}

static int visit_pkg_index(const char *json, int repo, pkg_visitor_t visitor,
                           void *context) {
    const char *p;
    pkg_entry_t pkg;
    int result;
    char key[64];

    p = skip_ws(json);
    if (*p == '{') {
        p++;
        p = skip_ws(p);
        while (*p && *p != '}') {
            if (*p == ',') { p++; p = skip_ws(p); }
            if (*p == '}') break;
            p = parse_json_string(p, key, sizeof(key));
            if (!p) return -1;
            p = skip_ws(p);
            if (*p != ':') return -1;
            p++;
            p = skip_ws(p);
            if (strcmp(key, "packages") == 0 && *p == '[')
                break;
            p = skip_json_value(p);
            if (!p) return -1;
            p = skip_ws(p);
        }
    }
    if (*p != '[') return -1;
    p++;
    p = skip_ws(p);
    while (*p && *p != ']') {
        if (*p == ',') { p++; p = skip_ws(p); }
        if (*p == ']') break;
        p = parse_pkg_object(p, &pkg);
        if (!p) return -1;
        pkg.repo = repo;
        result = visitor ? visitor(&pkg, context) : 0;
        free(pkg.file);
        if (result != 0) return result;
        p = skip_ws(p);
    }
    if (*p != ']') return -1;
    return 0;
}

static int load_repos(repo_t *repos, int max) {
    int fd;
    char name[64];
    unsigned int type;
    unsigned int idx;
    int count;
    char filepath[MAX_URL_LEN];
    char line[MAX_LINE_LEN];
    int rd;
    char *p;
    char *url_start;
    char *ver_start;
    char *scope_start;

    fd = vfs_open(LEBPKG_REPO_DIR, 0);
    if (fd < 0) {
        fprintf(stderr, "lebpkg: cannot open repository directory %s\n", LEBPKG_REPO_DIR);
        return 0;
    }

    count = 0;
    idx = 0;
    while (count < max) {
        if (vfs_readdir(fd, name, &type, idx) < 0) break;
        idx++;
        if (type != 1) continue;

        rd = strlen(name);
        if (rd < 6) continue;
        if (strcmp(name + rd - 6, ".lrepo") != 0) continue;

        snprintf(filepath, sizeof(filepath), "%s/%s", LEBPKG_REPO_DIR, name);
        rd = read_file_contents(filepath, line, sizeof(line));
        if (rd <= 0) {
            fprintf(stderr, "lebpkg: cannot read repository file '%s'\n", filepath);
            continue;
        }

        p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (strncmp(p, "repo ", 5)) {
            fprintf(stderr, "lebpkg: expected 'repo URL VERSION SCOPE' in %s\n", filepath);
            continue;
        }
        p += 5;
        while (*p == ' ') p++;

        url_start = p;
        while (*p && *p != ' ' && *p != '\n') p++;
        if (*p) { *p = '\0'; p++; }
        while (*p == ' ') p++;

        ver_start = p;
        while (*p && *p != ' ' && *p != '\n') p++;
        if (*p) { *p = '\0'; p++; }
        while (*p == ' ') p++;

        scope_start = p;
        while (*p && *p != ' ' && *p != '\n' && *p != '\r') p++;
        *p = '\0';

        if (!*url_start || !*ver_start || !*scope_start ||
            strlen(ver_start) >= sizeof(repos[count].ver) || strlen(scope_start) >= sizeof(repos[count].scope)) {
            fprintf(stderr, "lebpkg: invalid repository in %s\n", filepath);
            continue;
        }
        strncpy(repos[count].base_url, url_start, MAX_URL_LEN - 1);
        repos[count].base_url[MAX_URL_LEN - 1] = '\0';
        strncpy(repos[count].ver, ver_start, 31);
        repos[count].ver[31] = '\0';
        strncpy(repos[count].scope, scope_start, 31);
        repos[count].scope[31] = '\0';
        count++;
    }
    vfs_close_fd(fd);
    return count;
}

static int cmd_lebpkg_list(void) {
    DIR *dir;
    struct dirent *entry;
    char installed[32];
    pkg_entry_t pkg;
    int count, rc, found;

    dir = opendir(LEBPKG_DB_DIR);
    if (!dir && errno != ENOENT) {
        perror(LEBPKG_DB_DIR);
        return 1;
    }
    count = rc = 0;
    while (dir) {
        errno = 0;
        entry = readdir(dir);
        if (!entry) {
            if (errno) {
                perror(LEBPKG_DB_DIR);
                rc = 1;
            }
            break;
        }
        if (entry->d_type == DT_DIR || !valid_package(entry->d_name)) continue;
        if (get_installed_version(entry->d_name, installed, sizeof(installed))) strcpy(installed, "unknown");
        found = lookup_pkg_entry(entry->d_name, &pkg, NULL);
        if (found == -2) rc = 1;
        if (!count++ && !quiet) printf("%-24s %-16s %-16s %s\n", "Package", "Installed", "Available", "Description");
        if (quiet) puts(entry->d_name);
        else printf("%-24s %-16s %-16s %s\n", entry->d_name, installed,
                    found ? "-" : pkg.version, found ? "" : pkg.description);
    }
    if (dir) closedir(dir);
    if (!count && !quiet) puts("No packages installed.");
    return rc;
}

typedef struct {
    char file[64], sha256[65];
} category_t;

static int parse_manifest_categories(const char *json, category_t *cats, int max) {
    const char *p;
    const char *arr;
    int count;
    char key[64];
    char val[64];

    p = skip_ws(json);
    if (*p != '{') return 0;
    p++;
    p = skip_ws(p);

    arr = NULL;
    while (*p && *p != '}') {
        if (*p == ',') { p++; p = skip_ws(p); }
        if (*p == '}') break;
        p = parse_json_string(p, key, sizeof(key));
        if (!p) return 0;
        p = skip_ws(p);
        if (*p != ':') return 0;
        p++;
        p = skip_ws(p);
        if (strcmp(key, "categories") == 0 && *p == '[') {
            arr = p;
            break;
        }
        p = skip_json_value(p);
        if (!p) return 0;
        p = skip_ws(p);
    }

    if (!arr) return 0;
    p = arr + 1;
    p = skip_ws(p);
    count = 0;
    while (*p && *p != ']' && count < max) {
        if (*p == ',') { p++; p = skip_ws(p); }
        if (*p == ']') break;
        if (*p != '{') break;
        p++;
        p = skip_ws(p);
        val[0] = '\0';
        cats[count].sha256[0] = '\0';
        while (*p && *p != '}') {
            if (*p == ',') { p++; p = skip_ws(p); }
            if (*p == '}') break;
            p = parse_json_string(p, key, sizeof(key));
            if (!p) return count;
            p = skip_ws(p);
            if (*p != ':') return count;
            p++;
            p = skip_ws(p);
            if (strcmp(key, "file") == 0 && *p == '"')
                p = parse_json_string(p, val, sizeof(val));
            else if (!strcmp(key, "sha256")) {
                if (*p != '"' || strcspn(p + 1, "\"") != 64) return -1;
                p = parse_json_string(p, cats[count].sha256, sizeof(cats[count].sha256));
                if (!p || !valid_digest(cats[count].sha256)) return -1;
            } else p = skip_json_value(p);
            if (!p) return -1;
            p = skip_ws(p);
        }
        if (*p == '}') p++;
        p = skip_ws(p);
        if (val[0]) {
            if (strchr(val, '/') || *val == '.') return -1;
            strcpy(cats[count].file, val);
            count++;
        }
    }
    return count;
}

static int fetch_index(const repo_t *repo, const char *name, uint8_t **data, uint64_t *size) {
    char *url;
    int status, ret;

    if (asprintf(&url, "%s/%s/%s/index/%s", repo->base_url, repo->ver, repo->scope, name) < 0)
        return -1;
    *data = NULL;
    *size = status = 0;
    ret = http_get_alloc(url, data, size, &status);
    free(url);
    return ret;
}

static int cached_digest(const char *path, const char *sha256) {
    FILE *file;
    struct stat st;
    unsigned char *data;
    int match;

    if (!*sha256) return 0;
    file = fopen(path, "rb");
    if (!file) return 0;
    match = 0;
    if (!fstat(fileno(file), &st) && st.st_size > 0) {
        data = malloc(st.st_size);
        if (data && fread(data, 1, st.st_size, file) == (size_t)st.st_size)
            match = digest_matches(data, st.st_size, sha256);
        free(data);
    }
    fclose(file);
    return match;
}

static int save_index(const char *path, const uint8_t *data, size_t size) {
    char tmp[] = LEBPKG_IDX_DIR "/.index.XXXXXX";
    int fd, failed;
    FILE *out;

    fd = mkstemp(tmp);
    if (fd < 0) return -1;
    out = fdopen(fd, "wb");
    if (!out) {
        close(fd);
        unlink(tmp);
        return -1;
    }
    failed = fwrite(data, 1, size, out) != size || fchmod(fd, 0644);
    if (fclose(out) || failed || rename(tmp, path)) {
        unlink(tmp);
        return -1;
    }
    return 0;
}

static int cmd_lebpkg_update(void) {
    repo_t repos[MAX_REPOS];
    int nrepos, i, c, ncat, rc;
    uint8_t *buf;
    uint64_t got;
    char *manifest, *index;
    char idx_path[MAX_URL_LEN];
    category_t categories[MAX_CATEGORIES];

    nrepos = load_repos(repos, MAX_REPOS);
    if (!nrepos) {
        fprintf(stderr, "lebpkg: no repositories configured\n");
        return 1;
    }
    vfs_mkdir(LEBPKG_CONF_DIR, 0755);
    vfs_mkdir(LEBPKG_IDX_DIR, 0755);
    rc = 0;
    for (i = 0; i < nrepos; i++) {
        if (fetch_index(&repos[i], "index.json", &buf, &got)) {
            rc = 1;
            continue;
        }
        manifest = strndup((char *)buf, got);
        munmap(buf, got);
        if (!manifest) return 1;
        ncat = parse_manifest_categories(manifest, categories, MAX_CATEGORIES);
        free(manifest);
        if (ncat <= 0) {
            fprintf(stderr, "lebpkg: invalid or empty category manifest\n");
            rc = 1;
            continue;
        }
        for (c = 0; c < ncat; c++) {
            snprintf(idx_path, sizeof(idx_path), "%s/%d_%s", LEBPKG_IDX_DIR, i, categories[c].file);
            if (cached_digest(idx_path, categories[c].sha256)) {
                if (!quiet) printf("Unchanged: %s\n", categories[c].file);
                continue;
            }
            if (fetch_index(&repos[i], categories[c].file, &buf, &got)) {
                rc = 1;
                continue;
            }
            index = strndup((const char *)buf, got);
            if (*categories[c].sha256 && !digest_matches(buf, got, categories[c].sha256)) {
                fprintf(stderr, "lebpkg: SHA-256 mismatch for %s\n", categories[c].file);
                rc = 1;
            } else if (!index || strlen(index) != got || visit_pkg_index(index, i, NULL, NULL)) {
                fprintf(stderr, "lebpkg: invalid index '%s', keeping previous copy\n", categories[c].file);
                rc = 1;
            } else if (save_index(idx_path, buf, got)) {
                perror(idx_path);
                rc = 1;
            } else if (!quiet) printf("    Saved (%llu bytes)\n", (unsigned long long)got);
            free(index);
            munmap(buf, got);
        }
    }
    return rc;
}

static int visit_index_file(const char *path, int repo, pkg_visitor_t visitor,
                            void *context) {
    uint64_t file_size;
    uint64_t file_type;
    uint64_t total;
    char *buffer;
    int fd;
    int read_size;
    int result;

    fd = vfs_open(path, 0);
    if (fd < 0) return -1;
    if (vfs_stat(fd, &file_size, &file_type) < 0 || file_size == 0 ||
        file_size >= (uint64_t)(size_t)-1) {
        vfs_close_fd(fd);
        return -1;
    }
    file_type &= 0x07;
    if (file_type != 0 && file_type != 1) {
        vfs_close_fd(fd);
        return 0;
    }
    buffer = malloc((size_t)file_size + 1);
    if (!buffer) {
        vfs_close_fd(fd);
        return -1;
    }
    total = 0;
    while (total < file_size) {
        read_size = vfs_read_fd(fd, buffer + total, file_size - total);
        if (read_size <= 0) break;
        total += (uint64_t)read_size;
    }
    vfs_close_fd(fd);
    if (total != file_size) {
        free(buffer);
        return -1;
    }
    buffer[total] = '\0';
    result = visit_pkg_index(buffer, repo, visitor, context);
    free(buffer);
    return result;
}

static int visit_all_index_pkgs(pkg_visitor_t visitor, void *context) {
    DIR *dir;
    struct dirent *entry;
    char *path, *end;
    const char *name;
    size_t len;
    long repo;
    int result;

    dir = opendir(LEBPKG_IDX_DIR);
    if (!dir) {
        if (errno == ENOENT) return 0;
        perror(LEBPKG_IDX_DIR);
        return -1;
    }
    result = 0;
    for (;;) {
        errno = 0;
        entry = readdir(dir);
        if (!entry) {
            if (errno) {
                perror(LEBPKG_IDX_DIR);
                result = -1;
            }
            break;
        }
        name = entry->d_name;
        len = strlen(name);
        if (entry->d_type == DT_DIR || len < 5 || strcmp(name + len - 5, ".json")) continue;
        repo = strtol(name, &end, 10);
        if (*end != '_') repo = 0;
        if (repo < 0 || repo >= MAX_REPOS) continue;
        if (asprintf(&path, "%s/%s", LEBPKG_IDX_DIR, name) < 0) {
            result = -1;
            break;
        }
        result = visit_index_file(path, repo, visitor, context);
        if (result < 0) fprintf(stderr, "lebpkg: invalid or unreadable index '%s'\n", path);
        free(path);
        if (result) break;
    }
    closedir(dir);
    return result;
}

static int cmd_lebpkg_search(const char *term) {
    size_t i;
    const pkg_entry_t *pkg;
    int found;
    char version[32];

    if (load_catalog() < 0) return 1;
    found = 0;
    for (i = 0; i < catalog_count; i++) {
        pkg = catalog + i;
        if (i && !strcmp(pkg->name, catalog[i - 1].name)) continue;
        if (!strstr(pkg->name, term) && !strstr(pkg->description, term)) continue;
        found = 1;
        if (quiet) puts(pkg->name);
        else {
            printf("%s/%s", pkg->name, pkg->version);
            if (!get_installed_version(pkg->name, version, sizeof(version)))
                printf(" [installed: %s]", version);
            printf("\n  %s\n", pkg->description);
        }
    }
    if (!found && !quiet) printf("No packages matching '%s'. Try 'lebpkg update'.\n", term);
    return 0;
}

static int is_pkg_installed(const char *pkg) {
    char db_path[MAX_URL_LEN];
    int fd;

    snprintf(db_path, sizeof(db_path), "%s/%s", LEBPKG_DB_DIR, pkg);
    fd = vfs_open(db_path, 0);
    if (fd < 0) return 0;
    vfs_close_fd(fd);
    return 1;
}

static int get_installed_version(const char *pkg, char *ver, int ver_size) {
    char db_path[MAX_URL_LEN];
    char buf[256];
    int rd;

    ver[0] = '\0';
    snprintf(db_path, sizeof(db_path), "%s/%s", LEBPKG_DB_DIR, pkg);
    rd = read_file_contents(db_path, buf, sizeof(buf));
    if (rd <= 0) return -1;
    return parse_db_version(buf, ver, ver_size);
}

static int cmd_lebpkg_info(const char *pkg) {
    char db_path[MAX_URL_LEN];
    FILE *db;
    char *line;
    size_t cap;
    int lookup_result, files, failed;
    char installed[32];
    pkg_entry_t entry;

    snprintf(db_path, sizeof(db_path), "%s/%s", LEBPKG_DB_DIR, pkg);
    db = fopen(db_path, "r");
    if (!db && errno != ENOENT) {
        perror(db_path);
        return 1;
    }
    lookup_result = lookup_pkg_entry(pkg, &entry, NULL);
    if (lookup_result == 0) {
        printf("Name:        %s\n", entry.name);
        printf("Version:     %s\n", entry.version);
        printf("File:        %s%s\n", entry.file ? entry.file : entry.name, entry.file ? "" : ".lpkg");
        printf("Description: %s\n", entry.description);
        if (entry.author[0])
            printf("Author:      %s\n", entry.author);
        if (entry.license[0])
            printf("License:     %s\n", entry.license);
        if (entry.depends[0])
            printf("Depends:     %s\n", entry.depends);
        if (entry.arch[0])
            printf("Arch:        %s\n", entry.arch);
        if (entry.size) printf("Download:    %llu bytes\n", (unsigned long long)entry.size);
        if (entry.installed_size) printf("Disk space:  %llu bytes\n", (unsigned long long)entry.installed_size);
        if (*entry.sha256) printf("SHA-256:     %s\n", entry.sha256);
        if (db && !get_installed_version(pkg, installed, sizeof(installed)))
            printf("Installed:   %s\n", installed);
        else printf("Installed:   %s\n", db ? "yes" : "no");
        if (!db) return 0;
    } else if (db) printf("Package: %s (installed)\n", pkg);
    else {
        if (lookup_result == -2) fprintf(stderr, "lebpkg: cannot read package index\n");
        else fprintf(stderr, "lebpkg: package '%s' not found\n", pkg);
        return 1;
    }
    line = NULL;
    cap = files = 0;
    while (getline(&line, &cap, db) >= 0) {
        if (!strcmp(line, "Files:\n")) files = 1;
        if (files || lookup_result) fputs(line, stdout);
    }
    failed = ferror(db) || !feof(db);
    free(line);
    fclose(db);
    return failed;
}

enum operation { INSTALL, LOCAL, REMOVE, UPGRADE };

typedef struct change {
    struct change *next;
    pkg_entry_t meta;
    const char *path;
    char installed[32];
    const char *cursor;
} change_t;

typedef struct {
    change_t *first, *last;
    size_t count;
} plan_t;

static int local_name(const char *path, char *name) {
    const char *base;
    size_t len;

    base = strrchr(path, '/');
    base = base ? base + 1 : path;
    len = strlen(base);
    if (len <= 5 || strcmp(base + len - 5, ".lpkg") ||
        len - 5 >= sizeof(((pkg_entry_t *)0)->name)) return 1;
    memcpy(name, base, len - 5);
    name[len - 5] = '\0';
    return !valid_package(name);
}

static int next_dependency(const char **cursor, requirement_t *dep) {
    const char *p, *start;
    size_t len;
    int parens;

    p = *cursor + strspn(*cursor, ", \t");
    if (!*p) return 0;
    len = strcspn(p, " ,\t<>=!()");
    if (!len || len >= sizeof(dep->name)) return -1;
    memcpy(dep->name, p, len);
    dep->name[len] = '\0';
    if (!valid_package(dep->name)) return -1;
    p = skip_ws(p + len);
    parens = *p == '(';
    if (parens) p = skip_ws(p + 1);
    dep->op[0] = dep->version[0] = '\0';
    if (*p && strchr("<>=!", *p)) {
        start = p++;
        if (*p == '=') p++;
        if (*start == '!' && p == start + 1) return -1;
        memcpy(dep->op, start, p - start);
        dep->op[p - start] = '\0';
        p = skip_ws(p);
        len = strcspn(p, " ,\t<>=!()\r\n");
        if (!len || len >= sizeof(dep->version)) return -1;
        memcpy(dep->version, p, len);
        dep->version[len] = '\0';
        p += len;
        if (parens) {
            p = skip_ws(p);
            if (*p != ')') return -1;
            p++;
        }
        if (*p && !strchr(", \t", *p)) return -1;
    } else if (parens) return -1;
    *cursor = p;
    return 1;
}

static change_t *find_change(const plan_t *plan, const char *name) {
    change_t *item;

    for (item = plan->first; item; item = item->next)
        if (!strcmp(item->meta.name, name)) return item;
    return NULL;
}

static int check_requirements(const plan_t *plan, const char *owner, const char *deps, int remove) {
    requirement_t dep;
    change_t *item;
    int result;

    while ((result = next_dependency(&deps, &dep)) > 0) {
        item = find_change(plan, dep.name);
        if (!item || (!remove && satisfies(item->meta.version, &dep))) continue;
        fprintf(stderr, "lebpkg: %s requires %s%s%s, cannot %s '%s'\n", owner,
                dep.name, dep.op, dep.version, remove ? "remove" : "replace", dep.name);
        return 1;
    }
    if (result < 0) fprintf(stderr, "lebpkg: invalid dependency in '%s'\n", owner);
    return result < 0;
}

static void free_changes(change_t *item) {
    change_t *next;

    while (item) {
        next = item->next;
        free(item);
        item = next;
    }
}

static int queue_package(plan_t *plan, change_t **pending, enum operation op,
                         const char *name, const char *path, int all, const requirement_t *dep) {
    change_t *item;
    char current[32];
    int installed, result;

    item = find_change(plan, name);
    if (item) {
        if (op == LOCAL && strcmp(item->path, path)) {
            fprintf(stderr, "lebpkg: two files specify package '%s'\n", name);
            return 1;
        }
        return 0;
    }
    installed = is_pkg_installed(name);
    if (!installed && (op == REMOVE || op == UPGRADE)) {
        fprintf(stderr, "lebpkg: package '%s' is not installed\n", name);
        return 1;
    }
    if (installed && op == INSTALL) {
        if (!dep || !*dep->op) {
            if (!*pending && !quiet) printf("Package '%s' is already installed.\n", name);
            return 0;
        }
        if (get_installed_version(name, current, sizeof(current)) || !strcmp(current, "unknown")) {
            fprintf(stderr, "lebpkg: cannot verify installed version of '%s' for %s%s%s\n",
                    name, name, dep->op, dep->version);
            return 1;
        }
        if (satisfies(current, dep)) return 0;
        op = UPGRADE;
    }
    for (item = *pending; item; item = item->next) {
        if (!strcmp(item->meta.name, name)) {
            fprintf(stderr, "lebpkg: dependency cycle involving '%s'\n", name);
            return 1;
        }
    }
    item = calloc(1, sizeof(*item));
    if (!item) {
        perror("lebpkg");
        return 1;
    }
    if (installed && get_installed_version(name, item->installed, sizeof(item->installed)))
        strcpy(item->installed, "unknown");
    if (op == LOCAL || op == REMOVE) {
        strcpy(item->meta.name, name);
        if (op == LOCAL) item->path = path;
    } else {
        result = lookup_pkg_entry(name, &item->meta, dep);
        if (result) {
            free(item);
            if (result == -2) fprintf(stderr, "lebpkg: cannot read package index\n");
            else if (all) return 0;
            else fprintf(stderr, "lebpkg: package '%s' not found, try 'lebpkg update'\n", name);
            return 1;
        }
        if (dep && (!satisfies(item->meta.version, dep) ||
                    (installed && version_cmp(item->meta.version, item->installed) <= 0))) {
            fprintf(stderr, "lebpkg: cannot satisfy %s%s%s (available: %s)\n",
                    name, dep->op, dep->version, item->meta.version);
            free(item);
            return 1;
        }
        if (op == UPGRADE && (!*item->meta.version || !strcmp(item->meta.version, "unknown") ||
                              !strcmp(item->installed, "unknown") ||
                              version_cmp(item->meta.version, item->installed) <= 0)) {
            free(item);
            return 0;
        }
    }
    item->cursor = item->meta.depends;
    item->next = *pending;
    *pending = item;
    return 0;
}

static int plan_package(plan_t *plan, enum operation op, const char *arg, int all) {
    change_t *item, *pending;
    requirement_t dep;
    char name[sizeof(item->meta.name)];
    int result;

    if (op == LOCAL) {
        if (local_name(arg, name)) {
            fprintf(stderr, "lebpkg: invalid .lpkg filename '%s'\n", arg);
            return 1;
        }
    } else {
        if (!valid_package(arg)) {
            fprintf(stderr, "lebpkg: invalid package name '%s'\n", arg);
            return 1;
        }
        strcpy(name, arg);
    }

    pending = NULL;
    if (queue_package(plan, &pending, op, name, arg, all, NULL)) return 1;
    while (pending) {
        result = next_dependency(&pending->cursor, &dep);
        if (result < 0) {
            fprintf(stderr, "lebpkg: invalid dependency of '%s'\n", pending->meta.name);
            free_changes(pending);
            return 1;
        }
        if (result) {
            if (queue_package(plan, &pending, INSTALL, dep.name, NULL, 0, &dep)) {
                free_changes(pending);
                return 1;
            }
            continue;
        }
        item = pending;
        pending = item->next;
        item->next = NULL;
        if (plan->last) plan->last->next = item;
        else plan->first = item;
        plan->last = item;
        plan->count++;
    }
    return 0;
}

static int plan_upgrades(plan_t *plan) {
    DIR *dir;
    struct dirent *entry;
    int rc;

    dir = opendir(LEBPKG_DB_DIR);
    if (!dir) {
        if (errno == ENOENT) return 0;
        perror(LEBPKG_DB_DIR);
        return 1;
    }
    rc = 0;
    for (;;) {
        errno = 0;
        entry = readdir(dir);
        if (!entry) {
            if (errno) {
                perror(LEBPKG_DB_DIR);
                rc = 1;
            }
            break;
        }
        if (entry->d_type == DT_DIR || !valid_package(entry->d_name)) continue;
        if (plan_package(plan, UPGRADE, entry->d_name, 1)) {
            rc = 1;
            break;
        }
    }
    closedir(dir);
    return rc;
}

typedef struct file_change {
    char *path, *stage, *backup;
    struct file_change *next;
    const change_t *owner;
    mode_t mode;
    int previous, incoming, applied;
} file_change_t;

typedef struct {
    void *index;
    file_change_t *files, *dirs;
} transaction_t;

static int path_order(const void *x, const void *y) {
    const file_change_t *a = x, *b = y;

    return strcmp(a->path, b->path);
}

static int package_path(const char *path) {
    return path[0] == '/' && path[1] && !strpbrk(path, "\n\r") &&
           !strstr(path, "//") && !strstr(path, "/./") && !strstr(path, "/../") &&
           strcmp(strrchr(path, '/'), "/.") && strcmp(strrchr(path, '/'), "/..") &&
           path[strlen(path) - 1] != '/' &&
           strncmp(path, LEBPKG_CONF_DIR "/", sizeof(LEBPKG_CONF_DIR));
}

static int register_file(transaction_t *tx, const change_t *owner, const char *path,
                         int previous, file_change_t **out) {
    file_change_t *file, **slot;
    struct stat st;

    file = calloc(1, sizeof(*file));
    if (!file) return -1;
    file->path = strdup(path);
    file->owner = owner;
    file->previous = previous;
    slot = file->path ? tsearch(file, &tx->index, path_order) : NULL;
    if (!slot || *slot != file) {
        free(file->path);
        free(file);
        if (!slot) return -1;
        file = *slot;
        if (file->owner != owner || previous || !file->previous || file->incoming) {
            fprintf(stderr, "lebpkg: conflicting file '%s' (%s and %s)\n",
                    path, file->owner->meta.name, owner->meta.name);
            return -1;
        }
    } else {
        file->next = tx->files;
        tx->files = file;
    }
    if (!lstat(path, &st)) {
        file->mode = st.st_mode & 0777;
        if (!file->previous || !S_ISREG(st.st_mode)) {
            fprintf(stderr, "lebpkg: '%s' cannot replace existing path '%s'\n", owner->meta.name, path);
            return -1;
        }
    } else if (errno != ENOENT) {
        perror(path);
        return -1;
    }
    if (!previous) file->incoming = 1;
    if (out) *out = file;
    return 0;
}

static int prepare_dirs(transaction_t *tx, char *path) {
    char *p;
    struct stat st;
    file_change_t *dir;

    for (p = path + 1; *p; p++) {
        if (*p != '/') continue;
        *p = '\0';
        if (lstat(path, &st)) {
            if (errno != ENOENT) goto failed;
            dir = calloc(1, sizeof(*dir));
            if (!dir) goto failed;
            dir->path = strdup(path);
            if (!dir->path || mkdir(path, 0755)) {
                free(dir->path);
                free(dir);
                goto failed;
            }
            dir->next = tx->dirs;
            tx->dirs = dir;
        } else if (!S_ISDIR(st.st_mode)) {
            errno = ENOTDIR;
            goto failed;
        }
        *p = '/';
    }
    return 0;
failed:
    perror(path);
    *p = '/';
    return -1;
}

static int temporary_file(const char *path, char **name) {
    char *tmp;
    int fd;

    if (asprintf(&tmp, "%.*s/.lebpkg.XXXXXX", (int)(strrchr(path, '/') - path), path) < 0)
        return -1;
    fd = mkstemp(tmp);
    if (fd < 0) {
        perror(tmp);
        free(tmp);
    } else *name = tmp;
    return fd;
}

static FILE *stage_file(transaction_t *tx, const change_t *owner, const char *path, mode_t mode) {
    file_change_t *file;
    FILE *out;
    int fd;

    if (register_file(tx, owner, path, 0, &file) || prepare_dirs(tx, file->path)) return NULL;
    fd = temporary_file(path, &file->stage);
    if (fd < 0) return NULL;
    if (file->previous && file->mode) mode = file->mode;
    out = fchmod(fd, mode) ? NULL : fdopen(fd, "wb");
    if (!out) close(fd);
    return out;
}

static int commit_files(transaction_t *tx) {
    file_change_t *file;
    struct stat st;
    int fd;

    for (file = tx->files; file; file = file->next) {
        if (!lstat(file->path, &st)) {
            if (!file->previous || !S_ISREG(st.st_mode)) {
                fprintf(stderr, "lebpkg: destination changed: %s\n", file->path);
                return -1;
            }
            fd = temporary_file(file->path, &file->backup);
            if (fd < 0) return -1;
            if (close(fd) || rename(file->path, file->backup)) goto failed;
        } else if (errno != ENOENT) goto failed;
        file->applied = 1;
        if (file->stage && rename(file->stage, file->path)) goto failed;
    }
    return 0;
failed:
    perror(file->path);
    return -1;
}

static void discard_file(void *ptr) {
    file_change_t *file = ptr;

    free(file->path);
    free(file->stage);
    free(file->backup);
    free(file);
}

static void finish_files(transaction_t *tx, int success) {
    file_change_t *file, *next;

    for (file = tx->files; file; file = file->next) {
        if (!success && file->applied) {
            if (file->backup) {
                if (rename(file->backup, file->path))
                    fprintf(stderr, "lebpkg: could not restore %s, backup at %s\n", file->path, file->backup);
            } else if (file->stage && unlink(file->path) && errno != ENOENT) perror(file->path);
        } else if (file->backup && unlink(file->backup)) perror(file->backup);
        if (file->stage && !success && unlink(file->stage) && errno != ENOENT) perror(file->stage);
    }
    tdestroy(tx->index, discard_file);
    for (file = tx->dirs; file; file = next) {
        next = file->next;
        if (!success && rmdir(file->path)) perror(file->path);
        discard_file(file);
    }
}

static int read_archive(transaction_t *tx, change_t *item, FILE *in, int preview) {
    unsigned char header[7], buf[4096];
    uint32_t bytes;
    size_t i, count, len, chunk;
    uint64_t total;
    char *path, dbpath[MAX_URL_LEN];
    FILE *db, *out;
    pkg_entry_t *meta;
    int failed;

    meta = &item->meta;
    if (fread(header, 1, 7, in) != 7 || memcmp(header, LPKG_MAGIC, 4) ||
        header[4] != LPKG_VERSION) {
        fprintf(stderr, "lebpkg: invalid or unsupported archive for '%s'\n", meta->name);
        return -1;
    }
    count = read_u16(header + 5);
    db = NULL;
    if (!preview) {
        snprintf(dbpath, sizeof(dbpath), "%s/%s", LEBPKG_DB_DIR, meta->name);
        db = stage_file(tx, item, dbpath, 0644);
        if (!db) return -1;
        fprintf(db, "Package: %s\nStatus: install ok installed\nVersion: %s\n",
                meta->name, *meta->version ? meta->version : "unknown");
        if (*meta->depends) fprintf(db, "Depends: %s\n", meta->depends);
        if (*meta->category) fprintf(db, "Section: %s\n", meta->category);
        if (*meta->license) fprintf(db, "License: %s\n", meta->license);
        if (*meta->description) fprintf(db, "Description: %s\n", meta->description);
        fputs("Files:\n", db);
    }
    total = 0;
    path = NULL;
    out = NULL;
    failed = 1;
    for (i = 0; i < count; i++) {
        if (fread(header, 1, 2, in) != 2) goto done;
        len = read_u16(header);
        path = malloc(len + 1);
        if (!path || fread(path, 1, len, in) != len) goto done;
        path[len] = '\0';
        if (strlen(path) != len || !package_path(path) || fread(header, 1, 4, in) != 4) goto done;
        bytes = read_u32(header);
        total += bytes;
        if (preview) {
            if (register_file(tx, item, path, 0, NULL)) goto done;
        } else {
            fprintf(db, "%s\n", path);
            out = stage_file(tx, item, path, 0755);
            if (!out) goto done;
        }
        while (bytes) {
            chunk = bytes > sizeof(buf) ? sizeof(buf) : bytes;
            if (fread(buf, 1, chunk, in) != chunk || (out && fwrite(buf, 1, chunk, out) != chunk))
                goto done;
            bytes -= chunk;
        }
        if (out) {
            failed = ferror(out);
            if (fclose(out)) failed = 1;
            out = NULL;
            if (failed) goto done;
            failed = 1;
        }
        free(path);
        path = NULL;
    }
    meta->installed_size = total;
    failed = 0;
done:
    if (out) fclose(out);
    if (db) {
        if (ferror(db)) failed = 1;
        if (fclose(db)) failed = 1;
    }
    if (failed) fprintf(stderr, "lebpkg: cannot process %s entry %zu (%s)\n",
                        meta->name, i + 1, path ? path : "file list");
    free(path);
    return failed ? -1 : 0;
}

static int stage_package(transaction_t *tx, change_t *item, int preview, const repo_t *repos, int nrepos) {
    pkg_entry_t *meta;
    const repo_t *repo;
    FILE *in;
    char *url;
    uint8_t *data;
    uint64_t size;
    int status, result;

    meta = &item->meta;
    data = NULL;
    size = 0;
    if (item->path) {
        in = fopen(item->path, "rb");
        if (!in) {
            perror(item->path);
            return -1;
        }
    } else {
        if (preview) return 0;
        if (meta->repo < 0 || meta->repo >= nrepos) {
            fprintf(stderr, "lebpkg: repository missing for '%s', run 'lebpkg update'\n", meta->name);
            return -1;
        }
        repo = &repos[meta->repo];
        if (asprintf(&url, "%s/%s/%s/packages/%s%s", repo->base_url, repo->ver,
                     repo->scope, meta->file ? meta->file : meta->name, meta->file ? "" : ".lpkg") < 0)
            return -1;
        status = 0;
        result = http_get_alloc(url, &data, &size, &status);
        free(url);
        if (result < 0) return -1;
        if ((meta->size && size != meta->size) ||
            (*meta->sha256 && !digest_matches(data, size, meta->sha256))) {
            fprintf(stderr, "lebpkg: size or SHA-256 mismatch for '%s'\n", meta->name);
            munmap(data, size);
            return -1;
        }
        in = fmemopen(data, size, "rb");
        if (!in) {
            munmap(data, size);
            return -1;
        }
    }
    result = read_archive(tx, item, in, preview);
    if (fclose(in)) result = -1;
    if (data) munmap(data, size);
    return result;
}

static int check_record(transaction_t *tx, const plan_t *plan, const char *name,
                        change_t *owner, int remove) {
    char path[MAX_URL_LEN], *line;
    size_t cap;
    ssize_t n;
    FILE *db;
    int files, failed;
    file_change_t key = {0}, **slot;

    snprintf(path, sizeof(path), "%s/%s", LEBPKG_DB_DIR, name);
    if (owner && register_file(tx, owner, path, 1, NULL)) return -1;
    db = fopen(path, "r");
    if (!db) {
        perror(path);
        return -1;
    }
    line = NULL;
    cap = files = 0;
    failed = 1;
    while ((n = getline(&line, &cap, db)) >= 0) {
        while (n && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = '\0';
        if (!files) {
            if (!owner && !strncmp(line, "Depends:", 8) &&
                check_requirements(plan, name, line + 8, remove)) goto done;
            files = !strcmp(line, "Files:");
            continue;
        }
        if (!n) continue;
        if (owner) {
            if (!package_path(line) || register_file(tx, owner, line, 1, NULL)) goto done;
        } else {
            key.path = line;
            slot = tfind(&key, &tx->index, path_order);
            if (slot) {
                fprintf(stderr, "lebpkg: '%s' belongs to '%s'\n", line, name);
                goto done;
            }
        }
    }
    if (!feof(db) || ferror(db) || (owner && !files)) {
        fprintf(stderr, "lebpkg: invalid package record '%s'\n", path);
        goto done;
    }
    failed = 0;
done:
    free(line);
    if (fclose(db)) failed = 1;
    return failed ? -1 : 0;
}

static int check_installed(transaction_t *tx, const plan_t *plan, int remove) {
    DIR *dir;
    struct dirent *entry;
    int result;

    dir = opendir(LEBPKG_DB_DIR);
    if (!dir) {
        if (errno == ENOENT) return 0;
        perror(LEBPKG_DB_DIR);
        return -1;
    }
    result = 0;
    for (;;) {
        errno = 0;
        entry = readdir(dir);
        if (!entry) {
            if (errno) {
                perror(LEBPKG_DB_DIR);
                result = -1;
            }
            break;
        }
        if (entry->d_type == DT_DIR || !valid_package(entry->d_name) ||
            find_change(plan, entry->d_name)) continue;
        if (check_record(tx, plan, entry->d_name, NULL, remove)) {
            result = -1;
            break;
        }
    }
    closedir(dir);
    return result;
}

static int prepare_batch(plan_t *plan, enum operation op, int preview) {
    transaction_t tx = {0};
    repo_t repos[MAX_REPOS];
    int nrepos, result;
    size_t index;
    change_t *item;

    nrepos = 0;
    if (!preview && (op == INSTALL || op == UPGRADE)) {
        nrepos = load_repos(repos, MAX_REPOS);
        if (!nrepos) {
            fprintf(stderr, "lebpkg: no repositories configured\n");
            return 1;
        }
    }
    result = 1;
    index = 0;
    for (item = plan->first; item; item = item->next) {
        if (*item->installed && check_record(&tx, plan, item->meta.name, item, op == REMOVE)) goto done;
        if (op == REMOVE) continue;
        if (check_requirements(plan, item->meta.name, item->meta.depends, 0)) goto done;
        if (!preview && !quiet) printf("[%zu/%zu] %s\n", ++index, plan->count, item->meta.name);
        if (stage_package(&tx, item, preview, repos, nrepos)) goto done;
    }
    if (check_installed(&tx, plan, op == REMOVE)) goto done;
    if (!preview && commit_files(&tx)) goto done;
    result = 0;
done:
    finish_files(&tx, !result);
    return result;
}

static int apply_plan(plan_t *plan, enum operation op, int preview) {
    change_t *item;
    const char *action;
    uint64_t download, space;
    size_t missing_size, missing_space, unchecked;
    int show;
    struct statvfs fs;

    if (!plan->count) {
        if (!quiet) puts(op == UPGRADE ? "No upgrades available." : "Nothing to do.");
        return 0;
    }
    if (prepare_batch(plan, op, 1)) return 1;
    show = !quiet || !assume_yes || preview;
    download = space = missing_size = missing_space = unchecked = 0;
    if (show) printf("%s%zu package%s:\n", preview ? "Preview: " : "", plan->count,
                     plan->count == 1 ? "" : "s");
    for (item = plan->first; item; item = item->next) {
        if (op == REMOVE) action = "Remove";
        else if (!*item->installed) action = "Install";
        else action = item->path ? "Replace" : "Upgrade";
        if (!item->path && op != REMOVE) {
            if (!item->meta.size) missing_size++;
            if (!item->meta.installed_size) missing_space++;
            if (!*item->meta.sha256) unchecked++;
        }
        if (UINT64_MAX - download < item->meta.size || UINT64_MAX - space < item->meta.installed_size) {
            fprintf(stderr, "lebpkg: package sizes overflow\n");
            return 1;
        }
        download += item->meta.size;
        space += item->meta.installed_size;
        if (!show) continue;
        printf("  %-7s %s", action, item->meta.name);
        if (*item->installed) printf(" %s", item->installed);
        if (*item->meta.version) printf("%s%s", *item->installed ? " -> " : " ", item->meta.version);
        if (item->path) printf(" from %s", item->path);
        putchar('\n');
    }
    if (unchecked) fprintf(stderr, "lebpkg: warning: no SHA-256 in index for %zu package(s)\n", unchecked);
    if (show && op != REMOVE) {
        printf("Download: %llu bytes", (unsigned long long)download);
        if (missing_size) printf(" + %zu unknown", missing_size);
        printf("\nSpace for staged files: %llu bytes", (unsigned long long)space);
        if (missing_space) printf(" + %zu unknown", missing_space);
        putchar('\n');
        if (!statvfs("/", &fs) && fs.f_frsize)
            printf("Available on /: %llu bytes\n", (unsigned long long)fs.f_bavail * fs.f_frsize);
    }
    if (preview) return 0;
    if (!assume_yes && !confirm_yn("Proceed?")) {
        puts("Aborted.");
        return 1;
    }
    if (prepare_batch(plan, op, 0)) {
        fprintf(stderr, "lebpkg: transaction failed\n");
        return 1;
    }
    if (!quiet) printf("Completed %zu package(s).\n", plan->count);
    return 0;
}

static int run_lebpkg(int argc, char **argv) {
    static const struct option options[] = {
        {"quiet", no_argument, NULL, 'q'},
        {"yes", no_argument, NULL, 'y'},
        {"dry-run", no_argument, NULL, 'n'},
        {"file", no_argument, NULL, 'f'},
        {"help", no_argument, NULL, 'h'},
        {0}
    };
    const char *cmd;
    enum operation op;
    plan_t plan = {0};
    int i, rc, preview, search, lock, opt, local;

    local = preview = rc = 0;
    while ((opt = getopt_long(argc, argv, "qynfh", options, NULL)) != -1) {
        if (opt == 'q') quiet = 1;
        else if (opt == 'y') assume_yes = 1;
        else if (opt == 'n') preview = 1;
        else if (opt == 'f') local = 1;
        else if (opt == 'h') {
            print_usage(stdout);
            return 0;
        } else goto usage;
    }
    if (optind == argc) goto usage;
    cmd = argv[optind];
    i = optind + 1;
    if (!strcmp(cmd, "help")) {
        print_usage(stdout);
        return 0;
    }
    if (!strcmp(cmd, "install")) op = local ? LOCAL : INSTALL;
    else if (local) goto usage;
    else if (!strcmp(cmd, "remove")) op = REMOVE;
    else if (!strcmp(cmd, "upgrade")) op = UPGRADE;
    else {
        if (preview || assume_yes) goto usage;
        if (!strcmp(cmd, "list") && i == argc) return cmd_lebpkg_list();
        if (!strcmp(cmd, "update") && i == argc) return cmd_lebpkg_update();
        search = !strcmp(cmd, "search");
        if ((!search && strcmp(cmd, "info")) || i == argc) goto usage;
        for (; i < argc; i++) {
            if (!search && !valid_package(argv[i])) {
                fprintf(stderr, "lebpkg: invalid package name '%s'\n", argv[i]);
                rc = 1;
            } else if (search ? cmd_lebpkg_search(argv[i]) : cmd_lebpkg_info(argv[i])) rc = 1;
        }
        return rc;
    }
    if (i == argc && op != UPGRADE) goto usage;
    if (!preview && getuid()) {
        fprintf(stderr, "lebpkg: %s requires root\n", cmd);
        return 1;
    }
    lock = -1;
    if (!preview) {
        vfs_mkdir(LEBPKG_CONF_DIR, 0755);
        lock = open(LEBPKG_CONF_DIR "/.lock", O_CREAT | O_RDWR, 0600);
        if (lock < 0 || flock(lock, LOCK_EX | LOCK_NB)) {
            perror("lebpkg: cannot lock package database");
            if (lock >= 0) close(lock);
            return 1;
        }
    }
    if (i == argc) rc = plan_upgrades(&plan);
    for (; i < argc; i++) {
        if (plan_package(&plan, op, argv[i], 0)) {
            rc = 1;
            break;
        }
    }
    if (!rc) rc = apply_plan(&plan, op, preview);
    free_changes(plan.first);
    if (lock >= 0) close(lock);
    return rc;
usage:
    print_usage(stderr);
    return 1;
}

int cmd_lebpkg(int argc, char **argv) {
    int result;
    size_t i;

    quiet = assume_yes = 0;
    result = run_lebpkg(argc, argv);
    for (i = 0; i < catalog_count; i++) free(catalog[i].file);
    free(catalog);
    catalog = NULL;
    catalog_count = catalog_capacity = catalog_status = 0;
    return result;
}
