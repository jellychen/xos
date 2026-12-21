/**
 * @file select.cc
 * @brief Shared native descriptor-set timeout conversion.
 */

#include "user/include/sys/select.h"

#include "abi/poll.h"
#include "user/include/errno.h"

static_assert(FD_SETSIZE == XOS::MiniOS::Abi::kSelectSetSize);
static_assert(sizeof(fd_set) == FD_SETSIZE / 8);

/**
 * @brief Converts select's microsecond interval and performs the same descriptor scan as pselect.
 * @param count Highest inspected descriptor plus one.
 * @param readers Optional input readiness bitset.
 * @param writers Optional output readiness bitset.
 * @param exceptions Optional priority event bitset.
 * @param timeout Optional relative interval in microseconds.
 * @return Total ready bits or -1 with errno set.
 */
extern "C" int select(
    int             count,
    fd_set*         readers,
    fd_set*         writers,
    fd_set*         exceptions,
    struct timeval* timeout) noexcept {
    if (timeout == nullptr) {
        return pselect(count, readers, writers, exceptions, nullptr, nullptr);
    }
    if (timeout->tv_sec < 0 || timeout->tv_usec < 0 || timeout->tv_usec >= 1000000) {
        errno = EINVAL;
        return -1;
    }

    const timespec interval{timeout->tv_sec, timeout->tv_usec * 1000};
    return pselect(count, readers, writers, exceptions, &interval, nullptr);
}
