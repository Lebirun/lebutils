#include <ctype.h>
#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cu.h"

struct diff_line {
    char *data;
    size_t len;
};

struct diff_lines {
    struct diff_line *items;
    size_t count;
};

static int ignore_case, ignore_space;

static int equal(struct diff_line a, struct diff_line b) {
    size_t i, j;
    unsigned char x, y;

    if (!ignore_case && !ignore_space)
        return a.len == b.len && !memcmp(a.data, b.data, a.len);
    i = j = 0;
    for (;;) {
        if (ignore_space) {
            while (i < a.len && isspace((unsigned char)a.data[i])) i++;
            while (j < b.len && isspace((unsigned char)b.data[j])) j++;
        }
        if (i == a.len || j == b.len) return i == a.len && j == b.len;
        x = a.data[i++];
        y = b.data[j++];
        if (ignore_case) {
            x = tolower(x);
            y = tolower(y);
        }
        if (x != y) return 0;
    }
}

static int diff_brief(const char *a, const char *b) {
    FILE *left, *right;
    int x, y, rc;

    left = strcmp(a, "-") ? fopen(a, "rb") : stdin;
    if (!left) {
        perror(a);
        return 2;
    }
    right = strcmp(b, "-") ? fopen(b, "rb") : stdin;
    if (!right) {
        perror(b);
        if (left != stdin) fclose(left);
        return 2;
    }
    do {
        x = getc_unlocked(left);
        y = getc_unlocked(right);
    } while (x == y && x != EOF);
    rc = x != y;
    if (ferror(left) || ferror(right)) {
        fprintf(stderr, "diff: read error\n");
        rc = 2;
    }
    if (left != stdin) fclose(left);
    if (right != stdin) fclose(right);
    return rc;
}

static void diff_free_lines(struct diff_lines *lines) {
    size_t i;

    for (i = 0; i < lines->count; i++) free(lines->items[i].data);
    free(lines->items);
}

static int diff_read_lines(const char *path, struct diff_lines *lines) {
    FILE *file;
    char *buf;
    struct diff_line *grown, *line;
    ssize_t n;
    size_t cap, size;
    int rc;

    file = !strcmp(path, "-") ? stdin : fopen(path, "r");
    if (!file) return -1;
    cap = size = 0;
    buf = NULL;
    rc = -1;
    while ((n = getline(&buf, &size, file)) >= 0) {
        if (lines->count == cap) {
            if (cap > SIZE_MAX / 2 / sizeof(*grown)) goto done;
            cap = cap ? cap * 2 : 32;
            grown = realloc(lines->items, cap * sizeof(*grown));
            if (!grown) goto done;
            lines->items = grown;
        }
        line = &lines->items[lines->count];
        line->data = malloc(n);
        if (!line->data) goto done;
        memcpy(line->data, buf, n);
        line->len = n;
        lines->count++;
    }
    if (!ferror(file) && feof(file)) rc = 0;
done:
    free(buf);
    if (file != stdin) fclose(file);
    return rc;
}

static void diff_print_range(size_t first, size_t last)
{
    if (first == last) printf("%zu", first);
    else printf("%zu,%zu", first, last);
}

static void diff_print_line(const char *prefix, struct diff_line line)
{
    fputs(prefix, stdout);
    fwrite(line.data, 1, line.len, stdout);
    if (!line.len || line.data[line.len - 1] != '\n') {
        putchar('\n');
        puts("\\ No newline at end of file");
    }
}

