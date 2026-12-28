/**
 * @file threads.h
 * @brief C thread lifecycle, synchronization and per-thread storage.
 */

#ifndef MINIOS_USER_THREADS_H
#define MINIOS_USER_THREADS_H

#include "user/include/features.h"
#include "user/include/pthread.h"
#include "user/include/time.h"

#if !defined(MINIOS_CONFIGURED) || MINIOS_MODULE_c_threads

#if !defined(__cplusplus)
#define thread_local _Thread_local
#endif

#define ONCE_FLAG_INIT PTHREAD_ONCE_INIT
#define TSS_DTOR_ITERATIONS PTHREAD_DESTRUCTOR_ITERATIONS

/*
 * Both interfaces operate on the same scheduler identities, synchronization
 * words and key generations. Integer returns use a dedicated entry callback.
 */
typedef pthread_t       thrd_t;
typedef pthread_mutex_t mtx_t;
typedef pthread_cond_t  cnd_t;
typedef pthread_once_t  once_flag;
typedef pthread_key_t   tss_t;
typedef int (*thrd_start_t)(void*);
typedef void (*tss_dtor_t)(void*);

/**
 * @brief Mutex initialization choices. Recursive and timed locking can be combined.
 */
enum {
    /**
     * @brief Simple non-recursive lock.
     */
    mtx_plain = 0,

    /**
     * @brief Permit nested acquisitions by the owner.
     */
    mtx_recursive = 1,

    /**
     * @brief Accept absolute deadlines based on TIME_UTC.
     */
    mtx_timed = 2
};

/**
 * @brief Integer results used by the C thread API.
 */
enum {
    /**
     * @brief The requested operation completed.
     */
    thrd_success = 0,

    /**
     * @brief A nonblocking acquisition found the mutex in use.
     */
    thrd_busy,

    /**
     * @brief The operation could not be completed.
     */
    thrd_error,

    /**
     * @brief Insufficient storage for a new thread or condition.
     */
    thrd_nomem,

    /**
     * @brief A timed wait expired before the requested event.
     */
    thrd_timedout
};

MINIOS_POSIX_BEGIN

/**
 * @brief Creates a joinable thread with a native integer entry point.
 * @param thread Receives the published thread identifier.
 * @param callback Entry returning the status observed by a joiner.
 * @param argument Passed to the entry unchanged.
 * @return Success, thrd_nomem on allocation failure or thrd_error on rejection.
 */
int thrd_create(thrd_t* thread, thrd_start_t callback, void* argument) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads the identity shared by C threads and pthreads.
 * @return Identifier of the calling thread.
 */
thrd_t thrd_current(void) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Compares two thread identities.
 * @param first First identifier.
 * @param second Second identifier.
 * @return Nonzero for equal identifiers.
 */
int thrd_equal(thrd_t first, thrd_t second) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Transfers collection of the thread to the runtime.
 * @param thread Native identifier of the target thread.
 * @return Success or thrd_error.
 */
int thrd_detach(thrd_t thread) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Terminates this thread through the shared cleanup and destructor path.
 * @param result Integer status retained for a joiner.
 */
MINIOS_POSIX_NORETURN void thrd_exit(int result) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Waits for termination and collects the signed result.
 * @param thread Joinable thread whose resources will be reclaimed.
 * @param result Optional destination, changed only on successful collection.
 * @return Success or thrd_error.
 */
int thrd_join(thrd_t thread, int* result) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Suspends the calling thread for a relative interval.
 * @param duration Nonnegative requested interval.
 * @param remaining Optional remainder on interruption. May alias duration.
 * @return Zero on completion, -1 on interruption or -2 on other errors with errno set.
 */
int thrd_sleep(const struct timespec* duration, struct timespec* remaining) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Voluntarily yields to another ready thread.
 */
void thrd_yield(void) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Publishes a successful initialization and retries abandoned attempts.
 * @param flag Shared control initialized with ONCE_FLAG_INIT.
 * @param initialize Callback elected to perform the initialization.
 */
void call_once(once_flag* flag, void (*initialize)(void)) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Initializes an unlocked plain or recursive mutex.
 * @param mutex Uninitialized mutex storage.
 * @param type Plain or timed, optionally combined with mtx_recursive.
 * @return Success or thrd_error.
 */
int mtx_init(mtx_t* mutex, int type) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Releases an unlocked mutex with no waiting threads.
 * @param mutex Initialized mutex owned by the calling application.
 */
void mtx_destroy(mtx_t* mutex) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Blocks until the calling thread acquires the mutex.
 * @param mutex Initialized mutex owned by the calling application.
 * @return Success or thrd_error.
 */
int mtx_lock(mtx_t* mutex) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Drops one acquisition and wakes a waiter on final release.
 * @param mutex Initialized mutex owned by the calling application.
 * @return Success or thrd_error.
 */
int mtx_unlock(mtx_t* mutex) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Attempts to acquire the mutex without waiting.
 * @param mutex Initialized mutex owned by the calling application.
 * @return Success, thrd_busy on contention or thrd_error.
 */
int mtx_trylock(mtx_t* mutex) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Attempts immediate acquisition before waiting for a deadline.
 * @param mutex Initialized mutex owned by the calling application.
 * @param deadline Absolute TIME_UTC expiration time.
 * @return Success, thrd_timedout on expiration or thrd_error.
 */
int mtx_timedlock(mtx_t* mutex, const struct timespec* deadline) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Initializes a condition with the realtime clock.
 * @param condition Uninitialized condition storage.
 * @return Success, thrd_nomem on allocation failure or thrd_error.
 */
int cnd_init(cnd_t* condition) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Releases a condition once all waiters have departed.
 * @param condition Initialized condition variable shared with the waiters.
 */
void cnd_destroy(cnd_t* condition) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Notifies a waiter when one is present.
 * @param condition Initialized condition variable shared with the waiters.
 * @return Success or thrd_error.
 */
int cnd_signal(cnd_t* condition) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Notifies every current waiter.
 * @param condition Initialized condition variable shared with the waiters.
 * @return Success or thrd_error.
 */
int cnd_broadcast(cnd_t* condition) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Atomically releases the mutex to wait, then reacquires it.
 * @param condition Initialized condition variable shared with the waiters.
 * @param mutex Held once on entry and on successful return.
 * @return Success or thrd_error.
 */
int cnd_wait(cnd_t* condition, mtx_t* mutex) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Waits for notification or an absolute deadline.
 * @param condition Initialized condition variable shared with the waiters.
 * @param mutex Held once on entry and reacquired on wake or timeout.
 * @param deadline Absolute TIME_UTC expiration time.
 * @return Success, thrd_timedout on expiration or thrd_error.
 */
int cnd_timedwait(cnd_t* condition, mtx_t* mutex, const struct timespec* deadline)
    MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Allocates a key in the common thread-specific key space.
 * @param key Output identifier for the new key.
 * @param destructor Optional function invoked for non-null values at thread exit.
 * @return Success or thrd_error.
 */
int tss_create(tss_t* key, tss_dtor_t destructor) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Invalidates a key without invoking destructors.
 * @param key Live thread-specific storage key.
 */
void tss_delete(tss_t key) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Reads the calling thread association.
 * @param key Live thread-specific storage key.
 * @return The borrowed value or null for no association.
 */
void* tss_get(tss_t key) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Replaces the association without invoking the old destructor.
 * @param key Live thread-specific storage key.
 * @param value Pointer associated only with the calling thread.
 * @return Success or thrd_error.
 */
int tss_set(tss_t key, void* value) MINIOS_POSIX_NOEXCEPT;

MINIOS_POSIX_END

#endif
#endif
