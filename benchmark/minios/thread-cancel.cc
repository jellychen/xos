/**
 * @file thread-cancel.cc
 * @brief Verifies delivery, wait removal and cleanup on each native thread ABI.
 */

#include "user/include/errno.h"
#include "user/include/poll.h"
#include "user/include/pthread.h"
#include "user/include/semaphore.h"
#include "user/include/time.h"
#include "user/include/unistd.h"

namespace {

enum class Mode {
    DISABLED,
    ASYNC,
    SEMAPHORE,
    CONDITION,
    SLEEP,
    POLL,
    JOIN,
    TIMED,
    TOKEN,
    MUTEX,
    ONCE,
    ENABLE_ASYNC
};

pthread_mutex_t g_mutex     = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t  g_condition = PTHREAD_COND_INITIALIZER;
pthread_key_t   g_key;
pthread_t       g_child;
sem_t           g_gate;
unsigned        g_phase;
unsigned        g_order;
pthread_once_t  g_once = PTHREAD_ONCE_INIT;
unsigned        g_attempts;
bool            g_acquired;

/**
 * @brief Aborts the first initialization and publishes only the retry.
 */
void Initialize() noexcept {
    if (++g_attempts == 1) {
        if (pthread_cancel(pthread_self())) {
            _exit(89);
        }
        pthread_testcancel();
    }
}

/**
 * @brief Publishes completion before returning without any cancellation point.
 * @param token Value to retain for a late join.
 * @return Original token.
 */
void* Finish(void* token) noexcept {
    __atomic_store_n(&g_phase, 3u, __ATOMIC_RELEASE);
    return token;
}

/**
 * @brief Records the two cleanup callbacks followed by the key destructor.
 * @param digit Small integer identifying the callback.
 */
void Record(void* digit) noexcept {
    g_order = g_order * 10 + reinterpret_cast<uintptr_t>(digit);
}

/**
 * @brief Checks ownership after the canceled condition wait has relocked the mutex.
 * @param argument Mutex held on entry.
 */
void Unlock(void* argument) noexcept {
    if (pthread_mutex_unlock(static_cast<pthread_mutex_t*>(argument))) {
        _exit(61);
    }
}

/**
 * @brief Keeps the join target alive until a second joiner can collect it.
 * @param token Identity to return to the final joiner.
 * @return The original token after the semaphore is posted.
 */
void* Child(void* token) noexcept {
    return sem_wait(&g_gate) ? nullptr : token;
}

/**
 * @brief Enters a cancellation point or spins without any kernel calls.
 * @param argument Mode selected by the parent.
 * @return Null only when delivery failed.
 */
void* Worker(void* argument) noexcept {
    const Mode mode     = *static_cast<Mode*>(argument);
    int        previous = -1;
    if (pthread_setspecific(g_key, reinterpret_cast<void*>(3))) {
        _exit(62);
    }
    pthread_cleanup_push(Record, reinterpret_cast<void*>(1));
    pthread_cleanup_push(Record, reinterpret_cast<void*>(2));
    if (mode == Mode::DISABLED && (pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &previous) ||
                                   previous != PTHREAD_CANCEL_ENABLE)) {
        _exit(63);
    }
    if (mode == Mode::ASYNC && (pthread_setcanceltype(PTHREAD_CANCEL_ASYNCHRONOUS, &previous) ||
                                previous != PTHREAD_CANCEL_DEFERRED)) {
        _exit(64);
    }
    if (mode == Mode::CONDITION && pthread_mutex_lock(&g_mutex)) {
        _exit(65);
    }

    __atomic_store_n(&g_phase, 1u, __ATOMIC_RELEASE);
    const timespec delay{2, 0};
    switch (mode) {
    case Mode::DISABLED:
        while (__atomic_load_n(&g_phase, __ATOMIC_ACQUIRE) != 2) {
            sched_yield();
        }
        pthread_testcancel();
        if (pthread_setcancelstate(PTHREAD_CANCEL_ENABLE, &previous) ||
            previous != PTHREAD_CANCEL_DISABLE) {
            _exit(66);
        }
        pthread_testcancel();
        break;
    case Mode::ASYNC:
        for (;;) {
            asm volatile("" ::: "memory");
        }
    case Mode::ONCE: pthread_once(&g_once, Initialize); break;
    case Mode::ENABLE_ASYNC:
        if (pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, nullptr) ||
            pthread_setcanceltype(PTHREAD_CANCEL_ASYNCHRONOUS, nullptr) ||
            pthread_cancel(pthread_self())) {
            _exit(90);
        }
        pthread_setcancelstate(PTHREAD_CANCEL_ENABLE, nullptr);
        break;
    case Mode::MUTEX:
        if (pthread_mutex_lock(&g_mutex) || pthread_mutex_unlock(&g_mutex)) {
            _exit(91);
        }
        g_acquired = true;
        pthread_testcancel();
        break;
    case Mode::TOKEN:
        if (pthread_cancel(pthread_self())) {
            _exit(67);
        }
        sem_wait(&g_gate);
        break;
    case Mode::SEMAPHORE: sem_wait(&g_gate); break;
    case Mode::TIMED:     {
        timespec end{};
        if (clock_gettime(CLOCK_REALTIME, &end)) {
            _exit(68);
        }
        end.tv_sec += 2;
        sem_timedwait(&g_gate, &end);
        break;
    }
    case Mode::CONDITION:
        pthread_cleanup_push(Unlock, &g_mutex);
        pthread_cond_wait(&g_condition, &g_mutex);
        pthread_cleanup_pop(1);
        break;
    case Mode::SLEEP: nanosleep(&delay, nullptr); break;
    case Mode::POLL:  poll(nullptr, 0, 2000); break;
    case Mode::JOIN:  pthread_join(g_child, nullptr); break;
    }
    pthread_cleanup_pop(0);
    pthread_cleanup_pop(0);
    return nullptr;
}

