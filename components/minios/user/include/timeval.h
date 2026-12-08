/**
 * @file timeval.h
 * @brief POSIX microsecond interval type.
 */

#ifndef MINIOS_USER_TIMEVAL_H
#define MINIOS_USER_TIMEVAL_H

#include "user/include/time.h"

typedef long suseconds_t;

/**
 * @brief Seconds and microseconds for select and time-of-day APIs.
 */
struct timeval {
    /**
     * @brief Whole seconds.
     */
    time_t tv_sec;

    /**
     * @brief Microseconds within the current second.
     */
    suseconds_t tv_usec;
};

#endif
