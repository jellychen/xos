/**
 * @file pthread-mutex.h
 * @brief Storage for the native POSIX mutex interface.
 */

#ifndef MINIOS_USER_PTHREAD_MUTEX_H
#define MINIOS_USER_PTHREAD_MUTEX_H

#include <stdint.h>

/**
 * @brief Process-private pthread mutex with a futex-addressable owner word.
 */
typedef struct MiniOSPthreadMutex {
    /**
     * @brief Owner TID or zero, and number of threads in the blocking acquisition path.
     */
    uint32_t owner_;

    /**
     * @brief Threads registered for contention wakeups.
     */
    uint32_t waiters_;

    /**
     * @brief Mutex type and owner-only recursion depth.
     */
    int kind_;

    /**
     * @brief Recursive acquisition depth of the owner.
     */
    uint32_t depth_;
} pthread_mutex_t;

typedef int pthread_mutexattr_t;

#define PTHREAD_MUTEX_NORMAL 0
#define PTHREAD_MUTEX_DEFAULT PTHREAD_MUTEX_NORMAL
#define PTHREAD_MUTEX_ERRORCHECK 1
#define PTHREAD_MUTEX_RECURSIVE 2
#define PTHREAD_MUTEX_INITIALIZER {0, 0, PTHREAD_MUTEX_DEFAULT, 0}

#endif
