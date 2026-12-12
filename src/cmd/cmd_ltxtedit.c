#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <termios.h>
#include <poll.h>
#include "cu.h"

#include <errno.h>
#include <limits.h>
#define LTXT_MAX_CMD      256
#define LTXT_GUTTER_WIDTH 6

#define LTXT_KEY_CTRL(k) ((k) & 0x1F)

enum ltxt_mode {
    MODE_EDIT,
    MODE_SEARCH,
    MODE_REPLACE,
    MODE_REPLACE_WITH,
    MODE_GOTO,
    MODE_COMMAND,
    MODE_SAVE_AS
};

struct ltxt_line {
    char *data;
    int len;
    int cap;
};

struct ltxt_buf {
    struct ltxt_line *lines;
    int num_lines;
    int cx;
    int cy;
    int scroll_y;
    int scroll_x;
    int modified;
    char filename[256];
    int capacity;
};

struct ltxt_state {
    struct ltxt_buf *tabs;
    int num_tabs;
    int cur_tab;
    int screen_rows;
    int screen_cols;
    int running;
    enum ltxt_mode mode;
    char prompt_buf[LTXT_MAX_CMD];
    int prompt_len;
    char search_buf[LTXT_MAX_CMD];
    int search_len;
    int quit_count;
    char replace_buf[LTXT_MAX_CMD];
    int replace_len;
    int readonly;
    char msg[128];
    int msg_len;
};

static struct ltxt_state E;

static struct termios orig_termios;
static int raw_mode_on = 0;

static void ltxt_write(const char *s, int len) {
    ssize_t n;

    while (len > 0) {
        n = write(STDOUT_FILENO, s, len);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        s += n;
        len -= n;
    }
}

static void ltxt_puts(const char *s) {
    ltxt_write(s, strlen(s));
}

static int ltxt_enable_raw(void) {
    struct termios raw;

    if (tcgetattr(STDIN_FILENO, &orig_termios)) return -1;
    raw = orig_termios;
    raw.c_iflag &= ~(IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR | IGNCR | ICRNL | IXON);
    raw.c_oflag &= ~(OPOST);
    raw.c_lflag &= ~(ECHO | ECHONL | ICANON | ISIG | IEXTEN);
    raw.c_cc[VMIN] = 1;
    raw.c_cc[VTIME] = 0;
    if (tcsetattr(STDIN_FILENO, 0, &raw)) return -1;
    raw_mode_on = 1;
    return 0;
}

static void ltxt_disable_raw(void) {
    if (raw_mode_on) {
        tcsetattr(STDIN_FILENO, 0, &orig_termios);
        raw_mode_on = 0;
    }
}

static int ltxt_read_sequence(char *c) {
    struct pollfd input = {STDIN_FILENO, POLLIN, 0};

    return poll(&input, 1, 100) > 0 && read(STDIN_FILENO, c, 1) == 1;
}

static int ltxt_read_key(void) {
    char c;
    int n;
    char seq[4];

    do n = read(STDIN_FILENO, &c, 1); while (n < 0 && errno == EINTR);
    if (n <= 0) return -1;

    if (c == '\x1b') {
        if (!ltxt_read_sequence(&seq[0])) return '\x1b';
        if (!ltxt_read_sequence(&seq[1])) return '\x1b';
        if (seq[0] == '[') {
            if (seq[1] >= '0' && seq[1] <= '9') {
                if (!ltxt_read_sequence(&seq[2])) return '\x1b';
                if (seq[2] == '~') {
                    switch (seq[1]) {
                    case '1': return 1000;
                    case '3': return 1003;
                    case '4': return 1004;
                    case '5': return 1005;
                    case '6': return 1006;
                    case '7': return 1000;
                    case '8': return 1004;
                    }
                }
            } else {
                switch (seq[1]) {
                case 'A': return 1100;
                case 'B': return 1101;
                case 'C': return 1102;
                case 'D': return 1103;
                case 'H': return 1000;
                case 'F': return 1004;
                }
            }
        }
        return '\x1b';
    }
    return (unsigned char)c;
}

static void ltxt_get_screen_size(void) {
    int r;

    r = fb_getinfo(NULL, NULL, NULL, NULL, (unsigned int *)&E.screen_rows,
                   NULL, NULL, (unsigned int *)&E.screen_cols);
    if (r < 0 || E.screen_rows <= 0 || E.screen_cols <= 0) {
        E.screen_rows = 24;
        E.screen_cols = 80;
    }
}

