/**
 * @file thread-handlers.cc
 * @brief Verifies native handler entry, nested delivery, return and disposition inheritance.
 */

#include "user/include/errno.h"
#include "user/include/pthread.h"
#include "user/include/signal.h"
#include "user/include/sys/mman.h"
#include "user/include/sys/wait.h"
#include "user/include/unistd.h"

namespace {

volatile sig_atomic_t g_count;
volatile sig_atomic_t g_depth;
volatile sig_atomic_t g_maxDepth;
uintptr_t             g_base;
int*                  g_local;

/**
 * @brief Raises the same signal once to distinguish deferred and nested callbacks.
 * @param number Delivered user signal.
 */
void Nested(int number) noexcept {
    g_depth = g_depth + 1;
    if (g_depth > g_maxDepth) {
        g_maxDepth = g_depth;
    }
    g_count = g_count + 1;
    if (number != SIGUSR1 || (g_count == 1 && raise(SIGUSR1))) {
        _exit(61);
    }
    g_depth = g_depth - 1;
}

/**
 * @brief Checks that the interrupted thread retains its mask and local storage.
 * @param number Signal being delivered.
 * @param info Sender identity, cause and queued payload.
 * @param context Saved machine context provided to the callback.
 */
void Extended(int number, siginfo_t* info, void* context) noexcept {
    stack_t  active{};
    sigset_t mask{};
    auto     address = reinterpret_cast<uintptr_t>(&active);
    if (number != SIGRTMAX || !context || info->si_signo != number || info->si_pid != getpid() ||
        info->si_code != SI_QUEUE || info->si_value.sival_int != 735 || address < g_base ||
        address - g_base >= SIGSTKSZ || &errno != g_local || sigaltstack(nullptr, &active) ||
        active.ss_flags != SS_ONSTACK || reinterpret_cast<uintptr_t>(active.ss_sp) != g_base ||
        active.ss_size != SIGSTKSZ || sigaltstack(&active, nullptr) != -1 || errno != EPERM ||
        sigprocmask(0, nullptr, &mask) || sigismember(&mask, number) != 1 ||
        sigismember(&mask, SIGUSR2) != 1 || sigismember(&mask, SIGKILL)) {
        _exit(62);
    }
    g_count = 1;
}

/**
 * @brief Checks invalid stack settings, action masks, reset on entry and alternate stack release.
 */
void Alternate() noexcept {
    auto* memory =
        mmap(nullptr, SIGSTKSZ, PROT_READ | PROT_WRITE, MAP_ANONYMOUS | MAP_PRIVATE, -1, 0);
    g_base  = reinterpret_cast<uintptr_t>(memory);
    g_local = &errno;
    stack_t previous{};
    stack_t stack{memory, 0, MINSIGSTKSZ - 1};
    if (memory == MAP_FAILED || sigaltstack(&stack, nullptr) != -1 || errno != ENOMEM) {
        _exit(63);
    }
    stack.ss_size = SIGSTKSZ;
    struct sigaction action{};
    action.sa_sigaction = Extended;
    action.sa_flags     = SA_SIGINFO | SA_ONSTACK | SA_RESETHAND;
    if (sigaltstack(&stack, &previous) || previous.ss_flags != SS_DISABLE ||
        sigaddset(&action.sa_mask, SIGUSR2) || sigaddset(&action.sa_mask, SIGKILL) ||
        sigaction(SIGRTMAX, &action, nullptr) || sigqueue(getpid(), SIGRTMAX, {.sival_int = 735}) ||
        g_count != 1 || sigaction(SIGRTMAX, nullptr, &action) || action.sa_handler != SIG_DFL) {
        _exit(64);
    }
    sigset_t mask{};
    if (sigprocmask(0, nullptr, &mask) || sigismember(&mask, SIGUSR2) ||
        sigismember(&mask, SIGRTMAX) || sigaltstack(&previous, &stack) || stack.ss_flags ||
        stack.ss_sp != memory || munmap(memory, SIGSTKSZ)) {
        _exit(65);
    }
}

/**
 * @brief Compares recursive and deferred delivery and verifies failed updates are atomic.
 * @param flags SA_NODEFER or zero.
 * @param depth Expected maximum callback nesting.
 */
void Recursion(unsigned flags, int depth) noexcept {
    struct sigaction action{};
    action.sa_handler = Nested;
    action.sa_flags   = flags;
    g_count           = 0;
    g_maxDepth        = 0;
    if (sigaction(SIGKILL, &action, nullptr) != -1 || errno != EINVAL ||
        sigaction(SIGSTOP, &action, nullptr) != -1 || errno != EINVAL ||
        sigaction(0, &action, nullptr) != -1 || errno != EINVAL ||
        sigaction(SIGUSR1, &action, nullptr) || raise(SIGUSR1) || g_count != 2 ||
        g_maxDepth != depth || g_depth) {
        _exit(66);
    }
}

/**
 * @brief Checks handler inheritance, parent isolation and removal of an ignored pending signal.
 */
void Inherit() noexcept {
    const auto child = fork();
    if (!child) {
        if (raise(SIGUSR1) || g_count != 3 || signal(SIGUSR1, SIG_IGN) != Nested ||
            raise(SIGUSR1) || g_count != 3) {
            _exit(67);
        }
        _exit(0);
    }
    int      status = 0;
    sigset_t set{};
    sigset_t pending{};
    if (child < 0 || waitpid(child, &status, 0) != child || status || g_count != 2 ||
        sigaddset(&set, SIGUSR1) || sigprocmask(SIG_BLOCK, &set, nullptr) || raise(SIGUSR1) ||
        sigpending(&pending) || sigismember(&pending, SIGUSR1) != 1 ||
        signal(SIGUSR1, SIG_IGN) != Nested || sigpending(&pending) ||
        sigismember(&pending, SIGUSR1) || sigprocmask(SIG_UNBLOCK, &set, nullptr) ||
        signal(SIGUSR1, SIG_DFL) != SIG_IGN) {
        _exit(68);
    }
}

volatile sig_atomic_t g_child;
volatile sig_atomic_t g_status;
volatile sig_atomic_t g_reason;

/**
 * @brief Captures child metadata without consuming the wait status.
 * @param number Expected SIGCHLD signal.
 * @param info Child PID, reason and associated exit status.
 * @param context Interrupted register context.
 */
void ChildEvent(int number, siginfo_t* info, void* context) noexcept {
    if (number != SIGCHLD || info->si_signo != SIGCHLD || !context) {
        _exit(69);
    }
    g_child  = info->si_pid;
    g_status = info->si_status;
    g_reason = info->si_code;
}

/**
 * @brief Checks child notification, interruptible wait restart and automatic collection.
 * @param flags Parent-selected notification policy.
 */
void Children(unsigned flags) noexcept {
    g_child = 0;
    struct sigaction action{};
    action.sa_sigaction = ChildEvent;
    action.sa_flags     = SA_SIGINFO | SA_RESTART | flags;
    if (sigaction(SIGCHLD, &action, nullptr)) {
        _exit(70);
    }
    const auto child = fork();
    if (!child) {
        if (raise(SIGSTOP)) {
            _exit(71);
        }
        _exit(29);
    }
    int status = 0;
    if (child < 0 || waitpid(child, &status, WUNTRACED) != child || !WIFSTOPPED(status) ||
        WSTOPSIG(status) != SIGSTOP) {
        _exit(72);
    }
    if (flags & SA_NOCLDSTOP) {
        if (g_child) {
            _exit(73);
        }
    } else if (g_child != child || g_reason != CLD_STOPPED || g_status != SIGSTOP) {
        _exit(74);
    }
    if (kill(child, SIGCONT)) {
        _exit(75);
    }
    const auto collected = waitpid(child, &status, 0);
    if (flags & SA_NOCLDWAIT) {
        if (collected != -1 || errno != ECHILD) {
            _exit(76);
        }
    } else if (collected != child || !WIFEXITED(status) || WEXITSTATUS(status) != 29) {
        _exit(77);
    }
    if (g_child != child || g_reason != CLD_EXITED || g_status != 29 || wait(nullptr) != -1 ||
        errno != ECHILD) {
        _exit(78);
    }
}

}  // namespace

/**
 * @brief Runs handler tests in a process with initially default dispositions.
 */
extern "C" [[noreturn]] void _start() noexcept {
    Alternate();
    Recursion(0, 1);
    Recursion(SA_NODEFER, 2);
    Inherit();
    Children(0);
    Children(SA_NOCLDSTOP | SA_NOCLDWAIT);
    _exit(56);
}
