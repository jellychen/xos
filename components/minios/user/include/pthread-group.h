/**
 * @file pthread-group.h
 * @brief Native reader-writer locks and reusable barriers.
 */

#ifndef MINIOS_USER_PTHREAD_GROUP_H
#define MINIOS_USER_PTHREAD_GROUP_H

#include "user/include/pthread-barrier.h"
#include "user/include/features.h"
#include "user/include/time.h"

#include <stdint.h>

#define PTHREAD_PROCESS_PRIVATE 0
#define PTHREAD_PROCESS_SHARED 1
#define PTHREAD_BARRIER_SERIAL_THREAD (-1)

typedef int pthread_rwlockattr_t;
typedef int pthread_barrierattr_t;

/**
 * @brief The lock word encodes exclusive ownership or a read count and a wake flag.
 */
typedef struct MiniOSReadWriteLock {
    /**
     * @brief Reader count and exclusive ownership and wake bits.
     */
    uint32_t state_;

    /**
     * @brief Process sharing mode for wait and wake operations.
     */
    int shared_;
} pthread_rwlock_t;

#define PTHREAD_RWLOCK_INITIALIZER {0, PTHREAD_PROCESS_PRIVATE}

MINIOS_POSIX_BEGIN
int pthread_rwlockattr_init(pthread_rwlockattr_t* attr) MINIOS_POSIX_NOEXCEPT;
int pthread_rwlockattr_destroy(pthread_rwlockattr_t* attr) MINIOS_POSIX_NOEXCEPT;
int pthread_rwlockattr_getpshared(const pthread_rwlockattr_t* attr, int* value)
    MINIOS_POSIX_NOEXCEPT;
int pthread_rwlockattr_setpshared(pthread_rwlockattr_t* attr, int value) MINIOS_POSIX_NOEXCEPT;
int pthread_rwlock_init(pthread_rwlock_t* lock, const pthread_rwlockattr_t* attr)
    MINIOS_POSIX_NOEXCEPT;
int pthread_rwlock_destroy(pthread_rwlock_t* lock) MINIOS_POSIX_NOEXCEPT;
int pthread_rwlock_rdlock(pthread_rwlock_t* lock) MINIOS_POSIX_NOEXCEPT;
int pthread_rwlock_wrlock(pthread_rwlock_t* lock) MINIOS_POSIX_NOEXCEPT;
int pthread_rwlock_tryrdlock(pthread_rwlock_t* lock) MINIOS_POSIX_NOEXCEPT;
int pthread_rwlock_trywrlock(pthread_rwlock_t* lock) MINIOS_POSIX_NOEXCEPT;
int pthread_rwlock_timedrdlock(pthread_rwlock_t* lock, const struct timespec* deadline)
    MINIOS_POSIX_NOEXCEPT;
int pthread_rwlock_timedwrlock(pthread_rwlock_t* lock, const struct timespec* deadline)
    MINIOS_POSIX_NOEXCEPT;
int pthread_rwlock_clockrdlock(
    pthread_rwlock_t*      lock,
    clockid_t              clock,
    const struct timespec* deadline) MINIOS_POSIX_NOEXCEPT;
int pthread_rwlock_clockwrlock(
    pthread_rwlock_t*      lock,
    clockid_t              clock,
    const struct timespec* deadline) MINIOS_POSIX_NOEXCEPT;
int pthread_rwlock_unlock(pthread_rwlock_t* lock) MINIOS_POSIX_NOEXCEPT;

int pthread_barrierattr_init(pthread_barrierattr_t* attr) MINIOS_POSIX_NOEXCEPT;
int pthread_barrierattr_destroy(pthread_barrierattr_t* attr) MINIOS_POSIX_NOEXCEPT;
int pthread_barrierattr_getpshared(const pthread_barrierattr_t* attr, int* value)
    MINIOS_POSIX_NOEXCEPT;
int pthread_barrierattr_setpshared(pthread_barrierattr_t* attr, int value) MINIOS_POSIX_NOEXCEPT;
int pthread_barrier_init(
    pthread_barrier_t*           barrier,
    const pthread_barrierattr_t* attr,
    unsigned                     count) MINIOS_POSIX_NOEXCEPT;
int pthread_barrier_destroy(pthread_barrier_t* barrier) MINIOS_POSIX_NOEXCEPT;
int pthread_barrier_wait(pthread_barrier_t* barrier) MINIOS_POSIX_NOEXCEPT;
MINIOS_POSIX_END
#endif
