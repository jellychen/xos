/**
 * @file pthread-cond.h
 * @brief Storage for the native POSIX condition-variable interface.
 */

#ifndef MINIOS_USER_PTHREAD_COND_H
#define MINIOS_USER_PTHREAD_COND_H

#include "user/include/time.h"

#include <stdint.h>

/**
 * @brief Process-private condition variable with an atomic notification sequence.
 */
typedef struct MiniOSPthreadCond {
    /**
     * @brief Futex sequence, count of waiters and clock for timed waits.
     */
    uint32_t sequence_;

    /**
     * @brief Waiters registered for wakeup coordination.
     */
    uint32_t waiters_;

    /**
     * @brief Clock used for absolute wait deadlines.
     */
    clockid_t clock_;
} pthread_cond_t;

typedef clockid_t pthread_condattr_t;

#define PTHREAD_COND_INITIALIZER {0, 0, CLOCK_REALTIME}

#endif
