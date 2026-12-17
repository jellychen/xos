/**
 * @file runnable-blocked-queue.h
 * @brief Double-buffered queue with multiple producers and a single consumer.
 */

#ifndef TS_BASE_PARALLEL_RUNNABLE_BLOCKED_QUEUE_H
#define TS_BASE_PARALLEL_RUNNABLE_BLOCKED_QUEUE_H

#include "base/require.h"
#include "base/containers/noncopyable.h"

namespace XOS::TS::Base::Concurrence {

/**
 * @brief Runs each accepted batch outside the producer lock and drains it on close.
 */
class RunnableBlockedQueue final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the runnable blocked queue with its default state.
     */
    RunnableBlockedQueue();

    /**
     * @brief Submits work to the task queue.
     * @param runnable Work item submitted to the scheduler.
     * @return True if the task was accepted, false for an empty callback or closed queue.
     */
    bool Post(const std::function<void()>& runnable);

    /**
     * @brief Stops new submissions and wakes workers waiting for tasks.
     */
    void Close();

    /**
     * @brief Waits for a batch and runs it on the sole consumer thread.
     * @return False after closure when no further accepted work remains.
     */
    bool Drained();

    /**
     * @brief Wakes one or all consumers waiting for work.
     * @param all Whether to notify every waiting consumer.
     * @return True if the requested operation succeeds.
     */
    bool Weak(bool all = false);

private:

    /**
     * @brief Producer and consumer batches, exchanged under the mutex.
     */
    std::vector<std::function<void()>> inner_queue_[2];

    /**
     * @brief Writable and draining batches. Only the single consumer may access the latter.
     */
    std::vector<std::function<void()>>*in_, *out_;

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
