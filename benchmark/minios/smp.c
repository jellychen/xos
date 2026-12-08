/**
 * @file smp.c
 * @brief Proves simultaneous user-thread progress using atomic memory on Arm virt CPUs.
 */

#include "user/include/pthread.h"
#include "user/include/unistd.h"

#include <stdint.h>

enum {
    kLimit    = 4,
    kRounds   = 64,
    kVirtCpus = 512
};

// Main and workers synchronize without entering the kernel during the parallel phase.
static unsigned started;
static unsigned request[kLimit];
static unsigned response[kLimit];
static unsigned cpu_id[kLimit];

// The coverage phase records which logical CPUs have executed either pthread.
static unsigned visited[kVirtCpus];
static unsigned stop_scanning;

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
    while (*text >= '0' && *text <= '9' && count <= kVirtCpus) {
        count = count * 10 + (unsigned)(*text++ - '0');
    }
    return *text == '\0' && count <= kVirtCpus ? count : 0;
}

/**
 * @brief Marks the logical CPU currently executing user instructions.
 */
static void MarkCpu(void) {
    const unsigned cpu = ReadCpu();
    if (cpu < kVirtCpus) {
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
    if (count < 2 || pthread_create(&worker, 0, ScanWorker, 0) != 0) {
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
 * @brief Runs a multi-core handoff on normal pthreads built independently of the kernel.
 * @param argc Number of arguments.
 * @param argv Expected participant count is the second argument.
 * @param envp Environment supplied by the loader.
 */
_Noreturn void _start(int argc, char** argv, char** envp) {
    if (argc == 3 && argv[1][0] == 's') {
        ScanCpus(ReadCount(argv[2]));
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
