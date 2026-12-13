/**
 * @file timerfd.h
 * @brief ABI-compatible descriptor timers.
 */

#ifndef MINIOS_USER_SYS_TIMERFD_H
#define MINIOS_USER_SYS_TIMERFD_H
#include "user/include/time.h"
#define TFD_NONBLOCK 0x800
#define TFD_CLOEXEC 0x80000
#define TFD_TIMER_ABSTIME 1
#define TFD_TIMER_CANCEL_ON_SET 2

MINIOS_POSIX_BEGIN
/**
 * @brief Opens a timer on a supported clock.
 */
int timerfd_create(int clock, int flags) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Replaces the current timer and optionally retrieves the previous setting.
 */
int timerfd_settime(int fd, int flags, const struct itimerspec* value, struct itimerspec* previous)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Returns the current interval and relative time remaining.
 */
int timerfd_gettime(int fd, struct itimerspec* value) MINIOS_POSIX_NOEXCEPT;
MINIOS_POSIX_END
#endif
