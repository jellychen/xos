/**
 * @file thread-cwait.cc
 * @brief Checks C mutexes, conditions, calendar deadlines and interrupted sleeps.
 */

#include "thread-timing.h"
#include "user/include/errno.h"
#include "user/include/signal.h"
#include "user/include/threads.h"

namespace {

mtx_t     g_lock;
cnd_t     g_notice;
cnd_t     g_ready;
unsigned  g_waiters;
bool      g_open;
once_flag g_once = ONCE_FLAG_INIT;
unsigned  g_published;
thrd_t    g_target;
unsigned  g_signals;

/**
 * @brief Verifies contention when another thread holds the mutex.
 * @param argument Unused.
 * @return Result for an already expired deadline.
 */
int Busy([[maybe_unused]] void* argument) noexcept {
    const timespec past{};
    if (mtx_trylock(&g_lock) != thrd_busy) {
        _exit(110);
    }
    return mtx_timedlock(&g_lock, &past);
}

/**
 * @brief Checks immediate acquisition, recursion and ownership after a timed wait.
 */
void Cycle() noexcept {
    const timespec past{};
    if (mtx_init(&g_lock, mtx_timed | mtx_recursive) || cnd_init(&g_notice) ||
        mtx_timedlock(&g_lock, &past) || mtx_trylock(&g_lock) || mtx_unlock(&g_lock) ||
        cnd_timedwait(&g_notice, &g_lock, &past) != thrd_timedout || mtx_unlock(&g_lock)) {
        _exit(111);
    }
    cnd_destroy(&g_notice);
    mtx_destroy(&g_lock);
}

/**
 * @brief Publishes a single result to all racing callers.
 */
void Publish() noexcept {
    thrd_yield();
    ++g_published;
}

/**
 * @brief Waits for the common predicate, with one participant using a deadline.
 * @param argument Non-null selects a timed wait.
 * @return Number of initializations visible after call_once.
 */
int Wait(void* argument) noexcept {
    call_once(&g_once, Publish);
    timespec deadline{};
    if (timespec_get(&deadline, TIME_UTC) != TIME_UTC || mtx_lock(&g_lock)) {
        _exit(112);
    }
    ++deadline.tv_sec;
    ++g_waiters;
    if (cnd_signal(&g_ready)) {
        _exit(113);
    }
    while (!g_open) {
        if (argument ? cnd_timedwait(&g_notice, &g_lock, &deadline)
                     : cnd_wait(&g_notice, &g_lock)) {
            _exit(114);
        }
    }
    if (mtx_unlock(&g_lock)) {
        _exit(115);
    }
    return static_cast<int>(g_published);
}

/**
 * @brief Uses separate readiness and release conditions to avoid lost notifications.
 */
void Conditions() noexcept {
    thrd_t workers[3]{};
    if (mtx_init(&g_lock, mtx_plain) || cnd_init(&g_notice) || cnd_init(&g_ready)) {
        _exit(116);
    }
    for (auto& thread : workers) {
        if (thrd_create(&thread, Wait, &thread == workers ? &thread : nullptr)) {
            _exit(117);
        }
    }
    if (mtx_lock(&g_lock)) {
        _exit(118);
    }
    while (g_waiters < 3) {
        if (cnd_wait(&g_ready, &g_lock)) {
            _exit(119);
        }
    }
    g_open = true;
    if (cnd_broadcast(&g_notice) || mtx_unlock(&g_lock)) {
        _exit(120);
    }
    for (auto thread : workers) {
        int result{};
        if (thrd_join(thread, &result) || result != 1) {
            _exit(121);
        }
    }
    cnd_destroy(&g_ready);
    cnd_destroy(&g_notice);
    mtx_destroy(&g_lock);
}

/**
 * @brief Counts notifications directed at the sleeper.
 * @param number Delivered signal.
 */
void Catch(int number) noexcept {
    if (number != SIGUSR1 || thrd_current() != g_target) {
        _exit(122);
    }
    __atomic_add_fetch(&g_signals, 1u, __ATOMIC_RELEASE);
}

/**
 * @brief Sends a notification after a short complete sleep.
 * @param argument Unused.
 * @return Status of the directed signal.
 */
int Notify([[maybe_unused]] void* argument) noexcept {
    constexpr timespec delay{0, 2000000};
    if (thrd_sleep(&delay, nullptr)) {
        _exit(123);
    }
    return pthread_kill(g_target, SIGUSR1);
}

/**
 * @brief Tests time bases, elapsed sleep, invalid nanoseconds and an aliased remainder.
 */
void Sleep() noexcept {
    timespec begin{}, end{};
    timespec duration{0, 1000000};
    if (timespec_get(&begin, -1) || timespec_get(&begin, TIME_UTC) != TIME_UTC ||
        thrd_sleep(&duration, nullptr) || clock_gettime(CLOCK_REALTIME, &end) ||
        (end.tv_sec - begin.tv_sec) * 1000000000LL + end.tv_nsec - begin.tv_nsec < 1000000) {
        _exit(124);
    }
    duration.tv_nsec = -1;
    if (thrd_sleep(&duration, &duration) >= 0 || errno != EINVAL) {
        _exit(125);
    }
    duration.tv_nsec = 1000000000;
    if (thrd_sleep(&duration, nullptr) >= 0 || errno != EINVAL) {
        _exit(126);
    }
    thrd_t notifier{};
    int    result{};
    g_target = thrd_current();
    duration = {1, 0};
    if (signal(SIGUSR1, Catch) != SIG_DFL || thrd_create(&notifier, Notify, nullptr) ||
        thrd_sleep(&duration, &duration) != -1 || errno != EINTR || duration.tv_sec != 0 ||
        duration.tv_nsec <= 0 || duration.tv_nsec >= 1000000000 || thrd_join(notifier, &result) ||
        result || __atomic_load_n(&g_signals, __ATOMIC_ACQUIRE) != 1) {
        _exit(128);
    }

    /*
     * Check the common clock path separately. A relative interval larger
     * than a second preserves its whole seconds, an absolute one has no remainder.
     */
    for (unsigned index = 0; index < 2; ++index) {
        timespec deadline{2, 0}, remaining{41, 42};
        if (index) {
            if (clock_gettime(CLOCK_MONOTONIC, &deadline)) {
                _exit(145);
            }
            deadline.tv_sec += 2;
        }
        if (thrd_create(&notifier, Notify, nullptr)) {
            _exit(146);
        }
        errno = EDOM;
        if (clock_nanosleep(CLOCK_MONOTONIC, index ? TIMER_ABSTIME : 0, &deadline, &remaining) !=
                EINTR ||
            errno != EDOM || thrd_join(notifier, &result) || result) {
            _exit(147);
        }
        if (index ? (remaining.tv_sec != 41 || remaining.tv_nsec != 42)
                  : (remaining.tv_sec != 1 || remaining.tv_nsec <= 0 ||
                     remaining.tv_nsec >= 1000000000)) {
            _exit(148);
        }
    }
}

}  // namespace

/**
 * @brief Runs the C synchronization and time probe.
 */
extern "C" [[noreturn]] void _start() noexcept {
    thrd_t thread{};
    int    result{};
    if (mtx_init(&g_lock, mtx_timed) || mtx_lock(&g_lock) || thrd_create(&thread, Busy, nullptr) ||
        thrd_join(thread, &result) || result != thrd_timedout || mtx_unlock(&g_lock)) {
        _exit(129);
    }
    mtx_destroy(&g_lock);
    if (mtx_init(&g_lock, mtx_recursive) || mtx_trylock(&g_lock) || mtx_lock(&g_lock) ||
        mtx_unlock(&g_lock) || mtx_unlock(&g_lock)) {
        _exit(130);
    }
    mtx_destroy(&g_lock);
    Conditions();
    Sleep();
    MeasureCycles("cwait", Cycle);
    _exit(85);
}
