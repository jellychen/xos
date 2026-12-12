/**
 * @file smp.c
 * @brief Proves simultaneous user-thread progress using atomic memory on Arm virt CPUs.
 */

#include "user/include/errno.h"
#include "user/include/sched.h"
#include "user/include/stdlib.h"
#include "user/include/sys/resource.h"
#include "user/include/pthread.h"
#include "user/include/time.h"
#include "user/include/unistd.h"

#include <stdint.h>

enum {
    kLimit    = 4,
    kRounds   = 64
};

// Main and workers synchronize without entering the kernel during the parallel phase.
static unsigned started;
static unsigned request[kLimit];
static unsigned response[kLimit];
static unsigned cpu_id[kLimit];

// The coverage phase records which logical CPUs have executed either pthread.
static unsigned* visited;
static unsigned configured;
static unsigned stop_scanning;
static unsigned query_done;
static pid_t query_pid;

/**
 * @brief Reads the kernel-provided read-only identifier of this virtual CPU.
 * @return CPU index where the current instructions are executing.
 */
static unsigned ReadCpu(void) {
    uint64_t value;
    __asm__ volatile("mrs %0, tpidrro_el0" : "=r"(value));
    return (unsigned)value;
}

/**
 * @brief Reads the virtual counter enabled for EL0 on every CPU.
 * @return Current counter ticks.
 */
static uint64_t ReadTicks(void) {
    uint64_t value;
    __asm__ volatile("isb; mrs %0, cntvct_el0" : "=r"(value));
    return value;
}

/**
 * @brief Calculates an absolute watchdog deadline shorter than the worker's time slice.
 * @return Counter deadline for completing the shared-memory exchange.
 */
static uint64_t ShortDeadline(void) {
    uint64_t frequency;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(frequency));
    return ReadTicks() + frequency / 125;
}

/**
 * @brief Acknowledges each round without making a syscall or voluntarily yielding.
 * @param cookie Integer slot index stored as a pointer.
 * @return Cookie on success, or null if the exchange stalled.
 */
static void* Worker(void* cookie) {
    const unsigned slot = (unsigned)(uintptr_t)cookie;
    while (__atomic_load_n(&started, __ATOMIC_ACQUIRE) == 0) {
    }
    cpu_id[slot]            = ReadCpu();
    const uint64_t deadline = ShortDeadline();
    for (unsigned round = 1; round <= kRounds; ++round) {
        while (__atomic_load_n(&request[slot], __ATOMIC_ACQUIRE) != round) {
            if (ReadTicks() >= deadline) {
                return 0;
            }
        }
        if (ReadCpu() != cpu_id[slot]) {
            return 0;
        }
        __atomic_store_n(&response[slot], round, __ATOMIC_RELEASE);
    }
    return cookie;
}

/**
 * @brief Reads a decimal CPU count for the topology coverage test.
 * @param text NUL-terminated command-line argument.
 * @return CPU count or zero for invalid input.
 */
static unsigned ReadCount(const char* text) {
    unsigned count = 0;
    while (*text >= '0' && *text <= '9' && count <= (UINT32_MAX - 9) / 10) {
        count = count * 10 + (unsigned)(*text++ - '0');
    }
    return *text == '\0' ? count : 0;
}

/**
 * @brief Marks the logical CPU currently executing user instructions.
 */
static void MarkCpu(void) {
    const unsigned cpu = ReadCpu();
    if (cpu < configured) {
        __atomic_store_n(&visited[cpu], 1, __ATOMIC_RELAXED);
    }
}

/**
 * @brief Keeps a second runnable thread moving through the available CPU slots.
 * @param cookie Unused pthread argument.
 * @return Null after the main thread checks coverage.
 */
static void* ScanWorker(void* cookie) {
    (void)cookie;
    while (__atomic_load_n(&stop_scanning, __ATOMIC_ACQUIRE) == 0) {
        MarkCpu();
    }
    return 0;
}

/**
 * @brief Confirms every discovered CPU can execute a user thread, including high GICR slots.
 * @param count Expected number of online CPUs.
 */
static _Noreturn void ScanCpus(unsigned count) {
    pthread_t worker;
    configured = (unsigned)sysconf(_SC_NPROCESSORS_CONF);
    if (count < 2 || count != configured || sysconf(_SC_NPROCESSORS_ONLN) != count) {
        _exit(15);
    }
    visited = calloc(count, sizeof(*visited));
    if (!visited || pthread_create(&worker, 0, ScanWorker, 0) != 0) {
        _exit(9);
    }
    uint64_t frequency;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(frequency));
    // Let the scheduler rotate through the CPUs using only its periodic user time slices.
    const uint64_t deadline = ReadTicks() + (3 + count / 24) * frequency;
    for (unsigned index = 0; index < count; ++index) {
        while (__atomic_load_n(&visited[index], __ATOMIC_RELAXED) == 0) {
            MarkCpu();
            if (ReadTicks() >= deadline) {
                _exit(10);
            }
        }
    }
    __atomic_store_n(&stop_scanning, 1, __ATOMIC_RELEASE);
    if (pthread_join(worker, 0) != 0) {
        _exit(11);
    }
    free(visited);
    static const char passed[] = "smp: user instructions ran on every configured CPU\n";
    (void)write(STDOUT_FILENO, passed, sizeof(passed) - 1);
    _exit(0);
}