static void ltxt_message(const char *msg) {
    snprintf(E.msg, sizeof(E.msg), "%s", msg);
    E.msg_len = strlen(E.msg);
}

static int ltxt_line_ensure(struct ltxt_line *l, size_t need) {
    size_t cap;
    char *data;

    if (need <= (size_t)l->cap) return 0;
    cap = (size_t)l->cap * 2;
    if (cap < need || cap > INT_MAX) cap = need;
    data = cap <= INT_MAX ? realloc(l->data, cap) : NULL;
    if (!data) {
        ltxt_message("Cannot grow line");
        return -1;
    }
    l->data = data;
    l->cap = cap;
    return 0;
}

static int ltxt_line_insert(struct ltxt_line *l, int pos, char c) {
    int i;

    if (pos < 0) pos = 0;
    if (pos > l->len) pos = l->len;
    if (ltxt_line_ensure(l, (size_t)l->len + 2)) return -1;
    for (i = l->len; i > pos; i--)
        l->data[i] = l->data[i - 1];
    l->data[pos] = c;
    l->len++;
    l->data[l->len] = '\0';
    return 0;
}

static void ltxt_line_delete(struct ltxt_line *l, int pos) {
    int i;

    if (pos < 0 || pos >= l->len) return;
    for (i = pos; i < l->len - 1; i++)
        l->data[i] = l->data[i + 1];
    l->len--;
    l->data[l->len] = '\0';
}

static void ltxt_buf_free(struct ltxt_buf *b) {
    int i;

    for (i = 0; i < b->num_lines; i++)
        free(b->lines[i].data);
    free(b->lines);
}

static int ltxt_buf_insert_line(struct ltxt_buf *b, int at, const char *data, size_t len) {
    struct ltxt_line *lines;
    int cap;
    char *copy;

    if (len >= INT_MAX) return -1;
    if (b->num_lines == b->capacity) {
        if (b->capacity > INT_MAX / 2) return -1;
        cap = b->capacity ? b->capacity * 2 : 16;
        lines = realloc(b->lines, sizeof(*lines) * cap);
        if (!lines) return -1;
        b->lines = lines;
        b->capacity = cap;
    }
    copy = malloc(len + 1);
    if (!copy) return -1;
    memcpy(copy, data, len);
    copy[len] = '\0';
    memmove(b->lines + at + 1, b->lines + at, (b->num_lines - at) * sizeof(*lines));
    b->lines[at].data = copy;
    b->lines[at].len = len;
    b->lines[at].cap = len + 1;
    b->num_lines++;
    return 0;
}

static void ltxt_buf_delete_line(struct ltxt_buf *b, int at) {
    int i;

    if (at < 0 || at >= b->num_lines) return;
    if (b->num_lines <= 1) return;
    free(b->lines[at].data);
    for (i = at; i < b->num_lines - 1; i++)
        b->lines[i] = b->lines[i + 1];
    b->num_lines--;
}

static int ltxt_new_tab(const char *path) {
    struct ltxt_buf *tabs, *b;
    FILE *fp;
    char *line;
    size_t cap;
    ssize_t n;
    int newline, failed;

    if (path && (!*path || strlen(path) >= sizeof(b->filename))) return -1;
    tabs = realloc(E.tabs, (E.num_tabs + 1) * sizeof(*tabs));
    if (!tabs) return -1;
    E.tabs = tabs;
    b = &tabs[E.num_tabs];
    memset(b, 0, sizeof(*b));
    newline = 1;
    if (path) {
        strcpy(b->filename, path);
        fp = fopen(path, "r");
        if (!fp && (errno != ENOENT || E.readonly)) return -1;
        if (fp) {
            line = NULL;
            cap = 0;
            while ((n = getline(&line, &cap, fp)) >= 0) {
                newline = n && line[n - 1] == '\n';
                if (ltxt_buf_insert_line(b, b->num_lines, line, n - newline)) break;
            }
            free(line);
            failed = n >= 0 || !feof(fp) || ferror(fp);
            if (fclose(fp) || failed) goto fail;
        }
    }
    if (newline && ltxt_buf_insert_line(b, b->num_lines, "", 0)) goto fail;
    E.cur_tab = E.num_tabs++;
    return 0;
fail:
    ltxt_buf_free(b);
    return -1;
}

