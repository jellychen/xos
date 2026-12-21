/**
 * @file thread-gate.cc
 * @brief Verifies named semaphore lifetime, atomic creation and shared wakeups.
 */

#include "gate-cycle.h"

#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/pthread.h"
#include "user/include/semaphore.h"
#include "user/include/sys/mman.h"
#include "user/include/sys/wait.h"
#include "user/include/unistd.h"

namespace {

constexpr char kName[]  = "/gate-test";
constexpr char kReply[] = "/gate-reply";
constexpr int  kCreate  = O_CREAT | O_EXCL;

/**
 * @brief Rejects invalid names and values without leaving a live name behind.
 */
void Errors() noexcept {
    constexpr char longName[] = "/123456789012345678901234567890123456789012345678901234567890123";
    static_assert(sizeof(longName) == 65);
    if (sem_open("relative", 0) != SEM_FAILED || errno != EINVAL ||
        sem_open("/", 0) != SEM_FAILED || errno != EINVAL || sem_unlink("/a/b") != -1 ||
        errno != EINVAL || sem_unlink(longName) != -1 || errno != ENAMETOOLONG ||
        sem_open(kName, kCreate, 0600u, SEM_VALUE_MAX + 1u) != SEM_FAILED || errno != EINVAL ||
        sem_open(kName, 0) != SEM_FAILED || errno != ENOENT || sem_unlink(kName) != -1 ||
        errno != ENOENT) {
        _exit(81);
    }
    errno      = EIO;
    auto* gate = sem_open(kName, kCreate, 0600u, static_cast<unsigned>(SEM_VALUE_MAX));
    if (gate == SEM_FAILED || errno != EIO || sem_post(gate) != -1 || errno != EOVERFLOW ||
        sem_open(kName, kCreate, 0600u, 0u) != SEM_FAILED || errno != EEXIST ||
        sem_open(kName, O_CREAT, 0600u, 0u) != gate || sem_close(gate) || sem_trywait(gate) ||
        sem_close(gate) || sem_close(gate) != -1 || errno != EINVAL || sem_unlink(kName)) {
        _exit(82);
    }
    gate = sem_open(kName, kCreate, 0400u, 1u);
    if (gate == SEM_FAILED || sem_wait(gate) || sem_close(gate) ||
        sem_open(kName, 0) != SEM_FAILED || errno != EACCES || sem_unlink(kName)) {
        _exit(83);
    }
}

/**
 * @brief Concurrent creators keep their handles alive until the last join.
 * @param unused No shared argument needed.
 * @return Distinct marker for the winner and each observed existing name.
 */
void* Race(void* unused) noexcept {
    static_cast<void>(unused);
    auto* gate = sem_open(kName, kCreate, 0600u, 0u);
    if (gate != SEM_FAILED) {
        return gate;
    }
    if (errno != EEXIST || !(gate = sem_open(kName, 0)) || sem_post(gate) || sem_close(gate)) {
        _exit(84);
    }
    return nullptr;
}

/**
 * @brief Requires one successful exclusive creator and one token per other thread.
 */
void Creation() noexcept {
    pthread_t workers[4]{};
    for (auto& id : workers) {
        if (pthread_create(&id, nullptr, Race, nullptr)) {
            _exit(85);
        }
    }
    sem_t* winner = nullptr;
    for (auto id : workers) {
        void* result = nullptr;
        if (pthread_join(id, &result) || (result && winner)) {
            _exit(86);
        }
        if (result) {
            winner = static_cast<sem_t*>(result);
        }
    }
    int value = 0;
    if (!winner || sem_getvalue(winner, &value) || value != 3 || sem_close(winner) ||
        sem_unlink(kName)) {
        _exit(87);
    }
}

/**
 * @brief Reopens at a different address and exchanges tokens with a waiting parent.
 * @param gate Inherited twice, with independent close accounting.
 * @param reply Acknowledgment semaphore inherited once.
 */
[[noreturn]] void Child(sem_t* gate, sem_t* reply) noexcept {
    if (sem_close(gate) || sem_post(gate) || sem_close(gate)) {
        _exit(88);
    }
    auto* spare    = sem_open("/gate-spare", kCreate, 0600u, 0u);
    auto* reopened = sem_open(kName, 0);
    if (!spare || !reopened || reopened == gate || sem_unlink("/gate-spare") || sem_wait(reply) ||
        sem_post(reopened) || sem_wait(reply) || sem_post(reopened)) {
        _exit(89);
    }
    /*
     * Leave all three handles live to exercise automatic exit cleanup.
     */
    _exit(0);
}

/**
 * @brief Checks shared futex identity, independent closes and replacement after unlink.
 */
void Exchange() noexcept {
    auto* gate  = sem_open(kName, kCreate, 0600u, 0u);
    auto* reply = sem_open(kReply, kCreate, 0600u, 0u);
    if (!gate || !reply || sem_open(kName, 0) != gate || sem_unlink(kReply)) {
        _exit(90);
    }
    const auto pid = fork();
    if (!pid) {
        Child(gate, reply);
    }
    if (pid < 0 || sem_close(gate) || sem_wait(gate) || sem_post(reply) || sem_wait(gate) ||
        sem_unlink(kName) || sem_open(kName, 0) != SEM_FAILED || errno != ENOENT) {
        _exit(91);
    }
    auto* fresh  = sem_open(kName, kCreate, 0600u, 2u);
    int   status = -1;
    if (!fresh || fresh == gate || sem_post(reply) || sem_wait(gate) ||
        waitpid(pid, &status, 0) != pid || status || sem_trywait(gate) != -1 || errno != EAGAIN ||
        sem_close(gate) || sem_close(reply) || sem_trywait(fresh) || sem_trywait(fresh) ||
        sem_trywait(fresh) != -1 || errno != EAGAIN || sem_close(fresh) || sem_unlink(kName)) {
        _exit(92);
    }
}

/**
 * @brief Exhausts physical frames, then frees space for name metadata, page metadata and data.
 */
void Capacity() noexcept {
#if defined(MINIOS_FOREGROUND_USER)
    void*    slots[32]{};
    unsigned count = 0;
    while (count < 32) {
        auto* page =
            mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (page == MAP_FAILED) {
            break;
        }
        slots[count++] = page;
    }
    if (!count || count == 32 || errno != ENOMEM) {
        _exit(93);
    }
    if (sem_open(kName, kCreate, 0600u, 0u) != SEM_FAILED || errno != ENOMEM ||
        sem_unlink(kName) != -1 || errno != ENOENT) {
        _exit(97);
    }
    for (;;) {
        auto* gate = sem_open(kName, kCreate, 0600u, 0u);
        if (gate) {
            if (sem_close(gate) || sem_unlink(kName)) {
                _exit(94);
            }
            break;
        }
        if (errno != ENOMEM || sem_unlink(kName) != -1 || errno != ENOENT || !count ||
            munmap(slots[--count], 4096)) {
            _exit(96);
        }
    }
    while (count) {
        if (munmap(slots[--count], 4096)) {
            _exit(95);
        }
    }
#endif
}

/**
 * @brief Waits on the shared frame until cancellation.
 * @param argument Handle kept open by the joining thread.
 * @return Null on an unexpected return.
 */
void* Block(void* argument) noexcept {
    sem_wait(static_cast<sem_t*>(argument));
    return nullptr;
}

/**
 * @brief Verifies timeout and cancellation leave a named semaphore usable.
 */
void Interrupt() noexcept {
    auto*          gate = sem_open(kName, kCreate, 0600u, 0u);
    const timespec past{};
    const timespec delay{0, 2000000};
    pthread_t      id{};
    void*          result = nullptr;
    if (!gate || sem_clockwait(gate, CLOCK_MONOTONIC, &past) != -1 || errno != ETIMEDOUT ||
        pthread_create(&id, nullptr, Block, gate) || nanosleep(&delay, nullptr) ||
        sem_unlink(kName) || pthread_cancel(id) || pthread_join(id, &result) ||
        result != PTHREAD_CANCELED || sem_post(gate) || sem_trywait(gate) || sem_close(gate)) {
        _exit(98);
    }
}

/**
 * @brief Checks that a memory object and a semaphore can use the same spelling.
 */
void IndependentNames() noexcept {
#if MINIOS_MODULE_named_memory
    const int fd   = shm_open(kName, O_CREAT | O_EXCL | O_RDWR, 0600);
    auto*     gate = sem_open(kName, kCreate, 0600u, 1u);
    if (fd < 0 || !gate || shm_unlink(kName) || sem_open(kName, 0) != gate || close(fd) ||
        sem_trywait(gate) || sem_close(gate) || sem_unlink(kName) || sem_close(gate)) {
        _exit(99);
    }
#endif
}

/**
 * @brief Reports one native batch in hexadecimal, excluding serial output from timing.
 */
void Measure() noexcept {
    NamedSemaphoreCycle();
    timespec start{};
    timespec stop{};
    if (clock_gettime(CLOCK_MONOTONIC, &start)) {
        _exit(100);
    }
    for (unsigned i = 0; i < 32; ++i) {
        NamedSemaphoreCycle();
    }
    if (clock_gettime(CLOCK_MONOTONIC, &stop)) {
        _exit(101);
    }
    const auto elapsed = (stop.tv_sec - start.tv_sec) * 1000000000LL + stop.tv_nsec - start.tv_nsec;
    if (elapsed < 32 || elapsed > UINT32_MAX) {
        _exit(102);
    }
    const auto average = static_cast<unsigned>(elapsed) / 32;
    char       text[]  = "gate 00000000\n";
    for (unsigned i = 0; i < 8; ++i) {
        text[5 + i] = "0123456789abcdef"[(average >> (28 - 4 * i)) & 15];
    }
    if (write(1, text, sizeof(text) - 1) != sizeof(text) - 1) {
        _exit(103);
    }
}

}  // namespace

/**
 * @brief Publishes the success marker only after all resources have been reclaimed.
 */
extern "C" [[noreturn]] void _start() noexcept {
    Errors();
    Capacity();
    Creation();
    Interrupt();
    IndependentNames();
    for (unsigned i = 0; i < 3; ++i) {
        Exchange();
    }
    Measure();
    _exit(61);
}
