/**
 * @file lifecycle.c
 * @brief Exercises native pthread joins and process reaping across slot reuse.
 */

#include "user/include/errno.h"
#include "user/include/pthread.h"
#include "user/include/signal.h"
#include "user/include/sys/wait.h"
#include "user/include/time.h"
#include "user/include/unistd.h"

#include <stdint.h>

enum {
    MAX_WAITERS = 512
};

static pthread_t             targets[MAX_WAITERS];
static pthread_t             joiners[MAX_WAITERS];
static pthread_mutex_t       gates[MAX_WAITERS];
static unsigned              indices[MAX_WAITERS];
static unsigned              expected;
static unsigned              arrived;
static int                   started[2];
static int                   completed[2];
static volatile sig_atomic_t signalsSeen;

static void OnSignal(int signal) {
    (void)signal;
    ++signalsSeen;
}

static void* WaitForRelease(void* argument) {
    pthread_mutex_t* gate = argument;
    return pthread_mutex_lock(gate) == 0 && pthread_mutex_unlock(gate) == 0 ? gate : 0;
}

static void* CollectThread(void* argument) {
    const unsigned index = *(const unsigned*)argument;
    if (__atomic_add_fetch(&arrived, 1, __ATOMIC_ACQ_REL) == expected &&
        write(started[1], "s", 1) != 1) {
        return 0;
    }
    void* result;
    return pthread_join(targets[index], &result) == 0 && result == &gates[index] &&
                   write(completed[1], "c", 1) == 1
               ? argument
               : 0;
}

static int CheckJoins(unsigned count, uint64_t* elapsed) {
    struct sigaction action = {.sa_handler = OnSignal};
    if (sigemptyset(&action.sa_mask) != 0 || sigaction(SIGUSR1, &action, 0) != 0 ||
        pipe(started) != 0 || pipe(completed) != 0) {
        return 0;
    }
    expected = count;
    for (unsigned index = 0; index < count; ++index) {
        indices[index] = index;
        if (pthread_mutex_init(&gates[index], 0) != 0 || pthread_mutex_lock(&gates[index]) != 0 ||
            pthread_create(&targets[index], 0, WaitForRelease, &gates[index]) != 0 ||
            pthread_create(&joiners[index], 0, CollectThread, &indices[index]) != 0) {
            return 0;
        }
    }
    char                  byte;
    const struct timespec settle = {0, 1000000};
    if (read(started[0], &byte, 1) != 1 || byte != 's' || nanosleep(&settle, 0) != 0 ||
        pthread_kill(joiners[count - 1], SIGUSR1) != 0) {
        return 0;
    }

    struct timespec begin;
    struct timespec end;
    if (clock_gettime(CLOCK_MONOTONIC, &begin) != 0) {
        return 0;
    }

    /*
     * Release exactly one target and wait for its joiner before waking the next.
     */
    for (unsigned index = 0; index < count; ++index) {
        if (pthread_mutex_unlock(&gates[index]) != 0 || read(completed[0], &byte, 1) != 1 ||
            byte != 'c') {
            return 0;
        }
    }
    if (clock_gettime(CLOCK_MONOTONIC, &end) != 0) {
        return 0;
    }
    *elapsed = 1000000000ull * (end.tv_sec - begin.tv_sec) + end.tv_nsec - begin.tv_nsec;
    for (unsigned index = 0; index < count; ++index) {
        void* result;
        if (pthread_join(joiners[index], &result) != 0 || result != &indices[index] ||
            pthread_mutex_destroy(&gates[index]) != 0) {
            return 0;
        }
    }
    return signalsSeen == 1 && close(started[0]) == 0 && close(started[1]) == 0 &&
           close(completed[0]) == 0 && close(completed[1]) == 0;
}

