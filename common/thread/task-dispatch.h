/**
 * @file task-dispatch.h
 * @brief Carries a detached callback and its optional serial scheduling context.
 */

#ifndef COMMON_THREAD_TASK_DISPATCH_H
#define COMMON_THREAD_TASK_DISPATCH_H

#include "task-queue.h"

namespace XOS::Common::Detail {

/**
 * @brief Owns a removed callback and keeps its sequence state alive independently.
 */
struct TaskDispatch {
    // Taken callback, optional sequence lifetime, and whether this execution blocks shutdown.
    TaskQueue::Task                    callback_;
    std::shared_ptr<TaskSequenceState> sequence_;
    TaskShutdownBehavior               shutdown_behavior_ = TaskShutdownBehavior::BLOCK_SHUTDOWN;
    void* timer_context_           = nullptr;  ///< Borrowed owner-loop timer source.
    void (*timer_dispatch_)(void*) = nullptr;  ///< Owner-thread timer invocation.

    /**
     * @brief Check whether a pending callback was removed.
     * @return True for a dispatch containing work.
     */
    [[nodiscard]] explicit operator bool() const noexcept {
        return callback_ || timer_dispatch_;
    }
};

}  // namespace XOS::Common::Detail

#endif  // COMMON_THREAD_TASK_DISPATCH_H
