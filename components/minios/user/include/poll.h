/**
 * @file poll.h
 * @brief POSIX file descriptor readiness and timeouts.
 */

#ifndef MINIOS_USER_POLL_H
#define MINIOS_USER_POLL_H

#include "user/include/features.h"
#include "user/include/signal.h"
#include "user/include/time.h"

typedef unsigned long nfds_t;

#define POLLIN 0x0001
#define POLLPRI 0x0002
#define POLLOUT 0x0004
#define POLLERR 0x0008
#define POLLHUP 0x0010
#define POLLNVAL 0x0020
#define POLLRDNORM 0x0040
#define POLLRDBAND 0x0080
#define POLLWRNORM 0x0100
#define POLLWRBAND 0x0200
#define POLLRDHUP 0x2000

/**
 * @brief One descriptor and its requested and observed events.
 */
struct pollfd {
    /**
     * @brief User descriptor number, negative to ignore.
     */
    int fd;

    /**
     * @brief Requested events.
     */
    short events;

    /**
     * @brief Returned events.
     */
    short revents;
};

/**
 * @brief Waits for one or more file descriptors, or until the timeout expires.
 * @param descriptors Writable array of pollfd entries.
 * @param count Number of entries, bounded by the current RLIMIT_NOFILE soft limit.
 * @param timeout Milliseconds, zero for a snapshot or a negative value for an indefinite wait.
 * @return Number of ready entries, zero at timeout, or -1 with errno set.
 */
MINIOS_POSIX_EXTERN int poll(struct pollfd* descriptors, nfds_t count, int timeout)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Waits for descriptor events with an optional temporary signal mask.
 * @param descriptors Writable array of pollfd entries.
 * @param count Number of entries, bounded by the current RLIMIT_NOFILE soft limit.
 * @param timeout Optional relative nanosecond interval, preserved by the call.
 * @param mask Optional signal mask installed only during the wait.
 * @return Number of ready entries, zero on timeout, or -1 with errno set.
 */
MINIOS_POSIX_EXTERN int ppoll(
    struct pollfd*         descriptors,
    nfds_t                 count,
    const struct timespec* timeout,
    const sigset_t*        mask) MINIOS_POSIX_NOEXCEPT;

#endif