static int ltxt_buf_save(struct ltxt_buf *b, const char *path) {
    FILE *fp;
    int i;
    size_t len;

    if (!path) path = b->filename;
    if (E.readonly || !*path || strlen(path) >= sizeof(b->filename)) return -1;
    fp = fopen(path, "w");
    if (!fp) return -1;
    for (i = 0; i < b->num_lines; i++) {
        len = b->lines[i].len;
        if (i && fputc('\n', fp) == EOF) break;
        if (fwrite(b->lines[i].data, 1, len, fp) != len) break;
    }
    if (fclose(fp) || i != b->num_lines) return -1;
    if (path != b->filename) strcpy(b->filename, path);
    b->modified = 0;
    return 0;
}

static int ltxt_unsaved(void) {
    int i;

    for (i = 0; i < E.num_tabs; i++)
        if (E.tabs[i].modified) return 1;
    return 0;
}

static struct ltxt_buf *ltxt_cur_buf(void) {
    return &E.tabs[E.cur_tab];
}

static void ltxt_draw_title_bar(char *abuf, int *alen) {
    int i;
    int tab;
    int used;
    struct ltxt_buf *b;
    const char *name;
    int nlen;
    int tlen;

    memcpy(abuf + *alen, "\x1b[7m", 4);
    *alen += 4;

    memcpy(abuf + *alen, " ltxtedit ", 10);
    *alen += 10;

    used = 10;
    for (tab = E.cur_tab; tab < E.num_tabs; tab++) {
        b = &E.tabs[tab];
        name = b->filename[0] ? b->filename : "[new]";
        nlen = strlen(name);
        if (tab != E.cur_tab && used + (nlen > 20 ? 20 : nlen) + 6 >= E.screen_cols) break;

        if (tab == E.cur_tab) {
            memcpy(abuf + *alen, "\x1b[0m\x1b[7m\x1b[1m", 12);
            *alen += 12;
        } else {
            memcpy(abuf + *alen, "\x1b[0m\x1b[7m", 8);
            *alen += 8;
        }

        abuf[(*alen)++] = ' ';
        if (nlen > 20) {
            memcpy(abuf + *alen, name + nlen - 20, 20);
            *alen += 20;
            tlen = 20;
        } else {
            memcpy(abuf + *alen, name, nlen);
            *alen += nlen;
            tlen = nlen;
        }
        if (b->modified) {
            memcpy(abuf + *alen, " [+]", 4);
            *alen += 4;
            tlen += 4;
        }
        abuf[(*alen)++] = ' ';
        used += tlen + 2;
    }

    memcpy(abuf + *alen, "\x1b[0m\x1b[7m", 8);
    *alen += 8;

    for (i = used; i < E.screen_cols - 1; i++)
        abuf[(*alen)++] = ' ';

    memcpy(abuf + *alen, "\x1b[0m", 4);
    *alen += 4;
}

static void ltxt_draw_status_bar(char *abuf, int *alen) {
    struct ltxt_buf *b;
    char left[128];
    char right[64];
    int llen;
    int rlen;
    int pad;
    int i;

    b = ltxt_cur_buf();

    if (b->filename[0])
        llen = snprintf(left, sizeof(left), " %s%s",
                        b->filename, b->modified ? " [modified]" : "");
    else
        llen = snprintf(left, sizeof(left), "[new file]%s",
                        b->modified ? " [modified]" : "");

    rlen = snprintf(right, sizeof(right), "Ln %d, Col %d  %d lines ",
                    b->cy + 1, b->cx + 1, b->num_lines);

    memcpy(abuf + *alen, "\x1b[7m", 4);
    *alen += 4;

    if (llen >= (int)sizeof(left)) llen = sizeof(left) - 1;
    if (llen > E.screen_cols - 1 - rlen)
        llen = E.screen_cols - 1 - rlen;
    if (llen < 0) llen = 0;
    memcpy(abuf + *alen, left, llen);
    *alen += llen;

    pad = E.screen_cols - 1 - llen - rlen;
    if (pad < 0) pad = 0;
    for (i = 0; i < pad; i++)
        abuf[(*alen)++] = ' ';

    memcpy(abuf + *alen, right, rlen);
    *alen += rlen;

    memcpy(abuf + *alen, "\x1b[0m", 4);
    *alen += 4;
}

