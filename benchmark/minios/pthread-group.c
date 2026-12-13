/**
 * @file pthread-group.c
 * @brief Independent native C17 client of the public pthread ABI.
 */

#include "user/include/errno.h"
#include "user/include/pthread.h"
#include "user/include/sys/mman.h"
#include "user/include/sys/wait.h"
#include "user/include/sys/resource.h"
#include "user/include/time.h"
#include "user/include/unistd.h"

#define CHECK(test)          \
    do {                     \
        if (!(test))         \
            _exit(__LINE__); \
    } while (0)

enum {
    participants = 6,
    rounds       = 32
};

static pthread_rwlock_t  lock = PTHREAD_RWLOCK_INITIALIZER;
static pthread_barrier_t gate;
static unsigned          values[participants], serial[rounds * 3], total;

static pthread_key_t  key;
static pthread_once_t once = PTHREAD_ONCE_INIT;
static unsigned       initialized, destructors, attempts;

static void Initialize(void) {
    __atomic_add_fetch(&initialized, 1, __ATOMIC_RELAXED);
    sched_yield();
}

static void Destroy(void* data) {
    CHECK(!pthread_getspecific(key));
    __atomic_add_fetch(&destructors, 1, __ATOMIC_RELAXED);
    CHECK(!pthread_setspecific(key, data));
}

static void Retry(void) {
    if (++attempts == 1) {
        CHECK(!pthread_cancel(pthread_self()));
        pthread_testcancel();
        _exit(201);
    }
}

static void* Interrupt(void* ignored) {
    CHECK(!pthread_setspecific(key, &attempts));
    CHECK(!pthread_once(&once, Retry));
    return ignored;
}

static void CheckKeys(void) {
    pthread_key_t keys[PTHREAD_KEYS_MAX], extra;
    CHECK(sysconf(_SC_THREAD_KEYS_MAX) == PTHREAD_KEYS_MAX);
    CHECK(sysconf(_SC_THREAD_DESTRUCTOR_ITERATIONS) == PTHREAD_DESTRUCTOR_ITERATIONS);
    for (int i = 0; i < PTHREAD_KEYS_MAX; ++i) {
        CHECK(!pthread_key_create(&keys[i], 0));
    }
    CHECK(pthread_key_create(&extra, 0) == EAGAIN);
    CHECK(!pthread_setspecific(keys[0], &once));
    for (int i = 0; i < PTHREAD_KEYS_MAX; ++i) {
        CHECK(!pthread_key_delete(keys[i]));
    }
    CHECK(!pthread_key_create(&key, Destroy) && !pthread_getspecific(key));
    CHECK(pthread_setspecific(keys[0], &once) == EINVAL);
    CHECK(!pthread_setspecific(key, &once));
    pthread_t thread;
    void*     result = 0;
    CHECK(!pthread_create(&thread, 0, Interrupt, 0));
    CHECK(!pthread_join(thread, &result) && result == PTHREAD_CANCELED);
    CHECK(destructors == PTHREAD_DESTRUCTOR_ITERATIONS && pthread_getspecific(key) == &once);
    CHECK(!pthread_once(&once, Retry) && !pthread_once(&once, Retry) && attempts == 2);
}

static void Meet(unsigned index) {
    int result = pthread_barrier_wait(&gate);
    CHECK(result == 0 || result == PTHREAD_BARRIER_SERIAL_THREAD);
    if (result) {
        __atomic_add_fetch(&serial[index], 1, __ATOMIC_RELAXED);
    }
}

static void* Worker(void* argument) {
    unsigned id = (uintptr_t)argument;
    CHECK(!pthread_once(&once, Initialize) && initialized == 1);
    if (id) {
        CHECK(!pthread_getspecific(key));
        CHECK(!pthread_setspecific(key, argument));
    }
    for (unsigned i = 0; i < rounds; ++i) {
        CHECK(!pthread_rwlock_rdlock(&lock));
        values[id] = i + 1;
        Meet(i * 3);
        CHECK(pthread_getspecific(key) == (id ? argument : &once));
        for (unsigned j = 0; j < participants; ++j) {
            CHECK(values[j] == i + 1);
        }
        CHECK(pthread_rwlock_trywrlock(&lock) == EBUSY);
        Meet(i * 3 + 1);
        CHECK(!pthread_rwlock_unlock(&lock));
        CHECK(!pthread_rwlock_wrlock(&lock));
        ++total;
        CHECK(!pthread_rwlock_unlock(&lock));
        Meet(i * 3 + 2);
    }
    return argument;
}

