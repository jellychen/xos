/**
 * @file threads.cc
 * @brief C callbacks and synchronization over the native thread runtime.
 */

#include "user/include/threads.h"

#include "user/include/errno.h"
#if defined(MINIOS_FOREGROUND_USER)
#include "abi/foreground-start.h"
#include "user/foreground-call.h"
#else
#include "arch/arm64/user-call.h"
#endif

namespace {

using XOS::MiniOS::Abi::Syscall;

#if defined(MINIOS_FOREGROUND_USER)
using XOS::MiniOS::Abi::ForegroundStart;

/**
 * @brief Runs the user's integer callback from the private startup record.
 * @param payload Stack copy retained by the new thread until it terminates.
 */
[[noreturn]] void Start(const ForegroundStart* payload) noexcept {
    const auto callback = reinterpret_cast<thrd_start_t>(payload->callback_);
    thrd_exit(callback(reinterpret_cast<void*>(payload->argument_)));
}
#else
/**
 * @brief Runs the integer callback passed in the initial argument registers.
 * @param callback Application entry point.
 * @param argument Object borrowed by the callback.
 */
[[noreturn]] void Start(thrd_start_t callback, void* argument) noexcept {
    thrd_exit(callback(argument));
}
#endif

/**
 * @brief Converts a native synchronization result without publishing it in errno.
 * @param status Zero or a positive error code returned directly by pthread.
 * @return Success, expiration or a general thread error.
 */
[[nodiscard]] int TimedStatus(int status) noexcept {
    if (status == ETIMEDOUT) {
        return thrd_timedout;
    }
    return status ? thrd_error : thrd_success;
}

}  // namespace

/**
 * @brief Creates a joinable thread with a native integer entry point.
 * @param thread Receives the published thread identifier.
 * @param callback Entry returning the status observed by a joiner.
 * @param argument Passed to the entry unchanged.
 * @return Success, thrd_nomem on allocation failure or thrd_error on rejection.
 */
extern "C" int thrd_create(thrd_t* thread, thrd_start_t callback, void* argument) noexcept {
    if (!thread || !callback) {
        return thrd_error;
    }

    /*
     * Copy the callback and its argument into the scheduler's startup frame.
     * Neither a heap object nor a pointer to the creator's stack escapes.
     */
#if defined(MINIOS_FOREGROUND_USER)
    const ForegroundStart payload{
        reinterpret_cast<uintptr_t>(callback), reinterpret_cast<uintptr_t>(argument), 0};
    const auto status = XOS::MiniOS::User::InvokeForeground(
        Syscall::CREATE_FOREGROUND_THREAD,
        reinterpret_cast<uintptr_t>(thread),
        reinterpret_cast<uintptr_t>(Start),
        reinterpret_cast<uintptr_t>(&payload));
#else
    const auto status = XOS::MiniOS::User::Invoke(
        Syscall::CREATE_THREAD,
        reinterpret_cast<uintptr_t>(thread),
        reinterpret_cast<uintptr_t>(Start),
        reinterpret_cast<uintptr_t>(callback),
        reinterpret_cast<uintptr_t>(argument));
#endif
    if (status == -ENOMEM) {
        return thrd_nomem;
    }
    return status ? thrd_error : thrd_success;
}

/**
 * @brief Reads the identity shared by C threads and pthreads.
 * @return Identifier of the calling thread.
 */
extern "C" thrd_t thrd_current(void) noexcept {
    return pthread_self();
}

/**
 * @brief Compares two thread identities.
 * @param first First identifier.
 * @param second Second identifier.
 * @return Nonzero for equal identifiers.
 */
extern "C" int thrd_equal(thrd_t first, thrd_t second) noexcept {
    return pthread_equal(first, second);
}

/**
 * @brief Transfers collection of the thread to the runtime.
 * @param thread Native identifier of the target thread.
 * @return Success or thrd_error.
 */
extern "C" int thrd_detach(thrd_t thread) noexcept {
    return pthread_detach(thread) ? thrd_error : thrd_success;
}

/**
 * @brief Terminates this thread through the shared cleanup and destructor path.
 * @param result Integer status retained for a joiner.
 */
extern "C" [[noreturn]] void thrd_exit(int result) noexcept {
    pthread_exit(reinterpret_cast<void*>(static_cast<intptr_t>(result)));
}