/**
 * @brief Keeps a sibling active until exec removes this thread and its address space.
 * @param cookie Pointer to the thread's atomic readiness flag.
 * @return Unused. A successful exec quiesces this worker before replacing memory.
 */
static void* BusySibling(void* cookie) {
    unsigned* ready = (unsigned*)cookie;
    for (;;) {
        __atomic_store_n(ready, 1, __ATOMIC_RELEASE);
    }
}

/**
 * @brief Checks that identity and clock SVCs return on the original secondary CPU.
 * @param expected ID assigned by pthread_create.
 * @return True if a complete trial stayed on one worker.
 */
static int CheckWorkerQueries(pthread_t expected) {
    uint64_t frequency;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(frequency));
    const uint64_t deadline = ReadTicks() + frequency / 4;
    do {
        const unsigned cpu = ReadCpu();
        if (cpu == 0 || sched_getcpu() != (int)cpu) {
            continue;
        }
        struct timespec now;
        const pid_t     pid              = getpid();
        const int       pid_local        = ReadCpu() == cpu;
        const pthread_t tid              = pthread_self();
        const int       tid_local        = ReadCpu() == cpu;
        const int       clock_ok         = clock_gettime(CLOCK_MONOTONIC, &now);
        const int       clock_local      = ReadCpu() == cpu;
        const int       resolution_ok    = clock_getres(CLOCK_MONOTONIC, 0);
        const int       resolution_local = ReadCpu() == cpu;
        struct rlimit files;
        const int limit_ok = getrlimit(RLIMIT_NOFILE, &files);
        const int limit_local = ReadCpu() == cpu;
        if (limit_ok || files.rlim_cur != 1024 || files.rlim_max != 1048576) {
            return 0;
        }
        if (pid != query_pid || tid != expected || clock_ok != 0 || now.tv_nsec < 0 ||
            now.tv_nsec >= 1000000000 || resolution_ok != 0) {
            return 0;
        }
        if (pid_local && tid_local && clock_local && resolution_local && limit_local) {
            const int invalid       = clock_gettime(-1, &now);
            const int invalid_error = errno;
            const int inaccessible = clock_gettime(CLOCK_MONOTONIC, (struct timespec*)(uintptr_t)1);
            if (invalid != -1 || invalid_error != EINVAL || inaccessible != -1 || errno != EFAULT) {
                return 0;
            }
            if (ReadCpu() == cpu) {
                return 1;
            }
        }
    } while (ReadTicks() < deadline);
    return 0;
}

/**
 * @brief Runs the query trial and lets the boot CPU know it can stop spinning.
 * @param cookie Address of the worker ID written by pthread_create.
 * @return Cookie on success or null on failure.
 */
static void* QueryWorker(void* cookie) {
    const int passed = CheckWorkerQueries(*(pthread_t*)cookie);
    __atomic_store_n(&query_done, 1, __ATOMIC_RELEASE);
    return passed ? cookie : 0;
}

/**
 * @brief Verifies the secondary query path while another thread occupies the boot CPU.
 */
static _Noreturn void CheckLocalQueries(void) {
    pthread_t worker;
    void*     result;
    query_pid = getpid();
    if (pthread_create(&worker, 0, QueryWorker, &worker) != 0) {
        _exit(12);
    }
    uint64_t frequency;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(frequency));
    const uint64_t deadline = ReadTicks() + 2 * frequency;
    while (__atomic_load_n(&query_done, __ATOMIC_ACQUIRE) == 0) {
        if (ReadTicks() >= deadline) {
            _exit(13);
        }
    }
    if (pthread_join(worker, &result) != 0 || result != &worker) {
        _exit(14);
    }
    static const char passed[] = "smp: identity and clock syscalls return on their worker CPU\n";
    (void)write(STDOUT_FILENO, passed, sizeof(passed) - 1);
    _exit(0);
}

static unsigned epoch;
static unsigned acknowledged;

/** @brief Confirms that each completed limit exchange is visible to every worker. */
static void* ObserveLimits(void* cookie) {
    for (unsigned round = 1; round <= 8; ++round) {
        while (__atomic_load_n(&epoch, __ATOMIC_ACQUIRE) != round) {
        }
        const int cpu = sched_getcpu();
        struct rlimit limit;
        if (cpu < 0 || cpu >= sysconf(_SC_NPROCESSORS_ONLN) ||
            getrlimit(RLIMIT_NOFILE, &limit) || limit.rlim_max != 1048576 ||
            limit.rlim_cur != 1024 + round || sysconf(_SC_OPEN_MAX) != 1024 + round) {
            _exit(16);
        }
        __atomic_fetch_add(&acknowledged, 1u, __ATOMIC_RELEASE);
    }
    return cookie;
}

