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
    TaskRunner& runner_;
    TaskQueue&  queue_;

    // The queue mutex protects the intrusive list, eligibility, and nesting depth.
    TaskWorkerContext*  next_blocker_ = nullptr;
    Deadline::TimePoint compensation_at_{};
    std::size_t         blocking_depth_ = 0;

    /**
     * @brief Pool worker serving the current thread, or null outside a pool.
     */
    inline static thread_local TaskWorkerContext* current_ = nullptr;
};

}  // namespace XOS::Common::Detail

#endif  // COMMON_THREAD_TASK_WORKER_CONTEXT_H
