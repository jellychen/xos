/**
 * @file thread-sigwait.cc
 * @brief Exercises synchronous signal delivery, queued data and cancellation on all targets.
 */

#include "user/include/errno.h"
#include "user/include/pthread.h"
#include "user/include/sched.h"
#include "user/include/signal.h"
#include "user/include/sys/mman.h"
#include "user/include/sys/wait.h"
#include "user/include/unistd.h"

namespace {

sigset_t g_set{};
unsigned g_ready;
unsigned g_received;

/**
 * @brief Checks pending membership without removing an occurrence.
 * @param number Signal being checked.
 * @param expected Whether an occurrence must be present.
 */
void Pending(int number, bool expected) noexcept {
    sigset_t pending{};
    if (sigpending(&pending) || sigismember(&pending, number) != expected) {
        _exit(62);
    }
}

/**
 * @brief Sends one occurrence from this process and checks the first value survives overflow.
 */
void Queue() noexcept {
    const auto         self = getpid();
    const union sigval last{.sival_int = 193};
    const union sigval first{.sival_int = 482};
    if (kill(self, 0) || pthread_kill(pthread_self(), 0) || sigqueue(self, 0, first) ||
        kill(0x7fffffff, 0) != -1 || errno != ESRCH || sigqueue(self, SIGRTMAX + 1, first) != -1 ||
        errno != EINVAL || pthread_kill(pthread_self(), -1) != EINVAL ||
        sigqueue(self, SIGRTMAX, last) || sigqueue(self, SIGRTMIN, first)) {
        _exit(63);
    }
    Pending(SIGRTMIN, true);
    Pending(SIGRTMAX, true);
    auto* hidden =
        static_cast<siginfo_t*>(mmap(nullptr, 4096, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    if (hidden == MAP_FAILED || sigwaitinfo(&g_set, hidden) != -1 || errno != EFAULT ||
        munmap(hidden, 4096)) {
        _exit(64);
    }
    siginfo_t info{};
    if (sigwaitinfo(&g_set, &info) != SIGRTMIN || info.si_signo != SIGRTMIN ||
        info.si_code != SI_QUEUE || info.si_pid != self || info.si_value.sival_int != 482 ||
        sigwaitinfo(&g_set, &info) != SIGRTMAX || info.si_value.sival_int != 193) {
        _exit(65);
    }
    Pending(SIGRTMAX, false);
    for (int n = 0; n < 32; ++n) {
        if (sigqueue(self, SIGRTMIN, {.sival_int = n})) {
            _exit(66);
        }
    }
    if (sigqueue(self, SIGRTMAX, last) != -1 || errno != EAGAIN) {
        _exit(67);
    }
    Pending(SIGRTMAX, false);
    for (int n = 0; n < 32; ++n) {
        if (sigwaitinfo(&g_set, &info) != SIGRTMIN || info.si_value.sival_int != n) {
            _exit(68);
        }
        Pending(SIGRTMIN, n != 31);
    }

    int token = 7;
    if (sigqueue(self, SIGRTMAX, {.sival_ptr = &token}) || sigwaitinfo(&g_set, &info) != SIGRTMAX ||
        info.si_value.sival_ptr != &token) {
        _exit(69);
    }
}

/**
 * @brief Exercises coalescing, direct error returns and a monotonic timeout.
 */
void Timing() noexcept {
    constexpr timespec zero{};
    constexpr timespec brief{0, 2000000};
    constexpr timespec invalid{0, 1000000000};
    timespec           start{};
    timespec           finish{};
    int                number = -1;
    if (raise(SIGUSR1) || raise(SIGUSR1)) {
        _exit(70);
    }
    Pending(SIGUSR1, true);
    errno = EBUSY;
    if (sigwait(&g_set, &number) || errno != EBUSY || number != SIGUSR1 ||
        sigtimedwait(&g_set, nullptr, &zero) != -1 || errno != EAGAIN ||
        sigtimedwait(&g_set, nullptr, &invalid) != -1 || errno != EINVAL ||
        clock_gettime(CLOCK_MONOTONIC, &start) || sigtimedwait(&g_set, nullptr, &brief) != -1 ||
        errno != EAGAIN || clock_gettime(CLOCK_MONOTONIC, &finish) ||
        (finish.tv_sec - start.tv_sec) * 1000000000LL + finish.tv_nsec - start.tv_nsec < 2000000) {
        _exit(71);
    }
}

/**
 * @brief Tests fork isolation, sender identity and termination when unblocking a pending signal.
 */
void CrossProcess() noexcept {
    if (raise(SIGUSR2)) {
        _exit(72);
    }
    /*
     * Do not charge the child's startup and isolation check to the signal
     * deadline. The sender still sleeps for one millisecond after publication.
     */
    int ready[2]{};
    if (pipe(ready)) {
        _exit(235);
    }
    const auto child = fork();
    if (!child) {
        Pending(SIGUSR2, false);
        const timespec pause{0, 1000000};
        if (close(ready[0]) || write(ready[1], "r", 1) != 1 || close(ready[1]) ||
            nanosleep(&pause, nullptr) || sigqueue(getppid(), SIGRTMIN, {.sival_int = 42}) ||
            raise(SIGUSR1)) {
            _exit(73);
        }
        Pending(SIGUSR1, true);
        sigprocmask(SIG_UNBLOCK, &g_set, nullptr);
        _exit(74);
    }
    siginfo_t      info{};
    const timespec limit{0, 20000000};
    sigset_t       receive{};
    char           token{};
    if (child < 0 || close(ready[1]) || read(ready[0], &token, 1) != 1 || token != 'r' ||
        close(ready[0]) || sigemptyset(&receive) || sigaddset(&receive, SIGRTMIN)) {
        _exit(231);
    }

    /*
     * Keep the original deadline and distinguish a missed wakeup from a
     * wrong sender or payload, including when the host is under contention.
     */
    timespec start{}, finish{};
    if (clock_gettime(CLOCK_MONOTONIC, &start)) {
        _exit(236);
    }
    const int received = sigtimedwait(&receive, &info, &limit);
    if (received == -1) {
        if (errno != EAGAIN) {
            _exit(232);
        }
        if (clock_gettime(CLOCK_MONOTONIC, &finish) ||
            (finish.tv_sec - start.tv_sec) * 1000000000LL + finish.tv_nsec - start.tv_nsec <
                limit.tv_nsec) {
            _exit(237);
        }

        /*
         * A late sender still fails. Distinguish a genuine expiration with a
         * queued signal from loss or abnormal termination before the send.
         */
        int            status{};
        const timespec immediate{};
        if (waitpid(child, &status, 0) != child || !WIFSIGNALED(status) ||
            WTERMSIG(status) != SIGUSR1 || sigtimedwait(&receive, &info, &immediate) != SIGRTMIN ||
            info.si_pid != child || info.si_code != SI_QUEUE || info.si_value.sival_int != 42) {
            _exit(238);
        }
        _exit(75);
    }
    if (received != SIGRTMIN || info.si_code != SI_QUEUE) {
        _exit(233);
    }
    if (info.si_value.sival_int != 42 || info.si_pid != child) {
        _exit(234);
    }
    int status = 0;
    if (waitpid(child, &status, 0) != child || !WIFSIGNALED(status) ||
        WTERMSIG(status) != SIGUSR1 || sigwaitinfo(&g_set, nullptr) != SIGUSR2) {
        _exit(76);
    }
}

/**
 * @brief Awaits one blocked signal shared with the other test threads.
 * @param argument Optional expected number for a specifically directed signal.
 * @return Original argument on successful receipt.
 */
void* Receiver(void* argument) noexcept {
    __atomic_add_fetch(&g_ready, 1u, __ATOMIC_RELEASE);
    int number = -1;
    if (sigwait(&g_set, &number) || (argument && number != *static_cast<int*>(argument))) {
        _exit(77);
    }
    __atomic_add_fetch(&g_received, 1u, __ATOMIC_RELEASE);
    return argument;
}

/**
 * @brief Yields until the workers publish the expected step.
 * @param counter Counter written by the receiving threads.
 * @param expected Required count.
 */
void WaitFor(unsigned& counter, unsigned expected) noexcept {
    while (__atomic_load_n(&counter, __ATOMIC_ACQUIRE) < expected) {
        sched_yield();
    }
}

/**
 * @brief Leaves one unjoined worker that can be addressed until collection.
 * @param argument Unused test argument.
 * @return Null on normal exit.
 */
void* ExitWorker(void* argument) noexcept {
    return argument;
}

/**
 * @brief Confirms receiver selection, cancellation and one recipient per process occurrence.
 */
void Competition() noexcept {
    pthread_t first{};
    pthread_t second{};
    int       one = SIGUSR1;
    int       two = SIGUSR2;
    if (pthread_create(&first, nullptr, Receiver, &one) ||
        pthread_create(&second, nullptr, Receiver, &two)) {
        _exit(78);
    }
    WaitFor(g_ready, 2);
    void* result = nullptr;
    if (pthread_kill(second, SIGUSR2) || pthread_join(second, &result) || result != &two ||
        pthread_kill(first, SIGUSR1) || pthread_join(first, &result) || result != &one) {
        _exit(79);
    }
    if (pthread_create(&first, nullptr, Receiver, nullptr) ||
        pthread_create(&second, nullptr, Receiver, nullptr)) {
        _exit(80);
    }
    WaitFor(g_ready, 4);
    if (kill(getpid(), SIGUSR1)) {
        _exit(81);
    }
    WaitFor(g_received, 3);
    if (kill(getpid(), SIGUSR2) || pthread_join(first, nullptr) || pthread_join(second, nullptr) ||
        __atomic_load_n(&g_received, __ATOMIC_ACQUIRE) != 4) {
        _exit(82);
    }
    Pending(SIGUSR1, false);
    Pending(SIGUSR2, false);

    if (pthread_create(&first, nullptr, Receiver, nullptr)) {
        _exit(83);
    }
    WaitFor(g_ready, 5);
    if (sched_yield() || pthread_cancel(first) || pthread_join(first, &result) ||
        result != PTHREAD_CANCELED || kill(getpid(), SIGUSR1) ||
        sigwaitinfo(&g_set, nullptr) != SIGUSR1) {
        _exit(84);
    }

    const timespec brief{0, 1000000};
    if (pthread_create(&first, nullptr, ExitWorker, nullptr) || nanosleep(&brief, nullptr) ||
        pthread_kill(first, SIGUSR1) || pthread_join(first, nullptr)) {
        _exit(88);
    }
    Pending(SIGUSR1, false);
}

/**
 * @brief Checks a blocked signal produced by the pipe implementation.
 */
void BrokenPipe() noexcept {
    int ends[2];
    if (pipe(ends) || close(ends[0]) || write(ends[1], "x", 1) != -1 || errno != EPIPE ||
        close(ends[1])) {
        _exit(85);
    }
    Pending(SIGPIPE, true);
    if (sigwaitinfo(&g_set, nullptr) != SIGPIPE) {
        _exit(86);
    }
}

}  // namespace

/**
 * @brief Exercises both process and thread queues before restoring the initial mask.
 */
extern "C" [[noreturn]] void _start() noexcept {
    sigset_t original{};
    if (sigemptyset(&g_set) || sigaddset(&g_set, SIGUSR1) || sigaddset(&g_set, SIGUSR2) ||
        sigaddset(&g_set, SIGPIPE) || sigaddset(&g_set, SIGRTMIN) || sigaddset(&g_set, SIGRTMAX) ||
        pthread_sigmask(SIG_BLOCK, &g_set, &original)) {
        _exit(61);
    }
    Queue();
    Timing();
    CrossProcess();
    Competition();
    BrokenPipe();
    if (pthread_sigmask(SIG_SETMASK, &original, nullptr)) {
        _exit(87);
    }
    _exit(54);
}
