/**
 * @file fork-memory.c
 * @brief Checks that fork shares untouched pages without sharing subsequent writes.
 */

#ifdef MINIOS_NATIVE_POSIX
#include "user/include/errno.h"
#include "user/include/pthread.h"
#include "user/include/sched.h"
#include "user/include/sys/mman.h"
#include "user/include/sys/wait.h"
#include "user/include/time.h"
#include "user/include/unistd.h"
#else
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#endif

enum {
    PAGE_BYTES     = 4096,
    MAPPING_BYTES  = 4 * 1024 * 1024,
    CHILDREN       = 4,
    SNAPSHOT_BYTES = 3 * PAGE_BYTES,
    CHUNK          = 64 * PAGE_BYTES
};

static unsigned phase;

static void* WriteParentPage(void* data) {
    volatile unsigned char* page = data;
    *page                        = 6;
    __atomic_store_n(&phase, 1, __ATOMIC_RELEASE);
    while (__atomic_load_n(&phase, __ATOMIC_ACQUIRE) != 2) {
        sched_yield();
    }
    *page = 81;
    return data;
}

static int CheckChild(unsigned char* memory, int fd, unsigned char mark) {
    unsigned char* split = memory + 2 * PAGE_BYTES - 2;
    if (read(fd, split, 4) != 4 || split[0] != 'g' || split[1] != 'o' || split[2] != '!' ||
        split[3] != '!') {
        return 1;
    }

    /*
     * User stores and kernel clock copy-out must each create a private writable leaf.
     */
    volatile unsigned char* first       = memory;
    struct timespec*        now         = (struct timespec*)(memory + 6 * PAGE_BYTES + 16);
    const struct timespec*  parentClock = (const struct timespec*)(memory + 7 * PAGE_BYTES + 16);
    if (*first != 1 || memory[5 * PAGE_BYTES] != 6 || parentClock->tv_sec != 0 ||
        parentClock->tv_nsec != 0 || clock_gettime(CLOCK_MONOTONIC, now) != 0 ||
        (now->tv_sec == 0 && now->tv_nsec == 0)) {
        return 2;
    }
    *first = mark;
    if (*first != mark) {
        return 3;
    }

#ifndef MINIOS_NATIVE_POSIX

    /*
     * Changing the access of a shared read-only page must still preserve isolation.
     */
    unsigned char* formerlyReadonly = memory + 8 * PAGE_BYTES;
    if (mprotect(formerlyReadonly, PAGE_BYTES, PROT_READ | PROT_WRITE) != 0 ||
        *formerlyReadonly != 9) {
        return 4;
    }
    *formerlyReadonly = mark;
#endif

    return 0;
}

