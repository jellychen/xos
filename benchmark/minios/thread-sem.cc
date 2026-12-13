/**
 * @file thread-sem.cc
 * @brief Native semaphore accounting, data publication and contention checks.
 */

#include "user/include/errno.h"
#include "user/include/limits.h"
#include "user/include/pthread.h"
#include "user/include/semaphore.h"
#include "user/include/unistd.h"

namespace {

constexpr unsigned kReaders = 4;
constexpr unsigned kRounds  = 8;

sem_t    g_ready;
sem_t    g_tokens;
sem_t    g_done;
sem_t    g_resume[kReaders];
unsigned g_payload;
unsigned g_replies[kReaders];
unsigned g_taken;

/**
 * @brief Verifies a snapshot without consuming the token it describes.
 * @param semaphore Object to inspect.
 * @param expected Required number of available tokens.
 */
void CheckCount(sem_t& semaphore, int expected) noexcept {
    int count = -1;
    if (sem_getvalue(&semaphore, &count) || count != expected) {
        _exit(121);
    }
}

/**
 * @brief Checks that errors leave the count intact and the storage reusable.
 */
void Boundaries() noexcept {
    sem_t gate{};
    errno = EIO;
    if (sysconf(_SC_SEM_VALUE_MAX) != SEM_VALUE_MAX || errno != EIO) {
        _exit(120);
    }

    if (sem_init(&gate, 0, static_cast<unsigned>(SEM_VALUE_MAX) + 1) != -1 || errno != EINVAL) {
        _exit(122);
    }
#if defined(MINIOS_FOREGROUND_USER)
    if (sem_init(&gate, 1, 1) != -1 || errno != ENOTSUP) {
        _exit(123);
    }
#endif
    if (sem_init(&gate, 0, SEM_VALUE_MAX) || sem_post(&gate) != -1 || errno != EOVERFLOW) {
        _exit(125);
    }
    CheckCount(gate, SEM_VALUE_MAX);
    if (sem_trywait(&gate) || sem_post(&gate) || sem_destroy(&gate) || sem_init(&gate, 0, 0)) {
        _exit(126);
    }

    const timespec expired{-1, 0};
    const timespec malformed{0, 1000000000};
    const timespec negative{0, -1};
    if (sem_trywait(&gate) != -1 || errno != EAGAIN || sem_timedwait(&gate, &expired) != -1 ||
        errno != ETIMEDOUT || sem_clockwait(&gate, CLOCK_MONOTONIC, &expired) != -1 ||
        errno != ETIMEDOUT || sem_clockwait(&gate, -1, &expired) != -1 || errno != EINVAL ||
        sem_timedwait(&gate, &malformed) != -1 || errno != EINVAL ||
        sem_clockwait(&gate, CLOCK_REALTIME, &negative) != -1 || errno != EINVAL) {
        _exit(127);
    }
    CheckCount(gate, 0);
    errno = EIO;
    if (sem_post(&gate) || sem_timedwait(&gate, &expired) || sem_post(&gate) ||
        sem_clockwait(&gate, CLOCK_MONOTONIC, &expired) || errno != EIO || sem_destroy(&gate)) {
        _exit(128);
    }
}

/**
 * @brief Receives one payload per round and acknowledges the observed value.
 * @param cookie Unique reply slot owned by this worker.
 * @return Original slot after the final acknowledgement.
 */
void* Reader(void* cookie) noexcept {
    auto* reply = static_cast<unsigned*>(cookie);
    for (unsigned round = 1; round <= kRounds; ++round) {
        errno = EIO;
        if (sem_post(&g_ready) || sem_wait(&g_tokens) || errno != EIO || g_payload != round) {
            _exit(129);
        }
        *reply = g_payload;
        __atomic_fetch_add(&g_taken, 1u, __ATOMIC_RELAXED);
        if (sem_post(&g_done)) {
            _exit(130);
        }
        /*
         * Keep each worker out of the next round until all replies have arrived.
         */
        if (round != kRounds && sem_wait(&g_resume[reply - g_replies])) {
            _exit(131);
        }
    }
    return cookie;
}

/**
 * @brief Delivers one token first, then releases the other three readers together.
 * @param round Payload to publish to all readers.
 */
void Publish(unsigned round) noexcept {
    for (unsigned i = 0; i < kReaders; ++i) {
        if (sem_wait(&g_ready)) {
            _exit(132);
        }
    }
    CheckCount(g_tokens, 0);
    g_payload = round;
    if (sem_post(&g_tokens) || sem_wait(&g_done) ||
        __atomic_load_n(&g_taken, __ATOMIC_RELAXED) != (round - 1) * kReaders + 1) {
        _exit(133);
    }
    for (unsigned i = 1; i < kReaders; ++i) {
        if (sem_post(&g_tokens)) {
            _exit(134);
        }
    }
    for (unsigned i = 1; i < kReaders; ++i) {
        if (sem_wait(&g_done)) {
            _exit(135);
        }
    }
    for (auto reply : g_replies) {
        if (reply != round) {
            _exit(136);
        }
    }
    if (round != kRounds) {
        for (auto& gate : g_resume) {
            if (sem_post(&gate)) {
                _exit(137);
            }
        }
    }
}

}  // namespace

/**
 * @brief Checks that every successful post matches exactly one acquisition.
 */
extern "C" [[noreturn]] void _start() noexcept {
    Boundaries();
    pthread_t workers[kReaders]{};
    if (sem_init(&g_ready, 0, 0) || sem_init(&g_tokens, 0, 0) || sem_init(&g_done, 0, 0)) {
        _exit(138);
    }
    for (unsigned i = 0; i < kReaders; ++i) {
        if (sem_init(&g_resume[i], 0, 0) ||
            pthread_create(&workers[i], nullptr, Reader, &g_replies[i])) {
            _exit(140);
        }
    }
    for (unsigned round = 1; round <= kRounds; ++round) {
        Publish(round);
    }
    for (unsigned i = 0; i < kReaders; ++i) {
        void* result{};
        if (pthread_join(workers[i], &result) || result != &g_replies[i] ||
            sem_destroy(&g_resume[i])) {
            _exit(141);
        }
    }
    CheckCount(g_tokens, 0);
    CheckCount(g_done, 0);
    CheckCount(g_ready, 0);
    if (g_taken != kReaders * kRounds || sem_destroy(&g_ready) || sem_destroy(&g_tokens) ||
        sem_destroy(&g_done)) {
        _exit(142);
    }
    _exit(40);
}
