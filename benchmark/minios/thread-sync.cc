/**
 * @file thread-sync.cc
 * @brief Native pthread contention and cleanup checks for each user ABI.
 */

#if defined(MINIOS_FOREGROUND_USER)
#include "abi/futex.h"
#include "user/foreground-call.h"
#endif
#include "user/include/errno.h"
#include "user/include/pthread.h"
#include "user/include/unistd.h"

namespace {

constexpr unsigned kWorkers = 4;
constexpr unsigned kRounds  = 6;

pthread_mutex_t   g_mutex = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t    g_ready = PTHREAD_COND_INITIALIZER;
pthread_cond_t    g_open  = PTHREAD_COND_INITIALIZER;
pthread_rwlock_t  g_lock;
pthread_barrier_t g_barrier;
unsigned          g_waiting;
bool              g_started;
unsigned          g_sum;
unsigned          g_serial[kRounds * 2];
unsigned          g_cleaned;
pthread_once_t    g_once = PTHREAD_ONCE_INIT;
unsigned          g_attempts;
unsigned          g_published;

/**
 * @brief Abandons the first attempt and publishes data on the second.
 */
void Initialize() noexcept {
    if (++g_attempts == 1) {
        pthread_exit(&g_once);
    }
    g_published = 42;
}

/**
 * @brief Forces a rollback before the contending workers start.
 * @param control Initialization state shared by all workers.
 * @return Null only when the initializer unexpectedly returns.
 */
void* Abandon(void* control) noexcept {
    pthread_once(static_cast<pthread_once_t*>(control), Initialize);
    return nullptr;
}

/**
 * @brief Counts one explicit cleanup on worker exit.
 * @param argument Address of the shared counter.
 */
void Count(void* argument) noexcept {
    __atomic_fetch_add(static_cast<unsigned*>(argument), 1, __ATOMIC_RELAXED);
}

/**
 * @brief Records the elected participant for one generation.
 * @param index Generation number starting at zero.
 */
void Meet(unsigned index) noexcept {
    const int status = pthread_barrier_wait(&g_barrier);
    if (status == PTHREAD_BARRIER_SERIAL_THREAD) {
        Count(&g_serial[index]);
    } else if (status) {
        _exit(61);
    }
}

/**
 * @brief Registers before the broadcast and verifies each complete writer round.
 * @param cookie Identity returned to the joining thread.
 * @return The original cookie through explicit thread exit.
 */
void* Worker(void* cookie) noexcept {
    pthread_cleanup_push(Count, &g_cleaned);
    if (pthread_mutex_lock(&g_mutex)) {
        _exit(62);
    }
    if (++g_waiting == kWorkers && pthread_cond_signal(&g_ready)) {
        _exit(63);
    }
    while (!g_started) {
        if (pthread_cond_wait(&g_open, &g_mutex)) {
            _exit(64);
        }
    }
    if (pthread_mutex_unlock(&g_mutex)) {
        _exit(65);
    }

    if (pthread_once(&g_once, Initialize) || g_published != 42) {
        _exit(78);
    }

    for (unsigned round = 1; round <= kRounds; ++round) {
        if (pthread_rwlock_wrlock(&g_lock)) {
            _exit(66);
        }
        ++g_sum;
        if (pthread_rwlock_unlock(&g_lock)) {
            _exit(67);
        }
        Meet(round * 2 - 2);
        if (pthread_rwlock_rdlock(&g_lock) || g_sum != round * kWorkers ||
            pthread_rwlock_unlock(&g_lock)) {
            _exit(68);
        }
        Meet(round * 2 - 1);
    }
    pthread_exit(cookie);
    pthread_cleanup_pop(0);
}

/**
 * @brief Checks failure paths preserve ownership and caller errno.
 */
void Errors() noexcept {
#if defined(MINIOS_FOREGROUND_USER)
    using namespace XOS::MiniOS::Abi;
    using XOS::MiniOS::User::InvokeForeground;
    uint32_t           word    = 7;
    const auto         address = reinterpret_cast<uintptr_t>(&word);
    constexpr unsigned kWait   = kFutexPrivate | kFutexWait;
    if (InvokeForeground(Syscall::FUTEX, address, kWait, 8) != -EAGAIN ||
        InvokeForeground(Syscall::FUTEX, address + 1, kWait, 7) != -EINVAL ||
        InvokeForeground(Syscall::FUTEX, 0, kWait, 0) != -EFAULT ||
        InvokeForeground(Syscall::FUTEX, address, kFutexPrivate | kFutexWake, 1) != 0) {
        _exit(81);
    }

#endif
    int                   scope = -1;
    pthread_barrierattr_t barrier{};
    pthread_rwlockattr_t  rwlock{};
    if (pthread_barrierattr_init(&barrier) || pthread_rwlockattr_init(&rwlock) ||
        pthread_barrierattr_getpshared(&barrier, &scope) || scope != PTHREAD_PROCESS_PRIVATE ||
        pthread_rwlockattr_getpshared(&rwlock, &scope) || scope != PTHREAD_PROCESS_PRIVATE ||
        pthread_barrierattr_setpshared(&barrier, PTHREAD_PROCESS_SHARED) ||
        pthread_rwlockattr_setpshared(&rwlock, PTHREAD_PROCESS_SHARED) ||
        pthread_barrierattr_setpshared(&barrier, -1) != EINVAL ||
        pthread_rwlockattr_setpshared(&rwlock, -1) != EINVAL ||
        pthread_barrierattr_getpshared(&barrier, &scope) || scope != PTHREAD_PROCESS_SHARED ||
        pthread_rwlockattr_getpshared(&rwlock, &scope) || scope != PTHREAD_PROCESS_SHARED ||
        pthread_barrierattr_destroy(&barrier) || pthread_rwlockattr_destroy(&rwlock)) {
        _exit(82);
    }

    errno = EIO;
    pthread_mutexattr_t attr{};
    pthread_mutex_t     mutex{};
    const timespec      invalid{0, 1000000000};
    const timespec      expired{-1, 0};
    if (pthread_mutexattr_init(&attr) ||
        pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_ERRORCHECK) ||
        pthread_mutex_init(&mutex, &attr) || pthread_mutex_lock(&mutex) ||
        pthread_mutex_lock(&mutex) != EDEADLK || pthread_mutex_trylock(&mutex) != EBUSY ||
        pthread_cond_timedwait(&g_ready, &mutex, &invalid) != EINVAL ||
        pthread_cond_timedwait(&g_ready, &mutex, &expired) != ETIMEDOUT ||
        pthread_mutex_unlock(&mutex) || pthread_mutex_destroy(&mutex)) {
        _exit(69);
    }
    if (pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE) ||
        pthread_mutex_init(&mutex, &attr) || pthread_mutex_lock(&mutex) ||
        pthread_mutex_trylock(&mutex) || pthread_mutex_unlock(&mutex) ||
        pthread_mutex_unlock(&mutex) || pthread_mutex_destroy(&mutex) ||
        pthread_mutexattr_destroy(&attr) || errno != EIO) {
        _exit(70);
    }
    if (pthread_rwlock_init(&g_lock, nullptr) || pthread_rwlock_rdlock(&g_lock) ||
        pthread_rwlock_trywrlock(&g_lock) != EBUSY || pthread_rwlock_unlock(&g_lock) ||
        pthread_barrier_init(&g_barrier, nullptr, 0) != EINVAL ||
        pthread_barrier_init(&g_barrier, nullptr, kWorkers)) {
        _exit(71);
    }
}

}  // namespace

