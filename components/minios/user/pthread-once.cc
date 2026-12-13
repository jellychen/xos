/**
 * @file pthread-once.cc
 * @brief Process-local initialization with retry after early thread exit.
 */

#include "user/include/pthread.h"

#include "user/include/errno.h"
#include "user/include/unistd.h"
#include "user/thread-word.h"

namespace {

constexpr uint32_t kComplete = UINT32_MAX;

/**
 * @brief Restores an abandoned control word and wakes potential successors.
 * @param object Control word borrowed from the caller.
 */
void ResetOnce(void* object) noexcept {
    auto* control = static_cast<pthread_once_t*>(object);
    __atomic_store_n(control, 0u, __ATOMIC_RELEASE);
    XOS::MiniOS::User::WakeThreadWord(control, INT32_MAX);
}
}  // namespace

/**
 * @brief Publishes the effects of one successful initializer to all callers.
 * @param control Shared state initialized with PTHREAD_ONCE_INIT.
 * @param initialize Function run by the elected thread.
 * @return Zero after publication or EINVAL for a null argument.
 */
extern "C" int pthread_once(pthread_once_t* control, void (*initialize)()) noexcept {
    if (!control || !initialize) {
        return EINVAL;
    }

    auto state = __atomic_load_n(control, __ATOMIC_ACQUIRE);
    if (state == kComplete) {
        return 0;
    }

    /*
     * A child may inherit an in-progress initializer whose thread vanished at fork.
     */
    const uint32_t process = getpid();
    while (state != kComplete) {
        if (state != process) {
            if (!__atomic_compare_exchange_n(
                    control, &state, process, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
                continue;
            }
            pthread_cleanup_push(ResetOnce, control);
            initialize();
            pthread_cleanup_pop(0);
            __atomic_store_n(control, kComplete, __ATOMIC_RELEASE);
            XOS::MiniOS::User::WakeThreadWord(control, INT32_MAX);
            return 0;
        }
        XOS::MiniOS::User::WaitThreadWord(control, process, nullptr, CLOCK_MONOTONIC);
        state = __atomic_load_n(control, __ATOMIC_ACQUIRE);
    }
    return 0;
}
