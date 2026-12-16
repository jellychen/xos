/**
 * @file pthread-cond.h
 * @brief Storage for the native POSIX condition-variable interface.
 */

#ifndef MINIOS_USER_PTHREAD_COND_H
#define MINIOS_USER_PTHREAD_COND_H

#include "user/include/time.h"

#include <stdint.h>

/**
 * @brief Condition variable with an atomic notification sequence.
 */
typedef struct MiniOSPthreadCond {
    /**
     * @brief Notification sequence sampled before releasing the mutex.
     */
    uint32_t sequence_;

    /**
     * @brief Waiters registered for wakeup coordination.
     */
    uint32_t waiters_;

    /**
     * @brief Clock for absolute deadlines and process sharing flag.
     */
    clockid_t clock_;
} pthread_cond_t;

typedef clockid_t pthread_condattr_t;

#define PTHREAD_COND_INITIALIZER {0, 0, CLOCK_REALTIME}

#endif