static uint64_t Now(void) {
    struct timespec time;
    CHECK(!clock_gettime(CLOCK_MONOTONIC, &time));
    return time.tv_sec * 1000000000ull + time.tv_nsec;
}

static void Report(uint64_t value) {
    char     text[22];
    unsigned n = sizeof(text);
    text[--n]  = '\n';
    do {
        text[--n] = '0' + value % 10;
        value /= 10;
    } while (value);
    CHECK(write(1, text + n, sizeof(text) - n) == (ssize_t)(sizeof(text) - n));
}

static void Team(void) {
    once        = PTHREAD_ONCE_INIT;
    initialized = destructors = 0;
    pthread_t ids[participants - 1];
    CHECK(!pthread_barrier_init(&gate, 0, participants));
    total = 0;
    for (unsigned i = 0; i < rounds * 3; ++i) {
        serial[i] = 0;
    }
    uint64_t start = Now();
    for (uintptr_t i = 1; i < participants; ++i) {
        CHECK(!pthread_create(&ids[i - 1], 0, Worker, (void*)i));
    }
    Worker(0);
    for (uintptr_t i = 1; i < participants; ++i) {
        void* result = 0;
        CHECK(!pthread_join(ids[i - 1], &result) && result == (void*)i);
    }
    uint64_t elapsed = Now() - start;
    CHECK(initialized == 1 && destructors == (participants - 1) * PTHREAD_DESTRUCTOR_ITERATIONS);
    CHECK(total == participants * rounds);
    for (unsigned i = 0; i < rounds * 3; ++i) {
        CHECK(serial[i] == 1);
    }
    CHECK(!pthread_barrier_destroy(&gate));
    Report(elapsed);
}

struct Shared {
    /**
     * @brief Process-shared rendezvous for the test phases.
     */
    pthread_barrier_t barrier;

    /**
     * @brief Lock protecting the shared counter.
     */
    pthread_rwlock_t lock;

    /**
     * @brief Value transferred between processes under the lock.
     */
    unsigned value;
};

static void CrossProcess(void) {
    struct Shared* page = mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    CHECK(page != MAP_FAILED);
    pthread_barrierattr_t ba;
    pthread_rwlockattr_t  ra;
    int                   value;
    CHECK(!pthread_barrierattr_init(&ba) && !pthread_rwlockattr_init(&ra));
    CHECK(!pthread_barrierattr_getpshared(&ba, &value) && value == PTHREAD_PROCESS_PRIVATE);
    CHECK(!pthread_rwlockattr_getpshared(&ra, &value) && value == PTHREAD_PROCESS_PRIVATE);
    CHECK(pthread_rwlockattr_setpshared(&ra, 2) == EINVAL);
    CHECK(pthread_barrierattr_setpshared(&ba, 2) == EINVAL);
    CHECK(!pthread_barrierattr_setpshared(&ba, PTHREAD_PROCESS_SHARED));
    CHECK(!pthread_rwlockattr_setpshared(&ra, PTHREAD_PROCESS_SHARED));
    CHECK(!pthread_barrier_init(&page->barrier, &ba, 2));
    CHECK(!pthread_rwlock_init(&page->lock, &ra));
    CHECK(!pthread_barrierattr_destroy(&ba) && !pthread_rwlockattr_destroy(&ra));
    CHECK(!pthread_rwlock_wrlock(&page->lock));
    pid_t child = fork();
    CHECK(child >= 0);
    if (!child) {
        CHECK(pthread_rwlock_tryrdlock(&page->lock) == EBUSY);
        struct timespec deadline = {0, 0};
        CHECK(pthread_rwlock_timedrdlock(&page->lock, &deadline) == ETIMEDOUT);
        int rc = pthread_barrier_wait(&page->barrier);
        CHECK(rc == 0 || rc == PTHREAD_BARRIER_SERIAL_THREAD);
        CHECK(!pthread_rwlock_rdlock(&page->lock));
        CHECK(page->value == 42 && !pthread_rwlock_unlock(&page->lock));
        _exit(0);
    }
    int rc = pthread_barrier_wait(&page->barrier);
    CHECK(rc == 0 || rc == PTHREAD_BARRIER_SERIAL_THREAD);
    page->value = 42;
    CHECK(!pthread_rwlock_unlock(&page->lock));
    int status;
    CHECK(waitpid(child, &status, 0) == child && status == 0);
    CHECK(!pthread_barrier_destroy(&page->barrier) && !pthread_rwlock_destroy(&page->lock));
    CHECK(!munmap(page, 4096));
}