/**
 * @brief Waits for termination and collects the signed result.
 * @param thread Joinable thread whose resources will be reclaimed.
 * @param result Optional destination, changed only on successful collection.
 * @return Success or thrd_error.
 */
extern "C" int thrd_join(thrd_t thread, int* result) noexcept {
    void* word{};
    if (pthread_join(thread, result ? &word : nullptr)) {
        return thrd_error;
    }
    if (result) {
        *result = static_cast<int>(reinterpret_cast<intptr_t>(word));
    }
    return thrd_success;
}

/**
 * @brief Suspends the calling thread for a relative interval.
 * @param duration Nonnegative requested interval.
 * @param remaining Optional remainder on interruption. May alias duration.
 * @return Zero on completion, -1 on interruption or -2 on other errors with errno set.
 */
extern "C" int thrd_sleep(const struct timespec* duration, struct timespec* remaining) noexcept {
    if (!duration || duration->tv_sec < 0 || duration->tv_nsec < 0 ||
        duration->tv_nsec >= 1000000000L) {
        errno = EINVAL;
        return -2;
    }

    /*
     * The remainder may alias the request. Keep an immutable duration across
     * interruption and only propagate the elapsed remainder on EINTR.
     */
    const timespec request = *duration;
    timespec       pending{};
    if (!nanosleep(&request, remaining ? &pending : nullptr)) {
        return 0;
    }
    if (errno != EINTR) {
        return -2;
    }
    if (remaining) {
        *remaining = pending;
    }
    return -1;
}

/**
 * @brief Voluntarily yields to another ready thread.
 */
extern "C" void thrd_yield(void) noexcept {
    static_cast<void>(sched_yield());
}

/**
 * @brief Publishes a successful initialization and retries abandoned attempts.
 * @param flag Shared control initialized with ONCE_FLAG_INIT.
 * @param initialize Callback elected to perform the initialization.
 */
extern "C" void call_once(once_flag* flag, void (*initialize)(void)) noexcept {
    static_cast<void>(pthread_once(flag, initialize));
}

/**
 * @brief Initializes an unlocked plain or recursive mutex.
 * @param mutex Uninitialized mutex storage.
 * @param type Plain or timed, optionally combined with mtx_recursive.
 * @return Success or thrd_error.
 */
extern "C" int mtx_init(mtx_t* mutex, int type) noexcept {
    if (type & ~(mtx_recursive | mtx_timed)) {
        return thrd_error;
    }
    const pthread_mutexattr_t attributes =
        type & mtx_recursive ? PTHREAD_MUTEX_RECURSIVE : PTHREAD_MUTEX_NORMAL;
    return pthread_mutex_init(mutex, &attributes) ? thrd_error : thrd_success;
}

/**
 * @brief Releases an unlocked mutex with no waiting threads.
 * @param mutex Initialized mutex owned by the calling application.
 */
extern "C" void mtx_destroy(mtx_t* mutex) noexcept {
    static_cast<void>(pthread_mutex_destroy(mutex));
}

/**
 * @brief Blocks until the calling thread acquires the mutex.
 * @param mutex Initialized mutex owned by the calling application.
 * @return Success or thrd_error.
 */
extern "C" int mtx_lock(mtx_t* mutex) noexcept {
    return pthread_mutex_lock(mutex) ? thrd_error : thrd_success;
}

/**
 * @brief Drops one acquisition and wakes a waiter on final release.
 * @param mutex Initialized mutex owned by the calling application.
 * @return Success or thrd_error.
 */
extern "C" int mtx_unlock(mtx_t* mutex) noexcept {
    return pthread_mutex_unlock(mutex) ? thrd_error : thrd_success;
}

/**
 * @brief Attempts to acquire the mutex without waiting.
 * @param mutex Initialized mutex owned by the calling application.
 * @return Success, thrd_busy on contention or thrd_error.
 */
extern "C" int mtx_trylock(mtx_t* mutex) noexcept {
    const int status = pthread_mutex_trylock(mutex);
    if (status == EBUSY) {
        return thrd_busy;
    }
    return status ? thrd_error : thrd_success;
}

