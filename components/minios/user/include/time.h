/**
 * @file time.h
 * @brief POSIX time types used in filesystem metadata.
 */

#ifndef MINIOS_USER_TIME_H
#define MINIOS_USER_TIME_H

#include "user/include/features.h"

typedef long time_t;
typedef int  clockid_t;

#define CLOCK_REALTIME 0
#define CLOCK_MONOTONIC 1
#define TIMER_ABSTIME 1

/**
 * @brief POSIX seconds and nanoseconds timestamp.
 */
struct timespec {
    /**
     * @brief Whole seconds.
     */
    time_t tv_sec;
    /**
     * @brief Fractional nanoseconds.
     */
    long tv_nsec;
};

MINIOS_POSIX_BEGIN

/**
 * @brief Reads the requested clock.
 * @param clock CLOCK_REALTIME or CLOCK_MONOTONIC.
 * @param time Writable timestamp.
 * @return Zero or -1 with errno set.
 */
int clock_gettime(clockid_t clock, struct timespec* time) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reports the requested clock's time resolution.
 * @param clock CLOCK_REALTIME or CLOCK_MONOTONIC.
 * @param resolution Optional writable timestamp.
 * @return Zero or -1 with errno set.
 */
int clock_getres(clockid_t clock, struct timespec* resolution) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Sleeps for the requested interval.
 * @param request Relative duration.
 * @param remaining Optional interruption result.
 * @return Zero or -1 with errno set.
 */
int nanosleep(const struct timespec* request, struct timespec* remaining) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Sleeps for an interval or to an absolute monotonic deadline.
 * @param clock Clock to use.
 * @param flags Zero for a relative sleep or TIMER_ABSTIME for an absolute monotonic sleep.
 * @param request Duration or deadline.
 * @param remaining Optional relative interruption result.
 * @return Zero or an error number directly.
 */
int clock_nanosleep(
    clockid_t              clock,
    int                    flags,
    const struct timespec* request,
    struct timespec*       remaining) MINIOS_POSIX_NOEXCEPT;

MINIOS_POSIX_END

#endif
