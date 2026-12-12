#include <unistd.h>

int main(int argc, char **argv) {
    if (argc < 1) return 127;
    argv[0] = "dmesg";
    execv("/bin/lebu", argv);
    return 127;
}
