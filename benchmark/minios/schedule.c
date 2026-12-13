/**
 * @file schedule.c
 * @brief Exercises fixed-priority rotation and fair wakeups on one AArch64 CPU.
 */

#ifdef MINIOS_NATIVE_POSIX
#include "user/include/errno.h"
#include "user/include/pthread.h"
#include "user/include/sched.h"
#include "user/include/semaphore.h"
#include "user/include/spawn.h"
#include "user/include/sys/wait.h"
#include "user/include/time.h"
#include "user/include/unistd.h"
#define GetPolicy sched_getscheduler
#define SetPolicy sched_setscheduler
#define PREVIOUS_RR SCHED_RR
#define GetPriority sched_getparam
#define SetPriority sched_setparam
#else
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

/*
 * musl 1.2.5 stubs these four process wrappers but implements its pthread policy functions.
 */
#define PREVIOUS_RR 0
#define GetPolicy(pid) syscall(SYS_sched_getscheduler, (pid))
#define SetPolicy(pid, policy, parameters) \
    syscall(SYS_sched_setscheduler, (pid), (policy), (parameters))
#define GetPriority(pid, parameters) syscall(SYS_sched_getparam, (pid), (parameters))
#define SetPriority(pid, parameters) syscall(SYS_sched_setparam, (pid), (parameters))
#endif

#include <stdint.h>