static void ltxt_draw_prompt_bar(char *abuf, int *alen) {
    const char *label;
    int llen;
    int plen;
    int i;
    int pad;

    switch (E.mode) {
    case MODE_SEARCH:       label = "Search: "; break;
    case MODE_REPLACE:      label = "Replace: "; break;
    case MODE_REPLACE_WITH: label = "Replace with: "; break;
    case MODE_GOTO:         label = "Goto line: "; break;
    case MODE_COMMAND:      label = "Command: "; break;
    case MODE_SAVE_AS:      label = "Save as: "; break;
    default:
        if (E.msg_len > 0)
            label = E.msg;
        else if (E.quit_count > 0)
            label = "Unsaved changes! Press Ctrl+Q again to quit, or Ctrl+S to save.";
        else
            label = "^S Save  ^Q Quit  ^F Find  ^R Replace  ^G Goto  ^P Command  ^T New tab  ^W Close tab";
        break;
    }

    llen = strlen(label);
    if (llen >= E.screen_cols) llen = E.screen_cols - 1;
    memcpy(abuf + *alen, "\x1b[7m", 4);
    *alen += 4;

    memcpy(abuf + *alen, label, llen);
    *alen += llen;

    if (E.mode != MODE_EDIT) {
        plen = E.prompt_len;
        if (plen > E.screen_cols - 1 - llen - 1) plen = E.screen_cols - 1 - llen - 1;
        if (plen < 0) plen = 0;
        memcpy(abuf + *alen, E.prompt_buf, plen);
        *alen += plen;
        pad = E.screen_cols - 1 - llen - plen;
    } else {
        pad = E.screen_cols - 1 - llen;
    }

    if (pad < 0) pad = 0;
    for (i = 0; i < pad; i++)
        abuf[(*alen)++] = ' ';

    memcpy(abuf + *alen, "\x1b[0m", 4);
    *alen += 4;
}

static void ltxt_draw(void) {
    struct ltxt_buf *b;
    char *abuf;
    int alen;
    int y;
    int text_rows;
    int file_row;
    int vis_cols;
    int gutter;
    char posbuf[32];
    int poslen;
    int line_x_start;
    int line_len;
    int draw_len;
    char gstr[16];
    int gn;
    int scr_cx;
    int scr_cy;
    char pos[32];
    int pn;

    ltxt_get_screen_size();

    b = ltxt_cur_buf();
    text_rows = E.screen_rows - 3;
    if (text_rows < 1) text_rows = 1;
    gutter = LTXT_GUTTER_WIDTH;
    vis_cols = E.screen_cols - gutter;
    if (vis_cols < 1) vis_cols = 1;

    if ((size_t)E.screen_rows * ((size_t)E.screen_cols + 64) > INT_MAX - 4096) return;
    abuf = malloc(E.screen_rows * (E.screen_cols + 64) + 4096);
    if (!abuf) return;
    alen = 0;

    memcpy(abuf + alen, "\x1b[?25l\x1b[1;1H", 12);
    alen += 12;

    ltxt_draw_title_bar(abuf, &alen);

    for (y = 0; y < text_rows; y++) {
        poslen = snprintf(posbuf, sizeof(posbuf), "\x1b[%d;1H", y + 2);
        memcpy(abuf + alen, posbuf, poslen);
        alen += poslen;

        memcpy(abuf + alen, "\x1b[0m", 4);
        alen += 4;

        file_row = b->scroll_y + y;

        if (file_row < b->num_lines) {
            gn = snprintf(gstr, sizeof(gstr), "%*d ", gutter - 1, file_row + 1);

            if (file_row == b->cy) {
                memcpy(abuf + alen, "\x1b[33m", 5);
                alen += 5;
            } else {
                memcpy(abuf + alen, "\x1b[90m", 5);
                alen += 5;
            }

            memcpy(abuf + alen, gstr, gn);
            alen += gn;

            memcpy(abuf + alen, "\x1b[0m", 4);
            alen += 4;

            line_x_start = b->scroll_x;
            line_len = b->lines[file_row].len;
            if (line_x_start > line_len) line_x_start = line_len;
            draw_len = line_len - line_x_start;
            if (draw_len > vis_cols) draw_len = vis_cols;
            if (draw_len < 0) draw_len = 0;

            if (draw_len > 0)
                memcpy(abuf + alen, b->lines[file_row].data + line_x_start, draw_len);
            alen += draw_len;
        }

        memcpy(abuf + alen, "\x1b[K", 3);
        alen += 3;
    }

    poslen = snprintf(posbuf, sizeof(posbuf), "\x1b[%d;1H", E.screen_rows - 1);
    memcpy(abuf + alen, posbuf, poslen);
    alen += poslen;
    ltxt_draw_status_bar(abuf, &alen);

    poslen = snprintf(posbuf, sizeof(posbuf), "\x1b[%d;1H", E.screen_rows);
    memcpy(abuf + alen, posbuf, poslen);
    alen += poslen;
    ltxt_draw_prompt_bar(abuf, &alen);

    {
        scr_cy = b->cy - b->scroll_y + 2;
        scr_cx = b->cx - b->scroll_x + gutter + 1;
        pn = snprintf(pos, sizeof(pos), "\x1b[%d;%dH", scr_cy, scr_cx);
        memcpy(abuf + alen, pos, pn);
        alen += pn;
    }

    memcpy(abuf + alen, "\x1b[?25h", 6);
    alen += 6;

    ltxt_write(abuf, alen);
    free(abuf);
}

