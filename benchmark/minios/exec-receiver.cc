/**
 * @file exec-receiver.cc
 * @brief Independently linked target of native exec and spawn tests.
 */

#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/sched.h"
#include "user/include/signal.h"
#include "user/include/stdlib.h"
#include "user/include/string.h"
#include "user/include/unistd.h"

namespace {

/*
 * Touch both zero-initialized pages to distinguish this image from the caller.
 */
volatile unsigned char g_private[5100];

}  // namespace

/**
 * @brief Verifies startup vectors, inherited descriptors and initial scheduling.
 * @param argc Number of arguments.
 * @param argv Null-terminated argument pointers.
 * @param envp Null-terminated environment pointers.
 * @return Zero for a child, 46 for the replaced parent, or a diagnostic code.
 */
int UserMain(int argc, char** argv, char** envp) noexcept {
    if (argc != 2 || !argv || !argv[0] || !argv[1] || argv[2] || strcmp(argv[0], "receiver")) {
        return 71;
    }
    if (!envp || envp != environ || !envp[0] || !envp[1] || envp[2] || !getenv("TOKEN") ||
        strcmp(getenv("TOKEN"), "original")) {
        return 72;
    }
    if (g_private[0] || g_private[5099] || fcntl(10, F_GETFD) != -1 || errno != EBADF) {
        return 73;
    }
    sigset_t   actual{};
    sigset_t   expected{};
    const bool overrideMask = !strcmp(argv[1], "mask");
    const int  signal = !strcmp(argv[1], "finish") ? SIGRTMAX : overrideMask ? SIGUSR2 : SIGUSR1;
    if (sigemptyset(&expected) || sigaddset(&expected, signal) ||
        (signal == SIGRTMAX && sigaddset(&expected, SIGRTMIN)) ||
        pthread_sigmask(0, nullptr, &actual) || actual != expected) {
        return 79;
    }
    struct sigaction action{};
    if (sigaction(SIGALRM, nullptr, &action) || action.sa_handler != SIG_DFL ||
        sigaction(SIGPIPE, nullptr, &action) ||
        action.sa_handler != (!strcmp(argv[1], "session") ? SIG_DFL : SIG_IGN)) {
        return 83;
    }
    g_private[5099] = 1;
    if (!strcmp(argv[1], "finish")) {
        siginfo_t info{};
        if (sigwaitinfo(&expected, &info) != SIGRTMIN ||
            sigwaitinfo(&expected, &info) != SIGRTMAX || info.si_value.sival_int != 735 ||
            info.si_code != SI_QUEUE || info.si_pid != getpid()) {
            return 81;
        }
        return fcntl(11, F_GETFD) == FD_CLOFORK ? 46 : 77;
    }
    if (fcntl(11, F_GETFD) != -1 || errno != EBADF) {
        return 78;
    }
    if (overrideMask && (getpgrp() != getpid() || getsid(0) != getsid(getppid()))) {
        return 80;
    }
    const bool session = !strcmp(argv[1], "session");
    if (session && (getpgrp() != getpid() || getsid(0) != getpid())) {
        return 82;
    }
    if (overrideMask || session || !strcmp(argv[1], "spawn")) {
        sched_param priority{};
        char        first = 0;
        if (read(8, &first, 1) != 1 || first != 'd' || sched_getscheduler(0) != SCHED_RR ||
            sched_getparam(0, &priority) || priority.sched_priority != 7) {
            return 74;
        }
    } else if (strcmp(argv[1], "fork") || sigwaitinfo(&expected, nullptr) != SIGUSR1) {
        return 75;
    }
    return write(9, argv[1], 1) == 1 ? 0 : 76;
}
