#include <stdio.h>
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
} pkg_entry_t;

typedef struct {
    char base_url[MAX_URL_LEN];
    char ver[32];
    char scope[32];
} repo_t;

typedef int (*pkg_visitor_t)(const pkg_entry_t *pkg, void *context);

typedef struct {
    const char *name;
    pkg_entry_t *entry;
    int found;
} pkg_lookup_t;

typedef struct {
    char name[64];
    char version[32];
    char description[128];
    int matched;
} pkg_installed_t;

typedef struct {
    pkg_installed_t *packages;
    int count;
} pkg_list_t;

static int visit_all_index_pkgs(pkg_visitor_t visitor, void *context);
static int lookup_pkg_entry(const char *pkg, pkg_entry_t *out);
static void ensure_parent_dirs(const char *filepath);

static int visit_lookup_pkg(const pkg_entry_t *entry, void *context) {
    pkg_lookup_t *lookup;

    lookup = (pkg_lookup_t *)context;
    if (strcmp(entry->name, lookup->name) != 0) return 0;
    *lookup->entry = *entry;
    lookup->found = 1;
    return 1;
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

static int valid_package(const char *name) {
    return *name && *name != '-' && *name != '.' && !strpbrk(name, "/\r\n") &&
           strlen(name) < sizeof(((pkg_entry_t *)0)->name);
}

static int get_installed_version(const char *pkg, char *ver, int ver_size);

static int lookup_pkg_version(const char *pkg, char *ver, int ver_size) {
    pkg_entry_t entry;
    int result;

    ver[0] = '\0';
    result = lookup_pkg_entry(pkg, &entry);
    if (result != 0) return result;
    strncpy(ver, entry.version, (size_t)(ver_size - 1));
    ver[ver_size - 1] = '\0';
    return 0;
}

static int lookup_pkg_entry(const char *pkg, pkg_entry_t *out) {
    pkg_lookup_t lookup;
    int result;

    memset(out, 0, sizeof(*out));
    lookup.name = pkg;
    lookup.entry = out;
    lookup.found = 0;
    result = visit_all_index_pkgs(visit_lookup_pkg, &lookup);
    if (result < 0) return -2;
    return lookup.found ? 0 : -1;
}

static void print_usage(FILE *out) {
    fputs("Usage: lebpkg COMMAND [OPTIONS] [ARG]...\n"
          "Manage installed packages and the package index.\n"
          "Installing, removing and upgrading require root. Anyone can preview.\n"
          "\n"
          "  list                 List installed packages\n"
          "  search TERM...       Search the index for each term\n"
          "  info PACKAGE...      Show package details\n"
          "  update               Refresh the package index\n"
          "  install PACKAGE...   Install packages by name\n"
          "  install -f FILE...   Install local .lpkg files\n"
          "  remove PACKAGE...    Remove installed packages\n"
          "  upgrade [-n]         Upgrade installed packages\n"
          "  help                 Show this help\n"
          "\n"
          "  -f, --file           Use local files with install\n"
          "  -n, --dry-run        Preview an upgrade without installing anything\n"
          "  -h, --help           Show this help\n\n"
          "Examples\n"
          "  lebpkg install -f ./package.lpkg\n"
          "  lebpkg upgrade --dry-run\n", out);
}

static int http_get_alloc(const char *url, uint8_t **out_buf, uint64_t *out_size,
                          int *status) {
    http_get_alloc_req_t req;
    uint64_t buf_addr;

    if (!net_ready()) {
        fprintf(stderr, "lebpkg: network not configured (run dhcp)\n");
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
    if ((int)leb_syscall1(LEB_SYSCALL_NET_HTTP_GET_ALLOC, (long)&req) < 0)
        return -1;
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

static int write_file_contents(const char *path, const char *data, unsigned int len) {
    int fd;
    int wr;
    unsigned int total;

    ensure_parent_dirs(path);
    fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return -1;
    total = 0;
    while (total < len) {
        wr = vfs_write_fd(fd, data + total, len - total);
        if (wr <= 0) break;
        total += (unsigned int)wr;
    }
    close(fd);
    if (total != len) return -1;
    return (int)total;
}

static int read_u16(const uint8_t *p) {
    return p[0] | (p[1] << 8);
}

static uint32_t read_u32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void ensure_parent_dirs(const char *filepath) {
    char tmp[MAX_URL_LEN];
    int i;

    strncpy(tmp, filepath, MAX_URL_LEN - 1);
    tmp[MAX_URL_LEN - 1] = '\0';
    for (i = 1; tmp[i]; i++) {
        if (tmp[i] == '/') {
            tmp[i] = '\0';
            vfs_mkdir(tmp, 7);
            tmp[i] = '/';
        }
    }
}

static int extract_lpkg(const uint8_t *data, uint32_t len, const pkg_entry_t *meta) {
    uint16_t file_count, path_len;
    uint32_t off, file_size;
    int i, pass, fd, failed;
    char *filepath;
    char db_path[MAX_URL_LEN];
    char tmp[] = LEBPKG_DB_DIR "/.install.XXXXXX";
    FILE *db;

    if (!valid_package(meta->name)) return -1;
    if (len < 7) {
        fprintf(stderr, "lebpkg: package too small\n");
        return -1;
    }
    if (memcmp(data, LPKG_MAGIC, 4) != 0) {
        fprintf(stderr, "lebpkg: not a valid .lpkg file (bad magic)\n");
        return -1;
    }
    if (data[4] != LPKG_VERSION) {
        fprintf(stderr, "lebpkg: unsupported .lpkg version %d\n", data[4]);
        return -1;
    }

    file_count = read_u16(data + 5);
    vfs_mkdir(LEBPKG_CONF_DIR, 7);
    vfs_mkdir(LEBPKG_DB_DIR, 7);
    snprintf(db_path, sizeof(db_path), "%s/%s", LEBPKG_DB_DIR, meta->name);
    fd = mkstemp(tmp);
    if (fd < 0) return -1;
    db = fdopen(fd, "w");
    if (!db) {
        close(fd);
        unlink(tmp);
        return -1;
    }
    fprintf(db, "Package: %s\nStatus: install ok installed\nVersion: %s\n",
            meta->name, *meta->version ? meta->version : "unknown");
    if (*meta->depends) fprintf(db, "Depends: %s\n", meta->depends);
    if (*meta->category) fprintf(db, "Section: %s\n", meta->category);
    if (*meta->license) fprintf(db, "License: %s\n", meta->license);
    if (*meta->description) fprintf(db, "Description: %s\n", meta->description);
    fputs("Files:\n", db);

    failed = 1;
    filepath = NULL;
    for (pass = 0; pass < 2; pass++) {
        off = 7;
        for (i = 0; i < file_count; i++) {
            if (len - off < 2) goto invalid;
            path_len = read_u16(data + off);
            off += 2;
            if (!path_len || len - off < (uint32_t)path_len + 4) goto invalid;
            filepath = strndup((const char *)data + off, path_len);
            if (!filepath) goto done;
            if (strlen(filepath) != path_len || filepath[0] != '/' || strpbrk(filepath, "\r\n"))
                goto invalid;
            off += path_len;
            file_size = read_u32(data + off);
            off += 4;
            if (file_size > len - off || file_size > INT_MAX) goto invalid;
            if (!pass) fprintf(db, "%s\n", filepath);
            else {
                ensure_parent_dirs(filepath);
                vfs_create(filepath, 7);
                if (write_file_contents(filepath, (const char *)data + off, file_size) < 0) {
                    fprintf(stderr, "lebpkg: cannot write '%s'\n", filepath);
                    goto done;
                }
                printf("  %s (%u bytes)\n", filepath, file_size);
            }
            free(filepath);
            filepath = NULL;
            off += file_size;
        }
        if (!pass && (fflush(db) || ferror(db) || fchmod(fd, 0644))) goto done;
    }
    failed = 0;
    goto done;
invalid:
    fprintf(stderr, "lebpkg: invalid package entry %d\n", i + 1);
done:
    free(filepath);
    if (fclose(db)) failed = 1;
    if (!failed && !rename(tmp, db_path)) return 0;
    unlink(tmp);
    return -1;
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
    if (*p == '"') p++;
    return p;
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
    char key[64];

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

        if (*p == '"') {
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
            int doff;
            char tmp[64];
            doff = 0;
            pkg->depends[0] = '\0';
            p++;
            p = skip_ws(p);
            while (*p && *p != ']') {
                if (*p == ',') { p++; p = skip_ws(p); }
                if (*p == ']') break;
                if (*p == '"') {
                    p = parse_json_string(p, tmp, sizeof(tmp));
                    if (!p) return NULL;
                    if (tmp[0]) {
                        int tlen;
                        tlen = strlen(tmp);
                        if (doff > 0 && doff < (int)sizeof(pkg->depends) - 1)
                            pkg->depends[doff++] = ',';
                        if (doff + tlen < (int)sizeof(pkg->depends) - 1) {
                            memcpy(pkg->depends + doff, tmp, tlen);
                            doff += tlen;
                        }
                    }
                } else {
                    p = skip_json_value(p);
                    if (!p) return NULL;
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
    if (*p == '}') p++;
    return p;
}

static int visit_pkg_index(const char *json, pkg_visitor_t visitor,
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
        result = visitor(&pkg, context);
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
    if (fd < 0) return 0;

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
        if (rd <= 0) continue;

        p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (strncmp(p, "repo ", 5) != 0) continue;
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

static int visit_list_pkg(const pkg_entry_t *entry, void *context) {
    pkg_list_t *list;
    int i;

    list = (pkg_list_t *)context;
    for (i = 0; i < list->count; i++) {
        if (list->packages[i].matched ||
            strcmp(list->packages[i].name, entry->name) != 0) continue;
        strncpy(list->packages[i].description, entry->description,
                sizeof(list->packages[i].description) - 1);
        list->packages[i].description[
            sizeof(list->packages[i].description) - 1] = '\0';
        list->packages[i].matched = 1;
        break;
    }
    return 0;
}

static int cmd_lebpkg_list(void) {
    int fd;
    char name[64];
    unsigned int type;
    unsigned int idx;
    int count;
    int capacity;
    int new_capacity;
    int result;
    int i;
    pkg_installed_t *packages;
    pkg_installed_t *resized;
    pkg_list_t list;

    fd = vfs_open(LEBPKG_DB_DIR, 0);
    if (fd < 0) {
        printf("No packages installed.\n");
        return 0;
    }

    count = 0;
    capacity = 0;
    packages = NULL;
    idx = 0;
    for (;;) {
        if (vfs_readdir(fd, name, &type, idx) < 0) break;
        idx++;
        if (type != 0 && type != 1) continue;
        if (count == capacity) {
            if (capacity > INT_MAX / 2) {
                free(packages);
                vfs_close_fd(fd);
                fprintf(stderr, "lebpkg: too many installed packages\n");
                return 1;
            }
            new_capacity = capacity ? capacity * 2 : 4;
            if ((size_t)new_capacity >
                (size_t)-1 / sizeof(*packages)) {
                free(packages);
                vfs_close_fd(fd);
                fprintf(stderr, "lebpkg: too many installed packages\n");
                return 1;
            }
            resized = realloc(packages,
                              (size_t)new_capacity * sizeof(*packages));
            if (!resized) {
                free(packages);
                vfs_close_fd(fd);
                fprintf(stderr, "lebpkg: out of memory\n");
                return 1;
            }
            packages = resized;
            capacity = new_capacity;
        }
        memset(&packages[count], 0, sizeof(packages[count]));
        strncpy(packages[count].name, name,
                sizeof(packages[count].name) - 1);
        get_installed_version(name, packages[count].version,
                              sizeof(packages[count].version));
        count++;
    }
    vfs_close_fd(fd);
    if (count == 0) {
        free(packages);
        printf("No packages installed.\n");
        return 0;
    }

    list.packages = packages;
    list.count = count;
    result = visit_all_index_pkgs(visit_list_pkg, &list);
    if (result < 0)
        fprintf(stderr, "lebpkg: cannot read package index\n");

    for (i = 0; i < count; i++) {
        if (packages[i].version[0])
            printf("%s/%s [installed]", packages[i].name,
                   packages[i].version);
        else
            printf("%s [installed]", packages[i].name);
        if (packages[i].description[0])
            printf("\n  %s\n", packages[i].description);
        else
            putchar('\n');
    }
    free(packages);
    return result < 0 ? 1 : 0;
}

static int parse_manifest_categories(const char *json, char cats[][64], int max) {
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
            else
                p = skip_json_value(p);
            if (!p) return count;
            p = skip_ws(p);
        }
        if (*p == '}') p++;
        p = skip_ws(p);
        if (val[0]) {
            strncpy(cats[count], val, 63);
            cats[count][63] = '\0';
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
    printf("Fetching %s...\n", url);
    *data = NULL;
    *size = status = 0;
    ret = http_get_alloc(url, data, size, &status);
    free(url);
    if (ret < 0 || status != 200 || !*data || !*size) {
        if (*data && *size) munmap(*data, *size);
        fprintf(stderr, "lebpkg: failed to fetch %s (status %d)\n", name, status);
        return -1;
    }
    return 0;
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
    char *manifest;
    char idx_path[MAX_URL_LEN];
    char cat_files[MAX_CATEGORIES][64];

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
        ncat = parse_manifest_categories(manifest, cat_files, MAX_CATEGORIES);
        free(manifest);
        if (!ncat) {
            fprintf(stderr, "lebpkg: no categories in manifest\n");
            rc = 1;
            continue;
        }
        for (c = 0; c < ncat; c++) {
            if (fetch_index(&repos[i], cat_files[c], &buf, &got)) {
                rc = 1;
                continue;
            }
            snprintf(idx_path, sizeof(idx_path), "%s/%d_%s", LEBPKG_IDX_DIR, i, cat_files[c]);
            if (save_index(idx_path, buf, got)) {
                fprintf(stderr, "lebpkg: failed to save %s\n", idx_path);
                rc = 1;
            } else printf("    Saved (%llu bytes)\n", (unsigned long long)got);
            munmap(buf, got);
        }
    }
    return rc;
}

static int visit_index_file(const char *path, pkg_visitor_t visitor,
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
    result = visit_pkg_index(buffer, visitor, context);
    free(buffer);
    return result;
}

static int visit_all_index_pkgs(pkg_visitor_t visitor, void *context) {
    int dirfd;
    char name[64];
    unsigned int type;
    unsigned int idx;
    char path[MAX_URL_LEN];
    int nlen;
    int result;

    dirfd = vfs_open(LEBPKG_IDX_DIR, 0);
    if (dirfd < 0) return 0;

    idx = 0;
    result = 0;
    for (;;) {
        if (vfs_readdir(dirfd, name, &type, idx) < 0)
            break;
        idx++;
        if (type != 0 && type != 1) continue;
        nlen = strlen(name);
        if (nlen < 5 || strcmp(name + nlen - 5, ".json") != 0)
            continue;

        snprintf(path, sizeof(path), "%s/%s", LEBPKG_IDX_DIR, name);
        result = visit_index_file(path, visitor, context);
        if (result != 0) break;
    }
    vfs_close_fd(dirfd);

    return result;
}

typedef struct {
    const char *term;
    int found;
} pkg_search_t;

static int visit_search_pkg(const pkg_entry_t *pkg, void *context) {
    pkg_search_t *search;

    search = (pkg_search_t *)context;
    if (!strstr(pkg->name, search->term) &&
        !strstr(pkg->description, search->term)) return 0;
    printf("%s/%s\n  %s\n", pkg->name, pkg->version, pkg->description);
    search->found++;
    return 0;
}

static int cmd_lebpkg_search(const char *term) {
    pkg_search_t search;
    int result;

    search.term = term;
    search.found = 0;
    result = visit_all_index_pkgs(visit_search_pkg, &search);
    if (result < 0) {
        fprintf(stderr, "lebpkg: cannot read package index\n");
        return 1;
    }

    if (search.found == 0) {
        printf("No packages matching '%s' found.\n", term);
        printf("Try running 'lebpkg update' first.\n");
    }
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

static int download_and_install_pkg(const char *pkg, repo_t *repos, int nrepos) {
    int i;
    char url[MAX_URL_LEN];
    uint8_t *buf;
    uint64_t got;
    int status;
    int ret;
    int lookup_result;
    pkg_entry_t meta;

    lookup_result = lookup_pkg_entry(pkg, &meta);
    if (lookup_result == -2) {
        fprintf(stderr, "lebpkg: cannot read package index\n");
        return -1;
    }
    if (lookup_result < 0) {
        memset(&meta, 0, sizeof(meta));
        strncpy(meta.name, pkg, sizeof(meta.name) - 1);
        meta.name[sizeof(meta.name) - 1] = '\0';
    }

    for (i = 0; i < nrepos; i++) {
        snprintf(url, sizeof(url), "%s/%s/%s/packages/%s.lpkg",
                 repos[i].base_url, repos[i].ver, repos[i].scope, pkg);
        printf("Downloading %s...\n", url);

        buf = NULL;
        got = 0;
        status = 0;
        ret = http_get_alloc(url, &buf, &got, &status);
        if (ret < 0 || status != 200 || !buf || !got || got > UINT32_MAX) {
            if (buf && got) munmap(buf, got);
            continue;
        }
        printf("Downloaded %u bytes, extracting...\n", (unsigned int)got);
        ret = extract_lpkg(buf, (uint32_t)got, &meta);
        munmap(buf, got);
        if (ret < 0) {
            fprintf(stderr, "lebpkg: failed to extract package '%s'\n", pkg);
            return -1;
        }
        printf("Package '%s' installed successfully.\n", pkg);
        return 0;
    }

    fprintf(stderr, "lebpkg: package '%s' not found in any repository\n", pkg);
    return -1;
}

static int cmd_lebpkg_install(const char *pkg) {
    repo_t repos[MAX_REPOS];
    pkg_entry_t entry;
    int nrepos, result;
    char *dep, *end, *next;

    if (is_pkg_installed(pkg)) {
        printf("Package '%s' is already installed.\n", pkg);
        return 0;
    }
    nrepos = load_repos(repos, MAX_REPOS);
    if (!nrepos) {
        fprintf(stderr, "lebpkg: no repositories configured\n");
        return 1;
    }
    result = lookup_pkg_entry(pkg, &entry);
    if (result == -2) {
        fprintf(stderr, "lebpkg: cannot read package index\n");
        return 1;
    }
    if (result) {
        fprintf(stderr, "lebpkg: package '%s' not found, try 'lebpkg update'\n", pkg);
        return 1;
    }
    printf("Package: %s\n", pkg);
    end = entry.depends + strlen(entry.depends);
    for (dep = entry.depends; dep < end; dep = next) {
        dep += strspn(dep, ", \t");
        if (dep == end) break;
        next = dep + strcspn(dep, ", \t");
        if (next < end) *next++ = '\0';
        if (!valid_package(dep) || !strcmp(dep, pkg)) {
            fprintf(stderr, "lebpkg: invalid dependency '%s'\n", dep);
            return 1;
        }
        printf("  Requires %s%s\n", dep, is_pkg_installed(dep) ? " (installed)" : "");
    }
    if (!confirm_yn("Install?")) return 1;
    for (dep = entry.depends; dep < end; dep = next) {
        dep += strspn(dep, ", \t");
        if (dep == end) break;
        next = dep + strlen(dep) + 1;
        if (!is_pkg_installed(dep) && download_and_install_pkg(dep, repos, nrepos) < 0) {
            fprintf(stderr, "lebpkg: failed to install dependency '%s'\n", dep);
            return 1;
        }
    }
    return download_and_install_pkg(pkg, repos, nrepos) < 0;
}

static int cmd_lebpkg_install_file(const char *path) {
    int rd;
    uint64_t fsize;
    uint64_t ftype;
    int fd;
    uint8_t *buf;
    unsigned int total;
    int n;
    const char *base;
    const char *dot;
    char pkg_name[64];
    int name_len;
    pkg_entry_t meta;

    rd = strlen(path);
    if (rd < 6 || strcmp(path + rd - 5, ".lpkg") != 0) {
        fprintf(stderr, "lebpkg: file must have .lpkg extension\n");
        return 1;
    }

    fd = vfs_open(path, 0);
    if (fd < 0) {
        fprintf(stderr, "lebpkg: cannot open '%s'\n", path);
        return 1;
    }

    if (vfs_stat(fd, &fsize, &ftype) < 0) {
        fprintf(stderr, "lebpkg: cannot stat '%s'\n", path);
        vfs_close_fd(fd);
        return 1;
    }

    if (fsize == 0 || fsize > INT_MAX) {
        fprintf(stderr, "lebpkg: file too large or empty\n");
        vfs_close_fd(fd);
        return 1;
    }

    buf = malloc(fsize);
    if (!buf) {
        fprintf(stderr, "lebpkg: out of memory\n");
        vfs_close_fd(fd);
        return 1;
    }

    total = 0;
    while (total < fsize) {
        n = vfs_read_fd(fd, buf + total, fsize - total);
        if (n <= 0) break;
        total += (unsigned int)n;
    }
    vfs_close_fd(fd);

    if (total != fsize || total < 7) {
        fprintf(stderr, "lebpkg: file too small to be a valid package\n");
        free(buf);
        return 1;
    }

    base = path + rd - 1;
    while (base > path && *(base - 1) != '/') base--;
    dot = base + strlen(base) - 5;
    name_len = (int)(dot - base);
    if (name_len <= 0 || name_len >= (int)sizeof(pkg_name) || *base == '.' || *base == '-' ||
        strpbrk(base, "\r\n")) {
        fprintf(stderr, "lebpkg: invalid local package name\n");
        free(buf);
        return 1;
    }
    memcpy(pkg_name, base, (size_t)name_len);
    pkg_name[name_len] = '\0';
    memset(&meta, 0, sizeof(meta));
    strncpy(meta.name, pkg_name, sizeof(meta.name) - 1);
    meta.name[sizeof(meta.name) - 1] = '\0';
    strncpy(meta.version, "unknown", sizeof(meta.version) - 1);
    meta.version[sizeof(meta.version) - 1] = '\0';

    printf("Installing from %s (%u bytes)...\n", path, total);
    if (extract_lpkg(buf, total, &meta) < 0) {
        fprintf(stderr, "lebpkg: failed to extract package\n");
        free(buf);
        return 1;
    }

    printf("Package '%s' installed successfully.\n", pkg_name);
    free(buf);
    return 0;
}

static int remove_pkg_files(const char *pkg) {
    char db_path[MAX_URL_LEN];
    FILE *db;
    char *line;
    size_t cap;
    ssize_t n;
    int removed, failed, files;

    snprintf(db_path, sizeof(db_path), "%s/%s", LEBPKG_DB_DIR, pkg);
    db = fopen(db_path, "r");
    if (!db) {
        perror(db_path);
        return 1;
    }
    line = NULL;
    cap = removed = failed = files = 0;
    while ((n = getline(&line, &cap, db)) >= 0) {
        if (n && line[n - 1] == '\n') line[--n] = '\0';
        if (!files) {
            files = !strcmp(line, "Files:");
            continue;
        }
        if (!n) continue;
        if (*line != '/') {
            failed = 1;
            break;
        }
        if (!unlink(line)) {
            printf("  removed %s\n", line);
            removed++;
        } else if (errno != ENOENT) {
            perror(line);
            failed = 1;
        }
    }
    free(line);
    if (!files || !feof(db) || ferror(db)) failed = 1;
    if (fclose(db) || failed || unlink(db_path)) {
        fprintf(stderr, "lebpkg: failed to remove '%s' completely\n", pkg);
        return 1;
    }
    printf("Package '%s' removed (%d files).\n", pkg, removed);
    return 0;
}

static int cmd_lebpkg_remove(const char *pkg) {
    char db_path[MAX_URL_LEN];
    int fd;

    snprintf(db_path, sizeof(db_path), "%s/%s", LEBPKG_DB_DIR, pkg);
    fd = vfs_open(db_path, 0);
    if (fd < 0) {
        fprintf(stderr, "lebpkg: package '%s' is not installed\n", pkg);
        return 1;
    }
    vfs_close_fd(fd);

    printf("Package: %s\n", pkg);
    if (!confirm_yn("Remove?")) {
        printf("Aborted.\n");
        return 1;
    }

    return remove_pkg_files(pkg);
}

static int cmd_lebpkg_info(const char *pkg) {
    char db_path[MAX_URL_LEN];
    FILE *db;
    char *line;
    size_t cap;
    int lookup_result, files, failed;
    pkg_entry_t entry;

    snprintf(db_path, sizeof(db_path), "%s/%s", LEBPKG_DB_DIR, pkg);
    db = fopen(db_path, "r");
    if (!db && errno != ENOENT) {
        perror(db_path);
        return 1;
    }
    lookup_result = lookup_pkg_entry(pkg, &entry);
    if (lookup_result == 0) {
        printf("Name:        %s\n", entry.name);
        printf("Version:     %s\n", entry.version);
        printf("Description: %s\n", entry.description);
        if (entry.author[0])
            printf("Author:      %s\n", entry.author);
        if (entry.license[0])
            printf("License:     %s\n", entry.license);
        if (entry.depends[0])
            printf("Depends:     %s\n", entry.depends);
        if (entry.arch[0])
            printf("Arch:        %s\n", entry.arch);
        printf("Installed:   %s\n", db ? "yes" : "no");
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

static int cmd_lebpkg_upgrade(int preview) {
    DIR *dir;
    struct dirent *entry;
    char installed[32], available[32];
    char **names, **tmp;
    size_t count, capacity, i;
    repo_t repos[MAX_REPOS];
    int nrepos, rc, result;

    dir = opendir(LEBPKG_DB_DIR);
    if (!dir) {
        if (errno == ENOENT) {
            puts("No packages installed.");
            return 0;
        }
        perror(LEBPKG_DB_DIR);
        return 1;
    }
    names = NULL;
    count = capacity = 0;
    rc = 1;
    for (;;) {
        errno = 0;
        entry = readdir(dir);
        if (!entry) {
            if (errno) goto failed;
            break;
        }
        if (entry->d_name[0] == '.' || entry->d_type == DT_DIR) continue;
        if (!valid_package(entry->d_name)) continue;
        result = lookup_pkg_version(entry->d_name, available, sizeof(available));
        if (result == -2) {
            fprintf(stderr, "lebpkg: cannot read package index\n");
            closedir(dir);
            goto done;
        }
        if (result) continue;
        if (get_installed_version(entry->d_name, installed, sizeof(installed)) < 0)
            strcpy(installed, "unknown");
        if (!strcmp(installed, available)) continue;
        if (count == capacity) {
            capacity = capacity ? capacity * 2 : 8;
            tmp = realloc(names, capacity * sizeof(*names));
            if (!tmp) goto failed;
            names = tmp;
        }
        names[count] = strdup(entry->d_name);
        if (!names[count]) goto failed;
        if (!count) puts("Available upgrades:");
        printf("  %s (%s -> %s)\n", names[count++], installed, available);
    }
    closedir(dir);
    if (!count) puts("All packages are up to date.");
    if (!count || preview) {
        rc = 0;
        goto done;
    }
    if (!confirm_yn("Upgrade?")) goto done;
    nrepos = load_repos(repos, MAX_REPOS);
    if (!nrepos) {
        fprintf(stderr, "lebpkg: no repositories configured\n");
        goto done;
    }
    rc = 0;
    for (i = 0; i < count; i++) {
        printf("Upgrading %s...\n", names[i]);
        if (download_and_install_pkg(names[i], repos, nrepos) < 0) {
            fprintf(stderr, "lebpkg: failed to upgrade '%s'\n", names[i]);
            rc = 1;
        }
    }
    goto done;
failed:
    perror("lebpkg");
    closedir(dir);
done:
    for (i = 0; i < count; i++) free(names[i]);
    free(names);
    return rc;
}

int cmd_lebpkg(int argc, char **argv) {
    const char *cmd;
    int (*action)(const char *);
    int i, rc, preview;

    if (argc < 2) goto usage;
    cmd = argv[1];
    if (!strcmp(cmd, "help") || !strcmp(cmd, "-h") || !strcmp(cmd, "--help")) {
        print_usage(stdout);
        return 0;
    }
    if (!strcmp(cmd, "list") && argc == 2) return cmd_lebpkg_list();
    if (!strcmp(cmd, "update") && argc == 2) return cmd_lebpkg_update();
    preview = argc == 3 && (!strcmp(argv[2], "-n") || !strcmp(argv[2], "--dry-run"));
    if (!strcmp(cmd, "upgrade") && preview) return cmd_lebpkg_upgrade(1);
    if ((!strcmp(cmd, "install") || !strcmp(cmd, "remove") || !strcmp(cmd, "upgrade")) && getuid()) {
        fprintf(stderr, "lebpkg: %s requires root\n", cmd);
        return 1;
    }
    if (!strcmp(cmd, "upgrade") && argc == 2) return cmd_lebpkg_upgrade(0);
    i = 2;
    if (!strcmp(cmd, "install")) {
        action = cmd_lebpkg_install;
        if (argc > i && (!strcmp(argv[i], "-f") || !strcmp(argv[i], "--file"))) {
            action = cmd_lebpkg_install_file;
            i++;
        }
    } else if (!strcmp(cmd, "remove")) action = cmd_lebpkg_remove;
    else if (!strcmp(cmd, "info")) action = cmd_lebpkg_info;
    else if (!strcmp(cmd, "search")) action = cmd_lebpkg_search;
    else goto usage;
    if (i < argc && !strcmp(argv[i], "--")) i++;
    if (i == argc) goto usage;
    rc = 0;
    for (; i < argc; i++) {
        if (action != cmd_lebpkg_install_file && action != cmd_lebpkg_search &&
            !valid_package(argv[i])) {
            fprintf(stderr, "lebpkg: invalid package name '%s'\n", argv[i]);
            rc = 1;
        } else if (action(argv[i])) rc = 1;
    }
    return rc;
usage:
    print_usage(stderr);
    return 1;
}
