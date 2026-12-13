/**
 * @file cancel.c
 * @brief Verify cancellation delivery and cleanup in the cancelled thread.
 */

#include "user/include/errno.h"
#include "user/include/pthread.h"
#include "user/include/fcntl.h"
#include "user/include/mqueue.h"
#include "user/include/signal.h"
#include "user/include/sys/mman.h"
#include "user/include/sched.h"
#include "user/include/semaphore.h"
#include "user/include/sys/resource.h"
#include "user/include/unistd.h"
#include "user/include/sys/wait.h"

#define CHECK(test)          \
    do {                     \
        if (!(test))         \
            _exit(__LINE__); \
    } while (0)

static int             descriptors[2];
static unsigned        ready, order;
static sem_t           gate;
static pthread_mutex_t lock;
static pthread_cond_t  condition;

static void Record(void* arg) {
    order = order * 10 + (uintptr_t)arg;
}

static void Unlock(void* arg) {
    CHECK(!pthread_mutex_unlock(arg));
}

static void* Worker(void* arg) {
    uintptr_t mode = (uintptr_t)arg;
    int       old;
    pthread_cleanup_push(Record, (void*)1);
    pthread_cleanup_push(Record, (void*)2);
    if (mode == 1) {
        CHECK(!pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &old) && !old);
    }
    if (mode == 2) {
        CHECK(!pthread_setcanceltype(PTHREAD_CANCEL_ASYNCHRONOUS, &old) && !old);
    }
    __atomic_store_n(&ready, 1, __ATOMIC_RELEASE);
    if (mode == 1) {
        while (__atomic_load_n(&ready, __ATOMIC_ACQUIRE) == 1) {
            sched_yield();
        }
        pthread_testcancel();
        CHECK(!pthread_setcancelstate(PTHREAD_CANCEL_ENABLE, &old) && old == 1);
        pthread_testcancel();
    } else if (mode == 2) {
        for (;;) {
            __asm__ volatile("" ::: "memory");
        }
    } else if (mode == 3) {
        char byte;
        read(descriptors[0], &byte, 1);
    } else if (mode == 4) {
        sem_wait(&gate);
    } else if (mode == 5) {
        CHECK(!pthread_mutex_lock(&lock));
        pthread_cleanup_push(Unlock, &lock);
        pthread_cond_wait(&condition, &lock);
        pthread_cleanup_pop(1);
    } else {
        CHECK(!pthread_cancel(pthread_self()));
        sem_wait(&gate);
    }
    pthread_cleanup_pop(0);
    pthread_cleanup_pop(0);
    return 0;
}

