/* Exercises priority selection and equal-priority rotation on one AArch64 CPU. */

#ifdef MINIOS_NATIVE_POSIX
#include "user/include/errno.h"
#include "user/include/pthread.h"
#include "user/include/sched.h"
#include "user/include/time.h"
#include "user/include/unistd.h"
#define GetPolicy sched_getscheduler
#define SetPolicy sched_setscheduler
#define GetPriority sched_getparam
#define SetPriority sched_setparam
#else
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

// musl 1.2.5 stubs these four process wrappers but implements its pthread policy functions.
#define GetPolicy(pid) syscall(SYS_sched_getscheduler, (pid))
#define SetPolicy(pid, policy, parameters) \
    syscall(SYS_sched_setscheduler, (pid), (policy), (parameters))
#define GetPriority(pid, parameters) syscall(SYS_sched_getparam, (pid), (parameters))
#define SetPriority(pid, parameters) syscall(SYS_sched_setparam, (pid), (parameters))
#endif

static int            gate[2];
static unsigned       events[8];
static unsigned       eventCount;
static const unsigned priorities[] = {10, 75, 75, 40};
static unsigned       identities[] = {1, 2, 3, 4};

static void Record(unsigned id) {
    const unsigned index = __atomic_fetch_add(&eventCount, 1, __ATOMIC_RELAXED);
    if (index < sizeof(events) / sizeof(events[0])) {
        events[index] = id;
    }
}

static void* RunThread(void* argument) {
    const unsigned id = *(const unsigned*)argument;
    char           token;
    if (read(gate[0], &token, 1) != 1) {
        return 0;
    }
    Record(id);
    if ((id == 2 || id == 3) && sched_yield() != 0) {
        return 0;
    }
    Record(id + 10);
    return argument;
}

static int CheckScheduling(void) {
    struct sched_param parameter = {.sched_priority = 99};
    struct timespec    quantum;
    if (GetPolicy(0) != SCHED_OTHER || sched_get_priority_min(SCHED_OTHER) != 0 ||
        sched_get_priority_min(SCHED_RR) != 1 || sched_get_priority_max(SCHED_RR) != 99 ||
        SetPolicy(0, SCHED_RR, &parameter) != 0 || GetPolicy(0) != SCHED_RR ||
        GetPriority(0, &parameter) != 0 || parameter.sched_priority != 99 ||
        sched_rr_get_interval(0, &quantum) != 0 || quantum.tv_sec != 0 ||
        quantum.tv_nsec != 10000000 || pipe(gate) != 0) {
        return 1;
    }

    parameter.sched_priority = 100;
    if (SetPriority(0, &parameter) != -1 || errno != EINVAL) {
        return 2;
    }
    pthread_t threads[4];
    for (unsigned i = 0; i < 4; ++i) {
        int policy = -1;
        if (pthread_create(&threads[i], 0, RunThread, &identities[i]) != 0 ||
            pthread_getschedparam(threads[i], &policy, &parameter) != 0 || policy != SCHED_RR ||
            parameter.sched_priority != 99) {
            return 3;
        }
        parameter.sched_priority = priorities[i];
        if (pthread_setschedparam(threads[i], SCHED_RR, &parameter) != 0 ||
            pthread_getschedparam(threads[i], &policy, &parameter) != 0 || policy != SCHED_RR ||
            parameter.sched_priority != (int)priorities[i]) {
            return 4;
        }
    }

    if (write(gate[1], "rrrr", 4) != 4 || sched_yield() != 0 ||
        __atomic_load_n(&eventCount, __ATOMIC_RELAXED) != 0) {
        return 5;
    }

    // Lowering the caller makes all four workers outrank it immediately.
    parameter.sched_priority = 0;
    if (SetPolicy(0, SCHED_OTHER, &parameter) != 0 ||
        __atomic_load_n(&eventCount, __ATOMIC_RELAXED) != 8) {
        return 6;
    }
    const unsigned expected[] = {2, 3, 12, 13, 4, 14, 1, 11};
    for (unsigned i = 0; i < sizeof(expected) / sizeof(expected[0]); ++i) {
        if (events[i] != expected[i]) {
            return 7;
        }
    }
    for (unsigned i = 0; i < 4; ++i) {
        void* result;
        if (pthread_join(threads[i], &result) != 0 || result != &identities[i]) {
            return 8;
        }
    }
    return close(gate[0]) == 0 && close(gate[1]) == 0 ? 0 : 9;
}

static int Run(void) {
    const int result = CheckScheduling();
    if (result != 0) {
        char failure[] = "schedule: failure 0\n";
        failure[sizeof(failure) - 3] += result;
        (void)write(STDOUT_FILENO, failure, sizeof(failure) - 1);
        return result;
    }
    static const char passed[] = "schedule: inherited priority, preemption and round robin OK\n";
    (void)write(STDOUT_FILENO, passed, sizeof(passed) - 1);
    return 0;
}

#ifdef MINIOS_NATIVE_POSIX
_Noreturn void _start(int argc, char** argv, char** envp) {
    (void)argc;
    (void)argv;
    (void)envp;
    _exit(Run());
}
#else
int main(void) {
    return Run();
}
#endif
