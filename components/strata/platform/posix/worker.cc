/**
 * @file worker.cc
 * @brief POSIX worker startup and shutdown for deferred commits.
 */

#include "../worker.h"

#include <cerrno>

namespace XOS::Strata::Platform {

/**
 * @brief Start a worker. Creation and join are serialized by the volume owner.
 * @param action Entry point, valid through Join.
 * @param context Borrowed state which outlives the worker.
 * @return Zero on success, otherwise a positive errno.
 */
int Worker::Start(void (*action)(void*), void* context) noexcept {
    if (action_) {
        return EBUSY;
    }
    action_   = action;
    context_  = context;
    int error = pthread_create(
        &thread_,
        nullptr,
        [](void* arg) -> void* {
            auto& worker = *static_cast<Worker*>(arg);
            worker.action_(worker.context_);
            return nullptr;
        },
        this);
    if (error) {
        action_ = nullptr;
    }
    return error;
}

/**
 * @brief Wait for a previously started worker. Safe before the first start.
 */
void Worker::Join() noexcept {
    if (action_) {
        pthread_join(thread_, nullptr);
        action_ = nullptr;
    }
}

}
