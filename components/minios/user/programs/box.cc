/**
 * @file box.cc
 * @brief Runs a foreground command under a new PID 1 with a private writable root.
 */

#include "user/include/sys/wait.h"
#include "user/program-io.h"

/**
 * @brief Forwards arguments and reports the init process's termination status.
 */
int UserMain(int argc, char** argv, char** envp) noexcept {
    using XOS::MiniOS::User::Print;
    if (argc < 2) {
        static_cast<void>(Print(STDERR_FILENO, "usage: box /bin/PROGRAM [ARG ...]\n"));
        return 2;
    }

    const pid_t pid = minios_container_fork();
    if (!pid) {
        execve(argv[1], argv + 1, envp);
        static_cast<void>(Print(STDERR_FILENO, "box: cannot execute program\n"));
        _exit(127);
    }
    int status;
    if (pid < 0 || waitpid(pid, &status, 0) != pid) {
        static_cast<void>(Print(STDERR_FILENO, "box: launch or wait failed\n"));
        return 125;
    }

    return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}
