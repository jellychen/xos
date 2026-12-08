/**
 * @file pthread.h
 * @brief POSIX thread lifecycle and process-private synchronization.
 */

#ifndef MINIOS_USER_PTHREAD_H
#define MINIOS_USER_PTHREAD_H

#include "user/include/features.h"
#include "user/include/pthread-cond.h"
#include "user/include/pthread-mutex.h"

#include "user/include/sys/types.h"

typedef struct MiniOSPthreadAttr pthread_attr_t;

MINIOS_POSIX_BEGIN

/**
 * @brief Returns the calling thread identity.
 */
pthread_t pthread_self(void) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Creates a joinable thread in the current address space.
 * @param thread Destination for the new thread ID.
 * @param attributes Null to use the default attributes.
 * @param start User thread entry function.
 * @param argument Opaque argument passed to start.
 * @return Zero or an error number returned directly.
 */
int pthread_create(
    pthread_t*            thread,
    const pthread_attr_t* attributes,
    void* (*start)(void*),
    void* argument) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Waits for and collects a joinable thread.
 * @param thread Target in the current process.
 * @param result Optional destination for the return value.
 * @return Zero or an error number returned directly.
 */
int pthread_join(pthread_t thread, void** result) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Ends the calling thread.
 * @param result Opaque return value collected by pthread_join.
 */
MINIOS_POSIX_NORETURN void pthread_exit(void* result) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Initializes the default mutex attributes.
 * @param attributes Writable attribute object.
 * @return Zero or a positive error number.
 */
int pthread_mutexattr_init(pthread_mutexattr_t* attributes) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Destroys a mutex attribute object.
 * @param attributes Initialized attributes.
 * @return Zero or a positive error number.
 */
int pthread_mutexattr_destroy(pthread_mutexattr_t* attributes) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads the mutex type.
 * @param attributes Initialized attributes.
 * @param kind Receives the mutex type.
 * @return Zero or a positive error number.
 */
int pthread_mutexattr_gettype(const pthread_mutexattr_t* attributes, int* kind)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Selects normal, error-checking or recursive mutex behavior.
 * @param attributes Initialized attributes.
 * @param kind Mutex type to set.
 * @return Zero or a positive error number.
 */
int pthread_mutexattr_settype(pthread_mutexattr_t* attributes, int kind) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Initializes a process-private mutex.
 * @param mutex Writable mutex storage.
 * @param attributes Optional initialized attributes.
 * @return Zero or a positive error number.
 */
int pthread_mutex_init(pthread_mutex_t* mutex, const pthread_mutexattr_t* attributes)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Destroys an unlocked mutex with no waiters.
 * @param mutex Initialized mutex.
 * @return Zero or a positive error number.
 */
int pthread_mutex_destroy(pthread_mutex_t* mutex) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Acquires a mutex, blocking if another thread owns it.
 * @param mutex Initialized mutex.
 * @return Zero or a positive error number.
 */
int pthread_mutex_lock(pthread_mutex_t* mutex) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Attempts to acquire a mutex without waiting.
 * @param mutex Initialized mutex.
 * @return Zero or a positive error number.
 */
int pthread_mutex_trylock(pthread_mutex_t* mutex) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Acquires a mutex before an absolute realtime deadline.
 * @param mutex Initialized mutex.
 * @param deadline Absolute CLOCK_REALTIME time.
 * @return Zero or a positive error number.
 */
int pthread_mutex_timedlock(pthread_mutex_t* mutex, const struct timespec* deadline)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Acquires a mutex before a deadline on the specified clock.
 * @param mutex Initialized mutex.
 * @param clock CLOCK_REALTIME or CLOCK_MONOTONIC.
 * @param deadline Absolute expiration time on that clock.
 * @return Zero or a positive error number.
 */
int pthread_mutex_clocklock(
    pthread_mutex_t*       mutex,
    clockid_t              clock,
    const struct timespec* deadline) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Releases the calling thread's ownership.
 * @param mutex Mutex held by the caller.
 * @return Zero or a positive error number.
 */
int pthread_mutex_unlock(pthread_mutex_t* mutex) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Initializes condition attributes with CLOCK_REALTIME.
 * @param attributes Writable attribute object.
 * @return Zero or a positive error number.
 */
int pthread_condattr_init(pthread_condattr_t* attributes) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Destroys a condition attribute object.
 * @param attributes Initialized attributes.
 * @return Zero or a positive error number.
 */
int pthread_condattr_destroy(pthread_condattr_t* attributes) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads the clock used for timed condition waits.
 * @param attributes Initialized attributes.
 * @param clock Receives the clock identifier.
 * @return Zero or a positive error number.
 */
int pthread_condattr_getclock(const pthread_condattr_t* attributes, clockid_t* clock)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Selects the clock for timed condition waits.
 * @param attributes Initialized attributes.
 * @param clock CLOCK_REALTIME or CLOCK_MONOTONIC.
 * @return Zero or a positive error number.
 */
int pthread_condattr_setclock(pthread_condattr_t* attributes, clockid_t clock)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Initializes a process-private condition variable.
 * @param condition Writable condition storage.
 * @param attributes Optional initialized attributes.
 * @return Zero or a positive error number.
 */
int pthread_cond_init(pthread_cond_t* condition, const pthread_condattr_t* attributes)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Destroys a condition variable with no waiters.
 * @param condition Initialized condition variable.
 * @return Zero or a positive error number.
 */
int pthread_cond_destroy(pthread_cond_t* condition) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Releases the mutex, waits and reacquires the mutex.
 * @param condition Initialized condition variable.
 * @param mutex Mutex held by the caller.
 * @return Zero or a positive error number.
 */
int pthread_cond_wait(pthread_cond_t* condition, pthread_mutex_t* mutex) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Waits until notification or the configured clock's deadline.
 * @param condition Initialized condition variable.
 * @param mutex Mutex held by the caller.
 * @param deadline Absolute expiration time.
 * @return Zero or a positive error number.
 */
int pthread_cond_timedwait(
    pthread_cond_t*        condition,
    pthread_mutex_t*       mutex,
    const struct timespec* deadline) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Waits until notification or the specified clock's deadline.
 * @param condition Initialized condition variable.
 * @param mutex Mutex held by the caller.
 * @param clock CLOCK_REALTIME or CLOCK_MONOTONIC.
 * @param deadline Absolute expiration time on that clock.
 * @return Zero or a positive error number.
 */
int pthread_cond_clockwait(
    pthread_cond_t*        condition,
    pthread_mutex_t*       mutex,
    clockid_t              clock,
    const struct timespec* deadline) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Notifies at least one waiter when present.
 * @param condition Initialized condition variable.
 * @return Zero or a positive error number.
 */
int pthread_cond_signal(pthread_cond_t* condition) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Notifies every current waiter.
 * @param condition Initialized condition variable.
 * @return Zero or a positive error number.
 */
int pthread_cond_broadcast(pthread_cond_t* condition) MINIOS_POSIX_NOEXCEPT;

MINIOS_POSIX_END

#endif
