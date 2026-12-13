/**
 * @file task-capacity.c
 * @brief Checks concurrent tasks, sparse mappings and allocation recovery under pressure.
 */

#if defined(MINIOS_NATIVE_POSIX)
#include "user/include/errno.h"
#include "user/include/pthread.h"
#include "user/include/poll.h"
#include "user/include/sched.h"
#include "user/include/signal.h"
#include "user/include/sys/mman.h"
#include "user/include/sys/wait.h"
#include "user/include/time.h"
#include "user/include/unistd.h"
#else
#include <errno.h>
#include <pthread.h>
#include <poll.h>
#include <sched.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#endif

#include <stdint.h>

enum {
    kMaximumTasks = 512,
    kSpan         = 2 * 1024 * 1024 + 4096,
};

static int       read_gate;
static unsigned  timed;
static unsigned  entered;
static pid_t     children[kMaximumTasks];
static pthread_t threads[kMaximumTasks];

/**
 * @brief Parses the requested number of simultaneous tasks.
 * @param text Null-terminated decimal count.
 * @return Valid count, or zero when out of range.
 */
static unsigned Count(const char* text) {
    unsigned count = 0;
    while (*text >= '0' && *text <= '9' && count <= kMaximumTasks) {
        count = count * 10 + (unsigned)(*text++ - '0');
    }
    return *text == 0 && count <= kMaximumTasks ? count : 0;
}

/**
 * @brief Collects one child and checks that it completed successfully.
 * @param pid Child to collect.
 * @return True when its wait status indicates success.
 */
