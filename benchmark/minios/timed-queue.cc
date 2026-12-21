/**
 * @file timed-queue.cc
 * @brief Exercise both expiration paths without measuring host timer jitter.
 */

#ifdef MINIOS_NATIVE_POSIX
#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/mqueue.h"
#include "user/include/unistd.h"
#else
#include <errno.h>
#include <fcntl.h>
#include <mqueue.h>
#include <unistd.h>
#endif

namespace {

constinit mqd_t g_queue = -1;

/**
 * @brief Verifies two status changes and a fresh attribute read on the same description.
 */
void FlagsCycle() noexcept {
    mq_attr next{}, previous{}, current{};
    next.mq_flags = O_NONBLOCK;
    if (mq_setattr(g_queue, &next, &previous) || previous.mq_flags || previous.mq_maxmsg != 1 ||
        previous.mq_msgsize != 16 || previous.mq_curmsgs ||
        mq_setattr(g_queue, &previous, &current) || current.mq_flags != O_NONBLOCK ||
        mq_getattr(g_queue, &current) || current.mq_flags || current.mq_maxmsg != 1 ||
        current.mq_msgsize != 16 || current.mq_curmsgs) {
        _exit(112);
    }
}

void RoundTrip() noexcept {
    constexpr timespec expired{};
    char               data[16]{};
    unsigned           priority = 0;
    if (mq_timedreceive(g_queue, data, sizeof(data), &priority, &expired) != -1 ||
        errno != ETIMEDOUT || mq_timedsend(g_queue, "data", 4, 7, &expired) ||
        mq_timedsend(g_queue, "x", 1, 8, &expired) != -1 || errno != ETIMEDOUT ||
        mq_timedreceive(g_queue, data, sizeof(data), &priority, &expired) != 4 || priority != 7 ||
        data[0] != 'd' || data[1] != 'a' || data[2] != 't' || data[3] != 'a') {
        _exit(109);
    }
}
}  // namespace

extern "C" void MeasureTimedQueue(void (*measure)(const char*, void (*)())) noexcept {
    mq_attr attr{};
    attr.mq_maxmsg  = 1;
    attr.mq_msgsize = 16;
    g_queue         = mq_open("/timed-bench", O_CREAT | O_EXCL | O_RDWR, 0600, &attr);
    if (g_queue < 0 || mq_unlink("/timed-bench")) {
        _exit(110);
    }
    measure("mq-flags-cycle", FlagsCycle);
    measure("mq-deadline-cycle", RoundTrip);
    if (mq_close(g_queue)) {
        _exit(111);
    }
}
