/**
 * @file pthread-sync.cc
 * @brief Process-private POSIX mutexes and condition variables for native programs.
 */

#include "user/include/pthread.h"

#include "user/include/errno.h"
#include "user/thread-word.h"

namespace {

using XOS::MiniOS::User::WaitThreadWord;
using XOS::MiniOS::User::WakeThreadWord;

/**
 * @brief Checks the supported mutex types.
 * @param kind Candidate mutex type.
 * @return True for a supported type.
 */
bool ValidKind(int kind) noexcept {
    return kind == PTHREAD_MUTEX_NORMAL || kind == PTHREAD_MUTEX_ERRORCHECK ||
           kind == PTHREAD_MUTEX_RECURSIVE;
}

/**
 * @brief Checks the clocks available to timed pthread operations.
 * @param clock Candidate clock identifier.
 * @return True for realtime or monotonic time.
 */
bool ValidClock(clockid_t clock) noexcept {
    return clock == CLOCK_REALTIME || clock == CLOCK_MONOTONIC;
}

/**
 * @brief Checks the fractional field of an absolute timestamp.
 * @param deadline Optional timestamp.
 * @return True for a null timeout or a valid nanosecond fraction.
 */
bool ValidDeadline(const timespec* deadline) noexcept {
    return deadline == nullptr || (deadline->tv_nsec >= 0 && deadline->tv_nsec < 1000000000L);
}

/**
 * @brief Attempts to publish mutex ownership.
 * @param mutex Initialized mutex.
 * @param tid Calling thread ID.
 * @param owner Receives the current owner if acquisition fails.
 * @return True when the caller acquired the mutex.
 */
bool TryAcquire(pthread_mutex_t& mutex, uint32_t tid, uint32_t& owner) noexcept {
    owner = 0;
    if (!__atomic_compare_exchange_n(
            &mutex.owner_, &owner, tid, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) {
        return false;
    }

    mutex.depth_ = 1;
    return true;
}

/**
 * @brief Acquires an initialized mutex, with optional blocking and timeout.
 * @param mutex Initialized mutex.
 * @param tryOnly True to return immediately when another owner holds it.
 * @param clock Clock of the optional expiration.
 * @param deadline Absolute expiration, or null for a wait without a timeout.
 * @return Zero or a positive error number.
 */
int AcquireMutex(
    pthread_mutex_t* mutex,
    bool             tryOnly,
    clockid_t        clock,
    const timespec*  deadline) noexcept {
    if (mutex == nullptr || !ValidKind(mutex->kind_)) {
        return EINVAL;
    }

    const uint32_t tid = static_cast<uint32_t>(pthread_self());
    uint32_t       owner;
    if (TryAcquire(*mutex, tid, owner)) {
        return 0;
    }
    if (owner == tid && mutex->kind_ == PTHREAD_MUTEX_RECURSIVE) {
        if (mutex->depth_ == UINT32_MAX) {
            return EAGAIN;
        }
        ++mutex->depth_;
        return 0;
    }
    if (tryOnly) {
        return EBUSY;
    }
    if (owner == tid && mutex->kind_ == PTHREAD_MUTEX_ERRORCHECK) {
        return EDEADLK;
    }
    if (!ValidDeadline(deadline)) {
        return EINVAL;
    }

    /*
     * Publish the waiter before retrying acquisition so a release cannot miss it.
     */
    __atomic_add_fetch(&mutex->waiters_, 1, __ATOMIC_SEQ_CST);
    int status = 0;
    while (!TryAcquire(*mutex, tid, owner)) {
        status = deadline != nullptr && deadline->tv_sec < 0
                     ? ETIMEDOUT
                     : WaitThreadWord(&mutex->owner_, owner, deadline, clock);
        if (status != 0 && status != EAGAIN && status != EINTR) {
            break;
        }
        status = 0;
    }
    __atomic_sub_fetch(&mutex->waiters_, 1, __ATOMIC_SEQ_CST);
    return status;
}

/**
 * @brief Waits for a notification before returning with the mutex held again.
 * @param condition Initialized condition variable.
 * @param mutex Mutex currently held by the calling thread.
 * @param clock Clock of the optional expiration.
 * @param deadline Absolute expiration, or null for a wait without a timeout.
 * @return Zero or a positive error number.
 */
int WaitCondition(
    pthread_cond_t*  condition,
    pthread_mutex_t* mutex,
    clockid_t        clock,
    const timespec*  deadline) noexcept {
    if (condition == nullptr || !ValidClock(condition->clock_) || !ValidClock(clock) ||
        !ValidDeadline(deadline)) {
        return EINVAL;
    }
    pthread_testcancel();
    __atomic_add_fetch(&condition->waiters_, 1, __ATOMIC_RELAXED);

    /*
     * Snapshot the sequence before unlocking. A notification racing with the wait changes it.
     */
    const uint32_t sequence = __atomic_load_n(&condition->sequence_, __ATOMIC_ACQUIRE);
    const int      released = pthread_mutex_unlock(mutex);
    if (released != 0) {
        __atomic_sub_fetch(&condition->waiters_, 1, __ATOMIC_RELAXED);
        return released;
    }
    void*         pair[] = {condition, mutex};
    MiniOSCleanup cleanup{
        [](void* data) {
            auto** pair = static_cast<void**>(data);
            __atomic_sub_fetch(
                &static_cast<pthread_cond_t*>(pair[0])->waiters_, 1, __ATOMIC_RELAXED);
            pthread_mutex_lock(static_cast<pthread_mutex_t*>(pair[1]));
        },
        pair,
        nullptr};
    MiniOSPushCleanup(&cleanup);
    const int status =
        deadline != nullptr && deadline->tv_sec < 0
            ? ETIMEDOUT
            : WaitThreadWord(&condition->sequence_, sequence, deadline, clock, false, true);
    MiniOSPopCleanup(0);
    __atomic_sub_fetch(&condition->waiters_, 1, __ATOMIC_RELAXED);
    const int acquired = pthread_mutex_lock(mutex);
    if (acquired != 0) {
        return acquired;
    }

    /*
     * The caller retests its predicate after notification or a spurious wakeup.
     */
    return status == EAGAIN || status == EINTR ? 0 : status;
}

/**
 * @brief Advances the condition sequence and wakes parked waiters.
 * @param condition Initialized condition variable.
 * @param count Maximum number of waiters to wake.
 * @return Zero or a positive error number.
 */
int NotifyCondition(pthread_cond_t* condition, unsigned count) noexcept {
    if (condition == nullptr || !ValidClock(condition->clock_)) {
        return EINVAL;
    }
    __atomic_add_fetch(&condition->sequence_, 1, __ATOMIC_RELEASE);
    WakeThreadWord(&condition->sequence_, count);
    return 0;
}

}  // namespace

/**
 * @brief Initializes the default mutex attributes.
 * @param attributes Writable attribute object.
 * @return Zero or a positive error number.
 */
extern "C" int pthread_mutexattr_init(pthread_mutexattr_t* attributes) noexcept {
    if (attributes == nullptr) {
        return EINVAL;
    }
    *attributes = PTHREAD_MUTEX_DEFAULT;
    return 0;
}

/**
 * @brief Destroys a mutex attribute object.
 * @param attributes Initialized attributes.
 * @return Zero or a positive error number.
 */
extern "C" int pthread_mutexattr_destroy(pthread_mutexattr_t* attributes) noexcept {
    if (attributes == nullptr || !ValidKind(*attributes)) {
        return EINVAL;
    }
    *attributes = -1;
    return 0;
}

/**
 * @brief Reads the mutex type.
 * @param attributes Initialized attributes.
 * @param kind Receives the mutex type.
 * @return Zero or a positive error number.
 */
extern "C" int pthread_mutexattr_gettype(
    const pthread_mutexattr_t* attributes,
    int*                       kind) noexcept {
    if (attributes == nullptr || kind == nullptr || !ValidKind(*attributes)) {
        return EINVAL;
    }
    *kind = *attributes;
    return 0;
}

/**
 * @brief Selects normal, error-checking or recursive mutex behavior.
 * @param attributes Initialized attributes.
 * @param kind Mutex type to set.
 * @return Zero or a positive error number.
 */
extern "C" int pthread_mutexattr_settype(pthread_mutexattr_t* attributes, int kind) noexcept {
    if (attributes == nullptr || !ValidKind(*attributes) || !ValidKind(kind)) {
        return EINVAL;
    }
    *attributes = kind;
    return 0;
}

/**
 * @brief Initializes a process-private mutex.
 * @param mutex Writable mutex storage.
 * @param attributes Optional initialized attributes.
 * @return Zero or a positive error number.
 */
extern "C" int pthread_mutex_init(
    pthread_mutex_t*           mutex,
    const pthread_mutexattr_t* attributes) noexcept {
    const int kind = attributes == nullptr ? PTHREAD_MUTEX_DEFAULT : *attributes;
    if (mutex == nullptr || !ValidKind(kind)) {
        return EINVAL;
    }
    *mutex = {0, 0, kind, 0};
    return 0;
}

/**
 * @brief Destroys an unlocked mutex with no waiters.
 * @param mutex Initialized mutex.
 * @return Zero or a positive error number.
 */
extern "C" int pthread_mutex_destroy(pthread_mutex_t* mutex) noexcept {
    if (mutex == nullptr || !ValidKind(mutex->kind_)) {
        return EINVAL;
    }
    if (__atomic_load_n(&mutex->owner_, __ATOMIC_RELAXED) != 0 ||
        __atomic_load_n(&mutex->waiters_, __ATOMIC_RELAXED) != 0) {
        return EBUSY;
    }

    mutex->kind_ = -1;
    return 0;
}

/**
 * @brief Acquires a mutex, blocking if another thread owns it.
 * @param mutex Initialized mutex.
 * @return Zero or a positive error number.
 */
extern "C" int pthread_mutex_lock(pthread_mutex_t* mutex) noexcept {
    return AcquireMutex(mutex, false, CLOCK_REALTIME, nullptr);
}

/**
 * @brief Attempts to acquire a mutex without waiting.
 * @param mutex Initialized mutex.
 * @return Zero or a positive error number.
 */
extern "C" int pthread_mutex_trylock(pthread_mutex_t* mutex) noexcept {
    return AcquireMutex(mutex, true, CLOCK_REALTIME, nullptr);
}

/**
 * @brief Acquires a mutex before an absolute realtime deadline.
 * @param mutex Initialized mutex.
 * @param deadline Absolute CLOCK_REALTIME time.
 * @return Zero or a positive error number.
 */
extern "C" int pthread_mutex_timedlock(pthread_mutex_t* mutex, const timespec* deadline) noexcept {
    return pthread_mutex_clocklock(mutex, CLOCK_REALTIME, deadline);
}

/**
 * @brief Acquires a mutex before a deadline on the specified clock.
 * @param mutex Initialized mutex.
 * @param clock CLOCK_REALTIME or CLOCK_MONOTONIC.
 * @param deadline Absolute expiration time on that clock.
 * @return Zero or a positive error number.
 */
extern "C" int pthread_mutex_clocklock(
    pthread_mutex_t* mutex,
    clockid_t        clock,
    const timespec*  deadline) noexcept {
    return ValidClock(clock) && deadline != nullptr ? AcquireMutex(mutex, false, clock, deadline)
                                                    : EINVAL;
}

/**
 * @brief Releases the calling thread's ownership.
 * @param mutex Mutex held by the caller.
 * @return Zero or a positive error number.
 */
extern "C" int pthread_mutex_unlock(pthread_mutex_t* mutex) noexcept {
    if (mutex == nullptr || !ValidKind(mutex->kind_)) {
        return EINVAL;
    }
    if (__atomic_load_n(&mutex->owner_, __ATOMIC_RELAXED) != pthread_self()) {
        return EPERM;
    }
    if (--mutex->depth_ == 0) {
        __atomic_store_n(&mutex->owner_, 0, __ATOMIC_SEQ_CST);
        if (__atomic_load_n(&mutex->waiters_, __ATOMIC_SEQ_CST) != 0) {
            WakeThreadWord(&mutex->owner_, 1);
        }
    }
    return 0;
}

/**
 * @brief Initializes condition attributes with CLOCK_REALTIME.
 * @param attributes Writable attribute object.
 * @return Zero or a positive error number.
 */
extern "C" int pthread_condattr_init(pthread_condattr_t* attributes) noexcept {
    if (attributes == nullptr) {
        return EINVAL;
    }
    *attributes = CLOCK_REALTIME;
    return 0;
}

/**
 * @brief Destroys a condition attribute object.
 * @param attributes Initialized attributes.
 * @return Zero or a positive error number.
 */
extern "C" int pthread_condattr_destroy(pthread_condattr_t* attributes) noexcept {
    if (attributes == nullptr || !ValidClock(*attributes)) {
        return EINVAL;
    }
    *attributes = -1;
    return 0;
}

/**
 * @brief Reads the clock used for timed condition waits.
 * @param attributes Initialized attributes.
 * @param clock Receives the clock identifier.
 * @return Zero or a positive error number.
 */
extern "C" int pthread_condattr_getclock(
    const pthread_condattr_t* attributes,
    clockid_t*                clock) noexcept {
    if (attributes == nullptr || clock == nullptr || !ValidClock(*attributes)) {
        return EINVAL;
    }
    *clock = *attributes;
    return 0;
}

/**
 * @brief Selects the clock for timed condition waits.
 * @param attributes Initialized attributes.
 * @param clock CLOCK_REALTIME or CLOCK_MONOTONIC.
 * @return Zero or a positive error number.
 */
extern "C" int pthread_condattr_setclock(pthread_condattr_t* attributes, clockid_t clock) noexcept {
    if (attributes == nullptr || !ValidClock(*attributes) || !ValidClock(clock)) {
        return EINVAL;
    }
    *attributes = clock;
    return 0;
}

/**
 * @brief Initializes a process-private condition variable.
 * @param condition Writable condition storage.
 * @param attributes Optional initialized attributes.
 * @return Zero or a positive error number.
 */
extern "C" int pthread_cond_init(
    pthread_cond_t*           condition,
    const pthread_condattr_t* attributes) noexcept {
    const clockid_t clock = attributes == nullptr ? CLOCK_REALTIME : *attributes;
    if (condition == nullptr || !ValidClock(clock)) {
        return EINVAL;
    }
    *condition = {0, 0, clock};
    return 0;
}

/**
 * @brief Destroys a condition variable with no waiters.
 * @param condition Initialized condition variable.
 * @return Zero or a positive error number.
 */
extern "C" int pthread_cond_destroy(pthread_cond_t* condition) noexcept {
    if (condition == nullptr || !ValidClock(condition->clock_)) {
        return EINVAL;
    }
    if (__atomic_load_n(&condition->waiters_, __ATOMIC_RELAXED) != 0) {
        return EBUSY;
    }

    condition->clock_ = -1;
    return 0;
}

/**
 * @brief Releases the mutex, waits and reacquires the mutex.
 * @param condition Initialized condition variable.
 * @param mutex Mutex held by the caller.
 * @return Zero or a positive error number.
 */
extern "C" int pthread_cond_wait(pthread_cond_t* condition, pthread_mutex_t* mutex) noexcept {
    return WaitCondition(condition, mutex, CLOCK_REALTIME, nullptr);
}

/**
 * @brief Waits until notification or the configured clock's deadline.
 * @param condition Initialized condition variable.
 * @param mutex Mutex held by the caller.
 * @param deadline Absolute expiration time.
 * @return Zero or a positive error number.
 */
extern "C" int pthread_cond_timedwait(
    pthread_cond_t*  condition,
    pthread_mutex_t* mutex,
    const timespec*  deadline) noexcept {
    if (condition == nullptr) {
        return EINVAL;
    }

    return pthread_cond_clockwait(condition, mutex, condition->clock_, deadline);
}

/**
 * @brief Waits until notification or the specified clock's deadline.
 * @param condition Initialized condition variable.
 * @param mutex Mutex held by the caller.
 * @param clock CLOCK_REALTIME or CLOCK_MONOTONIC.
 * @param deadline Absolute expiration time on that clock.
 * @return Zero or a positive error number.
 */
extern "C" int pthread_cond_clockwait(
    pthread_cond_t*  condition,
    pthread_mutex_t* mutex,
    clockid_t        clock,
    const timespec*  deadline) noexcept {
    return deadline != nullptr ? WaitCondition(condition, mutex, clock, deadline) : EINVAL;
}

/**
 * @brief Notifies at least one waiter when present.
 * @param condition Initialized condition variable.
 * @return Zero or a positive error number.
 */
extern "C" int pthread_cond_signal(pthread_cond_t* condition) noexcept {
    return NotifyCondition(condition, 1);
}

/**
 * @brief Notifies every current waiter.
 * @param condition Initialized condition variable.
 * @return Zero or a positive error number.
 */
extern "C" int pthread_cond_broadcast(pthread_cond_t* condition) noexcept {
    return NotifyCondition(condition, INT32_MAX);
}