static void* Timeout(void* arg) {
    struct timespec deadline;
    CHECK(!clock_gettime(CLOCK_MONOTONIC, &deadline));
    deadline.tv_nsec += 2000000;
    if (deadline.tv_nsec >= 1000000000) {
        deadline.tv_sec++;
        deadline.tv_nsec -= 1000000000;
    }
    CHECK(pthread_rwlock_clockwrlock(&lock, CLOCK_MONOTONIC, &deadline) == ETIMEDOUT);
    CHECK(Now() >= (uint64_t)deadline.tv_sec * 1000000000 + deadline.tv_nsec);
    return arg;
}

static unsigned trace;

static void First(void) {
    trace = trace * 10 + 1;
}

static void Second(void) {
    trace = trace * 10 + 2;
}

static void Parent(void) {
    trace = trace * 10 + 3;
    errno = EINVAL;
}

static void Child(void) {
    trace = trace * 10 + 4;
}

static void CheckFork(void) {
    errno = EBUSY;
    CHECK(!pthread_atfork(First, Parent, Child) && errno == EBUSY);
    CHECK(!pthread_atfork(Second, First, Second));
    CHECK(!pthread_atfork(0, 0, 0));
    struct rlimit before;
    CHECK(!getrlimit(RLIMIT_NPROC, &before));
    struct rlimit low = {1, before.rlim_max};
    CHECK(!setrlimit(RLIMIT_NPROC, &low));
    CHECK(fork() == -1 && errno == EAGAIN && trace == 2131);
    CHECK(!setrlimit(RLIMIT_NPROC, &before));
    for (int raw = 0; raw < 2; ++raw) {
        trace    = 0;
        pid_t id = raw ? _Fork() : fork();
        CHECK(id >= 0);
        if (!id) {
            _exit(trace == (raw ? 0u : 2142u) ? 0 : 1);
        }
        CHECK(trace == (raw ? 0u : 2131u));
        int status;
        CHECK(waitpid(id, &status, 0) == id && !status);
    }
    for (int i = 0; i < 5; ++i) {
        trace          = 0;
        uint64_t start = Now();
        pid_t    id    = fork();
        CHECK(id >= 0);
        if (!id) {
            _exit(trace == 2142 ? 0 : 1);
        }
        int status;
        CHECK(waitpid(id, &status, 0) == id && !status && trace == 2131);
        Report(Now() - start);
    }
}

_Noreturn void _start(void) {
    CHECK(pthread_barrier_init(&gate, 0, 0) == EINVAL);
    CHECK(!pthread_barrier_init(&gate, 0, 1));
    CHECK(pthread_barrier_wait(&gate) == PTHREAD_BARRIER_SERIAL_THREAD);
    CHECK(!pthread_barrier_destroy(&gate));
    struct timespec past = {0, 0};
    CHECK(!pthread_rwlock_timedrdlock(&lock, &past));
    CHECK(!pthread_rwlock_tryrdlock(&lock));
    CHECK(pthread_rwlock_destroy(&lock) == EBUSY);
    CHECK(!pthread_rwlock_unlock(&lock));
    pthread_t id;
    CHECK(!pthread_create(&id, 0, Timeout, 0) && !pthread_join(id, 0));
    CHECK(!pthread_rwlock_unlock(&lock));
    CHECK(!pthread_rwlock_timedwrlock(&lock, &past));
    CHECK(pthread_rwlock_tryrdlock(&lock) == EBUSY);
    CHECK(!pthread_rwlock_unlock(&lock));
    CrossProcess();
    CheckKeys();
    for (int i = 0; i < 5; ++i) {
        Team();
    }
    CHECK(!pthread_rwlock_destroy(&lock));
    CHECK(!pthread_key_delete(key));
    CheckFork();
    _exit(0);
}
