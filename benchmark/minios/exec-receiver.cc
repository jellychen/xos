/**
 * @file exec-receiver.cc
 * @brief Independently linked target of native exec and spawn tests.
 */

#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/sched.h"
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
    g_private[5099] = 1;
    if (!strcmp(argv[1], "finish")) {
        return fcntl(11, F_GETFD) == FD_CLOFORK ? 46 : 77;
    }
    if (fcntl(11, F_GETFD) != -1 || errno != EBADF) {
        return 78;
    }
    if (!strcmp(argv[1], "spawn")) {
        sched_param priority{};
        char        first = 0;
        if (read(8, &first, 1) != 1 || first != 'd' || sched_getscheduler(0) != SCHED_RR ||
            sched_getparam(0, &priority) || priority.sched_priority != 7) {
            return 74;
        }
    } else if (strcmp(argv[1], "fork")) {
        return 75;
    }
    return write(9, argv[1], 1) == 1 ? 0 : 76;
}