static int            gate[2];
static unsigned       events[8];
static unsigned       eventCount;
static const unsigned priorities[] = {10, 75, 75, 40};
static unsigned       identities[] = {1, 2, 3, 4};
static unsigned       activeHogs;
static unsigned       stopHogs;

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

    /*
     * Lowering the caller makes all four workers outrank it immediately.
     */
    parameter.sched_priority = 0;
    if (SetPolicy(0, SCHED_OTHER, &parameter) != PREVIOUS_RR ||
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

static void* ReadInitialPolicy(void* argument) {
    const int          expected = *(const int*)argument;
    int                policy   = -1;
    struct sched_param observed;
    return pthread_getschedparam(pthread_self(), &policy, &observed) == 0 &&
                   policy == (expected == 0 ? SCHED_OTHER : SCHED_RR) &&
                   observed.sched_priority == expected
               ? argument
               : 0;
}

static int CreateWithPriority(pthread_attr_t* attributes, int expected) {
    pthread_t thread;
    void*     result;
    return pthread_create(&thread, attributes, ReadInitialPolicy, &expected) == 0 &&
           pthread_join(thread, &result) == 0 && result == &expected;
}

static int CheckThreadAttributes(void) {
    pthread_attr_t           attributes;
    const struct sched_param parent   = {.sched_priority = 50};
    const struct sched_param priority = {.sched_priority = 75};
    struct sched_param       observed;
    int                      mode;
    if (pthread_attr_init(&attributes) != 0 ||
        pthread_attr_getinheritsched(&attributes, &mode) != 0 || mode != PTHREAD_INHERIT_SCHED ||
        pthread_attr_setschedpolicy(&attributes, SCHED_RR) != 0 ||
        pthread_attr_setschedparam(&attributes, &priority) != 0 ||
        pthread_attr_getschedpolicy(&attributes, &mode) != 0 || mode != SCHED_RR ||
        pthread_attr_getschedparam(&attributes, &observed) != 0 || observed.sched_priority != 75 ||
        SetPolicy(0, SCHED_RR, &parent) != 0 || !CreateWithPriority(&attributes, 50)) {
        return 1;
    }
    if (pthread_attr_setinheritsched(&attributes, PTHREAD_EXPLICIT_SCHED) != 0 ||
        !CreateWithPriority(&attributes, 75) ||
        pthread_attr_setschedpolicy(&attributes, SCHED_OTHER) != 0) {
        return 2;
    }

    pthread_t rejected;
    if (pthread_create(&rejected, &attributes, ReadInitialPolicy, 0) != EINVAL) {
        return 3;
    }
    const struct sched_param ordinary = {0};
    if (pthread_attr_setschedparam(&attributes, &ordinary) != 0 ||
        !CreateWithPriority(&attributes, 0) || pthread_attr_destroy(&attributes) != 0 ||
        SetPolicy(0, SCHED_OTHER, &ordinary) != PREVIOUS_RR) {
        return 4;
    }
    return 0;
}

#ifdef MINIOS_NATIVE_POSIX
static sem_t    priorityGate;
static sem_t    priorityDone;
static unsigned priorityWinner;

static void* WaitByPriority(void* argument) {
    if (sem_wait(&priorityGate) != 0) {
        return 0;
    }
    priorityWinner = *(const unsigned*)argument;
    return sem_post(&priorityDone) == 0 ? argument : 0;
}

static int CheckSemaphorePriority(void) {
    const struct sched_param parent = {.sched_priority = 90};
    const struct sched_param normal = {0};
    struct sched_param       priority;
    pthread_t                waiters[2];
    const struct timespec    park = {.tv_nsec = 2000000};
    if (SetPolicy(0, SCHED_RR, &parent) != 0 || sem_init(&priorityGate, 0, 0) != 0 ||
        sem_init(&priorityDone, 0, 0) != 0) {
        return 8;
    }
    for (unsigned i = 0; i < 2; ++i) {
        priority.sched_priority = 10 * (i + 1);
        if (pthread_create(&waiters[i], 0, WaitByPriority, &identities[i]) != 0 ||
            pthread_setschedparam(waiters[i], SCHED_RR, &priority) != 0) {
            return 8;
        }
    }

    /*
     * Change the older, lower-priority waiter after both are parked on the same word.
     */
    priority.sched_priority = 30;
    if (nanosleep(&park, 0) != 0 || pthread_setschedparam(waiters[0], SCHED_RR, &priority) != 0 ||
        sem_post(&priorityGate) != 0 || sem_wait(&priorityDone) != 0 || priorityWinner != 1 ||
        sem_post(&priorityGate) != 0 || sem_wait(&priorityDone) != 0 || priorityWinner != 2 ||
        pthread_join(waiters[0], 0) != 0 || pthread_join(waiters[1], 0) != 0 ||
        sem_destroy(&priorityGate) != 0 || sem_destroy(&priorityDone) != 0 ||
        SetPolicy(0, SCHED_OTHER, &normal) != PREVIOUS_RR) {
        return 9;
    }
    return 0;
}

static int SpawnWithPriority(posix_spawnattr_t* attributes, char* expected) {
    char* arguments[] = {"schedule", expected, 0};
    pid_t pid;
    int   status;
    return posix_spawn(&pid, "/bin/schedule", 0, attributes, arguments, 0) == 0 &&
           waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

static int CheckSpawnAttributes(void) {
    posix_spawnattr_t        attributes;
    const struct sched_param parent   = {.sched_priority = 50};
    const struct sched_param ordinary = {0};
    struct sched_param       priority = {.sched_priority = 31};
    struct sched_param       observed;
    int                      policy;
    if (posix_spawnattr_init(&attributes) != 0 ||
        posix_spawnattr_setschedparam(&attributes, &priority) != 0 ||
        posix_spawnattr_getschedparam(&attributes, &observed) != 0 ||
        observed.sched_priority != 31 ||
        posix_spawnattr_getschedpolicy(&attributes, &policy) != 0 || policy != SCHED_OTHER ||
        posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETSCHEDPARAM) != 0 ||
        SetPolicy(0, SCHED_RR, &parent) != 0 || !SpawnWithPriority(&attributes, "31") ||
        SetPolicy(0, SCHED_OTHER, &ordinary) != PREVIOUS_RR) {
        return 5;
    }

    if (posix_spawnattr_setschedpolicy(&attributes, SCHED_RR) != 0 ||
        posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETSCHEDULER) != 0 ||
        !SpawnWithPriority(&attributes, "31") ||
        posix_spawnattr_setflags(
            &attributes, POSIX_SPAWN_SETSCHEDPARAM | POSIX_SPAWN_SETSCHEDULER) != 0 ||
        posix_spawnattr_setschedpolicy(&attributes, SCHED_OTHER) != 0) {
        return 6;
    }

    char* arguments[] = {"schedule", "0", 0};
    pid_t pid         = -1;
    if (posix_spawn(&pid, "/bin/schedule", 0, &attributes, arguments, 0) != EINVAL || pid != -1 ||
        waitpid(-1, 0, WNOHANG) != -1 || errno != ECHILD ||
        posix_spawnattr_setschedparam(&attributes, &ordinary) != 0 ||
        SetPolicy(0, SCHED_RR, &parent) != 0 || !SpawnWithPriority(&attributes, "0") ||
        SetPolicy(0, SCHED_OTHER, &ordinary) != PREVIOUS_RR ||
        posix_spawnattr_destroy(&attributes) != 0) {
        return 7;
    }
    return 0;
}
#endif

static void* SpinUntilStopped(void* argument) {
    __atomic_add_fetch(&activeHogs, 1, __ATOMIC_RELAXED);
    while (__atomic_load_n(&stopHogs, __ATOMIC_RELAXED) == 0) {
        /*
         * Keep the context CPU-bound until the sleeper records its wakeup.
         */
    }
    return argument;
}

static uint64_t Nanoseconds(struct timespec value) {
    return (uint64_t)value.tv_sec * 1000000000 + value.tv_nsec;
}

