/**
 * @file thread-interrupt.cc
 * @brief Verifies signal interruption and restart across real user threads.
 */

#include "user/include/errno.h"
#include "user/include/pthread.h"
#include "user/include/sched.h"
#include "user/include/signal.h"
#include "user/include/time.h"
#include "user/include/unistd.h"

namespace {

volatile sig_atomic_t g_count;
pthread_t             g_target;
int                   g_writer = -1;
unsigned              g_handled;

/**
 * @brief Confirms delivery to the intended waiting thread.
 * @param number Thread-directed signal.
 */
void Observe(int number) noexcept {
    if (number != SIGUSR1 || pthread_self() != g_target) {
        _exit(61);
    }
    g_count = g_count + 1;
    __atomic_store_n(&g_handled, 1u, __ATOMIC_RELEASE);
}

/**
 * @brief Notifies a suspended peer and writes only after its callback has run.
 * @param data Unused argument.
 * @return Null on completed notification.
 */
void* Notify(void* data) noexcept {
    constexpr timespec delay{0, 1000000};
    if (nanosleep(&delay, nullptr) || pthread_kill(g_target, SIGUSR1)) {
        _exit(62);
    }
    while (!__atomic_load_n(&g_handled, __ATOMIC_ACQUIRE)) {
        sched_yield();
    }
    if (g_writer >= 0 && write(g_writer, "x", 1) != 1) {
        _exit(63);
    }
    return data;
}

/**
 * @brief Tests atomic mask substitution, a pending signal and an asynchronous pause.
 */
void Suspend() noexcept {
    sigset_t  blocked{};
    sigset_t  original{};
    sigset_t  after{};
    pthread_t worker{};
    if (signal(SIGUSR1, Observe) != SIG_DFL || sigaddset(&blocked, SIGUSR1) ||
        pthread_sigmask(SIG_BLOCK, &blocked, &original) || raise(SIGUSR1) || g_count ||
        sigsuspend(&original) != -1 || errno != EINTR || g_count != 1 ||
        pthread_sigmask(0, nullptr, &after) || sigismember(&after, SIGUSR1) != 1 ||
        pthread_sigmask(SIG_SETMASK, &original, nullptr)) {
        _exit(64);
    }
    __atomic_store_n(&g_handled, 0u, __ATOMIC_RELEASE);
    if (pthread_create(&worker, nullptr, Notify, nullptr) || pause() != -1 || errno != EINTR ||
        g_count != 2 || pthread_join(worker, nullptr)) {
        _exit(65);
    }
}

/**
 * @brief Interrupts an empty pipe read with and without automatic restart.
 * @param restart Whether the original call should complete after notification.
 */
void Pipe(bool restart) noexcept {
    pthread_t        worker{};
    int              ends[2];
    struct sigaction action{};
    action.sa_handler = Observe;
    action.sa_flags   = restart ? SA_RESTART : 0;
    if (sigaction(SIGUSR1, &action, nullptr) || pipe(ends)) {
        _exit(66);
    }
    g_writer = ends[1];
    __atomic_store_n(&g_handled, 0u, __ATOMIC_RELEASE);
    if (pthread_create(&worker, nullptr, Notify, nullptr)) {
        _exit(67);
    }
    char       byte   = 0;
    const auto result = read(ends[0], &byte, 1);
    if (restart ? result != 1 : (result != -1 || errno != EINTR || read(ends[0], &byte, 1) != 1)) {
        _exit(68);
    }
    if (byte != 'x' || pthread_join(worker, nullptr) || close(ends[0]) || close(ends[1])) {
        _exit(69);
    }
}

}  // namespace

/**
 * @brief Runs the suspension and restart cases with one persistent signal receiver.
 */
extern "C" [[noreturn]] void _start() noexcept {
    g_target = pthread_self();
    Suspend();
    Pipe(false);
    Pipe(true);
    _exit(g_count == 4 ? 57 : 70);
}
