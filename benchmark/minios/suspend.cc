/**
 * @file suspend.cc
 * @brief Verifies progress on both sides of each timer wake and storage after a cold boot.
 */

#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/pthread.h"
#include "user/include/semaphore.h"
#include "user/include/sys/wait.h"
#include "user/include/time.h"
#include "user/include/sys/timerfd.h"
#include "user/include/unistd.h"

namespace {

constexpr unsigned kWorkers = 6;

/*
 * The parent advances one generation after each wake. Each worker contributes
 * exactly one semaphore post per generation. Zero is the final stop request.
 */
sem_t    g_gate;
unsigned g_generation = 1;
unsigned g_progress[kWorkers];

/**
 * @brief Preserves the failed source line in the serial report.
 * @param condition Required property.
 * @param line Location of the failed check.
 */
void Require(bool condition, unsigned line) noexcept {
    if (!condition) {
        char error[] = "suspend failed 000\n";
        error[15] += line / 100;
        error[16] += line / 10 % 10;
        error[17] += line % 10;
        write(2, error, sizeof(error) - 1);
        _exit(1);
    }
}

#define CHECK(condition) Require((condition), __LINE__)

/**
 * @brief Runs continuously and acknowledges a generation only after doing work.
 * @param value Private progress counter owned until join.
 * @return Original pointer for identity verification.
 */
void* Worker(void* value) noexcept {
    auto*    counter = static_cast<unsigned*>(value);
    unsigned seen{};
    while (const auto generation = __atomic_load_n(&g_generation, __ATOMIC_ACQUIRE)) {
        __atomic_fetch_add(counter, 1u, __ATOMIC_RELAXED);
        if (generation != seen) {
            seen = generation;
            CHECK(!sem_post(&g_gate));
        }
    }
    return value;
}

/**
 * @brief Confirms every worker ran after this particular resume.
 * @param generation New generation, distinct from all previous notifications.
 */
void CheckProgress(unsigned generation) noexcept {
    unsigned before[kWorkers]{};
    for (unsigned i = 0; i < kWorkers; ++i) {
        before[i] = __atomic_load_n(&g_progress[i], __ATOMIC_RELAXED);
    }
    __atomic_store_n(&g_generation, generation, __ATOMIC_RELEASE);
    for (unsigned i = 0; i < kWorkers; ++i) {
        CHECK(!sem_wait(&g_gate));
    }
    for (unsigned i = 0; i < kWorkers; ++i) {
        CHECK(__atomic_load_n(&g_progress[i], __ATOMIC_RELAXED) != before[i]);
    }
}

/**
 * @brief Reads a clock for a before-and-after comparison.
 * @param clock Monotonic or boot clock.
 * @return Nanoseconds elapsed in this clock domain.
 */
long long Now(clockid_t clock) noexcept {
    timespec stamp{};
    CHECK(!clock_gettime(clock, &stamp));
    return stamp.tv_sec * 1000000000LL + stamp.tv_nsec;
}

/**
 * @brief Verifies invalid intervals and a child without suspend permission.
 */
void Rejection() noexcept {
    CHECK(minios_suspend(0) == -1 && errno == EINVAL);
    CHECK(minios_suspend(60001) == -1 && errno == EINVAL);
    const auto child = minios_container_fork();
    CHECK(child >= 0);
    if (!child) {
        _exit(minios_suspend(1) == -1 && errno == EPERM ? 0 : 1);
    }
    int status{};
    CHECK(waitpid(child, &status, 0) == child && !status);
}

/**
 * @brief Writes a byte, sleeps through five timer periods and verifies the resumed system.
 * @param fd File held open across the transport reset.
 * @param index Zero-based write offset.
 */
void Suspend(int fd, unsigned index) noexcept {
    const char byte = static_cast<char>('a' + index);
    CHECK(write(fd, &byte, 1) == 1);
    const int        timer = timerfd_create(CLOCK_BOOTTIME, TFD_NONBLOCK);
    const itimerspec spec{
        {0, 2000000},
        {0, 2000000}
    };
    CHECK(timer >= 0 && !timerfd_settime(timer, 0, &spec, nullptr));
    const auto offset = Now(CLOCK_BOOTTIME) - Now(CLOCK_MONOTONIC);
    CHECK(!minios_suspend(10));
    const auto awake = Now(CLOCK_MONOTONIC);
    CHECK(Now(CLOCK_BOOTTIME) - awake - offset >= 9000000);
    unsigned long ticks{};
    CHECK(read(timer, &ticks, sizeof(ticks)) == sizeof(ticks) && ticks >= 5 && !close(timer));

    char data[4]{};
    CHECK(pread(fd, data, 1, index) == 1 && data[0] == byte);
    CHECK(!getentropy(data, sizeof(data)));
    CheckProgress(index + 2);
}

/**
 * @brief Runs six workers through four suspension cycles and collects each result.
 */
void Exercise() noexcept {
    const int fd = open("/power-check", O_CREAT | O_EXCL | O_RDWR, 0600);
    CHECK(fd >= 0 && !sem_init(&g_gate, 0, 0));
    pthread_t threads[kWorkers]{};
    for (unsigned i = 0; i < kWorkers; ++i) {
        CHECK(!pthread_create(&threads[i], nullptr, Worker, &g_progress[i]));
        CHECK(!sem_wait(&g_gate));
    }
    for (unsigned index = 0; index < 4; ++index) {
        Suspend(fd, index);
    }
    __atomic_store_n(&g_generation, 0u, __ATOMIC_RELEASE);
    for (unsigned i = 0; i < kWorkers; ++i) {
        void* result{};
        CHECK(!pthread_join(threads[i], &result));
        CHECK(result == &g_progress[i]);
        CHECK(g_progress[i] >= 5);
    }
    CHECK(!close(fd) && !sem_destroy(&g_gate));
}

}  // namespace

/**
 * @brief Exercises suspend or verifies all four persisted bytes after reboot.
 * @param argc Number of startup arguments.
 * @param argv Optional reload selector.
 */
extern "C" [[noreturn]] void _start(int argc, char** argv) noexcept {
    if (argc > 1 && argv[1][0] == 'r') {
        char      data[4]{};
        const int fd = open("/power-check", O_RDONLY);
        CHECK(fd >= 0 && read(fd, data, sizeof(data)) == sizeof(data) && !close(fd));
        CHECK(data[0] == 'a' && data[1] == 'b' && data[2] == 'c' && data[3] == 'd');
    } else {
        Rejection();
        Exercise();
    }
    write(1, "suspend OK\n", 11);
    _exit(0);
}
