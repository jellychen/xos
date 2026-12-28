/**
 * @file thread-cthread.cc
 * @brief Exercises C thread creation, identity, exit and shared key semantics.
 */

#include "thread-timing.h"
#include "user/include/errno.h"
#include "user/include/limits.h"
#include "user/include/signal.h"
#include "user/include/sys/resource.h"
#include "user/include/sys/wait.h"
#include "user/include/threads.h"
#if MINIOS_MODULE_locale
#include "user/include/locale.h"
#endif

namespace {

thrd_t    g_worker = PTHREAD_NULL;
tss_t     g_key;
tss_t     g_keys[PTHREAD_KEYS_MAX];
once_flag g_once = ONCE_FLAG_INIT;
unsigned  g_attempts;
unsigned  g_destructors;
unsigned  g_phase;

/**
 * @brief Proves the key was cleared before each destructor iteration.
 * @param address Counter rebound until the configured iteration limit.
 */
void Rebind(void* address) noexcept {
    if (address != &g_destructors || tss_get(g_key) || ++g_destructors > TSS_DTOR_ITERATIONS ||
        tss_set(g_key, address)) {
        _exit(91);
    }
}

/**
 * @brief Verifies publication, inheritance, key isolation and signed exit status.
 * @param argument Signed value to preserve across the native join path.
 * @return The input value, including the most negative int.
 */
int Worker(void* argument) noexcept {
    sigset_t mask{}, pending{};
    if (!thrd_equal(thrd_current(), g_worker) || !pthread_equal(pthread_self(), g_worker) ||
        pthread_sigmask(SIG_SETMASK, nullptr, &mask) || sigismember(&mask, SIGUSR1) != 1 ||
        sigpending(&pending) || sigismember(&pending, SIGUSR1) != 0) {
        _exit(92);
    }
#if MINIOS_MODULE_locale
    if (uselocale(nullptr) != LC_GLOBAL_LOCALE) {
        _exit(93);
    }
#endif
    if (tss_get(g_key) || tss_set(g_key, &g_destructors) ||
        pthread_getspecific(g_key) != &g_destructors) {
        _exit(94);
    }
    const int value = *static_cast<int*>(argument);
    if (value == -1) {
        thrd_exit(value);
    }
    return value;
}

/**
 * @brief Tests explicit and implicit exits with a distinct parent locale and signal mask.
 */
void Lifecycle() noexcept {
    sigset_t blocked{}, saved{};
    if (sigemptyset(&blocked) || sigaddset(&blocked, SIGUSR1) ||
        pthread_sigmask(SIG_BLOCK, &blocked, &saved) || tss_create(&g_key, Rebind) ||
        pthread_setspecific(g_key, &g_key)) {
        _exit(95);
    }
#if MINIOS_MODULE_locale
    auto locale = newlocale(LC_ALL_MASK, "C", nullptr);
    if (!locale || uselocale(locale) != LC_GLOBAL_LOCALE) {
        _exit(96);
    }
#endif
    int values[]{INT_MIN, -1, 0, INT_MAX};
    for (int& value : values) {
        int result    = 19;
        g_destructors = 0;
        if (thrd_create(&g_worker, Worker, &value) != thrd_success ||
            thrd_equal(thrd_current(), g_worker) || thrd_join(g_worker, &result) != thrd_success ||
            result != value || g_destructors != TSS_DTOR_ITERATIONS || tss_get(g_key) != &g_key) {
            _exit(97);
        }
    }
    tss_delete(g_key);
#if MINIOS_MODULE_locale
    if (uselocale(LC_GLOBAL_LOCALE) != locale) {
        _exit(98);
    }
    freelocale(locale);
#endif
    if (pthread_sigmask(SIG_SETMASK, &saved, nullptr)) {
        _exit(99);
    }
}

/**
 * @brief Forces one abandoned initialization before a successful retry.
 */
void Initialize() noexcept {
    if (++g_attempts == 1) {
        thrd_exit(-37);
    }
}

/**
 * @brief Enters the shared once control.
 * @param argument Unused.
 * @return Status distinguishing a normal initialization from an abandoned one.
 */
int Once([[maybe_unused]] void* argument) noexcept {
    call_once(&g_once, Initialize);
    return 31;
}

/**
 * @brief Exhausts the shared key table and verifies clean reuse after deletion.
 */
void Keys() noexcept {
    errno = EDOM;
    for (auto& key : g_keys) {
        if (tss_create(&key, Rebind) != thrd_success || tss_get(key) ||
            tss_set(key, &key) != thrd_success) {
            _exit(100);
        }
    }
    tss_t extra{};
    if (tss_create(&extra, nullptr) != thrd_error || errno != EDOM) {
        _exit(101);
    }
    for (auto& key : g_keys) {
        if (tss_get(key) != &key) {
            _exit(102);
        }
        tss_delete(key);
    }
    if (tss_create(&extra, nullptr) != thrd_success || tss_get(extra)) {
        _exit(103);
    }
    tss_delete(extra);
}

/**
 * @brief Waits until the creator has detached this live thread.
 * @param argument Unused.
 * @return Discarded status.
 */
int Detached([[maybe_unused]] void* argument) noexcept {
    while (!__atomic_load_n(&g_phase, __ATOMIC_ACQUIRE)) {
        thrd_yield();
    }
    __atomic_store_n(&g_phase, 2u, __ATOMIC_RELEASE);
    return 0;
}

/**
 * @brief Verifies that failure leaves no runnable callback and that a sole thread exits cleanly.
 */
void Admission() noexcept {
    const auto child = fork();
    if (!child) {
        thrd_exit(83);
    }
    int status{};
    if (child < 0 || waitpid(child, &status, 0) != child || !WIFEXITED(status) ||
        WEXITSTATUS(status) != 0) {
        _exit(107);
    }

    const int resources[]{RLIMIT_NPROC, RLIMIT_STACK};
    for (const int resource : resources) {
        rlimit saved{};
        if (getrlimit(resource, &saved)) {
            _exit(108);
        }
        const rlimit limit{1, saved.rlim_max};
        thrd_t       thread{};
        if (setrlimit(resource, &limit) || thrd_create(&thread, Once, nullptr) != thrd_error ||
            setrlimit(resource, &saved) || g_attempts) {
            _exit(109);
        }
    }
}

/**
 * @brief Times one creation, once fast path and signed join.
 */
void Cycle() noexcept {
    thrd_t thread{};
    int    result{};
    if (thrd_create(&thread, Once, nullptr) != thrd_success ||
        thrd_join(thread, &result) != thrd_success || result != 31 || g_attempts != 2) {
        _exit(104);
    }
}

}  // namespace

/**
 * @brief Runs the complete lifecycle probe on the current target.
 */
extern "C" [[noreturn]] void _start() noexcept {
    if (!thrd_equal(PTHREAD_NULL, PTHREAD_NULL) || thrd_equal(PTHREAD_NULL, thrd_current())) {
        _exit(90);
    }
    Admission();
    Lifecycle();
    Keys();
    thrd_t thread{};
    int    result{};
    if (thrd_create(&thread, Once, nullptr) != thrd_success ||
        thrd_join(thread, &result) != thrd_success || result != -37 ||
        thrd_create(&thread, Once, nullptr) != thrd_success ||
        thrd_join(thread, nullptr) != thrd_success || g_attempts != 2) {
        _exit(105);
    }
    if (thrd_create(&thread, Detached, nullptr) != thrd_success ||
        thrd_detach(thread) != thrd_success) {
        _exit(106);
    }
    __atomic_store_n(&g_phase, 1u, __ATOMIC_RELEASE);
    while (__atomic_load_n(&g_phase, __ATOMIC_ACQUIRE) != 2) {
        thrd_yield();
    }
    MeasureCycles("cthread", Cycle);
    _exit(84);
}
