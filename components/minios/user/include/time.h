/**
 * @file time.h
 * @brief POSIX time types used in filesystem metadata.
 */

#ifndef MINIOS_USER_TIME_H
#define MINIOS_USER_TIME_H

#include "user/include/features.h"

#include "user/include/timespec.h"

typedef int clockid_t;

#define CLOCK_REALTIME 0
#define CLOCK_MONOTONIC 1
#define CLOCK_BOOTTIME 7
#define TIMER_ABSTIME 1

/**
 * @brief Repeat interval followed by initial or remaining duration.
 */
struct itimerspec {
    /**
     * @brief Delay between expirations, zero for a single shot.
     */
    struct timespec it_interval;

    /**
     * @brief First expiration time, zero disarms the timer.
     */
    struct timespec it_value;
};

MINIOS_POSIX_BEGIN

#if !defined(MINIOS_CONFIGURED) || MINIOS_MODULE_c_threads
#define TIME_UTC 1

/**
 * @brief Samples calendar time using the requested C time base.
 * @param stamp Writable seconds and nanoseconds.
 * @param base TIME_UTC for the realtime clock.
 * @return The requested time base on success, otherwise zero.
 */
int timespec_get(struct timespec* stamp, int base) MINIOS_POSIX_NOEXCEPT;
#endif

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
 * @brief Sleeps for an interval or to an absolute clock deadline.
 * @param clock Clock to use.
 * @param flags Zero for a relative sleep or TIMER_ABSTIME for an absolute sleep.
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