/**
 * @brief Publishes the gate only after every worker has released the mutex.
 */
extern "C" [[noreturn]] void _start() noexcept {
    Errors();
    pthread_t first{};
    void*     abandoned{};
    if (pthread_create(&first, nullptr, Abandon, &g_once) || pthread_join(first, &abandoned) ||
        abandoned != &g_once) {
        _exit(79);
    }

    pthread_t ids[kWorkers]{};
    for (auto& id : ids) {
        if (pthread_create(&id, nullptr, Worker, &id)) {
            _exit(72);
        }
    }
    if (pthread_mutex_lock(&g_mutex)) {
        _exit(73);
    }
    while (g_waiting != kWorkers) {
        if (pthread_cond_wait(&g_ready, &g_mutex)) {
            _exit(74);
        }
    }
    g_started = true;
    if (pthread_cond_broadcast(&g_open) || pthread_mutex_unlock(&g_mutex)) {
        _exit(75);
    }
    for (auto& id : ids) {
        void* result{};
        if (pthread_join(id, &result) || result != &id) {
            _exit(76);
        }
    }
    if (g_attempts != 2 || g_cleaned != kWorkers || pthread_mutex_destroy(&g_mutex) ||
        pthread_cond_destroy(&g_open) || pthread_cond_destroy(&g_ready) ||
        pthread_barrier_destroy(&g_barrier) || pthread_rwlock_destroy(&g_lock)) {
        _exit(77);
    }
    for (auto count : g_serial) {
        if (count != 1) {
            _exit(80);
        }
    }
    _exit(38);
}
