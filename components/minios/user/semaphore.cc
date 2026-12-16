/**
 * @file semaphore.cc
 * @brief Private and process-shared POSIX unnamed counting semaphores backed by futexes.
 */

#include "user/include/semaphore.h"
#include "user/include/pthread.h"

#include "user/include/errno.h"
#include "user/thread-word.h"

namespace {

using XOS::MiniOS::User::WaitThreadWord;
using XOS::MiniOS::User::WakeThreadWord;

#if UINTPTR_MAX == UINT32_MAX
/*
 * The high bit of the second word is immutable while the semaphore is live.
 */
constexpr uint32_t kShared = uint32_t{1} << 31;
constexpr uint32_t kWake   = uint32_t{1} << 31;
static_assert(SEM_VALUE_MAX == kWake - 1);
#else
/*
 * A single CAS publishes a token and captures the waiter count before another thread can destroy
 * it.
 */
constexpr uint64_t kOneWaiter = uint64_t{1} << 32;

/*
 * The high bit is immutable for the semaphore lifetime and preserves the original ABI size.
 */
constexpr uint64_t kShared = uint64_t{1} << 63;
#endif

/**
 * @brief Gets the address of the token count used by the kernel's 32-bit futex comparison.
 * @param semaphore Initialized semaphore.
 * @return Address of the low word of the atomic state.
 */
const uint32_t* FutexAddress(const sem_t& semaphore) noexcept {
    auto address = reinterpret_cast<uintptr_t>(&semaphore.state_);
#if UINTPTR_MAX > UINT32_MAX && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    address += sizeof(uint32_t);
#endif
    return reinterpret_cast<const uint32_t*>(address);
}

/**
 * @brief Returns a POSIX error through the calling thread's errno.
 * @param error Positive error number.
 * @return Always -1.
 */
int Fail(int error) noexcept {
    errno = error;
    return -1;
}

/**
 * @brief Acquires one available token and synchronizes with its publisher.
 * @param semaphore Initialized semaphore.
 * @return True if a token was acquired.
 */
bool TryAcquire(sem_t& semaphore) noexcept {
    auto state = __atomic_load_n(&semaphore.state_, __ATOMIC_RELAXED);
    while ((state & SEM_VALUE_MAX) != 0) {
        if (__atomic_compare_exchange_n(
                &semaphore.state_, &state, state - 1, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Waits for a token using an optional deadline.
 * @param semaphore Initialized semaphore.
 * @param clock Clock to use for the optional deadline.
 * @param deadline Absolute expiry, or null for an unbounded wait.
 * @return Zero or -1 with errno set.
 */
int Wait(sem_t& semaphore, clockid_t clock, const timespec* deadline) noexcept {
    pthread_testcancel();
    if (TryAcquire(semaphore)) {
        return 0;
    }
    if (deadline != nullptr && (deadline->tv_nsec < 0 || deadline->tv_nsec >= 1'000'000'000)) {
        return Fail(EINVAL);
    }

    /*
     * Register before retesting the count. A post either sees the registration or supplies a token
     * visible to the retest or to the futex comparison.
     */
#if UINTPTR_MAX == UINT32_MAX
    const bool shared =
        (__atomic_add_fetch(&semaphore.waiters_, 1u, __ATOMIC_RELAXED) & kShared) != 0;
    MiniOSCleanup cleanup{
        [](void* data) {
            __atomic_sub_fetch(&static_cast<sem_t*>(data)->waiters_, 1u, __ATOMIC_RELAXED);
        },
        &semaphore,
        nullptr};
    MiniOSPushCleanup(&cleanup);
    int status = 0;
    while (!TryAcquire(semaphore)) {
        /*
         * Park only while the value is exactly the wake bit. A racing post
         * either observes the bit or makes the kernel reject the comparison.
         */
        __atomic_fetch_or(&semaphore.state_, kWake, __ATOMIC_RELAXED);
        status = WaitThreadWord(FutexAddress(semaphore), kWake, deadline, clock, shared, true);
        if (status != 0 && status != EAGAIN) {
            break;
        }
        status = 0;
    }
    MiniOSPopCleanup(1);
#else
    const bool shared =
        (__atomic_add_fetch(&semaphore.state_, kOneWaiter, __ATOMIC_RELAXED) & kShared) != 0;
    int           status = 0;
    MiniOSCleanup cleanup{
        [](void* data) {
            __atomic_sub_fetch(&static_cast<sem_t*>(data)->state_, kOneWaiter, __ATOMIC_RELAXED);
        },
        &semaphore,
        nullptr};
    MiniOSPushCleanup(&cleanup);
    while (!TryAcquire(semaphore)) {
        status = deadline != nullptr && deadline->tv_sec < 0
                     ? ETIMEDOUT
                     : WaitThreadWord(FutexAddress(semaphore), 0, deadline, clock, shared, true);
        if (status != 0 && status != EAGAIN) {
            break;
        }
        status = 0;
    }
    MiniOSPopCleanup(1);
#endif
    return status == 0 ? 0 : Fail(status);
}

}  // namespace

/**
 * @brief Initializes an unnamed semaphore in the process's address space.
 * @param semaphore Writable semaphore storage.
 * @param shared Nonzero selects a shared key for a semaphore placed in shared memory.
 * @param value Initial token count.
 * @return Zero or -1 with errno set.
 */
extern "C" int sem_init(sem_t* semaphore, int shared, unsigned value) noexcept {
    if (semaphore == nullptr || value > SEM_VALUE_MAX) {
        return Fail(EINVAL);
    }
#if UINTPTR_MAX == UINT32_MAX
    *semaphore = {value, shared ? kShared : 0};
#else
    *semaphore = {value | (shared ? kShared : 0)};
#endif
    return 0;
}

/**
 * @brief Ends the lifetime of a semaphore with no waiting threads.
 * @param semaphore Initialized semaphore.
 * @return Zero or -1 with errno set.
 */
extern "C" int sem_destroy(sem_t* semaphore) noexcept {
    if (semaphore == nullptr) {
        return Fail(EINVAL);
    }

#if UINTPTR_MAX == UINT32_MAX
    return (__atomic_load_n(&semaphore->waiters_, __ATOMIC_RELAXED) & ~kShared) ? Fail(EBUSY) : 0;
#else
    return (__atomic_load_n(&semaphore->state_, __ATOMIC_RELAXED) & ~kShared) < kOneWaiter
               ? 0
               : Fail(EBUSY);
#endif
}

/**
 * @brief Publishes one token and signals a waiter without taking a user-space lock.
 * @param semaphore Initialized semaphore.
 * @return Zero or -1 with errno set.
 */
extern "C" int sem_post(sem_t* semaphore) noexcept {
    if (semaphore == nullptr) {
        return Fail(EINVAL);
    }

    const uint32_t* word  = FutexAddress(*semaphore);
    auto            state = __atomic_load_n(&semaphore->state_, __ATOMIC_RELAXED);
#if UINTPTR_MAX == UINT32_MAX
    /*
     * Capture the mode before releasing the token. A successful waiter may
     * immediately retire the semaphore when there are no other users.
     */
    const bool shared = (__atomic_load_n(&semaphore->waiters_, __ATOMIC_RELAXED) & kShared) != 0;
    do {
        if ((state & SEM_VALUE_MAX) == SEM_VALUE_MAX) {
            return Fail(EOVERFLOW);
        }
    } while (!__atomic_compare_exchange_n(
        &semaphore->state_,
        &state,
        (state & SEM_VALUE_MAX) + 1,
        false,
        __ATOMIC_RELEASE,
        __ATOMIC_RELAXED));
    if (state & kWake) {
        /*
         * The successful publication consumed the shared wake request.
         * All parked contenders must retry, but only one can take this token.
         */
        WakeThreadWord(word, INT32_MAX, shared);
    }
#else
    do {
        if (static_cast<uint32_t>(state) == SEM_VALUE_MAX) {
            return Fail(EOVERFLOW);
        }
    } while (!__atomic_compare_exchange_n(
        &semaphore->state_, &state, state + 1, false, __ATOMIC_RELEASE, __ATOMIC_RELAXED));
    if ((state & ~kShared) >= kOneWaiter) {
        WakeThreadWord(word, 1, (state & kShared) != 0);
    }
#endif
    return 0;
}

/**
 * @brief Acquires a token with no timeout.
 * @param semaphore Initialized semaphore.
 * @return Zero or -1 with errno set.
 */
extern "C" int sem_wait(sem_t* semaphore) noexcept {
    return semaphore == nullptr ? Fail(EINVAL) : Wait(*semaphore, CLOCK_MONOTONIC, nullptr);
}

/**
 * @brief Acquires an available token without blocking.
 * @param semaphore Initialized semaphore.
 * @return Zero or -1 with errno set.
 */
extern "C" int sem_trywait(sem_t* semaphore) noexcept {
    if (semaphore == nullptr) {
        return Fail(EINVAL);
    }

    return TryAcquire(*semaphore) ? 0 : Fail(EAGAIN);
}

/**
 * @brief Acquires a token before an absolute realtime timeout.
 * @param semaphore Initialized semaphore.
 * @param deadline Absolute realtime deadline.
 * @return Zero or -1 with errno set.
 */
extern "C" int sem_timedwait(sem_t* semaphore, const timespec* deadline) noexcept {
    return sem_clockwait(semaphore, CLOCK_REALTIME, deadline);
}

/**
 * @brief Acquires a token before an absolute timeout on a supported clock.
 * @param semaphore Initialized semaphore.
 * @param clock Clock of the deadline.
 * @param deadline Absolute deadline.
 * @return Zero or -1 with errno set.
 */
extern "C" int sem_clockwait(sem_t* semaphore, clockid_t clock, const timespec* deadline) noexcept {
    if (semaphore == nullptr || deadline == nullptr ||
        (clock != CLOCK_REALTIME && clock != CLOCK_MONOTONIC)) {
        return Fail(EINVAL);
    }

    return Wait(*semaphore, clock, deadline);
}

/**
 * @brief Reads the number of tokens available at the time of the call.
 * @param semaphore Initialized semaphore.
 * @param value Writable count destination.
 * @return Zero or -1 with errno set.
 */
extern "C" int sem_getvalue(sem_t* semaphore, int* value) noexcept {
    if (semaphore == nullptr || value == nullptr) {
        return Fail(EINVAL);
    }
    *value =
        static_cast<int>(__atomic_load_n(&semaphore->state_, __ATOMIC_RELAXED) & SEM_VALUE_MAX);
    return 0;
}
