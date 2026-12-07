/**
 * @file time.h
 * @brief POSIX time types used in filesystem metadata.
 */

#ifndef MINIOS_USER_TIME_H
#define MINIOS_USER_TIME_H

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
