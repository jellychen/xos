/**
 * @file thread-clock.cc
 * @brief Native clocks, sleep and private synchronization on the same timeline.
 */

#include "user/include/errno.h"
#include "user/include/pthread.h"
#include "user/include/semaphore.h"
#include "user/include/time.h"
#include "user/include/unistd.h"

namespace {

pthread_mutex_t  g_mutex   = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t   g_changed = PTHREAD_COND_INITIALIZER;
pthread_rwlock_t g_lock;
sem_t            g_gate;
bool             g_signaled;

/**
 * @brief Reads a normalized timestamp and checks errno preservation.
 * @param clock Clock selector.
 * @return Current timestamp.
 */
timespec Read(clockid_t clock) noexcept {
    timespec now{};
    errno = EIO;
    if (clock_gettime(clock, &now) || errno != EIO || now.tv_sec < 0 || now.tv_nsec < 0 ||
        now.tv_nsec >= 1000000000L) {
        _exit(151);
    }
    return now;
}

/**
 * @brief Computes a short absolute deadline, including a second boundary.
 * @param clock Clock selector.
 * @param milliseconds Positive interval shorter than one second.
 * @return Normalized deadline.
 */
timespec After(clockid_t clock, unsigned milliseconds) noexcept {
    auto end = Read(clock);
    end.tv_nsec += milliseconds * 1000000;
    if (end.tv_nsec >= 1000000000L) {
        ++end.tv_sec;
        end.tv_nsec -= 1000000000L;
    }
    return end;
}

/**
 * @brief Rejects a wake earlier than the supplied deadline.
 * @param clock Clock selector.
 * @param end Minimum expected time.
 */
void Reached(clockid_t clock, const timespec& end) noexcept {
    const auto now = Read(clock);
    if (now.tv_sec < end.tv_sec || (now.tv_sec == end.tv_sec && now.tv_nsec < end.tv_nsec)) {
        _exit(152);
    }
}

/**
 * @brief Sends the epoch and monotonic sample for comparison across launches.
 */
void Report() noexcept {
    const auto     wall     = Read(CLOCK_REALTIME);
    const auto     now      = Read(CLOCK_MONOTONIC);
    const unsigned fields[] = {
        static_cast<unsigned>(wall.tv_sec),
        static_cast<unsigned>(now.tv_sec),
        static_cast<unsigned>(now.tv_nsec)};
    char     text[27]{};
    unsigned length = 0;
    for (auto value : fields) {
        for (unsigned i = 0; i < 8; ++i) {
            text[length++] = "0123456789abcdef"[(value >> (28 - i * 4)) & 15];
        }
        text[length++] = ' ';
    }
    text[length - 1] = '\n';
    if (write(1, text, length) != static_cast<ssize_t>(length)) {
        _exit(153);
    }
}

/**
 * @brief Checks errors, relative sleep, past and future absolute deadlines.
 */
void SleepChecks() noexcept {
    timespec       untouched{42, 77};
    const timespec malformed{0, 1000000000L};
    const timespec interval{0, 2000000};
    if (clock_gettime(-1, &untouched) != -1 || errno != EINVAL || clock_getres(-1, nullptr) != -1 ||
        errno != EINVAL || nanosleep(&malformed, nullptr) != -1 || errno != EINVAL) {
        _exit(154);
    }
    errno = EIO;
    if (clock_nanosleep(CLOCK_MONOTONIC, 2, &interval, nullptr) != EINVAL || errno != EIO) {
        _exit(155);
    }
    const auto lower = After(CLOCK_MONOTONIC, 2);
    if (nanosleep(&interval, nullptr)) {
        _exit(156);
    }
    Reached(CLOCK_MONOTONIC, lower);
    for (int clock = CLOCK_REALTIME; clock <= CLOCK_MONOTONIC; ++clock) {
        timespec resolution{};
        if (clock_getres(clock, nullptr) || clock_getres(clock, &resolution) || resolution.tv_sec ||
            resolution.tv_nsec < 1 || resolution.tv_nsec > 1000000) {
            _exit(157);
        }
        const auto end = After(clock, 2);
        if (clock_nanosleep(clock, TIMER_ABSTIME, &end, &untouched) || errno != EIO ||
            clock_nanosleep(clock, TIMER_ABSTIME, &end, &untouched) || untouched.tv_sec != 42 ||
            untouched.tv_nsec != 77) {
            _exit(158);
        }
        Reached(clock, end);
    }
}

/**
 * @brief Times out on two held locks, then releases a parked peer before expiry.
 * @param cookie Identity expected by the joiner.
 * @return Original identity.
 */
void* Contend(void* cookie) noexcept {
    auto end = After(CLOCK_MONOTONIC, 2);
    if (pthread_mutex_clocklock(&g_mutex, CLOCK_MONOTONIC, &end) != ETIMEDOUT) {
        _exit(159);
    }
    Reached(CLOCK_MONOTONIC, end);
    end = After(CLOCK_REALTIME, 2);
    if (pthread_rwlock_timedrdlock(&g_lock, &end) != ETIMEDOUT) {
        _exit(160);
    }
    Reached(CLOCK_REALTIME, end);
    if (sem_post(&g_gate) || pthread_mutex_lock(&g_mutex)) {
        _exit(161);
    }
    g_signaled = true;
    if (pthread_cond_signal(&g_changed) || pthread_mutex_unlock(&g_mutex)) {
        _exit(162);
    }
    return cookie;
}

/**
 * @brief Exercises timeout cleanup, normal wake, reacquisition and destruction.
 */
void Contention() noexcept {
    if (sem_init(&g_gate, 0, 0) || pthread_rwlock_init(&g_lock, nullptr) ||
        pthread_rwlock_wrlock(&g_lock) || pthread_mutex_lock(&g_mutex)) {
        _exit(163);
    }
    auto end = After(CLOCK_REALTIME, 2);
    if (sem_timedwait(&g_gate, &end) != -1 || errno != ETIMEDOUT) {
        _exit(164);
    }
    Reached(CLOCK_REALTIME, end);
    end = After(CLOCK_MONOTONIC, 2);
    if (pthread_cond_clockwait(&g_changed, &g_mutex, CLOCK_MONOTONIC, &end) != ETIMEDOUT ||
        pthread_mutex_trylock(&g_mutex) != EBUSY) {
        _exit(165);
    }
    Reached(CLOCK_MONOTONIC, end);
    pthread_t thread{};
    if (pthread_create(&thread, nullptr, Contend, &g_gate)) {
        _exit(166);
    }
    end = After(CLOCK_MONOTONIC, 500);
    if (sem_clockwait(&g_gate, CLOCK_MONOTONIC, &end)) {
        _exit(167);
    }
    while (!g_signaled) {
        if (pthread_cond_clockwait(&g_changed, &g_mutex, CLOCK_MONOTONIC, &end)) {
            _exit(168);
        }
    }
    void* result{};
    if (pthread_mutex_unlock(&g_mutex) || pthread_rwlock_unlock(&g_lock) ||
        pthread_join(thread, &result) || result != &g_gate || sem_destroy(&g_gate) ||
        pthread_mutex_destroy(&g_mutex) || pthread_cond_destroy(&g_changed) ||
        pthread_rwlock_destroy(&g_lock)) {
        _exit(169);
    }
}

}  // namespace

/**
 * @brief Returns a distinct marker only after both clocks and all waiters pass.
 */
extern "C" [[noreturn]] void _start() noexcept {
    Report();
    SleepChecks();
    Contention();
    _exit(41);
}