static void ltxt_scroll(void) {
    struct ltxt_buf *b;
    int text_rows;
    int vis_cols;

    b = ltxt_cur_buf();
    text_rows = E.screen_rows - 3;
    vis_cols = E.screen_cols - LTXT_GUTTER_WIDTH;
    if (text_rows < 1) text_rows = 1;
    if (vis_cols < 1) vis_cols = 1;

    if (b->cy < b->scroll_y) b->scroll_y = b->cy;
    if (b->cy >= b->scroll_y + text_rows) b->scroll_y = b->cy - text_rows + 1;
    if (b->cx < b->scroll_x) b->scroll_x = b->cx;
    if (b->cx >= b->scroll_x + vis_cols) b->scroll_x = b->cx - vis_cols + 1;
}

static void ltxt_clamp_cursor(void) {
    struct ltxt_buf *b;

    b = ltxt_cur_buf();
    if (b->cy < 0) b->cy = 0;
    if (b->cy >= b->num_lines) b->cy = b->num_lines - 1;
    if (b->cx < 0) b->cx = 0;
    if (b->cx > b->lines[b->cy].len) b->cx = b->lines[b->cy].len;
}

static void ltxt_insert_char(int c) {
    struct ltxt_buf *b;

    b = ltxt_cur_buf();
    if (ltxt_line_insert(&b->lines[b->cy], b->cx, (char)c)) return;
    b->cx++;
    b->modified = 1;
}

static void ltxt_insert_newline(void) {
    struct ltxt_buf *b;
    int rest_len;

    b = ltxt_cur_buf();
    rest_len = b->lines[b->cy].len - b->cx;
    if (ltxt_buf_insert_line(b, b->cy + 1, b->lines[b->cy].data + b->cx, rest_len)) {
        ltxt_message("Cannot insert line");
        return;
    }
    if (rest_len > 0) {
        b->lines[b->cy].len = b->cx;
        b->lines[b->cy].data[b->cx] = '\0';
    }

    b->cy++;
    b->cx = 0;
    b->modified = 1;
}

static void ltxt_delete_char(void) {
    struct ltxt_buf *b;
    int prev_len;

    b = ltxt_cur_buf();
    if (b->cx > 0) {
        ltxt_line_delete(&b->lines[b->cy], b->cx - 1);
        b->cx--;
        b->modified = 1;
    } else if (b->cy > 0) {
        prev_len = b->lines[b->cy - 1].len;
        if (ltxt_line_ensure(&b->lines[b->cy - 1], (size_t)prev_len + b->lines[b->cy].len + 1)) return;
        memcpy(b->lines[b->cy - 1].data + prev_len,
               b->lines[b->cy].data, b->lines[b->cy].len);
        b->lines[b->cy - 1].len += b->lines[b->cy].len;
        b->lines[b->cy - 1].data[b->lines[b->cy - 1].len] = '\0';
        ltxt_buf_delete_line(b, b->cy);
        b->cy--;
        b->cx = prev_len;
        b->modified = 1;
    }
}

static void ltxt_delete_forward(void) {
    struct ltxt_buf *b;
    int cur_len;

    b = ltxt_cur_buf();
    if (b->cx < b->lines[b->cy].len) {
        ltxt_line_delete(&b->lines[b->cy], b->cx);
        b->modified = 1;
    } else if (b->cy < b->num_lines - 1) {
        cur_len = b->lines[b->cy].len;
        if (ltxt_line_ensure(&b->lines[b->cy], (size_t)cur_len + b->lines[b->cy + 1].len + 1)) return;
        memcpy(b->lines[b->cy].data + cur_len,
               b->lines[b->cy + 1].data, b->lines[b->cy + 1].len);
        b->lines[b->cy].len += b->lines[b->cy + 1].len;
        b->lines[b->cy].data[b->lines[b->cy].len] = '\0';
        ltxt_buf_delete_line(b, b->cy + 1);
        b->modified = 1;
    }
}

