/**
 * @file thread-policy.cc
 * @brief Cross-architecture checks for priority changes, inheritance and runnable order.
 */

#include "user/include/errno.h"
#include "user/include/pthread.h"
#include "user/include/semaphore.h"
#include "user/include/unistd.h"

namespace {

unsigned g_events[6];
unsigned g_count;
unsigned g_cpus;
sem_t    g_ready;
sem_t    g_resume;

/**
 * @brief Checks the policy and priority returned together by the thread API.
 * @param thread Local native thread.
 * @param expected Expected static priority, zero for ordinary scheduling.
 * @return True if the snapshot is consistent and errno remains intact.
 */
bool Matches(pthread_t thread, int expected) noexcept {
    sched_param value{-1};
    int         policy = -1;
    errno              = EBUSY;
    return !pthread_getschedparam(thread, &policy, &value) && errno == EBUSY &&
           value.sched_priority == expected && policy == (expected ? SCHED_RR : SCHED_OTHER);
}

/**
 * @brief Checks default inheritance and a policy change while waiting.
 * @param argument Identity returned after release.
 * @return Original argument only when both observations match.
 */
void* Inherit(void* argument) noexcept {
    if (!Matches(pthread_self(), 51) || sem_post(&g_ready) || sem_wait(&g_resume) ||
        !Matches(pthread_self(), 27)) {
        _exit(51);
    }
    return argument;
}

/**
 * @brief Verifies publication before the first instruction and rollback on bad input.
 */
void ChangePeer() noexcept {
    const sched_param initial{51};
    const sched_param updated{27};
    const sched_param invalid{100};
    const sched_param ordinary{};
    pthread_t         peer{};
    if (sem_init(&g_ready, 0, 0) || sem_init(&g_resume, 0, 0) ||
        sched_setscheduler(0, SCHED_RR, &initial) != SCHED_OTHER ||
        pthread_create(&peer, nullptr, Inherit, &g_ready) || sem_wait(&g_ready)) {
        _exit(52);
    }
    errno = EBUSY;
    if (pthread_setschedparam(peer, SCHED_RR, &invalid) != EINVAL || errno != EBUSY ||
        !Matches(peer, 51) || pthread_setschedparam(peer, SCHED_RR, &updated) ||
        !Matches(peer, 27) || sem_post(&g_resume)) {
        _exit(53);
    }
    void* result = nullptr;
    if (pthread_join(peer, &result) || result != &g_ready || sem_destroy(&g_ready) ||
        sem_destroy(&g_resume) || sched_setscheduler(0, SCHED_OTHER, &ordinary) != SCHED_RR) {
        _exit(54);
    }
}

/**
 * @brief Records each worker twice with a voluntary scheduling boundary.
 * @param argument Distinct marker, one or two for the higher rank.
 * @return Original marker after both observations.
 */
void* Record(void* argument) noexcept {
    const auto id  = reinterpret_cast<uintptr_t>(argument);
    const int  cpu = sched_getcpu();
    if (cpu < 0 || static_cast<unsigned>(cpu) >= g_cpus ||
        !Matches(pthread_self(), id == 3 ? 10 : 75)) {
        _exit(55);
    }
    g_events[__atomic_fetch_add(&g_count, 1u, __ATOMIC_RELAXED)] = id;
    /*
     * A tick can interrupt a newly selected peer before its first record.
     * Require both equal ranks to make progress across voluntary handoffs
     * without assuming that one yield guarantees a full peer time slice.
     */
    unsigned turns = 0;
    do {
        if (sched_yield() || ++turns > 64) {
            _exit(56);
        }
    } while (g_cpus == 1 && id != 3 && __atomic_load_n(&g_count, __ATOMIC_ACQUIRE) < 2);
    g_events[__atomic_fetch_add(&g_count, 1u, __ATOMIC_RELAXED)] = id + 10;
    return argument;
}

/**
 * @brief Makes three workers eligible behind a higher ranked creator.
 */
void Rotation() noexcept {
    const sched_param setup{99};
    const sched_param ordinary{};
    pthread_attr_t    attr{};
    pthread_t         workers[3]{};
    if (pthread_setschedparam(pthread_self(), SCHED_RR, &setup) || pthread_attr_init(&attr) ||
        pthread_attr_setinheritsched(&attr, PTHREAD_EXPLICIT_SCHED) ||
        pthread_attr_setschedpolicy(&attr, SCHED_RR)) {
        _exit(57);
    }
    for (uintptr_t i = 0; i < 3; ++i) {
        const sched_param priority{i == 2 ? 10 : 75};
        if (pthread_attr_setschedparam(&attr, &priority) ||
            pthread_create(&workers[i], &attr, Record, reinterpret_cast<void*>(i + 1))) {
            _exit(58);
        }
    }
    if (pthread_attr_destroy(&attr) || sched_yield() ||
        (g_cpus == 1 && __atomic_load_n(&g_count, __ATOMIC_ACQUIRE)) ||
        sched_setscheduler(0, SCHED_OTHER, &ordinary) != SCHED_RR) {
        _exit(59);
    }
    if (g_cpus == 1 && __atomic_load_n(&g_count, __ATOMIC_ACQUIRE) != 6) {
        _exit(60);
    }
    for (uintptr_t i = 0; i < 3; ++i) {
        void* result = nullptr;
        if (pthread_join(workers[i], &result) || reinterpret_cast<uintptr_t>(result) != i + 1) {
            _exit(61);
        }
    }
    /*
     * Multiple CPUs may execute all three workers at once. Only a single
     * processor imposes a total order between the priority classes.
     */
    unsigned seen = 0;
    for (auto event : g_events) {
        if (event > 13 || (seen & (1u << event)) ||
            (event > 10 && !(seen & (1u << (event - 10))))) {
            _exit(69);
        }
        seen |= 1u << event;
    }
    if (g_count != 6 || seen != (14u | (14u << 10)) ||
        (g_cpus == 1 && (g_events[0] + g_events[1] != 3 || g_events[2] + g_events[3] != 23 ||
                         g_events[4] != 3 || g_events[5] != 13))) {
        _exit(62);
    }
}

#if defined(MINIOS_FOREGROUND_SMP)
unsigned g_completed;

/**
 * @brief Forces an ordinary peer to submit a syscall owned by the primary CPU.
 * @param token Identity retained until the creator joins.
 * @return Original argument after observing the scheduling policy.
 */
void* Query(void* token) noexcept {
    if (sched_getscheduler(0) != SCHED_OTHER) {
        _exit(66);
    }
    __atomic_store_n(&g_completed, 1u, __ATOMIC_RELEASE);
    return token;
}

/**
 * @brief Keeps one CPU busy while another needs primary-side syscall service.
 */
void ConcurrentQuery() noexcept {
    if (g_cpus < 2) {
        return;
    }
    const sched_param ranked{51};
    const sched_param ordinary{};
    pthread_attr_t    attr{};
    pthread_t         thread{};
    if (pthread_attr_init(&attr) || pthread_attr_setinheritsched(&attr, PTHREAD_EXPLICIT_SCHED) ||
        pthread_setschedparam(pthread_self(), SCHED_RR, &ranked) ||
        pthread_create(&thread, &attr, Query, &g_completed)) {
        _exit(67);
    }
    while (!__atomic_load_n(&g_completed, __ATOMIC_ACQUIRE)) {
        asm volatile("" ::: "memory");
    }
    void* result = nullptr;
    if (pthread_join(thread, &result) || result != &g_completed || pthread_attr_destroy(&attr) ||
        pthread_setschedparam(pthread_self(), SCHED_OTHER, &ordinary)) {
        _exit(68);
    }
}
#endif

}  // namespace

