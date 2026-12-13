/**
 * @file timespec.h
 * @brief Native POSIX timestamp and seconds type.
 */

#ifndef MINIOS_USER_INCLUDE_TIMESPEC_H
#define MINIOS_USER_INCLUDE_TIMESPEC_H

typedef long time_t;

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

#endif