static void ltxt_move_cursor(int key) {
    struct ltxt_buf *b;

    b = ltxt_cur_buf();
    switch (key) {
    case 1100:
        if (b->cy > 0) b->cy--;
        break;
    case 1101:
        if (b->cy < b->num_lines - 1) b->cy++;
        break;
    case 1102:
        b->cx++;
        break;
    case 1103:
        if (b->cx > 0) b->cx--;
        break;
    case 1000:
        b->cx = 0;
        break;
    case 1004:
        b->cx = b->lines[b->cy].len;
        break;
    case 1005:
        b->cy -= E.screen_rows - 3;
        if (b->cy < 0) b->cy = 0;
        break;
    case 1006:
        b->cy += E.screen_rows - 3;
        if (b->cy >= b->num_lines) b->cy = b->num_lines - 1;
        break;
    }
    ltxt_clamp_cursor();
}

static void ltxt_do_search(void) {
    struct ltxt_buf *b;
    int i;
    int j;
    int slen;
    int start;
    int end_j;

    b = ltxt_cur_buf();
    slen = E.search_len;
    if (slen <= 0) return;

    for (i = b->cy; i < b->num_lines; i++) {
        start = (i == b->cy) ? b->cx + 1 : 0;
        for (j = start; j <= b->lines[i].len - slen; j++) {
            if (memcmp(b->lines[i].data + j, E.search_buf, slen) == 0) {
                b->cy = i;
                b->cx = j;
                return;
            }
        }
    }

    for (i = 0; i <= b->cy; i++) {
        end_j = (i == b->cy) ? b->cx : b->lines[i].len - slen;
        for (j = 0; j <= end_j; j++) {
            if (j + slen > b->lines[i].len) break;
            if (memcmp(b->lines[i].data + j, E.search_buf, slen) == 0) {
                b->cy = i;
                b->cx = j;
                return;
            }
        }
    }
}

static void ltxt_do_replace_at_cursor(void) {
    struct ltxt_buf *b;
    struct ltxt_line *l;
    int slen;
    int rlen;
    int i;

    b = ltxt_cur_buf();
    slen = E.search_len;
    rlen = E.replace_len;
    if (slen <= 0) return;

    l = &b->lines[b->cy];
    if (b->cx + slen > l->len) return;
    if (memcmp(l->data + b->cx, E.search_buf, slen) != 0) return;

    if (rlen > slen) {
        if (ltxt_line_ensure(l, (size_t)l->len + (rlen - slen) + 1)) return;
        for (i = l->len; i >= b->cx + slen; i--)
            l->data[i + (rlen - slen)] = l->data[i];
    } else if (rlen < slen) {
        for (i = b->cx + rlen; i <= l->len - (slen - rlen); i++)
            l->data[i] = l->data[i + (slen - rlen)];
    }

    memcpy(l->data + b->cx, E.replace_buf, rlen);
    l->len += (rlen - slen);
    l->data[l->len] = '\0';
    b->cx += rlen;
    b->modified = 1;
}

static void ltxt_do_goto(const char *text) {
    struct ltxt_buf *b;
    char *end;
    long line;

    errno = 0;
    line = strtol(text, &end, 10);
    if (errno || *end || line < 1) {
        ltxt_message("Invalid line number");
        return;
    }
    b = ltxt_cur_buf();
    b->cy = (line > b->num_lines ? b->num_lines : line) - 1;
    b->cx = 0;
}

