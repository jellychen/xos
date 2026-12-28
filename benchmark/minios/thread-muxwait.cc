/**
 * @file thread-muxwait.cc
 * @brief Exercises temporary signal masks, wakeups, timeout preservation and cancellation.
 */

#include "user/include/errno.h"
#include "user/include/poll.h"
#include "user/include/pthread.h"
#include "user/include/sched.h"
#include "user/include/sys/select.h"
#include "user/include/unistd.h"

namespace {

constexpr timespec    kZero{};
constexpr timespec    kDelay{0, 2000000};
volatile sig_atomic_t g_delivered;
volatile sig_atomic_t g_calls;
pthread_t             g_target;
int                   g_ends[2];
unsigned              g_ready;

/**
 * @brief Records a caught signal without changing errno.
 * @param number Delivered signal number.
 */
void Observe(int number) noexcept {
    g_delivered = number;
    g_calls     = g_calls + 1;
}

/**
 * @brief Samples the signal bit of the interrupted thread.
 * @return True if the original mask has been reinstated.
 */
bool Blocked() noexcept {
    sigset_t mask{};
    return !pthread_sigmask(0, nullptr, &mask) && sigismember(&mask, SIGUSR1) == 1;
}

/**
 * @brief Signals a parked peer or publishes data to its selected pipe.
 * @param mode Null to notify by signal, non-null to write a byte.
 * @return Original mode pointer.
 */
void* Notify(void* mode) noexcept {
    if (nanosleep(&kDelay, nullptr) ||
        (mode ? write(g_ends[1], "r", 1) != 1 : pthread_kill(g_target, SIGUSR1) != 0)) {
        _exit(61);
    }
    return mode;
}

/**
 * @brief Waits with a temporary empty mask and checks interrupted outputs.
 * @param sets Selects descriptor sets or poll entries.
 */
void Interrupt(bool sets) noexcept {
    sigset_t  empty{};
    pthread_t worker{};
    g_delivered = 0;
    if (pthread_create(&worker, nullptr, Notify, nullptr)) {
        _exit(62);
    }
    const timespec timeout{0, 50000000};
#if MINIOS_MODULE_select
    if (sets) {
        fd_set readers{};
        FD_SET(g_ends[0], &readers);
        const int result = pselect(g_ends[0] + 1, &readers, nullptr, nullptr, &timeout, &empty);
        if (result == 0) {
            _exit(63);
        }
        if (result != -1 || errno != EINTR || !FD_ISSET(g_ends[0], &readers)) {
            _exit(235);
        }
    } else
#else
    static_cast<void>(sets);
#endif
    {
        pollfd    entry{g_ends[0], POLLIN, 73};
        const int result = ppoll(&entry, 1, &timeout, &empty);
        if (result == 0) {
            _exit(64);
        }
        if (result != -1 || errno != EINTR || entry.revents != 73) {
            _exit(236);
        }
    }
    if (timeout.tv_nsec != 50000000 || !Blocked() || g_delivered != SIGUSR1 ||
        pthread_join(worker, nullptr)) {
        _exit(65);
    }
}

/**
 * @brief Checks that data can wake an indefinite wait and is consumed exactly once.
 * @param sets Selects the pselect path when available.
 */
void Wake(bool sets) noexcept {
    pthread_t worker{};
    sigset_t  empty{};
    if (pthread_create(&worker, nullptr, Notify, &empty)) {
        _exit(66);
    }
#if MINIOS_MODULE_select
    if (sets) {
        fd_set readers{};
        FD_SET(g_ends[0], &readers);
        if (pselect(g_ends[0] + 1, &readers, nullptr, nullptr, nullptr, &empty) != 1 ||
            !FD_ISSET(g_ends[0], &readers)) {
            _exit(67);
        }
    } else
#else
    static_cast<void>(sets);
#endif
    {
        pollfd entry{g_ends[0], POLLIN, 0};
        if (ppoll(&entry, 1, nullptr, &empty) != 1 || entry.revents != POLLIN) {
            _exit(68);
        }
    }
    char byte = 0;
    if (!Blocked() || read(g_ends[0], &byte, 1) != 1 || byte != 'r' ||
        pthread_join(worker, nullptr)) {
        _exit(69);
    }
}

/**
 * @brief Samples the empty wait deadline and the pending-before-entry case.
 */
void Timeout() noexcept {
    sigset_t       empty{};
    const timespec invalid{0, 1000000000};
    timespec       start{};
    timespec       finish{};
    if (ppoll(nullptr, 0, &invalid, &empty) != -1 || errno != EINVAL || !Blocked() ||
        clock_gettime(CLOCK_MONOTONIC, &start) || ppoll(nullptr, 0, &kDelay, &empty) ||
        clock_gettime(CLOCK_MONOTONIC, &finish) || !Blocked() ||
        (finish.tv_sec - start.tv_sec) * 1000000000L + finish.tv_nsec - start.tv_nsec <
            kDelay.tv_nsec) {
        _exit(70);
    }
    g_delivered = 0;
    if (raise(SIGUSR1) || g_delivered || ppoll(nullptr, 0, &kZero, &empty) != -1 ||
        errno != EINTR || !Blocked() || g_delivered != SIGUSR1) {
        _exit(71);
    }
#if MINIOS_MODULE_select
    g_delivered = 0;
    if (raise(SIGUSR1) || pselect(0, nullptr, nullptr, nullptr, &kZero, &empty) != -1 ||
        errno != EINTR || !Blocked() || g_delivered != SIGUSR1) {
        _exit(72);
    }
#endif
}

/**
 * @brief Queues a temporarily blocked signal before waking the reader.
 * @param data Unused thread argument.
 * @return Original argument after both notifications.
 */
void* SignalThenWrite(void* data) noexcept {
    if (nanosleep(&kDelay, nullptr) || pthread_kill(g_target, SIGUSR1) ||
        write(g_ends[1], "s", 1) != 1) {
        _exit(77);
    }
    return data;
}

/**
 * @brief Confirms that readiness survives delayed signal delivery and that errors restore masks.
 * @param blocked Caller mask containing SIGUSR1.
 */
void Restore(const sigset_t& blocked) noexcept {
    sigset_t  empty{};
    pthread_t worker{};
    pollfd    entry{g_ends[0], POLLIN, 0};
    g_delivered = 0;
    g_calls     = 0;
    if (pthread_sigmask(SIG_UNBLOCK, &blocked, nullptr) ||
        pthread_create(&worker, nullptr, SignalThenWrite, nullptr)) {
        _exit(78);
    }
    char byte = 0;
    if (ppoll(&entry, 1, nullptr, &blocked) != 1 || entry.revents != POLLIN ||
        read(g_ends[0], &byte, 1) != 1 || byte != 's' || pthread_join(worker, nullptr) ||
        Blocked() || g_delivered != SIGUSR1 || g_calls != 1 ||
        pthread_sigmask(SIG_BLOCK, &blocked, nullptr)) {
        _exit(79);
    }
    const timespec large{__LONG_MAX__, 999999999L};
    entry = {g_ends[1], POLLOUT, 0};
    if (ppoll(&entry, 1, &large, &empty) != 1 || !(entry.revents & POLLOUT) || !Blocked()) {
        _exit(80);
    }
#if MINIOS_MODULE_select
    fd_set bad{};
    FD_SET(FD_SETSIZE - 1, &bad);
    if (pselect(FD_SETSIZE, &bad, nullptr, nullptr, &kZero, &empty) != -1 || errno != EBADF ||
        !FD_ISSET(FD_SETSIZE - 1, &bad) || !Blocked()) {
        _exit(81);
    }
#endif
}

/**
 * @brief Remains parked until cancellation is delivered.
 * @param mode Selects pselect or ppoll.
 * @return Null only if the indefinite wait returned unexpectedly.
 */
void* Park(void* mode) noexcept {
    sigset_t empty{};
    __atomic_store_n(&g_ready, 1u, __ATOMIC_RELEASE);
#if MINIOS_MODULE_select
    if (mode) {
        pselect(0, nullptr, nullptr, nullptr, nullptr, &empty);
        return nullptr;
    }
#else
    static_cast<void>(mode);
#endif
    ppoll(nullptr, 0, nullptr, &empty);
    return nullptr;
}

/**
 * @brief Checks cancellation before and during a wait without a watched descriptor.
 * @param mode Selects the waiting operation.
 */
void Cancel(void* mode) noexcept {
    pthread_t worker{};
    void*     result = nullptr;
    __atomic_store_n(&g_ready, 0u, __ATOMIC_RELEASE);
    if (pthread_create(&worker, nullptr, Park, mode)) {
        _exit(73);
    }
    while (!__atomic_load_n(&g_ready, __ATOMIC_ACQUIRE)) {
        sched_yield();
    }
    if (pthread_cancel(worker) || pthread_join(worker, &result) || result != PTHREAD_CANCELED) {
        _exit(74);
    }
}

}  // namespace

/**
 * @brief Requires all blocked operations to leave the original mask intact.
 */
extern "C" [[noreturn]] void _start() noexcept {
    g_target = pthread_self();
    sigset_t         blocked{};
    struct sigaction action{};
    action.sa_handler = Observe;
    if (pipe(g_ends) || sigaction(SIGUSR1, &action, nullptr) || sigaddset(&blocked, SIGUSR1) ||
        pthread_sigmask(SIG_BLOCK, &blocked, nullptr)) {
        _exit(75);
    }
    Timeout();
    Restore(blocked);
    Interrupt(false);
    Wake(false);
    Cancel(nullptr);
#if MINIOS_MODULE_select
    Interrupt(true);
    Wake(true);
    Cancel(&blocked);
#endif
    _exit(close(g_ends[0]) || close(g_ends[1]) ? 76 : 60);
}
