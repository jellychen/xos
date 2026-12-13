/**
 * @file thread-fork.cc
 * @brief Verifies callback snapshots, bypass, registration races and fork failure recovery.
 */

#include "user/include/errno.h"
#include "user/include/pthread.h"
#include "user/include/stdlib.h"
#include "user/include/sys/mman.h"
#include "user/include/sys/wait.h"
#include "user/include/unistd.h"

namespace {

unsigned g_trace;
unsigned g_callbacks;
unsigned g_ready;
bool     g_extended;

/**
 * @brief Appends one digit to the process-local execution trace.
 * @tparam Digit Unique callback marker.
 */
template <unsigned Digit>
void Mark() noexcept {
    g_trace = g_trace * 10 + Digit;
    errno   = EINVAL;
}

/**
 * @brief Adds a handler during preparation for use only by subsequent forks.
 */
void Prepare() noexcept {
    Mark<2>();
    if (!g_extended) {
        g_extended = true;
        if (pthread_atfork(Mark<5>, Mark<6>, Mark<7>)) {
            _exit(43);
        }
    }
}

/**
 * @brief Counts each registration once per phase without relying on thread order.
 */
void Count() noexcept {
    ++g_callbacks;
}

/**
 * @brief Races another publisher after both workers reach the gate.
 * @param token Identity returned to the joining thread.
 * @return Original token on success or null if publication failed.
 */
void* Publish(void* token) noexcept {
    __atomic_fetch_add(&g_ready, 1u, __ATOMIC_RELEASE);
    while (__atomic_load_n(&g_ready, __ATOMIC_ACQUIRE) != 2) {
        sched_yield();
    }
    errno = EBUSY;
    for (unsigned i = 0; i < 8; ++i) {
        if (pthread_atfork(Count, Count, Count) || errno != EBUSY) {
            return nullptr;
        }
    }
    return token;
}

/**
 * @brief Validates the two independent callback histories after waiting for the child.
 * @param raw Whether to bypass registration.
 * @param parent Expected parent trace.
 * @param child Expected child trace.
 * @param calls Expected count across preparation and completion.
 */
void Check(bool raw, unsigned parent, unsigned child, unsigned calls) noexcept {
    g_trace            = 0;
    g_callbacks        = 0;
    const auto creator = getpid();
    const auto pid     = raw ? _Fork() : fork();
    if (pid < 0) {
        _exit(44);
    }
    if (!pid) {
        _exit(g_trace == child && g_callbacks == calls && getppid() == creator ? 0 : 1);
    }
    int status = -1;
    if (waitpid(pid, &status, 0) != pid || status || g_trace != parent || g_callbacks != calls) {
        _exit(45);
    }
}

}  // namespace

/**
 * @brief Runs both fork entry points before and after concurrent registration.
 */
extern "C" [[noreturn]] void _start() noexcept {
    Check(false, 0, 0, 0);
    errno = EBUSY;
    if (pthread_atfork(Mark<1>, Mark<3>, Mark<4>) || pthread_atfork(Prepare, Mark<1>, Mark<2>) ||
        pthread_atfork(nullptr, nullptr, nullptr) || errno != EBUSY) {
        _exit(46);
    }
    Check(true, 0, 0, 0);
    Check(false, 2131, 2142, 0);

    pthread_t ids[2]{};
    for (auto& id : ids) {
        if (pthread_create(&id, nullptr, Publish, &id)) {
            _exit(47);
        }
    }
#if defined(MINIOS_FOREGROUND_USER)
    /*
     * An unjoined peer prevents foreground duplication. The parent handlers
     * deliberately overwrite errno to check restoration of the real error.
     */
    while (__atomic_load_n(&g_ready, __ATOMIC_ACQUIRE) != 2) {
        sched_yield();
    }
    g_trace = 0;
    if (fork() != -1 || errno != EAGAIN || g_trace != 521316) {
        _exit(48);
    }
#endif
    for (auto& id : ids) {
        void* token = nullptr;
        if (pthread_join(id, &token) || token != &id) {
            _exit(49);
        }
    }
    /*
     * Grow beyond the former 32 registrations and check every additional callback.
     */
    for (unsigned i = 0; i < 64; ++i) {
        if (pthread_atfork(Count, Count, Count)) {
            _exit(50);
        }
    }
#if defined(MINIOS_FOREGROUND_USER)
    /*
     * Retire local caches while keeping all registrations live. Force the next
     * registration to request a new page and verify rollback at window exhaustion.
     */
    MiniOSCollectHeap();
    void*    pages[32]{};
    unsigned count = 0;
    while (count < 32) {
        void* memory =
            mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (memory == MAP_FAILED) {
            break;
        }
        pages[count++] = memory;
    }
    if (!count || count == 32 || errno != ENOMEM) {
        _exit(52);
    }
    errno = EBUSY;
    if (pthread_atfork(Count, Count, Count) != ENOMEM || errno != EBUSY) {
        _exit(51);
    }
    while (count) {
        if (munmap(pages[--count], 4096)) {
            _exit(53);
        }
    }
#endif
    Check(false, 521316, 521427, 160);
    Check(true, 0, 0, 0);
    _exit(42);
}
