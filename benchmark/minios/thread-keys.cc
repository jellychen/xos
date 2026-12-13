/**
 * @file thread-keys.cc
 * @brief Exercises key publication, deletion and exit across native user ABIs.
 */

#include "user/include/errno.h"
#include "user/include/pthread.h"
#include "user/include/sys/uio.h"
#include "user/include/unistd.h"

namespace {

constexpr unsigned kWorkers = 4;
pthread_key_t      g_keys[PTHREAD_KEYS_MAX];
pthread_key_t      g_shared;
pthread_key_t      g_private[kWorkers];
pthread_barrier_t  g_gate;
unsigned           g_calls[kWorkers];
unsigned           g_cleanup[kWorkers];
unsigned           g_deleted;

/**
 * @brief Synchronizes deletion with every reader without accessing an invalid key.
 */
void Meet() noexcept {
    const int status = pthread_barrier_wait(&g_gate);
    if (status && status != PTHREAD_BARRIER_SERIAL_THREAD) {
        _exit(91);
    }
}

/**
 * @brief Detects an incorrect destructor on key deletion.
 * @param value Unused previous binding.
 */
void Unexpected([[maybe_unused]] void* value) noexcept {
    _exit(92);
}

/**
 * @brief Ensures thread cleanup precedes the first destructor.
 * @param value Worker counter that identifies the thread.
 */
void Cleanup(void* value) noexcept {
    auto* count = static_cast<unsigned*>(value);
    if (*count || pthread_getspecific(g_shared) != value) {
        _exit(93);
    }
    ++g_cleanup[count - g_calls];
}

/**
 * @brief Verifies nulling before callback and rebinds up to the iteration limit.
 * @param value Counter owned by this thread.
 */
void Rebind(void* value) noexcept {
    auto* count = static_cast<unsigned*>(value);
    if (pthread_getspecific(g_shared) || g_cleanup[count - g_calls] != 1 ||
        ++*count > PTHREAD_DESTRUCTOR_ITERATIONS || pthread_setspecific(g_shared, value)) {
        _exit(94);
    }
}

/**
 * @brief Checks isolation before and after another thread replaces the key.
 * @param value Address of the worker's counter.
 * @return Original identity for collection through join.
 */
void* Worker(void* value) noexcept {
    const auto index = static_cast<unsigned*>(value) - g_calls;
    errno            = EIO;
    if (pthread_getspecific(g_shared) || pthread_setspecific(g_shared, value) ||
        pthread_key_create(&g_private[index], nullptr) ||
        pthread_setspecific(g_private[index], value) || errno != EIO) {
        _exit(95);
    }

    Meet();
    Meet();
    if (pthread_getspecific(g_shared) || pthread_getspecific(g_private[index]) != value ||
        pthread_key_delete(g_private[index]) || pthread_setspecific(g_shared, value) ||
        pthread_getspecific(g_shared) != value) {
        _exit(96);
    }

    pthread_cleanup_push(Cleanup, value);
    pthread_exit(value);
    pthread_cleanup_pop(0);
}

/**
 * @brief Deletes a key inside its destructor without invalidating the replacement.
 * @param value Address of the shared key variable.
 */
void Replace(void* value) noexcept {
    if (value != &g_shared || pthread_getspecific(g_shared) || pthread_key_delete(g_shared) ||
        pthread_key_create(&g_shared, Unexpected) || pthread_getspecific(g_shared)) {
        _exit(97);
    }
    ++g_deleted;
}

/**
 * @brief Verifies the previous occupant of the stack left no visible bindings.
 * @param value Pointer to install on the fresh thread.
 * @return The same pointer after the callback returns normally.
 */
void* Fresh(void* value) noexcept {
    if (pthread_getspecific(g_shared) || pthread_setspecific(g_shared, value)) {
        _exit(98);
    }
    return value;
}

/**
 * @brief Fills the configured key space and checks recovery after exhaustion.
 */
void Exhaust() noexcept {
    errno = EIO;
    for (auto& key : g_keys) {
        if (pthread_key_create(&key, Unexpected) || pthread_getspecific(key) ||
            pthread_setspecific(key, &key)) {
            _exit(99);
        }
    }
    pthread_key_t extra = 41;
    if (pthread_key_create(&extra, nullptr) != EAGAIN || extra != 41 || errno != EIO) {
        _exit(100);
    }
    for (auto& key : g_keys) {
        if (pthread_getspecific(key) != &key || pthread_key_delete(key)) {
            _exit(101);
        }
    }
}

/**
 * @brief Checks declared limits, page size, processor counts and error reporting.
 */
void Limits() noexcept {
    errno             = EIO;
    const auto online = sysconf(_SC_NPROCESSORS_ONLN);
    if (online <= 0 || sysconf(_SC_NPROCESSORS_CONF) < online ||
        sysconf(_SC_THREAD_KEYS_MAX) != PTHREAD_KEYS_MAX ||
        sysconf(_SC_THREAD_DESTRUCTOR_ITERATIONS) != PTHREAD_DESTRUCTOR_ITERATIONS ||
        sysconf(_SC_PAGESIZE) != 4096 || sysconf(_SC_IOV_MAX) != IOV_MAX ||
        sysconf(_SC_OPEN_MAX) < 3 || errno != EIO || sysconf(-1) != -1 || errno != EINVAL) {
        _exit(102);
    }
}

}  // namespace

