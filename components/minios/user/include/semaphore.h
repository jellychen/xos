/**
 * @file semaphore.h
 * @brief POSIX named and unnamed semaphore operations.
 */

#ifndef MINIOS_USER_SEMAPHORE_H
#define MINIOS_USER_SEMAPHORE_H

#include "user/include/features.h"
#include "user/include/limits.h"
#include "user/include/time.h"

#include <stdint.h>

/**
 * @brief Semaphore in writable memory shared by threads or processes.
 */
typedef struct {
#if UINTPTR_MAX == UINT32_MAX
    /**
     * @brief Token count in the low 31 bits and a wake request in the high bit.
     */
    uint32_t state_;

    /**
     * @brief Active wait count in the low 31 bits and sharing mode in the high bit.
     */
    uint32_t waiters_;
#else
    /**
     * @brief Atomic token count, 31-bit waiter count and process-sharing flag.
     */
    uint64_t state_;
#endif
} sem_t;

#define SEM_FAILED ((sem_t*)0)

MINIOS_POSIX_BEGIN
/**
 * @brief Opens a named semaphore, creating it atomically when requested.
 * @param name Absolute single-component name of at most 63 bytes.
 * @param flags O_CREAT takes mode_t and unsigned arguments. O_EXCL rejects an existing name.
 * @return A handle shared by repeated opens in this process, or SEM_FAILED with errno set.
 */
sem_t* sem_open(const char* name, int flags, ...) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Releases one open reference without removing the name.
 * @param semaphore Handle returned by sem_open.
 * @return Zero or -1 with errno set.
 */
int sem_close(sem_t* semaphore) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Removes a name while existing handles retain the semaphore.
 * @param name Absolute single-component semaphore name.
 * @return Zero or -1 with errno set.
 */
int sem_unlink(const char* name) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Initializes an unnamed semaphore.
 * @param semaphore Writable semaphore storage.
 * @param shared Nonzero when the semaphore resides in a process-shared mapping.
 * @param value Initial token count.
 * @return Zero or -1 with errno set.
 */
int sem_init(sem_t* semaphore, int shared, unsigned value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Destroys an initialized semaphore with no waiters.
 * @param semaphore Semaphore to destroy.
 * @return Zero or -1 with errno set.
 */
int sem_destroy(sem_t* semaphore) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Publishes a token and wakes a waiter when one is registered.
 * @param semaphore Initialized semaphore.
 * @return Zero or -1 with errno set.
 */
int sem_post(sem_t* semaphore) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Takes a token, waiting if necessary.
 * @param semaphore Initialized semaphore.
 * @return Zero or -1 with errno set.
 */
int sem_wait(sem_t* semaphore) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Takes a token only when one is immediately available.
 * @param semaphore Initialized semaphore.
 * @return Zero or -1 with errno set.
 */
int sem_trywait(sem_t* semaphore) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Waits for a token until an absolute realtime deadline.
 * @param semaphore Initialized semaphore.
 * @param deadline Absolute CLOCK_REALTIME deadline.
 * @return Zero or -1 with errno set.
 */
int sem_timedwait(sem_t* semaphore, const struct timespec* deadline) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Waits for a token using the supplied absolute clock.
 * @param semaphore Initialized semaphore.
 * @param clock CLOCK_REALTIME or CLOCK_MONOTONIC.
 * @param deadline Absolute deadline on the selected clock.
 * @return Zero or -1 with errno set.
 */
int sem_clockwait(sem_t* semaphore, clockid_t clock, const struct timespec* deadline)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads the current count, reporting zero while no tokens are available.
 * @param semaphore Initialized semaphore.
 * @param value Writable count destination.
 * @return Zero or -1 with errno set.
 */
int sem_getvalue(sem_t* semaphore, int* value) MINIOS_POSIX_NOEXCEPT;

MINIOS_POSIX_END

#endif