/**
 * @brief Attempts immediate acquisition before waiting for a deadline.
 * @param mutex Initialized mutex owned by the calling application.
 * @param deadline Absolute TIME_UTC expiration time.
 * @return Success, thrd_timedout on expiration or thrd_error.
 */
extern "C" int mtx_timedlock(mtx_t* mutex, const struct timespec* deadline) noexcept {
    return TimedStatus(pthread_mutex_timedlock(mutex, deadline));
}

/**
 * @brief Initializes a condition with the realtime clock.
 * @param condition Uninitialized condition storage.
 * @return Success, thrd_nomem on allocation failure or thrd_error.
 */
extern "C" int cnd_init(cnd_t* condition) noexcept {
    const int status = pthread_cond_init(condition, nullptr);
    if (status == ENOMEM) {
        return thrd_nomem;
    }
    return status ? thrd_error : thrd_success;
}

/**
 * @brief Releases a condition once all waiters have departed.
 * @param condition Initialized condition variable shared with the waiters.
 */
extern "C" void cnd_destroy(cnd_t* condition) noexcept {
    static_cast<void>(pthread_cond_destroy(condition));
}

/**
 * @brief Notifies a waiter when one is present.
 * @param condition Initialized condition variable shared with the waiters.
 * @return Success or thrd_error.
 */
extern "C" int cnd_signal(cnd_t* condition) noexcept {
    return pthread_cond_signal(condition) ? thrd_error : thrd_success;
}

/**
 * @brief Notifies every current waiter.
 * @param condition Initialized condition variable shared with the waiters.
 * @return Success or thrd_error.
 */
extern "C" int cnd_broadcast(cnd_t* condition) noexcept {
    return pthread_cond_broadcast(condition) ? thrd_error : thrd_success;
}

/**
 * @brief Atomically releases the mutex to wait, then reacquires it.
 * @param condition Initialized condition variable shared with the waiters.
 * @param mutex Held once on entry and on successful return.
 * @return Success or thrd_error.
 */
extern "C" int cnd_wait(cnd_t* condition, mtx_t* mutex) noexcept {
    return pthread_cond_wait(condition, mutex) ? thrd_error : thrd_success;
}

/**
 * @brief Waits for notification or an absolute deadline.
 * @param condition Initialized condition variable shared with the waiters.
 * @param mutex Held once on entry and reacquired on wake or timeout.
 * @param deadline Absolute TIME_UTC expiration time.
 * @return Success, thrd_timedout on expiration or thrd_error.
 */
extern "C" int
cnd_timedwait(cnd_t* condition, mtx_t* mutex, const struct timespec* deadline) noexcept {
    return TimedStatus(pthread_cond_timedwait(condition, mutex, deadline));
}

/**
 * @brief Allocates a key in the common thread-specific key space.
 * @param key Output identifier for the new key.
 * @param destructor Optional function invoked for non-null values at thread exit.
 * @return Success or thrd_error.
 */
extern "C" int tss_create(tss_t* key, tss_dtor_t destructor) noexcept {
    return pthread_key_create(key, destructor) ? thrd_error : thrd_success;
}

/**
 * @brief Invalidates a key without invoking destructors.
 * @param key Live thread-specific storage key.
 */
extern "C" void tss_delete(tss_t key) noexcept {
    static_cast<void>(pthread_key_delete(key));
}

/**
 * @brief Reads the calling thread association.
 * @param key Live thread-specific storage key.
 * @return The borrowed value or null for no association.
 */
extern "C" void* tss_get(tss_t key) noexcept {
    return pthread_getspecific(key);
}

/**
 * @brief Replaces the association without invoking the old destructor.
 * @param key Live thread-specific storage key.
 * @param value Pointer associated only with the calling thread.
 * @return Success or thrd_error.
 */
extern "C" int tss_set(tss_t key, void* value) noexcept {
    return pthread_setspecific(key, value) ? thrd_error : thrd_success;
}

/**
 * @brief Samples calendar time using the requested C time base.
 * @param stamp Writable seconds and nanoseconds.
 * @param base TIME_UTC for the realtime clock.
 * @return The requested time base on success, otherwise zero.
 */
extern "C" int timespec_get(struct timespec* stamp, int base) noexcept {
    return base == TIME_UTC && !clock_gettime(CLOCK_REALTIME, stamp) ? base : 0;
}