static void ReportWakeLag(uint64_t nanoseconds) {
    char  digits[24];
    char* next = digits + sizeof(digits);
    *--next    = '\n';
    do {
        *--next = '0' + nanoseconds % 10;
        nanoseconds /= 10;
    } while (nanoseconds != 0);
    static const char prefix[] = "schedule: wake lag ns ";
    (void)write(STDOUT_FILENO, prefix, sizeof(prefix) - 1);
    (void)write(STDOUT_FILENO, next, digits + sizeof(digits) - next);
}

static int CheckFairWake(void) {
    pthread_t                hogs[10];
    const unsigned           count    = sizeof(hogs) / sizeof(hogs[0]);
    struct sched_param       setup    = {.sched_priority = 99};
    const struct sched_param ordinary = {0};
    if (SetPolicy(0, SCHED_RR, &setup) != 0) {
        return 1;
    }
    for (unsigned i = 0; i < count; ++i) {
        if (pthread_create(&hogs[i], 0, SpinUntilStopped, &hogs[i]) != 0 ||
            pthread_setschedparam(hogs[i], SCHED_OTHER, &ordinary) != 0) {
            return 2;
        }
    }

    /*
     * Allow every hog a slice before the sleeper becomes ready again.
     */
    struct timespec       before;
    struct timespec       after;
    const struct timespec sleep = {.tv_nsec = 125000000};
    if (SetPolicy(0, SCHED_OTHER, &ordinary) != PREVIOUS_RR ||
        clock_gettime(CLOCK_MONOTONIC, &before) != 0 || nanosleep(&sleep, 0) != 0 ||
        clock_gettime(CLOCK_MONOTONIC, &after) != 0) {
        return 3;
    }
    const unsigned visited = __atomic_load_n(&activeHogs, __ATOMIC_RELAXED);
    __atomic_store_n(&stopHogs, 1, __ATOMIC_RELAXED);
    for (unsigned i = 0; i < count; ++i) {
        void* result;
        if (pthread_join(hogs[i], &result) != 0 || result != &hogs[i]) {
            return 4;
        }
    }
    const uint64_t elapsed = Nanoseconds(after) - Nanoseconds(before);
    if (visited != count || elapsed < Nanoseconds(sleep)) {
        return 5;
    }
    const uint64_t lag = elapsed - Nanoseconds(sleep);
    ReportWakeLag(lag);
    return lag < 30000000 ? 0 : 6;
}

static int Run(void) {
    int attributes = CheckThreadAttributes();
#ifdef MINIOS_NATIVE_POSIX
    if (attributes == 0) {
        attributes = CheckSpawnAttributes();
    }
    if (attributes == 0) {
        attributes = CheckSemaphorePriority();
    }
#endif
    if (attributes != 0) {
        char failure[] = "schedule: attributes failure 0\n";
        failure[sizeof(failure) - 3] += attributes;
        (void)write(STDOUT_FILENO, failure, sizeof(failure) - 1);
        return attributes;
    }
    static const char configured[] = "schedule: creation attributes OK\n";
    (void)write(STDOUT_FILENO, configured, sizeof(configured) - 1);

    const int result = CheckScheduling();
    if (result != 0) {
        char failure[] = "schedule: failure 0\n";
        failure[sizeof(failure) - 3] += result;
        (void)write(STDOUT_FILENO, failure, sizeof(failure) - 1);
        return result;
    }
    static const char passed[] = "schedule: inherited priority, preemption and round robin OK\n";
    (void)write(STDOUT_FILENO, passed, sizeof(passed) - 1);
    const int fair = CheckFairWake();
    if (fair != 0) {
        char failure[] = "schedule: fair wake failure 0\n";
        failure[sizeof(failure) - 3] += fair;
        (void)write(STDOUT_FILENO, failure, sizeof(failure) - 1);
        return fair;
    }
    static const char woke[] = "schedule: fair wakeup under ten CPU-bound peers OK\n";
    (void)write(STDOUT_FILENO, woke, sizeof(woke) - 1);
    return 0;
}

#ifdef MINIOS_NATIVE_POSIX
_Noreturn void _start(int argc, char** argv, char** envp) {
    (void)envp;
    if (argc == 2) {
        int expected = 0;
        for (const char* digit = argv[1]; *digit != '\0'; ++digit) {
            expected = expected * 10 + *digit - '0';
        }
        struct sched_param observed;
        _exit(
            GetPolicy(0) != (expected == 0 ? SCHED_OTHER : SCHED_RR) ||
            GetPriority(0, &observed) != 0 || observed.sched_priority != expected);
    }
    _exit(Run());
}
#else
int main(void) {
    return Run();
}
#endif