static int Wait(pid_t pid) {
    int status;
    return waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

/**
 * @brief Checks mapping beyond 2 MiB, private copying on fork, unmapping and remapping.
 * @return Zero or a stage number.
 */
static int ExtendedMapping(void) {
    volatile char* memory =
        mmap(0, kSpan, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (memory == MAP_FAILED) {
        return 2;
    }
    memory[0]         = 'X';
    memory[kSpan - 1] = 'Y';

    /*
     * The last pair straddles two translation tables in the extended aperture.
     */
    if (madvise((void*)(memory + kSpan - 8192), 8192, MADV_PAGEOUT)) {
        return 34;
    }
    pid_t child = fork();
    if (child == 0) {
        const int valid   = memory[0] == 'X' && memory[kSpan - 1] == 'Y';
        memory[0]         = 'Z';
        memory[kSpan - 1] = 'Z';
        _exit(!valid);
    }
    if (child < 0 || !Wait(child) || memory[0] != 'X' || memory[kSpan - 1] != 'Y' ||
        munmap((void*)memory, kSpan) != 0) {
        return 3;
    }
    volatile char* reuse =
        mmap(0, kSpan, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (reuse != memory || reuse[0] != 0 || reuse[kSpan - 1] != 0 ||
        munmap((void*)reuse, kSpan) != 0) {
        return 4;
    }
    return 0;
}

/**
 * @brief Counts available user frames and verifies that each one can be returned.
 * @return Positive frame count, or zero on an unexpected allocator failure.
 */
static unsigned DrainFrames(void) {
    void*    mappings[kMaximumTasks];
    unsigned count = 0;
    while (count < kMaximumTasks) {
        void* page = mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (page == MAP_FAILED) {
            break;
        }
        mappings[count++] = page;
    }
    const int exhausted = count != kMaximumTasks && errno == ENOMEM;
    for (unsigned index = 0; index < count; ++index) {
        if (munmap(mappings[index], 4096) != 0) {
            return 0;
        }
    }
    return exhausted ? count : 0;
}

/**
 * @brief Consumes all free frames and checks every byte for stale donor data.
 */
static int ConsumeFrames(void) {
    unsigned char* pages[kMaximumTasks];
    unsigned       count = 0;

    /*
     * Leave errno untouched until the first allocation failure after fork.
     */
    while (count < kMaximumTasks) {
        unsigned char* next =
            mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (next == MAP_FAILED) {
            break;
        }
        for (unsigned i = 0; i < 4096; ++i) {
            if (next[i]) {
                return 38;
            }
        }
        next[0]        = (unsigned char)count;
        next[4095]     = (unsigned char)(count >> 8);
        pages[count++] = next;
    }
    if (count < 4 || count == kMaximumTasks || errno != ENOMEM) {
        return 39;
    }
    while (count) {
        unsigned char* page = pages[--count];
        if (page[0] != (unsigned char)count || page[4095] != count >> 8 || munmap(page, 4096)) {
            return 40;
        }
    }
    return 0;
}

/**
 * @brief Holds four dirty private pages until the requester has exited.
 */
static pid_t StartDonor(int* release, unsigned round, int automatic) {
    enum {
        bytes = 4 * 4096
    };

    int ready[2], gate[2];
    if (pipe(ready) || pipe(gate)) {
        return -1;
    }
    const pid_t child = fork();
    char        signal;
    if (!child) {
        unsigned char* data =
            mmap(0, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (data == MAP_FAILED || close(ready[0]) || close(gate[1])) {
            _exit(46);
        }
        for (unsigned i = 0; i < bytes; ++i) {
            data[i] = (unsigned char)(200 + i / 4096);
        }
        if ((!automatic && madvise(data, bytes, MADV_COLD)) || write(ready[1], "y", 1) != 1 ||
            read(gate[0], &signal, 1) != 0) {
            _exit(47);
        }
        if (round < 2) {
            for (unsigned i = 0; i < bytes; ++i) {
                if (data[i] != (unsigned char)(200 + i / 4096)) {
                    _exit(48);
                }
            }
        }
        _exit(0);
    }
    if (child < 0 || close(ready[1]) || close(gate[0]) || read(ready[0], &signal, 1) != 1 ||
        signal != 'y' || close(ready[0])) {
        return -1;
    }
    *release = gate[1];
    return child;
}

/**
 * @brief Two sleeping processes supply cold pages to an unrelated allocation.
 */
static int CheckRemoteSwap(int automatic) {
    enum {
        page  = 4096,
        bytes = 8 * page
    };

    const unsigned initial = DrainFrames();
    for (unsigned round = 0; round < 3; ++round) {
        int         gate[2], release;
        const pid_t donor = StartDonor(&release, round, automatic);
        if (donor < 0) {
            return 49;
        }
        unsigned char* memory =
            mmap(0, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (!initial || memory == MAP_FAILED || pipe(gate)) {
            return 41;
        }
        for (unsigned i = 0; i < bytes; ++i) {
            memory[i] = (unsigned char)(round + 1 + i / page);
        }
        const pid_t child = fork();
        if (!child) {
            char start;
            if (munmap(memory, bytes) || close(gate[1]) || read(gate[0], &start, 1) != 0) {
                _exit(42);
            }
            if (automatic) {
                /*
                 * Let both donors sleep beyond the idle threshold.
                 */
                const struct timespec delay = {0, 40000000};
                if (nanosleep(&delay, 0)) {
                    _exit(50);
                }
            }
            _exit(ConsumeFrames());
        }
        if (child < 0 || (!automatic && madvise(memory, bytes, MADV_COLD)) || close(gate[0]) ||
            close(gate[1]) || !Wait(child) || close(release) || !Wait(donor)) {
            return 43;
        }

        /*
         * In the final round release compressed entries without faulting them in.
         */
        if (round < 2) {
            for (unsigned i = bytes; i; --i) {
                if (memory[i - 1] != (unsigned char)(round + 1 + (i - 1) / page)) {
                    return 44;
                }
            }
        }
        if (munmap(memory, bytes) || DrainFrames() != initial) {
            return 45;
        }
    }
    return 0;
}

/**
 * @brief Forces real COW and swap-in faults with the free list empty.
 */
static int FaultUnderPressure(unsigned char* memory) {
    enum {
        page = 4096
    };

    volatile unsigned char* deferred = mmap(
        0, 2 * page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (deferred == MAP_FAILED) {
        return 28;
    }
    void*    pages[kMaximumTasks];
    unsigned count = 0;
    while (count < kMaximumTasks) {
        void* next = mmap(0, page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (next == MAP_FAILED) {
            break;
        }
        pages[count++] = next;
    }
    if (!count || count == kMaximumTasks || errno != ENOMEM ||
        madvise(memory, 4 * page, MADV_COLD)) {
        return 29;
    }
    deferred[0] = 99;
    if (madvise(memory, page, MADV_WILLNEED) != -1 || errno != ENOMEM) {
        return 30;
    }

    /*
     * Restoring the first page requires eviction of a second cold pair.
     */
    volatile unsigned char* data = memory;
    if (data[0] != 1 || data[page] != 2 || deferred[0] != 99 || deferred[page] != 0) {
        return 31;
    }
    while (count) {
        if (munmap(pages[--count], page)) {
            return 32;
        }
    }
    if (data[2 * page] != 3 || data[3 * page] != 4 || munmap((void*)deferred, 2 * page)) {
        return 33;
    }
    return 0;
}

/**
 * @brief Verifies physical savings and content across pressure, fork and kernel copies.
 */
static int CheckSwap(void) {
    enum {
        page  = 4096,
        bytes = 8 * page
    };

    const unsigned initial = DrainFrames();
    unsigned char* memory =
        mmap(0, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (!initial || memory == MAP_FAILED) {
        return 17;
    }
    for (unsigned i = 0; i < 8; ++i) {
        memory[i * page]           = (unsigned char)(i + 1);
        memory[(i + 1) * page - 1] = (unsigned char)(i + 41);
    }
    const unsigned base = DrainFrames();
    if (!base || madvise(memory + 1, page, MADV_COLD) != -1 || errno != EINVAL ||
        madvise(memory, bytes, 12345) != -1 || errno != EINVAL ||
        madvise(memory, bytes, MADV_COLD) || madvise(memory, bytes, MADV_NORMAL) ||
        DrainFrames() != base) {
        return 18;
    }

    /*
     * Eight resident pages must provide four more frames under mmap pressure.
     */
    if (madvise(memory, bytes, MADV_COLD) || DrainFrames() != base + 4 ||
        mprotect(memory, page, PROT_NONE)) {
        return 19;
    }
    int         status;
    const pid_t blocked = fork();
    if (!blocked) {
        _exit(*(volatile unsigned char*)memory);
    }
    if (blocked < 0 || waitpid(blocked, &status, 0) != blocked || !WIFSIGNALED(status) ||
        WTERMSIG(status) != SIGSEGV || mprotect(memory, page, PROT_READ)) {
        return 35;
    }
    const pid_t child = fork();
    if (!child) {
        if (memory[0] != 1 || memory[page] != 2) {
            _exit(1);
        }
        memory[page] = 93;
        _exit(memory[page] != 93);
    }
    if (child < 0 || !Wait(child) || DrainFrames() != base + 4) {
        return 20;
    }

    /*
     * Exercise kernel reads and writes across compressed page boundaries.
     */
    int pipefd[2];
    if (pipe(pipefd) || write(pipefd[1], memory + page - 1, 2) != 2 ||
        read(pipefd[0], memory + 3 * page - 1, 2) != 2 || close(pipefd[0]) || close(pipefd[1]) ||
        memory[3 * page - 1] != 41 || memory[3 * page] != 2) {
        return 21;
    }
    memory[3 * page - 1] = 43;
    memory[3 * page]     = 4;
    if (madvise(memory + 4 * page, 2 * page, MADV_WILLNEED) || DrainFrames() != base + 1) {
        return 22;
    }
    for (unsigned i = 0; i < 8; ++i) {
        if (memory[i * page] != i + 1 || memory[(i + 1) * page - 1] != i + 41) {
            return 23;
        }
    }
    if (DrainFrames() != base || mprotect(memory, page, PROT_READ | PROT_WRITE)) {
        return 24;
    }
    int pressure = FaultUnderPressure(memory);
    if (pressure) {
        return pressure;
    }

    /*
     * Dense data must survive the failed compression, leaving one unmatched candidate.
     */
    for (unsigned i = 0; i < page; ++i) {
        memory[i] = (unsigned char)(i / 8);
    }
    if (madvise(memory, bytes, MADV_PAGEOUT) || DrainFrames() != base + 3 ||
        munmap(memory + 2 * page, page) || madvise(memory, bytes, MADV_NORMAL) != -1 ||
        errno != ENOMEM || memory[page] != 2) {
        return 25;
    }
    for (unsigned i = 0; i < page; ++i) {
        if (memory[i] != (unsigned char)(i / 8)) {
            return 26;
        }
    }
    if (munmap(memory, bytes) || DrainFrames() != initial) {
        return 27;
    }
    memory = mmap(0, bytes, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    if (memory == MAP_FAILED || madvise(memory, bytes, MADV_PAGEOUT) || DrainFrames() != base) {
        return 36;
    }
    const pid_t writer = fork();
    if (!writer) {
        memory[0] = 11;
        _exit(0);
    }
    if (writer < 0 || !Wait(writer) || memory[0] != 11 || munmap(memory, bytes) ||
        DrainFrames() != initial) {
        return 37;
    }
    return 0;
}

/**
 * @brief Verifies that a partially installed large mapping returns all claimed frames.
 * @return Zero after complete recovery, or a diagnostic stage.
 */
static int CheckFrameRecovery(void) {
    const unsigned frames = DrainFrames();
    if (frames == 0 ||
        mmap(0, kSpan, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0) != MAP_FAILED ||
        errno != ENOMEM || DrainFrames() != frames) {
        return 14;
    }
    return 0;
}

/**
 * @brief Sleeps on the shared gate while preserving distinct local stack contents.
 * @param argument Nonzero worker index.
 * @return The worker index when its stack and gate state are intact.
 */
static void* Thread(void* argument) {
    volatile uintptr_t stack_marker = (uintptr_t)argument;
    char               byte;
    if (timed) {
        struct pollfd event = {read_gate, POLLIN, 0};
        __atomic_fetch_add(&entered, 1u, __ATOMIC_RELEASE);
        if (poll(&event, 1, 5000) != 1 || !(event.revents & POLLHUP)) {
            return 0;
        }
    }
    if (read(read_gate, &byte, 1) != 0 || stack_marker != (uintptr_t)argument) {
        return 0;
    }
    return argument;
}

/**
 * @brief Starts multiple threads before letting any of them exit.
 * @param count Target number of concurrent workers, or zero to test exhaustion.
 * @return Zero or a stage number.
 */
static int Threads(unsigned count) {
    int gate[2];
    if (pipe(gate) != 0) {
        return 10;
    }
    read_gate              = gate[0];
    const unsigned target  = count != 0 ? count : kMaximumTasks;
    unsigned       created = 0;
    int            error   = 0;
    for (; created < target; ++created) {
        error = pthread_create(&threads[created], 0, Thread, (void*)(uintptr_t)(created + 1));
        if (error != 0) {
            break;
        }
    }
    while (timed && __atomic_load_n(&entered, __ATOMIC_ACQUIRE) < created) {
        sched_yield();
    }
    if (close(gate[1]) != 0) {
        return 11;
    }
    for (unsigned index = 0; index < created; ++index) {
        void* result;
        if (pthread_join(threads[index], &result) != 0 || (uintptr_t)result != index + 1) {
            return 12;
        }
    }
    const int reached = count != 0 ? created == count : created >= 2 && error == EAGAIN;
    return close(gate[0]) == 0 && reached ? 0 : 13;
}

/**
 * @brief Holds children simultaneously until a pipe release and checks collection.
 * @param count Target concurrency, or zero to require allocation to reach its limit.
 * @param workers Threads to run in the parent while the child processes are still blocked.
 * @return Zero or a stage number.
 */
static int Processes(unsigned count, unsigned workers) {
    int gate[2];
    if (pipe(gate) != 0) {
        return 5;
    }
    const unsigned target    = count != 0 ? count : kMaximumTasks;
    unsigned       created   = 0;
    int            exhausted = 0;
    for (; created < target; ++created) {
        const pid_t pid = fork();
        if (pid == 0) {
            char byte;
            _exit(close(gate[1]) != 0 || read(gate[0], &byte, 1) != 0);
        }
        if (pid < 0) {
            exhausted = errno == EAGAIN || errno == ENOMEM;
            break;
        }
        children[created] = pid;
    }
    const int threadStatus = created == count && workers != 0 ? Threads(workers) : 0;
    if (close(gate[0]) != 0 || close(gate[1]) != 0) {
        return 6;
    }
    for (unsigned index = created; index != 0; --index) {
        if (!Wait(children[index - 1])) {
            return 7;
        }
    }
    if ((count != 0 && created != count) || (count == 0 && (created < 2 || !exhausted))) {
        return 8;
    }

    if (threadStatus != 0) {
        return threadStatus;
    }

    /*
     * A further fork must succeed after all child records and pages are available again.
     */
    const pid_t after = fork();
    if (after == 0) {
        _exit(0);
    }
    return after > 0 && Wait(after) ? 0 : 9;
}

/**
 * @brief Runs the concurrency or low-memory recovery scenario selected by the launcher.
 * @param argc Argument count.
 * @param argv Scenario and optional per-scenario counts.
 * @return Zero on success or a diagnostic stage number.
 */
static int Run(int argc, char** argv) {
    int status = 1;
    if (argc == 2 && argv[1][0] == 's') {
        status = CheckSwap();
    } else if (argc == 2 && (argv[1][0] == 'r' || argv[1][0] == 'i')) {
        status = CheckRemoteSwap(argv[1][0] == 'i');
    } else if (argc == 2 && argv[1][0] == 'g') {
        /*
         * Force process allocation from recycled frames, then extend the timer heap.
         */
        const unsigned frames = DrainFrames();
        timed                 = 1;
        status                = frames ? 0 : 15;
        for (unsigned round = 0; round < 3 && !status; ++round) {
            status = Processes(7, 0);
            if (!status) {
                entered = 0;
                status  = Threads(20);
            }
            if (!status && DrainFrames() != frames) {
                status = 16;
            }
        }
    } else if (argc == 2 && argv[1][0] == 'e') {
        status = Processes(0, 0);
        if (status == 0) {
            status = Processes(0, 0);
        }
        if (status == 0) {
            status = CheckFrameRecovery();
        }
        if (status == 0) {
            status = Threads(0);
        }
        if (status == 0) {
            status = Threads(0);
        }
    } else if (argc == 3 && argv[1][0] == 't') {
        const unsigned count = Count(argv[2]);
        status               = count != 0 ? Threads(count) : 1;
    } else if (argc == 3) {
        const unsigned processes = Count(argv[1]);
        const unsigned workers   = Count(argv[2]);
        if (processes != 0 && workers != 0) {
            status = ExtendedMapping();
            if (status == 0) {
                status = Processes(processes, workers);
            }
        }
    }
    if (status != 0) {
        char failed[]              = "task-capacity: failed stage 00\n";
        failed[sizeof(failed) - 4] = (char)('0' + status / 10);
        failed[sizeof(failed) - 3] = (char)('0' + status % 10);
        (void)write(STDOUT_FILENO, failed, sizeof(failed) - 1);
        return status;
    }
    static const char report[] = "task-capacity: concurrent tasks and resource recovery OK\n";
    return write(STDOUT_FILENO, report, sizeof(report) - 1) != sizeof(report) - 1;
}

#if defined(MINIOS_NATIVE_POSIX)
_Noreturn void _start(int argc, char** argv, char** environment) {
    (void)environment;
    _exit(Run(argc, argv));
}
#else
int main(int argc, char** argv) {
    return Run(argc, argv);
}
#endif