/**
 * @brief Holds four active readers across deletion and verifies callback results.
 */
extern "C" [[noreturn]] void _start() noexcept {
    Limits();
    Exhaust();
    if (pthread_key_create(&g_shared, Unexpected) || pthread_getspecific(g_shared) ||
        pthread_setspecific(g_shared, &g_shared) ||
        pthread_barrier_init(&g_gate, nullptr, kWorkers + 1)) {
        _exit(103);
    }
    pthread_t workers[kWorkers]{};
    for (unsigned i = 0; i < kWorkers; ++i) {
        if (pthread_create(&workers[i], nullptr, Worker, &g_calls[i])) {
            _exit(104);
        }
    }
    Meet();
    for (unsigned i = 0; i < kWorkers; ++i) {
        if (pthread_getspecific(g_private[i])) {
            _exit(105);
        }
        for (unsigned j = 0; j < i; ++j) {
            if (g_private[i] == g_private[j]) {
                _exit(106);
            }
        }
    }
    if (pthread_getspecific(g_shared) != &g_shared || pthread_key_delete(g_shared) ||
        pthread_key_create(&g_shared, Rebind) || pthread_getspecific(g_shared) ||
        pthread_setspecific(g_shared, &g_shared)) {
        _exit(107);
    }
    Meet();
    for (unsigned i = 0; i < kWorkers; ++i) {
        void* result{};
        if (pthread_join(workers[i], &result) || result != &g_calls[i] ||
            g_calls[i] != PTHREAD_DESTRUCTOR_ITERATIONS || g_cleanup[i] != 1) {
            _exit(108);
        }
    }
    pthread_t reused{};
    void*     observed = &g_shared;
    if (pthread_create(&reused, nullptr, Fresh, nullptr) || pthread_join(reused, &observed) ||
        observed) {
        _exit(111);
    }

    if (pthread_barrier_destroy(&g_gate) || pthread_getspecific(g_shared) != &g_shared ||
        pthread_setspecific(g_shared, nullptr) || pthread_getspecific(g_shared) ||
        pthread_key_delete(g_shared) || pthread_key_create(&g_shared, Replace)) {
        _exit(109);
    }
    pthread_t last{};
    void*     result{};
    if (pthread_create(&last, nullptr, Fresh, &g_shared) || pthread_join(last, &result) ||
        result != &g_shared || g_deleted != 1 || pthread_key_delete(g_shared)) {
        _exit(110);
    }
    Exhaust();
    _exit(39);
}
