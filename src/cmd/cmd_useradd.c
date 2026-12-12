#include <getopt.h>
#include <limits.h>
#include <crypt.h>
#include <pwd.h>
#include <grp.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include "cu.h"

#define PASSWD_FILE  "/etc/passwd"
#define SHADOW_FILE  "/etc/shadow"
#define GROUP_FILE   "/etc/group"
#define MAX_LINE     512
#define MAX_FIELD    256
#define SALT_LEN     16

static int ua_find_next_uid(void)
{
    struct passwd *pw;
    uid_t next;

    next = 1000;
    setpwent();
    while ((pw = getpwent())) {
        if (pw->pw_uid >= next && pw->pw_uid < 60000) next = pw->pw_uid + 1;
    }
    endpwent();
    return next;
}

static int ua_append_file(const char *path, const char *line)
{
    int fd;
    int len;

    fd = open(path, O_WRONLY | O_APPEND);
    if (fd < 0) {
        vfs_create(path, !strcmp(path, SHADOW_FILE) ? 0600 : 0644);
        fd = open(path, O_WRONLY | O_APPEND);
        if (fd < 0) return -1;
    }

    len = strlen(line);
    if (write(fd, line, len) != len) {
        close(fd);
        return -1;
    }
    close(fd);
    return 0;
}

static void ua_generate_salt(char *salt, int len)
{
    static const char charset[] =
        "abcdefghijklmnopqrstuvwxyz"
        "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
        "0123456789./";
    unsigned int ticks;
    unsigned int seed;
    int i;

    ticks = getticks();
    seed = ticks ^ (ticks >> 16) ^ (unsigned int)getpid();

    for (i = 0; i < len; i++) {
        seed = seed * 1103515245 + 12345;
        salt[i] = charset[(seed >> 16) % (sizeof(charset) - 1)];
    }
    salt[len] = '\0';
}

