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

    /**
     * @brief Callback whose ownership was transferred out of the queue for dispatch.
     */
    TaskQueue::Task callback_;

    /**
     * @brief Logical sequence retained for serial dispatch, empty for unsequenced tasks.
     */
    std::shared_ptr<TaskSequenceState> sequence_;

    /**
     * @brief Policy controlling how completion is accounted for during shutdown.
     */
    TaskShutdownBehavior shutdown_behavior_ = TaskShutdownBehavior::BLOCK_SHUTDOWN;
    /**
     * @brief Borrowed owner-loop timer source.
     */
    void* timer_context_ = nullptr;
    /**
     * @brief Owner-thread timer invocation.
     */
    void (*timer_dispatch_)(void*) = nullptr;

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
