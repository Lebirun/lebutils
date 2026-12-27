#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "cu.h"

struct cu_cmd {
    const char *name;
    int (*fn)(int, char **);
};

int cu_color_mode(const char *when, int terminal) {
    const char *term;
    const char *no_color;

    if (!when || !strcmp(when, "always")) return 1;
    if (!strcmp(when, "never")) return 0;
    if (strcmp(when, "auto")) return -1;
    term = getenv("TERM");
    no_color = getenv("NO_COLOR");
    return terminal && term && *term && strcmp(term, "dumb") &&
           (!no_color || !*no_color);
}

const char cu_name_lebu[] __attribute__((section(".text.hot.user"))) = "lebu";
const char cu_name_lebu_bin[] __attribute__((section(".text.hot.user"))) = "lebu.bin";
const char cu_option_help[] __attribute__((section(".text.hot.user"))) = "--help";
const char cu_option_help_short[] __attribute__((section(".text.hot.user"))) = "-h";
#ifdef CONFIG_CMD_ECHO
static const char cu_name_echo[] __attribute__((section(".text.hot.user"))) = "echo";
#endif
#ifdef CONFIG_CMD_PWD
static const char cu_name_pwd[] __attribute__((section(".text.hot.user"))) = "pwd";
#endif
#ifdef CONFIG_CMD_LS
static const char cu_name_ls[] __attribute__((section(".text.hot.user"))) = "ls";
#endif
#ifdef CONFIG_CMD_CAT
static const char cu_name_cat[] __attribute__((section(".text.hot.user"))) = "cat";
#endif
#ifdef CONFIG_CMD_FREE
static const char cu_name_free[] __attribute__((section(".text.hot.user"))) = "free";
#endif

static const struct cu_cmd cu_hot_cmds[]
    __attribute__((section(".text.hot.user"))) = {
#ifdef CONFIG_CMD_ECHO
    {cu_name_echo, cmd_echo},
#endif
#ifdef CONFIG_CMD_PWD
    {cu_name_pwd, cmd_pwd},
#endif
#ifdef CONFIG_CMD_LS
    {cu_name_ls, cmd_ls},
#endif
#ifdef CONFIG_CMD_CAT
    {cu_name_cat, cmd_cat},
#endif
#ifdef CONFIG_CMD_FREE
    {cu_name_free, cmd_free},
#endif
    {NULL, NULL}
};

