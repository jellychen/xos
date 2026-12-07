/**
 * @file sched.h
 * @brief Scheduling interface for relinquishing a time slice.
 */

#ifndef MINIOS_USER_SCHED_H
#define MINIOS_USER_SCHED_H

#include "user/include/features.h"

/**
 * @brief Lets another runnable thread run.
 * @return Zero.
 */
MINIOS_POSIX_EXTERN int sched_yield() MINIOS_POSIX_NOEXCEPT;

#endif