static void ltxt_exec_command(void) {
    struct ltxt_buf *b;

    b = ltxt_cur_buf();
    E.prompt_buf[E.prompt_len] = '\0';

    if (E.readonly && !strncmp(E.prompt_buf, "save", 4)) {
        ltxt_message("Read-only mode");
        return;
    }
    if (strcmp(E.prompt_buf, "quit") == 0) {
        if (ltxt_unsaved()) {
            E.quit_count = 1;
            return;
        }
        E.running = 0;
    } else if (strcmp(E.prompt_buf, "quit!") == 0) {
        E.running = 0;
    } else if (strcmp(E.prompt_buf, "save") == 0) {
        if (ltxt_buf_save(b, NULL) < 0) {
            ltxt_message(E.readonly ? "Read-only mode" : "Could not save file");
        }
    } else if (strcmp(E.prompt_buf, "save-quit") == 0) {
        if (ltxt_buf_save(b, NULL) < 0) {
            ltxt_message(E.readonly ? "Read-only mode" : "Could not save file");
        } else if (ltxt_unsaved()) {
            E.quit_count = 1;
        } else {
            E.running = 0;
        }
    } else if (strncmp(E.prompt_buf, "save ", 5) == 0) {
        if (ltxt_buf_save(b, E.prompt_buf + 5) < 0) {
            ltxt_message(E.readonly ? "Read-only mode" : "Could not save file");
        }
    } else if (strncmp(E.prompt_buf, "open ", 5) == 0) {
        if (ltxt_new_tab(E.prompt_buf + 5)) ltxt_message("Could not open file");
    } else if (strncmp(E.prompt_buf, "goto ", 5) == 0) {
        ltxt_do_goto(E.prompt_buf + 5);
    } else if (strcmp(E.prompt_buf, "help") == 0) {
        strncpy(E.msg, "quit quit! save save-quit save <file> open <file> goto <n> help", sizeof(E.msg) - 1);
        E.msg[sizeof(E.msg) - 1] = '\0';
        E.msg_len = strlen(E.msg);
    }
}

static void ltxt_close_tab(void) {
    int i;

    if (ltxt_cur_buf()->modified) {
        ltxt_message("Save changes before closing this tab");
        return;
    }
    if (E.num_tabs <= 1) {
        E.running = 0;
        return;
    }
    ltxt_buf_free(&E.tabs[E.cur_tab]);
    for (i = E.cur_tab; i < E.num_tabs - 1; i++)
        E.tabs[i] = E.tabs[i + 1];
    E.num_tabs--;
    if (E.cur_tab >= E.num_tabs) E.cur_tab = E.num_tabs - 1;
}

static void ltxt_process_key(int key) {
    if (E.mode != MODE_EDIT) {
        if (key == '\x1b') {
            E.mode = MODE_EDIT;
            return;
        }
        if (key == '\r' || key == '\n') {
            E.prompt_buf[E.prompt_len] = '\0';
            switch (E.mode) {
            case MODE_SEARCH:
                memcpy(E.search_buf, E.prompt_buf, E.prompt_len + 1);
                E.search_len = E.prompt_len;
                ltxt_do_search();
                break;
            case MODE_REPLACE:
                memcpy(E.search_buf, E.prompt_buf, E.prompt_len + 1);
                E.search_len = E.prompt_len;
                E.mode = MODE_REPLACE_WITH;
                E.prompt_len = 0;
                E.prompt_buf[0] = '\0';
                return;
            case MODE_REPLACE_WITH:
                memcpy(E.replace_buf, E.prompt_buf, E.prompt_len + 1);
                E.replace_len = E.prompt_len;
                ltxt_do_search();
                ltxt_do_replace_at_cursor();
                break;
            case MODE_GOTO:
                ltxt_do_goto(E.prompt_buf);
                break;
            case MODE_COMMAND:
                ltxt_exec_command();
                break;
            case MODE_SAVE_AS:
                if (ltxt_buf_save(ltxt_cur_buf(), E.prompt_buf) < 0) {
                    ltxt_message(E.readonly ? "Read-only mode" : "Could not save file");
                }
                break;
            default:
                break;
            }
            E.mode = MODE_EDIT;
            return;
        }
        if (key == 127 || key == 8) {
            if (E.prompt_len > 0) E.prompt_len--;
            return;
        }
        if (key >= 32 && key < 127) {
            if (E.prompt_len < LTXT_MAX_CMD - 1) {
                E.prompt_buf[E.prompt_len++] = (char)key;
            }
            return;
        }
        return;
    }

    if (key != LTXT_KEY_CTRL('q'))
        E.quit_count = 0;
    E.msg_len = 0;
    if (E.readonly && ((key >= 32 && key <= 127) || key == 8 || key == 1003 ||
        key == '\r' || key == '\n' || key == '\t' || key == LTXT_KEY_CTRL('r'))) {
        ltxt_message("Read-only mode");
        return;
    }

    switch (key) {
    case LTXT_KEY_CTRL('q'):
        if (ltxt_unsaved() && E.quit_count == 0) {
            E.quit_count = 1;
            return;
        }
        E.running = 0;
        break;
    case LTXT_KEY_CTRL('s'):
        if (ltxt_cur_buf()->filename[0] == '\0') {
            E.mode = MODE_SAVE_AS;
            E.prompt_len = 0;
            return;
        }
        if (ltxt_buf_save(ltxt_cur_buf(), NULL) < 0) {
            ltxt_message(E.readonly ? "Read-only mode" : "Could not save file");
        }
        break;
    case LTXT_KEY_CTRL('f'):
        E.mode = MODE_SEARCH;
        E.prompt_len = 0;
        break;
    case LTXT_KEY_CTRL('r'):
        E.mode = MODE_REPLACE;
        E.prompt_len = 0;
        break;
    case LTXT_KEY_CTRL('g'):
        E.mode = MODE_GOTO;
        E.prompt_len = 0;
        break;
    case LTXT_KEY_CTRL('p'):
        E.mode = MODE_COMMAND;
        E.prompt_len = 0;
        break;
    case LTXT_KEY_CTRL('t'):
        if (ltxt_new_tab(NULL)) ltxt_message("Cannot create tab");
        break;
    case LTXT_KEY_CTRL('w'):
        ltxt_close_tab();
        break;
    case LTXT_KEY_CTRL('n'):
        if (E.cur_tab < E.num_tabs - 1) {
            E.cur_tab++;
        }
        break;
    case LTXT_KEY_CTRL('b'):
        if (E.cur_tab > 0) {
            E.cur_tab--;
        }
        break;
    case '\r':
    case '\n':
        ltxt_insert_newline();
        break;
    case 127:
    case 8:
        ltxt_delete_char();
        break;
    case 1003:
        ltxt_delete_forward();
        break;
    case '\t':
        ltxt_insert_char(' ');
        ltxt_insert_char(' ');
        ltxt_insert_char(' ');
        ltxt_insert_char(' ');
        break;
    case 1100:
    case 1101:
    case 1102:
    case 1103:
    case 1000:
    case 1004:
    case 1005:
    case 1006:
        ltxt_move_cursor(key);
        break;
    default:
        if (key >= 32 && key < 127)
            ltxt_insert_char(key);
        break;
    }
}

