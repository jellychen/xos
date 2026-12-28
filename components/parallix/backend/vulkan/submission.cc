/**
 * @file submission.cc
 * @brief Wait for queued Vulkan commands before freeing their bindings.
 */

#include "submission.h"

namespace XOS::Parallix::Vulkan {

/**
 * @brief Poll or await the fence protecting the submission.
 * @param wait Block until completion when true.
 * @return True if resources can be reclaimed.
 * @throws std::runtime_error On device failure.
 */
bool Submission::Finish(bool wait) {
    if (pending_) {
        /*
         * A zero timeout is a nonblocking status query. A blocking wait
         * must tolerate a driver returning timeout even at the maximum.
         */
        do {
            pending_ =
                owner_->waitForFences(*fence_, true, wait ? UINT64_MAX : 0) != vk::Result::eSuccess;
        } while (wait && pending_);
    }
    return !pending_;
}

/**
 * @brief Drain unfinished work if the computer was released without a final read.
 */
Submission::~Submission() {
    try {
        (void)Finish(true);
    } catch (...) {
        /*
         * A lost device can fail during teardown. Explicit Synchronize
         * and Read surface execution errors while the context is live.
         */
    }
}

}  // namespace XOS::Parallix::Vulkan
