/**
 * @file suspend.c
 * @brief Exercise live threads and storage across a full transport reset and timer wakeup.
 */

#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/pthread.h"
#include "user/include/semaphore.h"
#include "user/include/sys/wait.h"
#include "user/include/time.h"
#include "user/include/sys/timerfd.h"
#include "user/include/unistd.h"

static sem_t    gate;
static unsigned stopping;
static unsigned progress[6];

static void require(int ok, unsigned line) {
    if (!ok) {
        char error[] = "suspend failed 00\n";
        error[15] += line / 10;
        error[16] += line % 10;
        write(2, error, sizeof(error) - 1);
        _exit(1);
    }
}

#define CHECK(x) require((x), __LINE__)

static void* worker(void* value) {
    unsigned* counter = value;
    CHECK(!sem_post(&gate));
    while (!__atomic_load_n(&stopping, __ATOMIC_ACQUIRE)) {
        __atomic_fetch_add(counter, 1, __ATOMIC_RELAXED);
    }
    return value;
}

static long long now(int clock) {
    struct timespec ts;
    CHECK(!clock_gettime(clock, &ts));
    return ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

_Noreturn void _start(int argc, char** argv) {
    char data[4];
    if (argc > 1 && argv[1][0] == 'r') {
        int fd = open("/power-check", O_RDONLY);
        CHECK(fd >= 0 && read(fd, data, sizeof(data)) == 4 && !close(fd));
        CHECK(data[0] == 'a' && data[1] == 'b' && data[2] == 'c' && data[3] == 'd');
    } else {
        CHECK(minios_suspend(0) == -1 && errno == EINVAL);
        CHECK(minios_suspend(60001) == -1 && errno == EINVAL);
        pid_t pid = minios_container_fork();
        CHECK(pid >= 0);
        if (!pid) {
            _exit(minios_suspend(1) == -1 && errno == EPERM ? 0 : 1);
        }
        int status;
        CHECK(waitpid(pid, &status, 0) == pid && !status);
        int fd = open("/power-check", O_CREAT | O_EXCL | O_RDWR, 0600);
        CHECK(fd >= 0 && !sem_init(&gate, 0, 0));
        pthread_t threads[6];
        for (unsigned i = 0; i < 6; ++i) {
            CHECK(!pthread_create(&threads[i], 0, worker, &progress[i]));
            CHECK(!sem_wait(&gate));
        }
        for (int i = 0; i < 4; ++i) {
            const char byte = 'a' + i;
            CHECK(write(fd, &byte, 1) == 1);
            const int               timer = timerfd_create(CLOCK_BOOTTIME, TFD_NONBLOCK);
            const struct itimerspec spec  = {
                {0, 2000000},
                {0, 2000000}
            };
            CHECK(timer >= 0 && !timerfd_settime(timer, 0, &spec, 0));
            const long long offset = now(CLOCK_BOOTTIME) - now(CLOCK_MONOTONIC);
            CHECK(!minios_suspend(10));
            const long long awake = now(CLOCK_MONOTONIC);
            const long long delta = now(CLOCK_BOOTTIME) - awake - offset;
            CHECK(delta >= 9000000);
            unsigned long ticks = 0;
            CHECK(
                read(timer, &ticks, sizeof(ticks)) == sizeof(ticks) && ticks >= 5 && !close(timer));
            CHECK(pread(fd, data, 1, i) == 1 && data[0] == byte);
            CHECK(!getentropy(data, sizeof(data)));
        }
        __atomic_store_n(&stopping, 1, __ATOMIC_RELEASE);
        for (unsigned i = 0; i < 6; ++i) {
            void* result;
            CHECK(!pthread_join(threads[i], &result) && result == &progress[i] && progress[i]);
        }
        CHECK(!close(fd) && !sem_destroy(&gate));
    }
    write(1, "suspend OK\n", 11);
    _exit(0);
}