/**
 * @brief Checks error handling and previous-policy returns before running peers.
 */
extern "C" [[noreturn]] void _start() noexcept {
    g_cpus = sysconf(_SC_NPROCESSORS_ONLN);
    if (!g_cpus || !Matches(pthread_self(), 0) || sched_getscheduler(0) != SCHED_OTHER ||
        sched_get_priority_min(SCHED_OTHER) || sched_get_priority_max(SCHED_OTHER) ||
        sched_get_priority_min(SCHED_RR) != 1 || sched_get_priority_max(SCHED_RR) != 99 ||
        sched_get_priority_max(99) != -1 || errno != EINVAL) {
        _exit(63);
    }
    sched_param       value{1};
    const sched_param invalid{100};
    const sched_param zero{};
    timespec          interval{};
    if (sched_setparam(0, &value) != -1 || errno != EINVAL ||
        sched_setscheduler(0, SCHED_RR, &value) != SCHED_OTHER ||
        sched_setscheduler(0, SCHED_RR, &invalid) != -1 || errno != EINVAL ||
        !Matches(pthread_self(), 1) || sched_rr_get_interval(0, &interval) ||
        interval.tv_sec != 0 || interval.tv_nsec <= 0 || interval.tv_nsec >= 1000000000) {
        _exit(64);
    }
    value.sched_priority = 99;
    if (sched_setparam(0, &value) || sched_getparam(0, &value) || value.sched_priority != 99 ||
        sched_getscheduler(0) != SCHED_RR ||
        sched_setscheduler(0, SCHED_OTHER, &zero) != SCHED_RR || !Matches(pthread_self(), 0)) {
        _exit(65);
    }
    ChangePeer();
    Rotation();
#if defined(MINIOS_FOREGROUND_SMP)
    ConcurrentQuery();
#endif
    _exit(44);
}