static int CheckReaping(void) {
    int release[2];
    int reply[2];
    if (pipe(release) != 0 || pipe(reply) != 0) {
        return 0;
    }

    const pid_t child = fork();
    if (child == 0) {
        const pid_t parent     = getpid();
        const pid_t grandchild = fork();
        if (grandchild != 0) {
            _exit(grandchild < 0 ? 1 : 42);
        }
        char token;

        /*
         * The parent releases this gate only after reaping the original parent and forking again.
         */
        const int adopted =
            read(release[0], &token, 1) == 1 && token == 'r' && getppid() == 0 && parent != 0;
        (void)write(reply[1], adopted ? "a" : "e", 1);
        _exit(adopted ? 0 : 2);
    }

    int status;
    if (child < 0 || waitpid(child, &status, 0) != child || !WIFEXITED(status) ||
        WEXITSTATUS(status) != 42) {
        return 0;
    }
    const pid_t replacement = fork();
    if (replacement == 0) {
        _exit(9);
    }
    char token;
    return replacement > 0 && write(release[1], "r", 1) == 1 && read(reply[0], &token, 1) == 1 &&
           token == 'a' && waitpid(-1, &status, 0) == replacement && WIFEXITED(status) &&
           WEXITSTATUS(status) == 9 && waitpid(-1, &status, WNOHANG) == -1 && errno == ECHILD &&
           close(release[0]) == 0 && close(release[1]) == 0 && close(reply[0]) == 0 &&
           close(reply[1]) == 0;
}

struct ChildWait {
    /**
     * @brief Child process to collect.
     */
    pid_t id;

    /**
     * @brief Pipe used to release this child independently.
     */
    int release[2];

    /**
     * @brief Expected child exit code.
     */
    int status;
};

static void* CollectChild(void* argument) {
    const struct ChildWait* child = argument;
    int                     status;
    if (waitpid(child->id, &status, 0) != child->id || !WIFEXITED(status) ||
        WEXITSTATUS(status) != child->status) {
        return 0;
    }
    return argument;
}

static int CheckConcurrentWaitpid(void) {
    struct ChildWait children[3];
    pthread_t        waiters[3];
    for (unsigned index = 0; index < 3; ++index) {
        struct ChildWait* child = &children[index];
        child->status           = 10 + index;
        if (pipe(child->release) != 0) {
            return 0;
        }
        child->id = fork();
        if (child->id == 0) {
            char token;
            _exit(read(child->release[0], &token, 1) == 1 ? child->status : 1);
        }
        if (child->id < 0) {
            return 0;
        }
    }
    for (unsigned index = 0; index < 3; ++index) {
        if (pthread_create(&waiters[index], 0, CollectChild, &children[index]) != 0) {
            return 0;
        }
    }
    const struct timespec settle = {0, 1000000};
    if (nanosleep(&settle, 0) != 0) {
        return 0;
    }

    /*
     * Release children in a different order from their waiters' enrollment.
     */
    for (unsigned index = 3; index != 0;) {
        struct ChildWait* child = &children[--index];
        void*             result;
        if (write(child->release[1], "r", 1) != 1 || pthread_join(waiters[index], &result) != 0 ||
            result != child || close(child->release[0]) != 0 || close(child->release[1]) != 0) {
            return 0;
        }
    }
    return waitpid(-1, 0, WNOHANG) == -1 && errno == ECHILD;
}

static void ReportTime(uint64_t elapsed) {
    static const char label[] = "lifecycle: join work ns ";
    char              digits[24];
    char*             cursor = digits + sizeof(digits) - 1;
    *cursor                  = '\n';
    do {
        *--cursor = '0' + elapsed % 10;
        elapsed /= 10;
    } while (elapsed != 0);
    (void)write(STDOUT_FILENO, label, sizeof(label) - 1);
    (void)write(STDOUT_FILENO, cursor, digits + sizeof(digits) - cursor);
}

_Noreturn void _start(int argc, char** argv, char** envp) {
    (void)envp;
    unsigned count = 32;
    if (argc == 2) {
        count = 0;
        for (const char* digit = argv[1]; *digit != '\0'; ++digit) {
            if (*digit < '0' || *digit > '9' || count > MAX_WAITERS) {
                _exit(1);
            }
            count = count * 10 + *digit - '0';
        }
    }
    uint64_t elapsed;
    if (count == 0 || count > MAX_WAITERS || !CheckJoins(count, &elapsed)) {
        _exit(2);
    }
    if (!CheckReaping() || !CheckConcurrentWaitpid()) {
        _exit(3);
    }
    if (argc == 2) {
        ReportTime(elapsed);
    }
    static const char passed[] =
        "lifecycle: targeted joins, signal restart and child adoption OK\n";
    (void)write(STDOUT_FILENO, passed, sizeof(passed) - 1);
    _exit(0);
}
