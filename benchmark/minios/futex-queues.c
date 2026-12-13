/**
 * @file futex-queues.c
 * @brief Verifies private futex keys, bitsets, requeueing and waiter cleanup.
 */

#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdint.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

enum {
    kWait           = 0,
    kWake           = 1,
    kCompareRequeue = 4,
    kWaitBitset     = 9,
    kWakeBitset     = 10,
    kPrivate        = 128,
};

struct Waiter {
    /**
     * @brief Word used as the wait key.
     */
    int* address;

    /**
     * @brief Bits selecting matching wake requests.
     */
    unsigned mask;

    /**
     * @brief Error expected when the wait fails.
     */
    int expected_error;
};

static int source;
static int target;

static long
Futex(int* address, int operation, unsigned value, uintptr_t argument, int* second, unsigned mask) {
    return syscall(SYS_futex, address, operation | kPrivate, value, argument, second, mask);
}

static void* Wait(void* data) {
    const struct Waiter* waiter = data;
    long                 result;
    if (waiter->expected_error == ETIMEDOUT) {
        const struct timespec timeout = {0, 120000000};
        result                        = Futex(waiter->address, kWait, 0, (uintptr_t)&timeout, 0, 0);
    } else {
        result = Futex(waiter->address, kWaitBitset, 0, 0, 0, waiter->mask);
    }
    const int expected = waiter->expected_error;
    return (expected == 0 ? result == 0 : result == -1 && errno == expected) ? data : 0;
}

static int Start(pthread_t* thread, struct Waiter* waiter) {
    const struct sched_param priority = {.sched_priority = 1};

    /*
     * On one CPU this lets the waiter park before the ordinary creator resumes.
     */
    return pthread_create(thread, 0, Wait, waiter) == 0 &&
           pthread_setschedparam(*thread, SCHED_RR, &priority) == 0;
}

static int Join(pthread_t thread, const struct Waiter* waiter) {
    void* result;
    return pthread_join(thread, &result) == 0 && result == waiter;
}

static int IsolatedChild(void) {
    const pid_t child = fork();
    if (child == 0) {
        _exit(Futex(&source, kWake, 8, 0, 0, 0) == 0 ? 0 : 9);
    }
    int status;
    return child > 0 && waitpid(child, &status, 0) == child && status == 0;
}

static int CheckRequeue(void) {
    struct Waiter waiters[] = {
        {&source, 1, 0},
        {&source, 2, 0},
        {&source, 2, 0},
        {&target, 4, 0},
    };
    pthread_t threads[4];
    for (unsigned i = 0; i < 4; ++i) {
        if (!Start(&threads[i], &waiters[i])) {
            return 0;
        }
    }
    if (!IsolatedChild() || Futex(&source, kWakeBitset, 4, 0, 0, 4) != 0 ||
        Futex(&source, kWakeBitset, 4, 0, 0, 1) != 1 ||
        Futex(&source, kCompareRequeue, 0, 2, &target, 1) != -1 || errno != EAGAIN ||
        Futex(&source, kCompareRequeue, 0, 2, &target, 0) != 2 ||
        Futex(&source, kWake, 4, 0, 0, 0) != 0 || Futex(&target, kWakeBitset, 4, 0, 0, 2) != 2 ||
        Futex(&target, kWakeBitset, 4, 0, 0, 4) != 1) {
        return 0;
    }
    for (unsigned i = 0; i < 4; ++i) {
        if (!Join(threads[i], &waiters[i])) {
            return 0;
        }
    }
    return 1;
}

static void HandleSignal(int number) {
    (void)number;
}

static int CheckCleanup(void) {
    struct Waiter    timeout     = {&source, 1, ETIMEDOUT};
    struct Waiter    interrupted = {&source, 1, EINTR};
    pthread_t        thread;
    struct sigaction action = {.sa_handler = HandleSignal};
    if (pthread_create(&thread, 0, Wait, &timeout) != 0 || !Join(thread, &timeout) ||
        Futex(&source, kWake, 1, 0, 0, 0) != 0 || sigaction(SIGUSR1, &action, 0) != 0 ||
        !Start(&thread, &interrupted) || pthread_kill(thread, SIGUSR1) != 0 ||
        !Join(thread, &interrupted) || Futex(&source, kWake, 1, 0, 0, 0) != 0) {
        return 0;
    }

    const pid_t child = fork();
    if (child == 0) {
        struct Waiter abandoned = {&source, 1, 0};
        _exit(Start(&thread, &abandoned) ? 0 : 8);
    }
    int status;
    if (child <= 0 || waitpid(child, &status, 0) != child || status != 0) {
        return 0;
    }

    struct Waiter reused = {&source, 1, 0};
    return Start(&thread, &reused) && Futex(&source, kWake, 4, 0, 0, 0) == 1 &&
           Join(thread, &reused);
}

int main(void) {
    if (!CheckRequeue()) {
        return 1;
    }
    if (!CheckCleanup()) {
        return 2;
    }
    static const char passed[] = "futex: private keys, bitsets, requeue and waiter cleanup OK\n";
    (void)write(STDOUT_FILENO, passed, sizeof(passed) - 1);
    return 0;
}