static int diff_compare(struct diff_lines *left, struct diff_lines *right, int brief) {
    size_t *row;
    unsigned char *down;
    size_t first, last, end, columns, cells, diagonal, prev, index;
    size_t i, j, left_start, right_start, removed, added;

    first = 0;
    last = left->count;
    end = right->count;
    while (first < last && first < end && equal(left->items[first], right->items[first])) first++;
    if (first == last && first == end) return 0;
    if (brief) return 1;
    while (last > first && end > first && equal(left->items[last - 1], right->items[end - 1])) {
        last--;
        end--;
    }
    columns = end - first;
    if (columns && last - first > (SIZE_MAX - 7) / columns) goto nomem;
    cells = (last - first) * columns;
    down = calloc(cells / 8 + 1, 1);
    row = calloc(columns + 1, sizeof(*row));
    if (!row || !down) {
        free(row);
        free(down);
        goto nomem;
    }
    for (i = last; i > first; i--) {
        diagonal = 0;
        for (j = columns; j > 0; j--) {
            prev = row[j - 1];
            if (equal(left->items[i - 1], right->items[first + j - 1])) row[j - 1] = diagonal + 1;
            else if (prev >= row[j]) {
                index = (i - first - 1) * columns + j - 1;
                down[index / 8] |= 1u << (index % 8);
            } else row[j - 1] = row[j];
            diagonal = prev;
        }
    }
    free(row);
    i = j = first;
    while (i < last || j < end) {
        if (i < last && j < end && equal(left->items[i], right->items[j])) {
            i++;
            j++;
            continue;
        }
        left_start = i;
        right_start = j;
        while (i < last || j < end) {
            if (i < last && j < end && equal(left->items[i], right->items[j])) break;
            index = (i - first) * columns + j - first;
            if (j == end || (i < last && (down[index / 8] & (1u << (index % 8))))) i++;
            else j++;
        }
        removed = i - left_start;
        added = j - right_start;
        if (removed > 0 && added > 0) {
            diff_print_range(left_start + 1, i);
            putchar('c');
            diff_print_range(right_start + 1, j);
            putchar('\n');
            for (removed = left_start; removed < i; removed++)
                diff_print_line("< ", left->items[removed]);
            puts("---");
            for (added = right_start; added < j; added++)
                diff_print_line("> ", right->items[added]);
        } else if (removed > 0) {
            diff_print_range(left_start + 1, i);
            printf("d%zu\n", right_start);
            for (removed = left_start; removed < i; removed++)
                diff_print_line("< ", left->items[removed]);
        } else {
            printf("%zua", left_start);
            diff_print_range(right_start + 1, j);
            putchar('\n');
            for (added = right_start; added < j; added++)
                diff_print_line("> ", right->items[added]);
        }
    }

    free(down);
    return 1;
nomem:
    fprintf(stderr, "diff: out of memory\n");
    return 2;
}

int cmd_diff(int argc, char **argv) {
    static const struct option options[] = {
        {"brief", no_argument, NULL, 'q'},
        {"report-identical-files", no_argument, NULL, 's'},
        {"ignore-case", no_argument, NULL, 'i'},
        {"ignore-all-space", no_argument, NULL, 'w'},
        {"help", no_argument, NULL, 'h'},
        {0}
    };
    struct diff_lines left = {0}, right = {0};
    const char *a, *b;
    int opt, brief, report, rc;

    brief = report = 0;
    while ((opt = getopt_long(argc, argv, "qsiwh", options, NULL)) != -1) {
        if (opt == 'q') brief = 1;
        else if (opt == 's') report = 1;
        else if (opt == 'i') ignore_case = 1;
        else if (opt == 'w') ignore_space = 1;
        else if (opt == 'h') {
            puts("Usage: diff [OPTIONS] FILE1 FILE2\n"
                 "Compare two files line by line. Use - for standard input.\n"
                 "\n"
                 "  -q, --brief                   Report only whether the files differ\n"
                 "  -s, --report-identical-files  Report when the files are identical\n"
                 "  -i, --ignore-case             Ignore case\n"
                 "  -w, --ignore-all-space        Ignore whitespace\n"
                 "  -h, --help                    Show this help\n"
                 "\n"
                 "Exit status: 0 if equal, 1 if different, 2 on error.");
            return 0;
        } else return 2;
    }
    if (argc - optind != 2) {
        fprintf(stderr, "diff: two operands required\n"
                        "Usage: diff [OPTIONS] FILE1 FILE2\n"
                        "Try 'diff --help' for more information.\n");
        return 2;
    }
    a = argv[optind];
    b = argv[optind + 1];
    rc = 2;
    if (!strcmp(a, "-") && !strcmp(b, "-")) rc = 0;
    else if (brief && !ignore_case && !ignore_space) rc = diff_brief(a, b);
    else if (diff_read_lines(a, &left)) fprintf(stderr, "diff: cannot read '%s'\n", a);
    else if (diff_read_lines(b, &right)) fprintf(stderr, "diff: cannot read '%s'\n", b);
    else rc = diff_compare(&left, &right, brief);
    if (brief && rc == 1) printf("Files %s and %s differ\n", a, b);
    if (report && !rc) printf("Files %s and %s are identical\n", a, b);
    diff_free_lines(&left);
    diff_free_lines(&right);
    return fflush(stdout) || ferror(stdout) ? 2 : rc;
}