_Noreturn void _start(void) {
    pthread_t id;
    CHECK(!pipe(descriptors));
    CHECK(!sem_init(&gate, 0, 0));
    CHECK(!pthread_mutex_init(&lock, 0));
    CHECK(!pthread_cond_init(&condition, 0));
    CHECK(pthread_setcanceltype(2, 0) == EINVAL);
    CHECK(pthread_setcancelstate(-1, 0) == EINVAL);
    struct rlimit before, saved;
    CHECK(getrlimit(RLIMIT_NLIMITS, &saved) == -1 && errno == EINVAL);
    for (int i = 0; i < RLIMIT_NLIMITS; ++i) {
        CHECK(!getrlimit(i, &before));
        struct rlimit low = {1, before.rlim_max};
        CHECK(!prlimit(0, i, &low, &saved));
        CHECK(before.rlim_cur == saved.rlim_cur && before.rlim_max == saved.rlim_max);
        if (i == RLIMIT_NPROC || i == RLIMIT_STACK) {
            CHECK(pthread_create(&id, 0, Worker, 0) == EAGAIN);
        }
        if (i == RLIMIT_NPROC) {
            CHECK(fork() == -1 && errno == EAGAIN);
        }
        if (i == RLIMIT_RTPRIO) {
            struct sched_param high = {2};
            CHECK(sched_setscheduler(0, SCHED_RR, &high) == -1 && errno == EPERM);
        }
        if (i == RLIMIT_DATA) {
            CHECK(
                mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0) ==
                    MAP_FAILED &&
                errno == ENOMEM);
        }
        if (i == RLIMIT_DATA) {
            low.rlim_cur = 4096;
            CHECK(!setrlimit(i, &low));
            void* page = mmap(
                0,
                4096,
                PROT_READ | PROT_WRITE,
                MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE,
                -1,
                0);
            CHECK(page != MAP_FAILED);
            CHECK(
                mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0) ==
                    MAP_FAILED &&
                errno == ENOMEM);
            CHECK(!munmap(page, 4096));
        }
        if (i == RLIMIT_MSGQUEUE) {
            struct mq_attr attr = {0, 1, 2, 0};
            CHECK(mq_open("/overbudget", O_CREAT | O_RDWR, 0600, &attr) == -1 && errno == EMFILE);
            CHECK(mq_unlink("/overbudget") == -1 && errno == ENOENT);
            attr.mq_msgsize = 1;
            int fd          = mq_open("/held", O_CREAT | O_RDWR, 0600, &attr);
            CHECK(fd >= 0 && !mq_unlink("/held"));
            CHECK(mq_open("/held", O_CREAT | O_RDWR, 0600, &attr) == -1 && errno == EMFILE);
            CHECK(!mq_close(fd));
            fd = mq_open("/held", O_CREAT | O_RDWR, 0600, &attr);
            CHECK(fd >= 0 && !mq_unlink("/held") && !mq_close(fd));
        }
        if (i == RLIMIT_SIGPENDING) {
            sigset_t     mask, original;
            union sigval value = {0};
            CHECK(!sigemptyset(&mask) && !sigaddset(&mask, SIGRTMIN));
            CHECK(!sigprocmask(SIG_BLOCK, &mask, &original));
            CHECK(!sigqueue(getpid(), SIGRTMIN, value));
            CHECK(sigqueue(getpid(), SIGRTMIN, value) == -1 && errno == EAGAIN);
            int number;
            CHECK(!sigwait(&mask, &number) && number == SIGRTMIN);
            CHECK(!sigprocmask(SIG_SETMASK, &original, 0));
        }
        CHECK(!setrlimit(i, &before));
    }
    pid_t target = fork();
    CHECK(target >= 0);
    if (!target) {
        char byte;
        CHECK(read(descriptors[0], &byte, 1) == 1);
        _exit(0);
    }
    for (int resource = 0; resource < RLIMIT_NLIMITS; ++resource) {
        struct rlimit local, modified;
        CHECK(!getrlimit(resource, &local));
        struct rlimit low = {2, local.rlim_max};
        CHECK(!prlimit(target, resource, &low, &saved));
        CHECK(local.rlim_cur == saved.rlim_cur && local.rlim_max == saved.rlim_max);
        CHECK(!prlimit(target, resource, &saved, &modified));
        CHECK(modified.rlim_cur == 2 && modified.rlim_max == local.rlim_max);
        CHECK(!getrlimit(resource, &before) && before.rlim_cur == local.rlim_cur);
    }
    CHECK(write(descriptors[1], "x", 1) == 1);
    int child_status;
    CHECK(waitpid(target, &child_status, 0) == target && child_status == 0);
    for (int trial = 0; trial < 3; ++trial) {
        pid_t child = fork();
        CHECK(child >= 0);
        if (!child) {
            struct rlimit bound = {0, trial == 0 ? RLIM_INFINITY : 0};
            if (trial == 2) {
                struct sched_param high = {2};
                CHECK(!sched_setscheduler(0, SCHED_RR, &high));
            }
            CHECK(!setrlimit(trial == 2 ? RLIMIT_RTTIME : RLIMIT_CPU, &bound));
            for (;;) {
                __asm__ volatile("" ::: "memory");
            }
        }
        int status;
        CHECK(waitpid(child, &status, 0) == child);
        CHECK(WIFSIGNALED(status) && WTERMSIG(status) == (trial == 0 ? SIGXCPU : SIGKILL));
    }
    for (uintptr_t mode = 1; mode <= 6; ++mode) {
        ready = order = 0;
        if (mode == 6) {
            CHECK(!sem_post(&gate));
        }
        CHECK(!pthread_create(&id, 0, Worker, (void*)mode));
        while (!__atomic_load_n(&ready, __ATOMIC_ACQUIRE)) {
            sched_yield();
        }
        if (mode != 6) {
            sched_yield();
            CHECK(!pthread_cancel(id));
            __atomic_store_n(&ready, 2, __ATOMIC_RELEASE);
        }
        void* result = 0;
        CHECK(!pthread_join(id, &result));
        CHECK(result == PTHREAD_CANCELED && order == 21);
        CHECK(pthread_cancel(id) == ESRCH);
    }
    CHECK(!sem_trywait(&gate));
    CHECK(!sem_destroy(&gate));
    CHECK(!pthread_cond_destroy(&condition));
    CHECK(!pthread_mutex_trylock(&lock));
    CHECK(!pthread_mutex_unlock(&lock));
    CHECK(!pthread_mutex_destroy(&lock));
    _exit(0);
}
