/**
 * @file select.h
 * @brief POSIX descriptor-set multiplexing for native MiniOS programs.
 */

#ifndef MINIOS_USER_SYS_SELECT_H
#define MINIOS_USER_SYS_SELECT_H

#include "user/include/features.h"
#include "user/include/signal.h"
#include "user/include/timeval.h"

#include <stdint.h>

#define FD_SETSIZE 1024

/**
 * @brief Fixed-size native descriptor set using 64-bit words on all native targets.
 */
typedef struct {
    /**
     * @brief Descriptor bitset, indexed first by word and then by bit.
     */
    uint64_t words_[FD_SETSIZE / 64];
} fd_set;

/**
 * @brief Clears a descriptor set.
 * @param set Set to initialize.
 */
static inline void MiniOSFdZero(fd_set* set) {
    for (unsigned word = 0; word < FD_SETSIZE / 64; ++word) {
        set->words_[word] = 0;
    }
}

/**
 * @brief Adds a descriptor to a set.
 * @param fd Descriptor number within FD_SETSIZE.
 * @param set Set to update.
 */
static inline void MiniOSFdSet(unsigned fd, fd_set* set) {
    set->words_[fd / 64] |= UINT64_C(1) << (fd % 64);
}

/**
 * @brief Removes a descriptor from a set.
 * @param fd Descriptor number within FD_SETSIZE.
 * @param set Set to update.
 */
static inline void MiniOSFdClear(unsigned fd, fd_set* set) {
    set->words_[fd / 64] &= ~(UINT64_C(1) << (fd % 64));
}

/**
 * @brief Checks whether a descriptor is present in a set.
 * @param fd Descriptor number within FD_SETSIZE.
 * @param set Set to inspect.
 * @return Nonzero when fd is present.
 */
static inline int MiniOSFdIsSet(unsigned fd, const fd_set* set) {
    return (set->words_[fd / 64] & (UINT64_C(1) << (fd % 64))) != 0;
}

#define FD_ZERO(set) MiniOSFdZero(set)
#define FD_SET(fd, set) MiniOSFdSet((fd), (set))
#define FD_CLR(fd, set) MiniOSFdClear((fd), (set))
#define FD_ISSET(fd, set) MiniOSFdIsSet((fd), (set))

MINIOS_POSIX_BEGIN

/**
 * @brief Waits for descriptor readiness with a relative microsecond timeout.
 * @param count Maximum descriptor number checked plus one.
 * @param readers Optional read interest and result set.
 * @param writers Optional write interest and result set.
 * @param exceptions Optional exceptional-condition interest and result set.
 * @param timeout Optional relative interval.
 * @return Total ready bits, zero on timeout, or -1 with errno set.
 */
int select(int count, fd_set* readers, fd_set* writers, fd_set* exceptions, struct timeval* timeout)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Waits for readiness while atomically installing an optional signal mask.
 * @param count Maximum descriptor number checked plus one.
 * @param readers Optional read interest and result set.
 * @param writers Optional write interest and result set.
 * @param exceptions Optional exceptional-condition interest and result set.
 * @param timeout Optional relative nanosecond interval, preserved by the call.
 * @param mask Optional signal mask installed only during the wait.
 * @return Total ready bits, zero on timeout, or -1 with errno set.
 */
int pselect(
    int                    count,
    fd_set*                readers,
    fd_set*                writers,
    fd_set*                exceptions,
    const struct timespec* timeout,
    const sigset_t*        mask) MINIOS_POSIX_NOEXCEPT;

MINIOS_POSIX_END

#endif