/**
 * @brief Cancels one worker and checks that no join right, token or mutex was lost.
 * @param mode Wait or delivery path under test.
 */
void Check(Mode mode) noexcept {
    g_order = 0;
    __atomic_store_n(&g_phase, 0u, __ATOMIC_RELAXED);
    if (mode == Mode::JOIN && pthread_create(&g_child, nullptr, Child, &g_gate)) {
        _exit(69);
    }
    if (mode == Mode::TOKEN && sem_post(&g_gate)) {
        _exit(70);
    }
    if (mode == Mode::MUTEX && pthread_mutex_lock(&g_mutex)) {
        _exit(92);
    }
    pthread_t thread{};
    if (pthread_create(&thread, nullptr, Worker, &mode)) {
        _exit(71);
    }
    while (!__atomic_load_n(&g_phase, __ATOMIC_ACQUIRE)) {
        sched_yield();
    }
    if (mode != Mode::TOKEN && mode != Mode::ONCE && mode != Mode::ENABLE_ASYNC) {
        if (mode == Mode::CONDITION && pthread_mutex_lock(&g_mutex)) {
            _exit(72);
        }
        sched_yield();
        errno = EBUSY;
        if (pthread_cancel(thread) || errno != EBUSY) {
            _exit(73);
        }
        if ((mode == Mode::CONDITION || mode == Mode::MUTEX) && pthread_mutex_unlock(&g_mutex)) {
            _exit(74);
        }
        __atomic_store_n(&g_phase, 2u, __ATOMIC_RELEASE);
    }
    void* result = nullptr;
    if (pthread_join(thread, &result) || result != PTHREAD_CANCELED || g_order != 213) {
        _exit(75 + static_cast<int>(mode));
    }
    if (mode == Mode::JOIN &&
        (sem_post(&g_gate) || pthread_join(g_child, &result) || result != &g_gate)) {
        _exit(84);
    }
    if (mode == Mode::TOKEN && sem_trywait(&g_gate)) {
        _exit(85);
    }
}

}  // namespace

/**
 * @brief Checks invalid policy changes and reuses synchronization objects across all phases.
 */
extern "C" [[noreturn]] void _start() noexcept {
    int previous = 19;
    errno        = EBUSY;
    if (pthread_setcanceltype(9, &previous) != EINVAL ||
        pthread_setcancelstate(-1, &previous) != EINVAL || previous != 19 || errno != EBUSY ||
        pthread_key_create(&g_key, Record) || sem_init(&g_gate, 0, 0)) {
        _exit(86);
    }
    constexpr Mode paths[]{
        Mode::DISABLED,
        Mode::ASYNC,
        Mode::SEMAPHORE,
        Mode::CONDITION,
        Mode::SLEEP,
        Mode::POLL,
        Mode::JOIN,
        Mode::TIMED,
        Mode::TOKEN,
        Mode::MUTEX,
        Mode::ONCE,
        Mode::ENABLE_ASYNC};
    for (auto mode : paths) {
        Check(mode);
    }

    if (!g_acquired || pthread_once(&g_once, Initialize) || pthread_once(&g_once, Initialize) ||
        g_attempts != 2) {
        _exit(93);
    }

    /*
     * An exited but unjoined thread keeps its identity and original return value.
     */
    pthread_t      finished{};
    void*          result = nullptr;
    const timespec pause{0, 2000000};
    if (pthread_create(&finished, nullptr, Finish, &g_gate)) {
        _exit(94);
    }
    while (__atomic_load_n(&g_phase, __ATOMIC_ACQUIRE) != 3) {
        sched_yield();
    }
    if (nanosleep(&pause, nullptr) || pthread_cancel(finished) || pthread_join(finished, &result) ||
        result != &g_gate) {
        _exit(87);
    }
    if (pthread_key_delete(g_key) || sem_destroy(&g_gate) || pthread_cond_destroy(&g_condition) ||
        pthread_mutex_trylock(&g_mutex) || pthread_mutex_unlock(&g_mutex) ||
        pthread_mutex_destroy(&g_mutex)) {
        _exit(88);
    }
    _exit(43);
}
