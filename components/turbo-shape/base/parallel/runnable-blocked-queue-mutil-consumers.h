/**
 * @file runnable-blocked-queue-mutil-consumers.h
 * @brief Delivers each accepted task to one waiting consumer, including during shutdown.
 */

#ifndef TS_BASE_PARALLEL_RUNNABLE_BLOCKED_QUEUE_MUTIL_CONSUMERS_H
#define TS_BASE_PARALLEL_RUNNABLE_BLOCKED_QUEUE_MUTIL_CONSUMERS_H

#include "base/require.h"
#include "base/containers/noncopyable.h"

namespace XOS::TS::Base::Concurrence {

/**
 * @brief Delivers each accepted task to one waiting consumer, including during shutdown.
 */
class RunnableBlockedQueueMutilConsumers final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the runnable blocked queue mutil consumers with its default state.
     */
    RunnableBlockedQueueMutilConsumers();

    /**
     * @brief Submits work to the task queue.
     * @param runnable Work item submitted to the scheduler.
     * @return True for a nonempty accepted callback.
     * @throws std::runtime_error For submissions after closure.
     */
    bool Post(const std::function<void()>& runnable);

    /**
     * @brief Stops new submissions and wakes workers waiting for tasks.
     */
    void Close();

    /**
     * @brief Retrieves the wait and run of the runnable blocked queue mutil consumers.
     * @return True if the requested operation succeeds.
     */
    bool WaitAndRun();

private:

    /**
     * @brief Inner queue.
     */
    std::queue<std::function<void()>> inner_queue_;

    /**
     * @brief Protected by the queue mutex so closure cannot race a producer or a waiter.
     */
    bool closed_ = false;

    /**
     * @brief Mutex.
     */
    mutable std::mutex mutex_;

    /**
     * @brief Wakes blocked consumers when a task arrives or the queue closes.
     */
    std::condition_variable cond_var_;
};

}

#endif