int cmd_useradd(int argc, char **argv)
{
    char *username;
    char *home_dir;
    char *shell;
    char *password;
    int uid;
    int gid;
    int i;
    int custom_uid;
    int custom_gid;
    char passwd_line[MAX_LINE];
    char shadow_line[MAX_LINE];
    char group_line[MAX_LINE];
    char salt[4 + SALT_LEN + 1];
    char home_buf[MAX_FIELD];
    char *hashed;
    int create_home, length, create_group;
    const char *comment;
    char *end;
    long id;
    static const struct option options[] = {
        {"home-dir", required_argument, NULL, 'd'},
        {"shell", required_argument, NULL, 's'},
        {"uid", required_argument, NULL, 'u'},
        {"gid", required_argument, NULL, 'g'},
        {"comment", required_argument, NULL, 'c'},
        {"no-create-home", no_argument, NULL, 'M'},
        {"create-home", no_argument, NULL, 'm'},
        {"help", no_argument, NULL, 'h'},
        {0}
    };

    username = NULL;
    home_dir = NULL;
    shell = "/bin/sh";
    password = NULL;
    custom_uid = -1;
    custom_gid = -1;
    create_home = 1;

    comment = NULL;
    while ((i = getopt_long(argc, argv, "d:s:u:g:c:p:Mmh", options, NULL)) != -1) {
        if (i == 'd') home_dir = optarg;
        else if (i == 's') shell = optarg;
        else if (i == 'c') comment = optarg;
        else if (i == 'p') password = optarg;
        else if (i == 'M' || i == 'm') create_home = i == 'm';
        else if (i == 'u' || i == 'g') {
            id = strtol(optarg, &end, 10);
            if (*optarg < '0' || *optarg > '9' || *end || id < 0 || id > INT_MAX) {
                fprintf(stderr, "useradd: invalid numeric ID\n");
                return 1;
            }
            if (i == 'u') custom_uid = id;
            else custom_gid = id;
        } else if (i == 'h') {
            puts("Usage: useradd [OPTIONS] USER\n"
                 "Create a user account. Omit -p to keep passwords off the command line.\n"
                 "\n"
                 "  -d, --home-dir DIR    Set the home directory (default /home/USER)\n"
                 "  -m, --create-home     Create the home directory (default)\n"
                 "  -M, --no-create-home  Skip home directory creation\n"
                 "  -s, --shell PATH      Set the login shell (default /bin/sh)\n"
                 "  -c, --comment TEXT    Set the account description\n"
                 "  -u, --uid UID         Set the numeric user ID\n"
                 "  -g, --gid GID         Set the primary group ID\n"
                 "  -p PASS               Set the initial password on the command line\n"
                 "  -h, --help            Show this help");
            return 0;
        } else return 1;
    }
    if (argc - optind != 1) {
        fprintf(stderr, "useradd: expected one username\n"
                        "Usage: useradd [OPTIONS] USER\n"
                        "Try 'useradd --help' for more information.\n");
        return 1;
    }
    username = argv[optind];
    if (!comment) comment = username;
    if (!*username || !strcmp(username, ".") || !strcmp(username, "..") ||
        strpbrk(username, ":/\r\n") || strpbrk(comment, ":\r\n") ||
        *shell != '/' || strpbrk(shell, ":\r\n") ||
        (home_dir && (*home_dir != '/' || strpbrk(home_dir, ":\r\n")))) {
        fprintf(stderr, "useradd: invalid account field\n");
        return 1;
    }

    if (getuid() != 0) {
        fprintf(stderr, "useradd: permission denied (must be root)\n");
        return 1;
    }

    if (getpwnam(username)) {
        fprintf(stderr, "useradd: user '%s' already exists\n", username);
        return 1;
    }

    uid = (custom_uid >= 0) ? custom_uid : ua_find_next_uid();
    if (getpwuid(uid)) {
        fprintf(stderr, "useradd: UID %d already in use\n", uid);
        return 1;
    }
    gid = (custom_gid >= 0) ? custom_gid : uid;
    create_group = !getgrgid(gid);
    if (create_group && getgrnam(username)) {
        fprintf(stderr, "useradd: group '%s' already exists with another ID\n", username);
        return 1;
    }
    if (!create_group && custom_gid < 0) {
        fprintf(stderr, "useradd: GID %d already in use, specify -g explicitly\n", gid);
        return 1;
    }

    if (!home_dir) {
        length = snprintf(home_buf, sizeof(home_buf), "/home/%s", username);
        if (length < 0 || length >= (int)sizeof(home_buf)) {
            fprintf(stderr, "useradd: home path too long\n");
            return 1;
        }
        home_dir = home_buf;
    }

    length = snprintf(passwd_line, sizeof(passwd_line),
        "%s:x:%d:%d:%s:%s:%s\n",
        username, uid, gid, comment, home_dir, shell);
    if (length < 0 || length >= (int)sizeof(passwd_line) ||
        strlen(username) >= MAX_FIELD || strlen(home_dir) >= MAX_FIELD) {
        fprintf(stderr, "useradd: account record too long\n");
        return 1;
    }

    if (password) {
        memcpy(salt, "$5$", 3);
        ua_generate_salt(salt + 3, SALT_LEN);
        salt[3 + SALT_LEN] = '$';
        salt[3 + SALT_LEN + 1] = '\0';
        hashed = crypt(password, salt);
        if (!hashed) {
            fprintf(stderr, "useradd: failed to hash password\n");
            return 1;
        }
        snprintf(shadow_line, sizeof(shadow_line),
            "%s:%s:0:0:99999:7:::\n", username, hashed);
    } else {
        snprintf(shadow_line, sizeof(shadow_line),
            "%s:!:0:0:99999:7:::\n", username);
    }

    snprintf(group_line, sizeof(group_line),
        "%s:x:%d:\n", username, gid);

    if (ua_append_file(PASSWD_FILE, passwd_line) < 0) {
        fprintf(stderr, "useradd: failed to update %s\n", PASSWD_FILE);
        return 1;
    }

    if (ua_append_file(SHADOW_FILE, shadow_line) < 0) {
        fprintf(stderr, "useradd: failed to update %s\n", SHADOW_FILE);
        return 1;
    }

    if (create_group && ua_append_file(GROUP_FILE, group_line) < 0) {
        fprintf(stderr, "useradd: warning: failed to update %s\n", GROUP_FILE);
    }

    if (create_home) {
        if (vfs_mkdir(home_dir, 0755) < 0) {
            fprintf(stderr, "useradd: warning: could not create home directory '%s'\n", home_dir);
        } else if (chown(home_dir, uid, gid)) {
            perror(home_dir);
            return 1;
        }
    }

    printf("useradd: user '%s' created (uid=%d, gid=%d)\n", username, uid, gid);
    return 0;
}