static int CheckForkMemory(void) {
    unsigned char* memory =
        mmap(0, MAPPING_BYTES, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    int gate[2];
    if (memory == MAP_FAILED || pipe(gate) != 0) {
        return 1;
    }
    for (unsigned offset = 0; offset < MAPPING_BYTES; offset += PAGE_BYTES) {
        memory[offset] = (unsigned char)(1 + offset / PAGE_BYTES % 251);
    }
#ifndef MINIOS_NATIVE_POSIX
    if (mprotect(memory + 8 * PAGE_BYTES, PAGE_BYTES, PROT_READ) != 0) {
        return 2;
    }
#endif

    pthread_t sibling;
    if (pthread_create(&sibling, 0, WriteParentPage, memory + 5 * PAGE_BYTES) != 0) {
        return 3;
    }
    while (__atomic_load_n(&phase, __ATOMIC_ACQUIRE) == 0) {
        sched_yield();
    }

    /*
     * All children remain alive together. Eagerly copying the mapping runs out of RAM.
     */
    pid_t children[CHILDREN];
    for (unsigned index = 0; index < CHILDREN; ++index) {
        const pid_t child = fork();
        if (child < 0) {
            return 4;
        }
        if (child == 0) {
            if (close(gate[1]) != 0) {
                _exit(1);
            }
            _exit(CheckChild(memory, gate[0], 50 + index));
        }
        children[index] = child;
    }
    __atomic_store_n(&phase, 2, __ATOMIC_RELEASE);
    struct timespec* now = (struct timespec*)(memory + 7 * PAGE_BYTES + 16);
    if (pthread_join(sibling, 0) != 0 || memory[5 * PAGE_BYTES] != 81 ||
        clock_gettime(CLOCK_MONOTONIC, now) != 0 || write(gate[1], "go!!go!!go!!go!!", 16) != 16) {
        return 5;
    }
    for (unsigned index = 0; index < CHILDREN; ++index) {
        int status = 0;
        if (waitpid(children[index], &status, 0) != children[index] || !WIFEXITED(status) ||
            WEXITSTATUS(status) != 0) {
            return 6;
        }
    }

    const struct timespec* childClock = (const struct timespec*)(memory + 6 * PAGE_BYTES + 16);
    if (memory[0] != 1 || memory[2 * PAGE_BYTES - 2] != 0 || memory[2 * PAGE_BYTES - 1] != 0 ||
        memory[2 * PAGE_BYTES] != 3 || memory[8 * PAGE_BYTES] != 9 || childClock->tv_sec != 0 ||
        childClock->tv_nsec != 0) {
        return 7;
    }
    return close(gate[0]) == 0 && close(gate[1]) == 0 && munmap(memory, MAPPING_BYTES) == 0 ? 0 : 8;
}

/**
 * @brief Exhausts mappings, then spends any remaining table budget on private writes.
 * @param snapshot Three shared pages, with the first reserved for the failure check.
 */
static void ExhaustFrames(void* snapshot) {
    /*
     * The first failed mmap must be able to store errno even with no frames left.
     */
    volatile int* error = &errno;
    *error              = 0;
    size_t bytes        = CHUNK;
    for (;;) {
        if (mmap(0, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0) ==
            MAP_FAILED) {
            if (errno != ENOMEM) {
                _exit(91);
            }
            if (bytes == PAGE_BYTES) {
                break;
            }
            bytes = PAGE_BYTES;
        }
    }

    /*
     * At a sparse boundary mmap may need two table frames before the data
     * frame. A failed mapping returns those frames. Existing copy-on-write
     * leaves need just one each and leave the first page shared for the test.
     */
    for (size_t offset = PAGE_BYTES; offset < SNAPSHOT_BYTES; offset += PAGE_BYTES) {
        struct timespec* clock = (struct timespec*)((unsigned char*)snapshot + offset);
        if (clock_gettime(CLOCK_MONOTONIC, clock) != 0) {
            if (errno != EFAULT) {
                _exit(92);
            }
            break;
        }
    }
}

#ifndef MINIOS_NATIVE_POSIX
static void* WaitForExit(void* argument) {
    char byte;
    (void)read(*(const int*)argument, &byte, 1);
    return 0;
}

static int CheckThreadExit(void) {
    int* tid = mmap(0, SNAPSHOT_BYTES, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    int  gate[2];
    if (tid == MAP_FAILED || pipe(gate) != 0) {
        return 1;
    }
    *tid              = 420;
    const pid_t child = fork();
    if (child < 0) {
        return 2;
    }
    if (child == 0) {
        char      byte;
        pthread_t sibling;
        if (read(gate[0], &byte, 1) != 1 || syscall(SYS_set_tid_address, tid) < 0 ||
            pthread_create(&sibling, 0, WaitForExit, &gate[0]) != 0) {
            _exit(1);
        }
        ExhaustFrames(tid);
        syscall(SYS_exit, 0);
        _exit(2);
    }

    /*
     * Touch the parent's stack before the child exhausts memory with its snapshot.
     */
    int status;
    *(volatile int*)&status = 0;
    if (write(gate[1], "x", 1) != 1 || waitpid(child, &status, 0) != child ||
        !WIFSIGNALED(status) || WTERMSIG(status) != SIGKILL || *tid != 420) {
        return 3;
    }
    return close(gate[0]) == 0 && close(gate[1]) == 0 && munmap(tid, SNAPSHOT_BYTES) == 0 ? 0 : 4;
}
#endif

static int CheckFailedCopyOut(void) {
    unsigned char* page =
        mmap(0, SNAPSHOT_BYTES, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    int data[2];
    int notice[2];
    int release[2];
    if (page == MAP_FAILED || pipe(data) != 0 || pipe(notice) != 0 || pipe(release) != 0) {
        return 1;
    }
    *page             = 51;
    const pid_t child = fork();
    char        byte;
    if (child < 0) {
        return 2;
    }
    if (child == 0) {
        if (close(release[1]) != 0 || write(notice[1], "r", 1) != 1 ||
            read(release[0], &byte, 1) != 1 || byte != 'q' || *page != 51) {
            _exit(1);
        }
        _exit(0);
    }
    if (read(notice[0], &byte, 1) != 1 || write(data[1], "d", 1) != 1) {
        return 3;
    }

    void* reserve = mmap(0, CHUNK, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (reserve == MAP_FAILED) {
        return 9;
    }
    ExhaustFrames(page);
    if (read(data[0], page, 1) != -1 || errno != EFAULT || *page != 51) {
        return 4;
    }

    /*
     * Releasing the reserve lets the copy-out retry without losing the queued byte.
     */
    if (munmap(reserve, CHUNK) != 0 || read(data[0], page, 1) != 1 || *page != 'd' ||
        write(release[1], "q", 1) != 1) {
        return 5;
    }
    int status = 0;
    return waitpid(child, &status, 0) == child && status == 0 ? 0 : 6;
}

static int Run(void) {
    int failure = CheckForkMemory();
    int stage   = 1;
#ifndef MINIOS_NATIVE_POSIX
    if (failure == 0) {
        stage   = 2;
        failure = CheckThreadExit();
    }
#endif
    if (failure == 0) {
        stage   = 3;
        failure = CheckFailedCopyOut();
    }
    if (failure != 0) {
        char message[] = "fork-memory: stage 0 failed 0\n";
        message[sizeof("fork-memory: stage ") - 1] += stage;
        message[sizeof(message) - 3] += failure;
        (void)write(STDOUT_FILENO, message, sizeof(message) - 1);
        return failure;
    }
    static const char passed[] =
        "fork-memory: four snapshots, private writes and copy-out recovery OK\n";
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
