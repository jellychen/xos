/**
 * @file pthread-group.cc
 * @brief Futex-backed POSIX synchronization without per-waiter heap allocations.
 */

#include "user/include/pthread.h"
#include "user/include/errno.h"
#include "user/thread-word.h"

namespace {

using XOS::MiniOS::User::WaitThreadWord;
using XOS::MiniOS::User::WakeThreadWord;

constexpr unsigned  kGenerationShift = sizeof(uintptr_t) * 4;
constexpr uintptr_t kArrivalMask     = (uintptr_t{1} << kGenerationShift) - 1;

constexpr uint32_t kWriter  = 1u << 31;
constexpr uint32_t kWake    = 1u << 30;
constexpr uint32_t kReaders = kWake - 1;

bool ValidSharing(int value) noexcept {
    return value == PTHREAD_PROCESS_PRIVATE || value == PTHREAD_PROCESS_SHARED;
}

int SetSharing(int* attr, int value) noexcept {
    if (!attr || !ValidSharing(value)) {
        return EINVAL;
    }
    *attr = value;
    return 0;
}

int GetSharing(const int* attr, int* value) noexcept {
    return attr ? SetSharing(value, *attr) : EINVAL;
}

/**
 * @brief Readers may nest even while a writer waits. The last owner wakes all contenders.
 * @details Publish the wake flag before sleeping. An unlock racing the wait either wakes
 * the caller or changes the expected word so the kernel rejects the stale wait.
 */
int Acquire(
    pthread_rwlock_t* lock,
    bool              write,
    bool              attempt,
    clockid_t         clock,
    const timespec*   deadline) noexcept {
    if (!lock || !ValidSharing(lock->shared_) ||
        (clock != CLOCK_REALTIME && clock != CLOCK_MONOTONIC)) {
        return EINVAL;
    }
    uint32_t state = __atomic_load_n(&lock->state_, __ATOMIC_RELAXED);
    for (;;) {
        if (write ? !state : !(state & kWriter)) {
            if ((state & kReaders) == kReaders) {
                return EAGAIN;
            }

            const uint32_t desired = write ? kWriter : state + 1;
            if (__atomic_compare_exchange_n(
                    &lock->state_, &state, desired, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
                return 0;
            }
            continue;
        }
        if (attempt) {
            return EBUSY;
        }
        if (deadline) {
            if (deadline->tv_nsec < 0 || deadline->tv_nsec >= 1000000000) {
                return EINVAL;
            }
            if (deadline->tv_sec < 0) {
                return ETIMEDOUT;
            }
        }
        if (!(state & kWake) &&
            !__atomic_compare_exchange_n(
                &lock->state_, &state, state | kWake, false, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {
            continue;
        }

        const int result =
            WaitThreadWord(&lock->state_, state | kWake, deadline, clock, lock->shared_);
        if (result && result != EAGAIN && result != EINTR) {
            return result;
        }
        state = __atomic_load_n(&lock->state_, __ATOMIC_RELAXED);
    }
}
}  // namespace

extern "C" int pthread_rwlockattr_init(pthread_rwlockattr_t* attr) noexcept {
    return SetSharing(attr, PTHREAD_PROCESS_PRIVATE);
}

extern "C" int pthread_rwlockattr_destroy(pthread_rwlockattr_t* attr) noexcept {
    if (!attr || !ValidSharing(*attr)) {
        return EINVAL;
    }
    *attr = -1;
    return 0;
}

extern "C" int pthread_rwlockattr_setpshared(pthread_rwlockattr_t* attr, int value) noexcept {
    return SetSharing(attr, value);
}

extern "C" int pthread_rwlockattr_getpshared(
    const pthread_rwlockattr_t* attr,
    int*                        value) noexcept {
    return GetSharing(attr, value);
}

extern "C" int pthread_rwlock_init(
    pthread_rwlock_t*           lock,
    const pthread_rwlockattr_t* attr) noexcept {
    if (!lock || (attr && !ValidSharing(*attr))) {
        return EINVAL;
    }
    *lock = {0, attr ? *attr : PTHREAD_PROCESS_PRIVATE};
    return 0;
}

extern "C" int pthread_rwlock_destroy(pthread_rwlock_t* lock) noexcept {
    if (!lock || !ValidSharing(lock->shared_)) {
        return EINVAL;
    }
    if (__atomic_load_n(&lock->state_, __ATOMIC_RELAXED)) {
        return EBUSY;
    }

    lock->shared_ = -1;
    return 0;
}

extern "C" int pthread_rwlock_rdlock(pthread_rwlock_t* lock) noexcept {
    return Acquire(lock, false, false, CLOCK_REALTIME, nullptr);
}

extern "C" int pthread_rwlock_wrlock(pthread_rwlock_t* lock) noexcept {
    return Acquire(lock, true, false, CLOCK_REALTIME, nullptr);
}

extern "C" int pthread_rwlock_tryrdlock(pthread_rwlock_t* lock) noexcept {
    return Acquire(lock, false, true, CLOCK_REALTIME, nullptr);
}

extern "C" int pthread_rwlock_trywrlock(pthread_rwlock_t* lock) noexcept {
    return Acquire(lock, true, true, CLOCK_REALTIME, nullptr);
}

extern "C" int pthread_rwlock_clockrdlock(
    pthread_rwlock_t* lock,
    clockid_t         clock,
    const timespec*   deadline) noexcept {
    return deadline ? Acquire(lock, false, false, clock, deadline) : EINVAL;
}

extern "C" int pthread_rwlock_clockwrlock(
    pthread_rwlock_t* lock,
    clockid_t         clock,
    const timespec*   deadline) noexcept {
    return deadline ? Acquire(lock, true, false, clock, deadline) : EINVAL;
}

extern "C" int pthread_rwlock_timedrdlock(
    pthread_rwlock_t* lock,
    const timespec*   deadline) noexcept {
    return pthread_rwlock_clockrdlock(lock, CLOCK_REALTIME, deadline);
}

extern "C" int pthread_rwlock_timedwrlock(
    pthread_rwlock_t* lock,
    const timespec*   deadline) noexcept {
    return pthread_rwlock_clockwrlock(lock, CLOCK_REALTIME, deadline);
}

extern "C" int pthread_rwlock_unlock(pthread_rwlock_t* lock) noexcept {
    if (!lock || !ValidSharing(lock->shared_)) {
        return EINVAL;
    }

    const bool shared = lock->shared_;
    uint32_t   state  = __atomic_load_n(&lock->state_, __ATOMIC_RELAXED);
    for (;;) {
        if (!state) {
            return EPERM;
        }

        const uint32_t next = (state & kReaders) > 1 ? state - 1 : 0;
        if (__atomic_compare_exchange_n(
                &lock->state_, &state, next, false, __ATOMIC_RELEASE, __ATOMIC_RELAXED)) {
            if (!next && (state & kWake)) {
                WakeThreadWord(&lock->state_, INT32_MAX, shared);
            }
            return 0;
        }
    }
}

extern "C" int pthread_barrierattr_init(pthread_barrierattr_t* attr) noexcept {
    return SetSharing(attr, PTHREAD_PROCESS_PRIVATE);
}

extern "C" int pthread_barrierattr_destroy(pthread_barrierattr_t* attr) noexcept {
    if (!attr || !ValidSharing(*attr)) {
        return EINVAL;
    }
    *attr = -1;
    return 0;
}

extern "C" int pthread_barrierattr_getpshared(
    const pthread_barrierattr_t* attr,
    int*                         value) noexcept {
    return GetSharing(attr, value);
}

extern "C" int pthread_barrierattr_setpshared(pthread_barrierattr_t* attr, int value) noexcept {
    return SetSharing(attr, value);
}

extern "C" int pthread_barrier_init(
    pthread_barrier_t*           barrier,
    const pthread_barrierattr_t* attr,
    unsigned                     count) noexcept {
    if (!barrier || !count || count > kArrivalMask || (attr && !ValidSharing(*attr))) {
        return EINVAL;
    }
    *barrier = {0, count, attr ? *attr : PTHREAD_PROCESS_PRIVATE};
    return 0;
}

extern "C" int pthread_barrier_destroy(pthread_barrier_t* barrier) noexcept {
    if (!barrier || !barrier->count_) {
        return EINVAL;
    }
    if (__atomic_load_n(&barrier->phase_, __ATOMIC_RELAXED) & kArrivalMask) {
        return EBUSY;
    }

    barrier->count_ = 0;
    return 0;
}

/**
 * @brief A single CAS closes one round and opens the next, even with excess arrivals.
 */
extern "C" int pthread_barrier_wait(pthread_barrier_t* barrier) noexcept {
    if (!barrier || !barrier->count_) {
        return EINVAL;
    }

    const unsigned count  = barrier->count_;
    const bool     shared = barrier->shared_;
    if (count == 1) {
        return PTHREAD_BARRIER_SERIAL_THREAD;
    }

    auto* word = reinterpret_cast<const uint32_t*>(
        reinterpret_cast<uintptr_t>(&barrier->phase_) +
        (__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__ ? sizeof(uintptr_t) - sizeof(uint32_t) : 0));
    uintptr_t phase = __atomic_load_n(&barrier->phase_, __ATOMIC_RELAXED);
    for (;;) {
        const uint32_t  generation = phase >> kGenerationShift;
        const bool      last       = (phase & kArrivalMask) == count - 1;
        const uintptr_t next = last ? (uintptr_t{generation + 1} << kGenerationShift) : phase + 1;
        if (!__atomic_compare_exchange_n(
                &barrier->phase_, &phase, next, false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) {
            continue;
        }
        if (last) {
            WakeThreadWord(word, INT32_MAX, shared);
            return PTHREAD_BARRIER_SERIAL_THREAD;
        }
        for (;;) {
            const auto snapshot = __atomic_load_n(&barrier->phase_, __ATOMIC_ACQUIRE);
            if ((snapshot >> kGenerationShift) != generation) {
                break;
            }
            /*
             * Once counted, a participant cannot withdraw on signal interruption.
             */
            WaitThreadWord(
                word,
                sizeof(uintptr_t) == 4 ? static_cast<uint32_t>(snapshot) : generation,
                nullptr,
                CLOCK_MONOTONIC,
                shared);
        }
        return 0;
    }
}
