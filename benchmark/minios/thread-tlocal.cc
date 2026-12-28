/**
 * @file thread-tlocal.cc
 * @brief Verifies static thread-local object lifetime across C17 and C++20 code.
 */

#include "thread-timing.h"
#include "user/include/errno.h"
#include "user/include/threads.h"

/**
 * @brief Accesses the C17 object compiled separately from the C++ probe.
 * @return Address private to the calling thread.
 */
extern "C" int* MiniOSCThreadCell(void) noexcept;

namespace {

constinit thread_local int           g_number = -7;
constinit thread_local int           g_zero;
constinit thread_local int           g_next = 11;
constinit thread_local unsigned char g_bytes[7]{1, 2, 3};
alignas(64) constinit thread_local unsigned char g_aligned[67];
tss_t             g_key;
int*              g_parent;
int*              g_parentCell;
unsigned          g_cleanups;
pthread_barrier_t g_barrier;

/**
 * @brief Exercises simultaneous first access to several independently initialized objects.
 */
void Meet() noexcept {
    const auto result = pthread_barrier_wait(&g_barrier);
    if (result && result != PTHREAD_BARRIER_SERIAL_THREAD) {
        _exit(131);
    }
}

/**
 * @brief Observes both language runtimes during thread-specific key cleanup.
 * @param value Original address published before table growth.
 */
void Observe(void* value) noexcept {
    if (value != &g_number || g_number != -43 || g_aligned[66] != 8 || *MiniOSCThreadCell() != 5 ||
        tss_get(g_key)) {
        _exit(132);
    }
    __atomic_add_fetch(&g_cleanups, 1u, __ATOMIC_RELAXED);
}

/**
 * @brief Checks zero and nonzero templates, table growth and address stability.
 * @param rendezvous Non-null for concurrent workers.
 * @return Signed thread-specific value after rescheduling.
 */
int Work(void* rendezvous) noexcept {
    errno       = EDOM;
    int*  saved = &g_number;
    auto* cell  = MiniOSCThreadCell();
    if (saved == g_parent || cell == g_parentCell || *saved != -7 || *cell != 29 ||
        tss_set(g_key, saved)) {
        _exit(133);
    }
    g_number = -43;
    *cell    = 5;
    if (rendezvous) {
        Meet();
    }
    if (g_zero || g_next != 11 || g_bytes[2] != 3 || g_bytes[6] ||
        reinterpret_cast<uintptr_t>(g_aligned) % 64 != 0 || g_aligned[0] || g_aligned[66]) {
        _exit(134);
    }
    ++g_zero;
    ++g_next;
    ++g_bytes[2];
    g_aligned[66] = 8;
    thrd_yield();
    if (rendezvous) {
        Meet();
    }
    if (tss_get(g_key) != &g_number || &g_number != saved || MiniOSCThreadCell() != cell ||
        *cell != 5 || g_zero != 1 || g_next != 12 || g_bytes[2] != 4 || errno != EDOM) {
        _exit(135);
    }
    return g_number;
}

/**
 * @brief Forces index expansion and a separate over-aligned allocation after first touch.
 * @param argument Unused.
 * @return Initial values preserved across expansion.
 */
int Grow([[maybe_unused]] void* argument) noexcept {
    static constinit thread_local int                        extra  = 19;
    static constinit thread_local int                        second = 23;
    alignas(256) static constinit thread_local unsigned char overflow[257];
    auto*                                                    saved = MiniOSCThreadCell();
    if (Work(nullptr) != -43) {
        _exit(142);
    }
    if (extra != 19 || second != 23 || overflow[256] ||
        reinterpret_cast<uintptr_t>(overflow) % 256 != 0 || saved != MiniOSCThreadCell() ||
        *saved != 5 || g_number != -43 || g_aligned[66] != 8) {
        _exit(143);
    }
    ++extra;
    ++second;
    overflow[256] = 1;
    return extra + second;
}

/**
 * @brief Measures creation, first touch, lookup and reclamation of six private objects.
 */
void Cycle() noexcept {
    thrd_t thread{};
    int    result{};
    if (thrd_create(&thread, Work, nullptr) || thrd_join(thread, &result) || result != -43) {
        _exit(136);
    }
}

}  // namespace

/**
 * @brief Runs the isolation test before repeatedly reusing the thread stack.
 */
extern "C" [[noreturn]] void _start() noexcept {
    g_parent      = &g_number;
    g_parentCell  = MiniOSCThreadCell();
    *g_parent     = 71;
    *g_parentCell = 73;
    if (tss_create(&g_key, Observe) || pthread_barrier_init(&g_barrier, nullptr, 3)) {
        _exit(137);
    }
    thrd_t workers[3]{};
    for (auto& thread : workers) {
        if (thrd_create(&thread, Work, &g_barrier)) {
            _exit(138);
        }
    }
    for (auto thread : workers) {
        int result{};
        if (thrd_join(thread, &result) || result != -43) {
            _exit(139);
        }
    }
    if (pthread_barrier_destroy(&g_barrier) || g_number != 71 || *MiniOSCThreadCell() != 73 ||
        g_zero || g_next != 11 || g_bytes[2] != 3 || g_aligned[66]) {
        _exit(140);
    }
    for (unsigned index = 0; index < 2; ++index) {
        thrd_t thread{};
        int    result{};
        if (thrd_create(&thread, Grow, nullptr) || thrd_join(thread, &result) || result != 44) {
            _exit(144);
        }
    }
    MeasureCycles("tlocal", Cycle);
    tss_delete(g_key);
    _exit(__atomic_load_n(&g_cleanups, __ATOMIC_RELAXED) == 37 ? 86 : 141);
}
