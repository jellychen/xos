/**
 * @file task-capacity.c
 * @brief Checks concurrent tasks, sparse mappings and allocation recovery under pressure.
 */

#if defined(MINIOS_NATIVE_POSIX)
#include "user/include/errno.h"
#include "user/include/pthread.h"
#include "user/include/sys/mman.h"
#include "user/include/sys/wait.h"
#include "user/include/unistd.h"
#else
#include <errno.h>
#include <pthread.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include <stdint.h>

enum {
    kMaximumTasks = 512,
    kSpan         = 2 * 1024 * 1024 + 4096,
};

static int       read_gate;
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
    pid_t child       = fork();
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

    // A further fork must succeed after all child records and pages are available again.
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
    if (argc == 2 && argv[1][0] == 'e') {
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
