#include <getopt.h>
#include <limits.h>
#include <sys/mman.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <lebirun.h>
#include <lebirun/syscall.h>

#include "cu.h"

#define MAX_RESPONSE_SIZE (64 * 1024)
#define MAX_HEADERS_SIZE  4096

typedef struct {
    const char *url;
    uint64_t *out_buffer;
    uint64_t *out_size;
    int *status_code;
    int max_redirects;
    uint8_t *headers_buf;
    uint64_t headers_buf_size;
    uint64_t *out_headers_len;
} __attribute__((packed)) http_get_req_t;

typedef struct {
    const char *url;
    const char *content_type;
    const uint8_t *post_body;
    uint64_t post_body_len;
    uint8_t *buffer;
    uint64_t buffer_size;
    uint64_t *out_size;
    int *status_code;
} __attribute__((packed)) http_post_req_t;

int cmd_lneturl(int argc, char **argv) {
    static const struct option options[] = {
        {"request", required_argument, NULL, 'X'},
        {"data", required_argument, NULL, 'd'},
        {"content-type", required_argument, NULL, 'H'},
        {"output", required_argument, NULL, 'o'},
        {"verbose", no_argument, NULL, 'v'},
        {"silent", no_argument, NULL, 's'},
        {"head", no_argument, NULL, 'I'},
        {"include", no_argument, NULL, 'i'},
        {"fail", no_argument, NULL, 'f'},
        {"location", no_argument, NULL, 'L'},
        {"max-redirs", required_argument, NULL, 'r'},
        {"progress", no_argument, NULL, 'p'},
        {"help", no_argument, NULL, 'h'},
        {0}
    };
    http_get_req_t get = {0};
    http_post_req_t post = {0};
    const char *url, *body, *method, *type, *output;
    int opt, status, verbose, silent, headers, progress, fail, redirects, result, rc;
    uint64_t size, address, header_size;
    uint8_t *data, *header;
    FILE *out, *file;
    char *end;
    long limit;

    body = type = output = method = NULL;
    verbose = silent = headers = progress = fail = status = 0;
    redirects = 5;
    while ((opt = getopt_long(argc, argv, "X:d:H:o:vsIifLpr:h", options, NULL)) != -1) {
        if (opt == 'X') method = optarg;
        else if (opt == 'd') body = optarg;
        else if (opt == 'H') type = optarg;
        else if (opt == 'o') output = optarg;
        else if (opt == 'v') verbose = 1;
        else if (opt == 's') silent = 1;
        else if (opt == 'I' || opt == 'i') headers = opt;
        else if (opt == 'p') progress = 1;
        else if (opt == 'f') fail = 1;
        else if (opt == 'L' || opt == 'r') {
            if (opt == 'L') {
                if (optind >= argc || !*argv[optind] || argv[optind][strspn(argv[optind], "0123456789")]) continue;
                optarg = argv[optind++];
            }
            limit = strtol(optarg, &end, 10);
            if (!*optarg || *end || limit < 0 || limit > INT_MAX) {
                fprintf(stderr, "lneturl: invalid redirect count '%s' (expected 0 or more)\n", optarg);
                return 1;
            }
            redirects = limit;
        } else if (opt == 'h') {
            puts("Usage: lneturl [OPTIONS] URL\n"
                 "Send an HTTP request and write the response body to standard output.\n"
                 "\n"
                 "Request\n"
                 "  -X, --request METHOD     Use GET (default) or POST\n"
                 "  -d, --data DATA          Select POST and send DATA as the request body\n"
                 "  -H, --content-type TYPE  POST content type (default: URL-encoded form)\n"
                 "  -L, --location [N]       Follow up to N GET redirects (default 5)\n"
                 "  -r, --max-redirs N       Set the GET redirect limit (0 disables redirects)\n"
                 "\n"
                 "Output\n"
                 "  -o, --output FILE        Write to FILE (- for standard output)\n"
                 "  -i, --include            Include GET response headers before the body\n"
                 "  -I, --head               Send GET and print only the response headers\n"
                 "  -f, --fail               Fail without writing output for HTTP status >= 400\n"
                 "  -s, --silent             Suppress transfer messages and errors\n"
                 "  -v, --verbose            Show method, HTTP status and bytes received\n"
                 "  -p, --progress           Report bytes received when the transfer finishes\n"
                 "  -h, --help               Show this help\n"
                 "\n"
                 "Examples\n"
                 "  lneturl -f -o page.html http://example.com/\n"
                 "  lneturl -d 'name=Leb' http://localhost:8080/form");
            return 0;
        } else {
            fprintf(stderr, "Try 'lneturl --help' for available options.\n");
            return 1;
        }
    }
    if (optind == argc || !*argv[optind]) {
        fprintf(stderr, "lneturl: missing URL\n"
                        "Usage: lneturl [OPTIONS] URL\n"
                        "Example: lneturl http://example.com/\n"
                        "Try 'lneturl --help' for available options.\n");
        return 1;
    }
    if (optind + 1 < argc) {
        fprintf(stderr, "lneturl: unexpected argument '%s' (only one URL allowed)\n", argv[optind + 1]);
        return 1;
    }
    url = argv[optind];
    if (!method) method = body ? "POST" : "GET";
    if (strcmp(method, "GET") && strcmp(method, "POST")) {
        fprintf(stderr, "lneturl: unsupported method '%s' (use GET or POST)\n", method);
        return 1;
    }
    if (!strcmp(method, "GET") && (body || type)) {
        fprintf(stderr, "lneturl: -%c requires POST\n", body ? 'd' : 'H');
        return 1;
    }
    if (!strcmp(method, "POST") && headers) {
        fprintf(stderr, "lneturl: -%c requires GET\n", headers);
        return 1;
    }
    rc = 1;
    size = address = header_size = 0;
    header = NULL;
    if (!strcmp(method, "GET")) {
        if (headers) {
            header = malloc(MAX_HEADERS_SIZE);
            if (!header) return 1;
        }
        get.url = url;
        get.out_buffer = &address;
        get.out_size = &size;
        get.status_code = &status;
        get.max_redirects = redirects;
        get.headers_buf = header;
        get.headers_buf_size = header ? MAX_HEADERS_SIZE : 0;
        get.out_headers_len = &header_size;
        result = leb_syscall1(LEB_SYSCALL_NET_HTTP_GET_ALLOC, (long)&get);
        data = (uint8_t *)address;
    } else {
        data = malloc(MAX_RESPONSE_SIZE);
        if (!data) return 1;
        post.url = url;
        post.content_type = type;
        post.post_body = (const uint8_t *)body;
        post.post_body_len = body ? strlen(body) : 0;
        post.buffer = data;
        post.buffer_size = MAX_RESPONSE_SIZE;
        post.out_size = &size;
        post.status_code = &status;
        result = leb_syscall1(LEB_SYSCALL_NET_HTTP_POST, (long)&post);
        if (size > MAX_RESPONSE_SIZE) result = -1;
    }
    if (verbose && !silent && status) fprintf(stderr, "%s HTTP status %d\n", method, status);
    if (result < 0 || (fail && status >= 400) || (headers && header_size >= MAX_HEADERS_SIZE)) {
        if (!silent) {
            if (headers && header_size >= MAX_HEADERS_SIZE)
                fprintf(stderr, "lneturl: response headers too large\n");
            else if (status)
                fprintf(stderr, "lneturl: %s failed (HTTP %d)\n", method, status);
            else
                fprintf(stderr, "lneturl: %s failed before receiving an HTTP status\n", method);
        }
        goto done;
    }
    file = NULL;
    if (output && strcmp(output, "-")) {
        file = fopen(output, "wb");
        if (!file) {
            if (!silent) perror(output);
            goto done;
        }
    }
    out = file ? file : stdout;
    rc = 0;
    if (header && header_size && fwrite(header, 1, header_size, out) != header_size) rc = 1;
    if (!rc && headers != 'I' && size && fwrite(data, 1, size, out) != size) rc = 1;
    if (fflush(out) || ferror(out)) rc = 1;
    if (file && fclose(file)) rc = 1;
    if (!silent && rc) fprintf(stderr, "lneturl: write failed\n");
    if (!silent && (progress || verbose)) fprintf(stderr, "%lu bytes received\n", (unsigned long)size);
done:
    if (address) munmap(data, size);
    else free(data);
    free(header);
    return rc;
}
