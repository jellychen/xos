/**
 * @file qemu-init.c
 * @brief Linux init for qemu-performance.py. Arguments pair each emulator with a test.
 */

#include <stdio.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/wait.h>
#include <unistd.h>

/**
 * @brief Runs each requested emulator and reports the aggregate guest exit status.
 * @param argc Number of boot arguments, including the init program.
 * @param argv Writable boot arguments, each test encoded as emulator/program.
 * @return Number of failed tests if power-off returns.
 */
int main(int argc, char** argv) {
    setbuf(stdout, NULL);
    mount("proc", "/proc", "proc", 0, NULL);

    /*
     * Linux may forward unrecognized kernel options to PID 1. Count only
     * commands with the emulator prefix and wait for each child separately.
     */
    int failed = 0;
    for (int i = 1; i < argc; ++i) {
        if (strncmp(argv[i], "qemu-", 5)) {
            continue;
        }

        /*
         * Split the emulator path from its relative executable name in place.
         */
        char* file = strchr(argv[i], '/');
        if (!file) {
            ++failed;
            continue;
        }
        *file++ = 0;
        printf("RUN %s\n", file);

        /*
         * ARM64 runs directly in the guest. Other targets use their
         * matching user-mode emulator. Both receive the same test mode.
         */
        const pid_t pid = fork();
        if (pid == 0) {
#if defined(XOS_ASM_GUEST_CHECK)
            const char* mode = "--check";
#else
            const char* mode = NULL;
#endif
            if (!strcmp(argv[i], "qemu-aarch64")) {
                execl(file, file, mode, NULL);
            } else {
                execl(argv[i], argv[i], file, mode, NULL);
            }
            perror(file);
            _exit(255);
        }

        /*
         * A signal or failed exec must never look like a passing guest.
         */
        int status = 0;
        if (pid < 0 || waitpid(pid, &status, 0) < 0 || !WIFEXITED(status) ||
            WEXITSTATUS(status) != 0) {
            printf("FAIL %s status=%d\n", file, status);
            ++failed;
        }
    }
    printf("DONE errors=%d\n", failed);
    reboot(RB_POWER_OFF);
    return failed;
}