int cmd_ltxtedit(int argc, char **argv) {
    int i, key, rc;
    long line;
    char *end;

    memset(&E, 0, sizeof(E));
    line = 1;
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--")) {
            i++;
            break;
        }
        if (!strcmp(argv[i], "-R") || !strcmp(argv[i], "--read-only")) E.readonly = 1;
        else if (argv[i][0] == '+') {
            errno = 0;
            line = strtol(argv[i] + 1, &end, 10);
            if (errno || *end || line < 1) {
                fprintf(stderr, "ltxtedit: invalid line '%s'\n", argv[i]);
                return 1;
            }
        } else if (argv[i][0] == '-') {
            if (strcmp(argv[i], "-h") && strcmp(argv[i], "--help")) {
                fprintf(stderr, "ltxtedit: unknown option '%s'\nTry 'ltxtedit --help' for usage.\n", argv[i]);
                return 1;
            }
            puts("Usage: ltxtedit [OPTIONS] [+LINE] [--] [FILE]...\n"
                 "Edit text files in tabs.\n\n"
                 "  -R, --read-only  Open files for viewing\n"
                 "  +LINE            Start at the given line, counting from 1\n"
                 "  --               Treat remaining arguments as filenames\n"
                 "  -h, --help       Show this help\n\n"
                 "  Ctrl+S    Save the current file\n"
                 "  Ctrl+Q    Quit\n"
                 "  Ctrl+N/B  Switch tabs\n"
                 "  Ctrl+P    Open the command menu");
            return 0;
        } else break;
    }
    rc = 1;
    do {
        if (ltxt_new_tab(argv[i])) {
            fprintf(stderr, "ltxtedit: cannot open %s\n", argv[i] ? argv[i] : "new tab");
            goto done;
        }
    } while (++i < argc);
    E.cur_tab = 0;
    E.tabs[0].cy = (line > E.tabs[0].num_lines ? E.tabs[0].num_lines : line) - 1;
    ltxt_get_screen_size();
    if (ltxt_enable_raw()) {
        perror("ltxtedit");
        goto done;
    }
    ltxt_puts("\x1b[?1049h\x1b[r\x1b[2J\x1b[H");
    E.running = 1;
    while (E.running) {
        ltxt_scroll();
        ltxt_draw();
        key = ltxt_read_key();
        if (key < 0) break;
        ltxt_process_key(key);
    }
    ltxt_puts("\x1b[?1049l\x1b[2J\x1b[H");
    ltxt_disable_raw();
    rc = E.running;
done:
    for (i = 0; i < E.num_tabs; i++) ltxt_buf_free(&E.tabs[i]);
    free(E.tabs);
    return rc;
}