/** @brief Exercises repeated process-wide recalls and concurrent mailbox completions. */
static _Noreturn void CheckManyWorkers(unsigned count) {
    if (count < 2 || count != sysconf(_SC_NPROCESSORS_ONLN)) {
        _exit(17);
    }
    pthread_t* workers = calloc(count, sizeof(*workers));
    if (!workers) {
        _exit(18);
    }
    for (unsigned i = 1; i < count; ++i) {
        if (pthread_create(&workers[i], 0, ObserveLimits, &workers[i])) {
            _exit(19);
        }
    }
    for (unsigned round = 1; round <= 8; ++round) {
        struct rlimit limit = {1024 + round, 1048576};
        if (setrlimit(RLIMIT_NOFILE, &limit)) {
            _exit(20);
        }
        __atomic_store_n(&epoch, round, __ATOMIC_RELEASE);
        while (__atomic_load_n(&acknowledged, __ATOMIC_ACQUIRE) != round * (count - 1)) {
        }
    }
    for (unsigned i = 1; i < count; ++i) {
        void* result = 0;
        if (pthread_join(workers[i], &result) || result != &workers[i]) {
            _exit(21);
        }
    }
    free(workers);
    static const char passed[] = "smp: concurrent limit exchanges OK\n";
    (void)write(STDOUT_FILENO, passed, sizeof(passed) - 1);
    _exit(0);
}

/**
 * @brief Runs a multi-core handoff on normal pthreads built independently of the kernel.
 * @param argc Number of arguments.
 * @param argv Expected participant count is the second argument.
 * @param envp Environment supplied by the loader.
 */
_Noreturn void _start(int argc, char** argv, char** envp) {
    if (argc == 3 && argv[1][0] == 'm') {
        CheckManyWorkers(ReadCount(argv[2]));
    }
    if (argc == 3 && argv[1][0] == 's') {
        ScanCpus(ReadCount(argv[2]));
    }
    if (argc == 2 && argv[1][0] == 'q') {
        CheckLocalQueries();
    }
    if (argc != 2 || argv[1][0] < '2' || argv[1][0] > '4' || argv[1][1] != '\0') {
        _exit(1);
    }
    const unsigned count           = (unsigned)(argv[1][0] - '0');
    pthread_t      workers[kLimit] = {0};
    for (unsigned slot = 1; slot < count; ++slot) {
        if (pthread_create(&workers[slot], 0, Worker, (void*)(uintptr_t)slot) != 0) {
            _exit(2);
        }
    }

    cpu_id[0]               = ReadCpu();
    const uint64_t deadline = ShortDeadline();
    __atomic_store_n(&started, 1, __ATOMIC_RELEASE);
    for (unsigned round = 1; round <= kRounds; ++round) {
        for (unsigned slot = 1; slot < count; ++slot) {
            __atomic_store_n(&request[slot], round, __ATOMIC_RELEASE);
        }
        for (unsigned slot = 1; slot < count; ++slot) {
            while (__atomic_load_n(&response[slot], __ATOMIC_ACQUIRE) != round) {
                if (ReadTicks() >= deadline) {
                    _exit(3);
                }
            }
        }
        if (ReadCpu() != cpu_id[0]) {
            _exit(4);
        }
    }

    if (cpu_id[0] >= kLimit) {
        _exit(5);
    }
    unsigned cpus = 1u << cpu_id[0];
    for (unsigned slot = 1; slot < count; ++slot) {
        void* result;
        if (pthread_join(workers[slot], &result) != 0 || (uintptr_t)result != slot ||
            cpu_id[slot] >= kLimit || (cpus & (1u << cpu_id[slot])) != 0) {
            _exit(5);
        }
        cpus |= 1u << cpu_id[slot];
    }
    static const char passed[] = "smp: concurrent pthreads on distinct CPUs OK\n";
    (void)write(STDOUT_FILENO, passed, sizeof(passed) - 1);

    unsigned  running = 0;
    pthread_t busy;
    if (pthread_create(&busy, 0, BusySibling, &running) != 0) {
        _exit(6);
    }
    const uint64_t deadline_for_exec = ShortDeadline();
    while (__atomic_load_n(&running, __ATOMIC_ACQUIRE) == 0) {
        if (ReadTicks() >= deadline_for_exec) {
            _exit(7);
        }
    }
    char  command[]   = "echo";
    char  marker[]    = "smp: exec replaced a live multithreaded image";
    char* arguments[] = {command, marker, 0};
    (void)execve("/bin/echo", arguments, envp);
    _exit(8);
}