static const struct cu_cmd cu_cmds[] = {
#ifdef CONFIG_CMD_TOUCH
    {"touch", cmd_touch},
#endif
#ifdef CONFIG_CMD_MKDIR
    {"mkdir", cmd_mkdir},
#endif
#ifdef CONFIG_CMD_RM
    {"rm", cmd_rm},
#endif
#ifdef CONFIG_CMD_WRITE
    {"write", cmd_write},
#endif
#ifdef CONFIG_CMD_TICKS
    {"ticks", cmd_ticks},
#endif
#ifdef CONFIG_CMD_CRES
    {"cres", cmd_cres},
#endif
#ifdef CONFIG_CMD_DF
    {"df", cmd_df},
#endif
#ifdef CONFIG_CMD_UNAME
    {"uname", cmd_uname},
#endif
#ifdef CONFIG_CMD_DATE
    {"date", cmd_date},
#endif
#ifdef CONFIG_CMD_LNETURL
    {"lneturl", cmd_lneturl},
#endif
#ifdef CONFIG_CMD_DHCP
    {"dhcp", cmd_dhcp},
#endif
#ifdef CONFIG_CMD_DNS
    {"dns", cmd_dns},
#endif
#ifdef CONFIG_CMD_LEBPKG
    {"lebpkg", cmd_lebpkg},
#endif
#ifdef CONFIG_CMD_SYSCALL
    {"syscall", cmd_syscall},
#endif
#ifdef CONFIG_CMD_MOUNT
    {"mount", cmd_mount},
#endif
#ifdef CONFIG_CMD_UMOUNT
    {"umount", cmd_umount},
#endif
#ifdef CONFIG_CMD_PANIC
    {"panic", cmd_panic},
#endif
#ifdef CONFIG_CMD_LTXTEDIT
    {"ltxtedit", cmd_ltxtedit},
#endif
#ifdef CONFIG_CMD_LDISKUTIL
    {"ldiskutil", cmd_ldiskutil},
#endif
#ifdef CONFIG_CMD_LFORMAT_EXT4
    {"lformat.ext4", cmd_lformat_ext4},
#endif
#ifdef CONFIG_CMD_LFORMAT_FAT
    {"lformat.fat", cmd_lformat_fat},
#endif
#ifdef CONFIG_CMD_LFORMAT_EXFAT
    {"lformat.exfat", cmd_lformat_exfat},
#endif
#ifdef CONFIG_CMD_PASSWD
    {"passwd", cmd_passwd},
#endif
#ifdef CONFIG_CMD_USERADD
    {"useradd", cmd_useradd},
#endif
#ifdef CONFIG_CMD_USERDEL
    {"userdel", cmd_userdel},
#endif
#ifdef CONFIG_CMD_CHMOD
    {"chmod", cmd_chmod},
#endif
#ifdef CONFIG_CMD_CHOWN
    {"chown", cmd_chown},
#endif
#ifdef CONFIG_CMD_INSMOD
    {"insmod", cmd_insmod},
#endif
#ifdef CONFIG_CMD_RMMOD
    {"rmmod", cmd_rmmod},
#endif
#ifdef CONFIG_CMD_LSMOD
    {"lsmod", cmd_lsmod},
#endif
#ifdef CONFIG_CMD_MODINFO
    {"modinfo", cmd_modinfo},
#endif
#ifdef CONFIG_CMD_MODPROBE
    {"modprobe", cmd_modprobe},
#endif
#ifdef CONFIG_CMD_CP
    {"cp", cmd_cp},
#endif
#ifdef CONFIG_CMD_MV
    {"mv", cmd_mv},
#endif
#ifdef CONFIG_CMD_HEAD
    {"head", cmd_head},
#endif
#ifdef CONFIG_CMD_TAIL
    {"tail", cmd_tail},
#endif
#ifdef CONFIG_CMD_GREP
    {"grep", cmd_grep},
#endif
#ifdef CONFIG_CMD_CLEAR
    {"clear", cmd_clear},
#endif
#ifdef CONFIG_CMD_HOSTNAME
    {"hostname", cmd_hostname},
#endif
#ifdef CONFIG_CMD_WHOAMI
    {"whoami", cmd_whoami},
#endif
#ifdef CONFIG_CMD_HEXDUMP
    {"hexdump", cmd_hexdump},
#endif
#ifdef CONFIG_CMD_PS
    {"ps", cmd_ps},
#endif
#ifdef CONFIG_CMD_KILL
    {"kill", cmd_kill},
#endif
#ifdef CONFIG_CMD_DMESG
    {"dmesg", cmd_dmesg},
#endif
#ifdef CONFIG_CMD_FILE
    {"file", cmd_file},
#endif
#ifdef CONFIG_CMD_LESS
    {"less", cmd_less},
#endif
#ifdef CONFIG_CMD_DIFF
    {"diff", cmd_diff},
#endif
#ifdef CONFIG_CMD_TRUNCATE
    {"truncate", cmd_truncate},
#endif
#ifdef CONFIG_CMD_SUDO
    {"sudo", cmd_sudo},
#endif
#ifdef CONFIG_CMD_PING
    {"ping", cmd_ping},
#endif
#ifdef CONFIG_CMD_LN
    {"ln", cmd_ln},
#endif
#ifdef CONFIG_CMD_FIND
    {"find", cmd_find},
#endif
#ifdef CONFIG_CMD_IP
    {"ip", cmd_ip},
#endif
#ifdef CONFIG_CMD_SORT
    {"sort", cmd_sort},
#endif
#ifdef CONFIG_CMD_TR
    {"tr", cmd_tr},
#endif
#ifdef CONFIG_CMD_WC
    {"wc", cmd_wc},
#endif
#ifdef CONFIG_CMD_TEE
    {"tee", cmd_tee},
#endif
#ifdef CONFIG_CMD_CHROOT
    {"chroot", cmd_chroot},
#endif
#ifdef CONFIG_CMD_UPTIME
    {"uptime", cmd_uptime},
#endif
#ifdef CONFIG_CMD_SU
    {"su", cmd_su},
#endif
    {NULL, NULL}
};

#define CU_HOT_CMD_COUNT (sizeof(cu_hot_cmds) / sizeof(cu_hot_cmds[0]) - 1)
#define CU_CMD_COUNT (sizeof(cu_cmds) / sizeof(cu_cmds[0]) - 1)

static const struct cu_cmd *cu_find(const char *name) {
    unsigned int i;

    for (i = 0; i < CU_HOT_CMD_COUNT; i++) {
        if (strcmp(cu_hot_cmds[i].name, name) == 0) {
            return &cu_hot_cmds[i];
        }
    }
    for (i = 0; i < CU_CMD_COUNT; i++) {
        if (cu_cmds[i].name && strcmp(cu_cmds[i].name, name) == 0) {
            return &cu_cmds[i];
        }
    }
    return 0;
}

void cu_print_commands(void) {
    const char *name;
    size_t i, width, length;

    width = 0;
    for (i = 0; i < CU_HOT_CMD_COUNT + CU_CMD_COUNT; i++) {
        name = i < CU_HOT_CMD_COUNT ? cu_hot_cmds[i].name : cu_cmds[i - CU_HOT_CMD_COUNT].name;
        if (!name) continue;
        length = strlen(name);
        if (width && width + length + 2 > 78) {
            putchar('\n');
            width = 0;
        }
        printf("  %s", name);
        width += length + 2;
    }
    if (!width) puts("(no commands enabled)");
    else putchar('\n');
}

int cu_dispatch_as(const char *applet, int argc, char **argv) {
    const struct cu_cmd *cmd;

    if (!applet || !*applet) return 1;
    cmd = cu_find(applet);
    if (!cmd) {
        fprintf(stderr, "%s: unknown command\n", applet);
        return 127;
    }
    return cmd->fn(argc, argv);
}

int cu_dispatch(int argc, char **argv) {
    const char *applet;

    applet = cu_basename((argc > 0 && argv) ? argv[0] : "");
    if (!applet || !*applet) return 1;
    return cu_dispatch_as(applet, argc, argv);
}
