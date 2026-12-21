/**
 * @file thread-sigstack.cc
 * @brief Tests concurrent alternate stacks, failed updates and cancellation during suspension.
 */

#include "user/include/errno.h"
#include "user/include/pthread.h"
#include "user/include/sched.h"
#include "user/include/signal.h"
#include "user/include/sys/mman.h"
#include "user/include/unistd.h"

namespace {

constexpr unsigned kThreads = 2;
constexpr size_t   kBytes   = 8192;
unsigned char*     g_memory;
unsigned           g_ready;
unsigned           g_counts[kThreads];
int*               g_locals[kThreads];

/**
 * @brief Confirms that the callback is using the stack and thread storage of its caller.
 * @param number Thread-directed signal.
 */
void Observe(int number) noexcept {
    stack_t    active{};
    const auto address = reinterpret_cast<uintptr_t>(&active);
    const auto base    = reinterpret_cast<uintptr_t>(g_memory);
    const auto index   = (address - base) / kBytes;
    if (number != SIGUSR2 || index >= kThreads || sigaltstack(nullptr, &active) ||
        active.ss_flags != SS_ONSTACK || active.ss_sp != g_memory + index * kBytes ||
        active.ss_size != kBytes || &errno != g_locals[index] || errno != EBUSY) {
        _exit(61);
    }
    __atomic_add_fetch(&g_counts[index], 1u, __ATOMIC_RELAXED);
}

/**
 * @brief Registers one stack, then keeps both registrations alive until both workers are ready.
 * @param data Stack index encoded as a pointer to the assigned memory.
 * @return Original stack pointer on successful completion.
 */
void* Worker(void* data) noexcept {
    const auto index = (static_cast<unsigned char*>(data) - g_memory) / kBytes;
    stack_t    stack{data, 0, kBytes};
    stack_t    original{};
    if (sigaltstack(&stack, &original) || original.ss_flags != SS_DISABLE) {
        _exit(62);
    }
    g_locals[index] = &errno;
    __atomic_add_fetch(&g_ready, 1u, __ATOMIC_ACQ_REL);
    while (__atomic_load_n(&g_ready, __ATOMIC_ACQUIRE) != kThreads) {
        sched_yield();
    }
    for (unsigned i = 1; i <= 8; ++i) {
        errno = EBUSY;
        if (raise(SIGUSR2) || errno != EBUSY ||
            __atomic_load_n(&g_counts[index], __ATOMIC_RELAXED) != i) {
            _exit(63);
        }
    }
    if (sigaltstack(&original, &stack) || stack.ss_flags || stack.ss_sp != data) {
        _exit(64);
    }
    return data;
}

/**
 * @brief Exercises rejected input and output mappings without changing the previous stack.
 */
void Rollback() noexcept {
    auto*            hidden = mmap(nullptr, 4096, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    stack_t          stack{g_memory, 0, kBytes};
    stack_t          old{};
    struct sigaction action{};
    action.sa_handler = Observe;
    action.sa_flags   = SA_ONSTACK;
    if (hidden == MAP_FAILED || sigaltstack(&stack, static_cast<stack_t*>(hidden)) != -1 ||
        errno != EFAULT || sigaltstack(nullptr, &old) || old.ss_flags != SS_DISABLE ||
        sigsuspend(static_cast<const sigset_t*>(hidden)) != -1 || errno != EFAULT ||
        munmap(hidden, 4096) || sigaction(SIGUSR2, &action, nullptr)) {
        _exit(65);
    }
    action.sa_handler = SIG_IGN;
    action.sa_flags   = 0x20000000u;
    if (sigaction(SIGUSR2, &action, nullptr) != -1 || errno != EINVAL ||
        sigaction(SIGUSR2, nullptr, &action) || action.sa_handler != Observe ||
        !(action.sa_flags & SA_ONSTACK)) {
        _exit(66);
    }
}

/**
 * @brief Waits indefinitely until cancellation occurs before or during the suspension.
 * @param data Unused argument.
 * @return Never returns under the expected cancellation policy.
 */
void* Park(void* data) noexcept {
    sigset_t empty{};
    __atomic_store_n(&g_ready, 1u, __ATOMIC_RELEASE);
    sigsuspend(&empty);
    return data;
}

}  // namespace

/**
 * @brief Verifies independent storage, teardown and cancellation with a shared disposition.
 */
extern "C" [[noreturn]] void _start() noexcept {
    g_memory = static_cast<unsigned char*>(mmap(
        nullptr, kThreads * kBytes, PROT_READ | PROT_WRITE, MAP_ANONYMOUS | MAP_PRIVATE, -1, 0));
    if (g_memory == MAP_FAILED) {
        _exit(67);
    }
    Rollback();
    pthread_t workers[kThreads]{};
    for (unsigned i = 0; i < kThreads; ++i) {
        if (pthread_create(&workers[i], nullptr, Worker, g_memory + i * kBytes)) {
            _exit(68);
        }
    }
    void* result = nullptr;
    for (unsigned i = 0; i < kThreads; ++i) {
        if (pthread_join(workers[i], &result) || result != g_memory + i * kBytes) {
            _exit(69);
        }
    }
    __atomic_store_n(&g_ready, 0u, __ATOMIC_RELAXED);
    if (munmap(g_memory, kThreads * kBytes) || pthread_create(workers, nullptr, Park, nullptr)) {
        _exit(70);
    }
    while (!__atomic_load_n(&g_ready, __ATOMIC_ACQUIRE)) {
        sched_yield();
    }
    if (pthread_cancel(workers[0]) || pthread_join(workers[0], &result) ||
        result != PTHREAD_CANCELED) {
        _exit(71);
    }
    _exit(58);
}
