/**
 * @file runnable-blocked-queue-mutil-consumers.cc
 * @brief Delivers each accepted task to one waiting consumer, including during shutdown.
 */

#include "runnable-blocked-queue-mutil-consumers.h"

namespace XOS::TS::Base::Concurrence {

/**
 * @brief Initializes the runnable blocked queue mutil consumers with its default state.
 */
RunnableBlockedQueueMutilConsumers::RunnableBlockedQueueMutilConsumers() : closed_(false) {
}

/**
 * @brief Submits work to the task queue.
 * @param runnable Work item submitted to the scheduler.
 * @return True if the requested operation succeeds.
 * @throws std::runtime_error Queue is closed.
 */
bool RunnableBlockedQueueMutilConsumers::Post(const std::function<void()>& runnable) {
    if (!runnable) {
        return false;
    }
    {
        std::lock_guard lock(mutex_);
        if (closed_) {
            throw std::runtime_error("queue is closed");
        }
        inner_queue_.push(runnable);
    }
    cond_var_.notify_one();
    return true;
}

/**
 * @brief Wakes every idle consumer and prevents further submissions.
 */
void RunnableBlockedQueueMutilConsumers::Close() {
    {
        std::lock_guard lock(mutex_);
        closed_ = true;
    }
    cond_var_.notify_all();
}

/**
 * @brief Takes exactly one pending callback, including callbacks queued before closure.
 * @return True if a callback ran. False only when the closed queue has drained.
 */
bool RunnableBlockedQueueMutilConsumers::WaitAndRun() {
    std::function<void()> runnable;
    {
        std::unique_lock lock(mutex_);
        cond_var_.wait(lock, [this] { return closed_ || !inner_queue_.empty(); });
        if (inner_queue_.empty()) {
            return false;
        }
        runnable = std::move(inner_queue_.front());
        inner_queue_.pop();
    }
    runnable();
    return true;
}

}
