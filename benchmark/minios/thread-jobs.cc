/**
 * @file thread-jobs.cc
 * @brief Tests job-control selectors, state reports and child collection.
 */

#include "user/include/errno.h"
#include "user/include/pthread.h"
#include "user/include/signal.h"
#include "user/include/sys/mman.h"
#include "user/include/sys/wait.h"
#include "user/include/unistd.h"

namespace {

/**
 * @brief Checks that an unavailable output never consumes an event and a stop is reported once.
 * @param child Identifier and process group of the stopped child.
 * @param hidden Unwritable destination used for the first attempt.
 */
void Stopped(pid_t child, int* hidden) noexcept {
    int status = 791;
    if (waitpid(child, hidden, WUNTRACED) != -1 || errno != EFAULT ||
        waitpid(-child, &status, WUNTRACED) != child || !WIFSTOPPED(status) ||
        WSTOPSIG(status) != SIGSTOP || WIFSIGNALED(status) || WIFEXITED(status) ||
        waitpid(child, &status, WUNTRACED | WNOHANG) || getpgid(child) != child) {
        _exit(61);
    }
}

/**
 * @brief Forms a group, applies signals by group, then waits for a normal exit.
 */
void Resume() noexcept {
    auto* hidden =
        static_cast<int*>(mmap(nullptr, 4096, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    int ends[2];
    if (hidden == MAP_FAILED || pipe(ends)) {
        _exit(62);
    }
    const auto group   = getpgrp();
    const auto session = getsid(0);
    const auto child   = fork();
    if (!child) {
        char byte = 0;
        if (close(ends[1]) || getpgid(0) != group || getsid(0) != session || setpgid(0, 0) ||
            getpgrp() != getpid() || setsid() != -1 || errno != EPERM || raise(SIGSTOP) ||
            read(ends[0], &byte, 1) != 1 || byte != 'x') {
            _exit(63);
        }
        _exit(23);
    }
    if (child < 0 || close(ends[0])) {
        _exit(64);
    }
    Stopped(child, hidden);
    int status = 0;
    if (waitpid(0, nullptr, WNOHANG) != -1 || errno != ECHILD || kill(-child, 0) ||
        kill(-child, SIGCONT) || waitpid(child, hidden, WCONTINUED) != -1 || errno != EFAULT ||
        waitpid(-1, &status, WCONTINUED) != child || !WIFCONTINUED(status) || WIFSIGNALED(status) ||
        WIFSTOPPED(status) || WIFEXITED(status) || waitpid(child, nullptr, WNOHANG | WCONTINUED) ||
        write(ends[1], "x", 1) != 1 || close(ends[1]) || wait(hidden) != -1 || errno != EFAULT ||
        wait(&status) != child || !WIFEXITED(status) || WEXITSTATUS(status) != 23 ||
        wait(nullptr) != -1 || errno != ECHILD || kill(-child, 0) != -1 || errno != ESRCH ||
        munmap(hidden, 4096)) {
        _exit(65);
    }
}

/**
 * @brief Creates a separate session and verifies group restrictions and forced termination.
 */
void Session() noexcept {
    const auto child = fork();
    if (!child) {
        const auto self = getpid();
        if (setsid() != self || getpgrp() != self || getsid(0) != self || setpgid(0, 0) != -1 ||
            errno != EPERM || raise(SIGSTOP)) {
            _exit(66);
        }
        _exit(67);
    }
    int status = 0;
    if (child < 0 || waitpid(-1, &status, WUNTRACED) != child || !WIFSTOPPED(status) ||
        getsid(child) != child || setpgid(child, 0) != -1 || errno != EPERM ||
        kill(child, SIGKILL) || waitpid(-child, &status, 0) != child || !WIFSIGNALED(status) ||
        WTERMSIG(status) != SIGKILL) {
        _exit(68);
    }
}

/**
 * @brief Delivers one process-group signal to two children and collects both exactly once.
 */
void Broadcast() noexcept {
    pid_t children[2]{};
    for (unsigned i = 0; i < 2; ++i) {
        const auto child = fork();
        if (!child) {
            if (raise(SIGSTOP)) {
                _exit(69);
            }
            _exit(70);
        }
        int status = 0;
        if (child < 0 || waitpid(child, &status, WUNTRACED) != child || !WIFSTOPPED(status)) {
            _exit(71);
        }
        children[i] = child;
        if (setpgid(child, children[0]) || getpgid(child) != children[0]) {
            _exit(72);
        }
    }
    if (kill(-children[0], SIGKILL)) {
        _exit(73);
    }
    int        status = 0;
    const auto first  = waitpid(-children[0], &status, 0);
    if ((first != children[0] && first != children[1]) || !WIFSIGNALED(status) ||
        WTERMSIG(status) != SIGKILL) {
        _exit(74);
    }
    const auto second = waitpid(-children[0], &status, 0);
    if (second != (first == children[0] ? children[1] : children[0]) || !WIFSIGNALED(status) ||
        WTERMSIG(status) != SIGKILL) {
        _exit(75);
    }
}

}  // namespace

/**
 * @brief Validates errors before exercising observable state transitions.
 */
extern "C" [[noreturn]] void _start() noexcept {
    if (getpgrp() <= 0 || getpgid(getpid()) != getpgrp() || getsid(0) <= 0 ||
        setpgid(0, -1) != -1 || errno != EINVAL || getpgid(0x7fffffff) != -1 || errno != ESRCH ||
        waitpid(-1, nullptr, 0x4000) != -1 || errno != EINVAL) {
        _exit(76);
    }
    Resume();
    Session();
    Broadcast();
    _exit(55);
}
