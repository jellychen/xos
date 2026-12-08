/**
 * @file task-worker-context.h
 * @brief Tracks one worker's active blocking scope and group membership.
 */

#ifndef COMMON_THREAD_TASK_WORKER_CONTEXT_H
#define COMMON_THREAD_TASK_WORKER_CONTEXT_H

#include "../time/deadline.h"

#include <cstddef>

namespace XOS::Common {
class TaskQueue;
class TaskRunner;
}

namespace XOS::Common::Detail {

/**
 * @brief Stack-lifetime state of a task pool worker.
 */
struct TaskWorkerContext {
    // The owning pool and dispatch queue stay alive until this worker exits.

    /**
     * @brief Borrowed runner that owns this worker thread.
     */
    TaskRunner& runner_;

    /**
     * @brief Borrowed dispatch queue used by this worker.
     */
    TaskQueue& queue_;

    // The queue mutex protects the intrusive list, eligibility, and nesting depth.

    /**
     * @brief Intrusive link maintained under the queue mutex while blocking.
     */
    TaskWorkerContext* next_blocker_ = nullptr;

    /**
     * @brief Monotonic deadline after which a replacement worker may be started.
     */
    Deadline::TimePoint compensation_at_{};

    /**
     * @brief Owner-thread nesting count for scoped blocking calls.
     */
    std::size_t blocking_depth_ = 0;

    /**
     * @brief Pool worker serving the current thread, or null outside a pool.
     */
    inline static thread_local TaskWorkerContext* current_ = nullptr;
};

}  // namespace XOS::Common::Detail

#endif  // COMMON_THREAD_TASK_WORKER_CONTEXT_H
