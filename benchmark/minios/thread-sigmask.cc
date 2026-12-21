/**
 * @file thread-sigmask.cc
 * @brief Validates native signal sets, mask transactions and inheritance across schedulers.
 */

#include "user/include/errno.h"
#include "user/include/pthread.h"
#include "user/include/sched.h"
#include "user/include/signal.h"
#include "user/include/sys/mman.h"
#include "user/include/sys/wait.h"
#include "user/include/unistd.h"

namespace {

/**
 * @brief Exercises the low and high words and checks that failures preserve the set.
 */
void CheckSets() noexcept {
    sigset_t set{};
    sigset_t full{};
    errno = EBUSY;
    if (sigemptyset(&set) || sigfillset(&full)) {
        _exit(61);
    }
    for (int i = 1; i <= SIGRTMAX; ++i) {
        if (sigismember(&set, i) || sigismember(&full, i) != 1 || sigaddset(&set, i) ||
            sigaddset(&set, i) || sigismember(&set, i) != 1) {
            _exit(62);
        }
    }
    for (int i = SIGRTMAX; i > 0; --i) {
        if (sigdelset(&full, i) || sigdelset(&full, i) || sigismember(&full, i) ||
            sigismember(&set, i) != 1 || errno != EBUSY) {
            _exit(63);
        }
    }
    const int invalid[] = {-1, 0, SIGRTMAX + 1, 0x7fffffff};
    for (const auto number : invalid) {
        if (sigaddset(&full, number) != -1 || errno != EINVAL || full ||
            sigdelset(&set, number) != -1 || errno != EINVAL || set != UINT64_MAX ||
            sigismember(&set, number) != -1 || errno != EINVAL) {
            _exit(64);
        }
    }
}

/**
 * @brief Reads the calling thread's mask with a deliberately unused operation.
 * @return The exact native mask before any subsequent operation.
 */
sigset_t Current() noexcept {
    sigset_t current{};
    if (pthread_sigmask(-1, nullptr, &current)) {
        _exit(65);
    }
    return current;
}

/**
 * @brief Validates a full mask, invalid operations and bad-address rollback.
 * @param initial Mask to restore before testing inheritance.
 */
void CheckTransactions(sigset_t initial) noexcept {
    sigset_t full{};
    sigset_t old{};
    if (sigfillset(&full) || sigprocmask(SIG_SETMASK, &full, &old) || old != initial ||
        sigdelset(&full, SIGKILL) || sigdelset(&full, SIGSTOP) || Current() != full) {
        _exit(66);
    }
    errno = EBUSY;
    if (pthread_sigmask(37, &initial, &old) != EINVAL || errno != EBUSY || old != initial ||
        sigprocmask(-1, &initial, &old) != -1 || errno != EINVAL || old != initial ||
        sigprocmask(-1, nullptr, &old) || old != full || Current() != full) {
        _exit(67);
    }

    auto* memory =
        static_cast<sigset_t*>(mmap(nullptr, 4096, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    if (memory == MAP_FAILED || pthread_sigmask(SIG_SETMASK, memory, &old) != EFAULT ||
        sigprocmask(SIG_SETMASK, &initial, memory) != -1 || errno != EFAULT || Current() != full ||
        munmap(memory, 4096) || sigprocmask(SIG_SETMASK, &initial, &old) || old != full) {
        _exit(68);
    }
}

/**
 * @brief Alternates blocking and unblocking a high signal while sibling threads run.
 * @param argument Address of the creator's mask at thread creation.
 * @return The original argument after restoring the inherited mask.
 */
void* Worker(void* argument) noexcept {
    const auto inherited = *static_cast<const sigset_t*>(argument);
    sigset_t   extra{};
    if (Current() != inherited || sigemptyset(&extra) || sigaddset(&extra, SIGRTMAX)) {
        _exit(69);
    }
    for (unsigned i = 0; i < 8; ++i) {
        sigset_t old{};
        if (pthread_sigmask(SIG_BLOCK, &extra, &old) || old != inherited || sched_yield() ||
            pthread_sigmask(SIG_UNBLOCK, &extra, &old) || old != (inherited | extra)) {
            _exit(70);
        }
    }
    return Current() == inherited ? argument : nullptr;
}

/**
 * @brief Checks that child changes do not affect the parent and that reused slots start clean.
 * @param initial Signal mask to restore.
 */
void CheckInheritance(sigset_t initial) noexcept {
    sigset_t parent{};
    if (sigemptyset(&parent) || sigaddset(&parent, SIGUSR1) ||
        pthread_sigmask(SIG_SETMASK, &parent, nullptr)) {
        _exit(71);
    }
    const pid_t child = fork();
    if (!child) {
        _exit(Current() != parent || sigprocmask(SIG_UNBLOCK, &parent, nullptr) || Current());
    }
    int status = -1;
    if (child < 0 || waitpid(child, &status, 0) != child || status || Current() != parent) {
        _exit(72);
    }

    pthread_t workers[3]{};
    for (auto& worker : workers) {
        if (pthread_create(&worker, nullptr, Worker, &parent)) {
            _exit(73);
        }
    }
    if (pthread_sigmask(SIG_SETMASK, &initial, nullptr)) {
        _exit(74);
    }
    for (auto worker : workers) {
        void* result = nullptr;
        if (pthread_join(worker, &result) || result != &parent || Current() != initial) {
            _exit(75);
        }
    }
}

}  // namespace

/**
 * @brief Exits successfully only after all masks are restored.
 */
extern "C" [[noreturn]] void _start() noexcept {
    CheckSets();
    const auto initial = Current();
    CheckTransactions(initial);
    CheckInheritance(initial);
    _exit(53);
}
