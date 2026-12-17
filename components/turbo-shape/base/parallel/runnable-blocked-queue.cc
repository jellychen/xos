/**
 * @file runnable-blocked-queue.cc
 * @brief Swaps producer and consumer buffers to drain work without holding the queue lock.
 */

#include "runnable-blocked-queue.h"

namespace XOS::TS::Base::Concurrence {

/**
 * @brief Initializes the runnable blocked queue with its default state.
 */
RunnableBlockedQueue::RunnableBlockedQueue() : closed_(false) {
    in_  = &(inner_queue_[0]);
    out_ = &(inner_queue_[1]);
}

/**
 * @brief Enqueues a work item unless shutdown has already started.
 * @param runnable Callback copied into the producer batch.
 * @return True only after the queue accepts a nonempty item.
 */
bool RunnableBlockedQueue::Post(const std::function<void()>& runnable) {
    if (!runnable) {
        return false;
    }
    {
        std::lock_guard lock(mutex_);
        if (closed_) {
            return false;
        }
        in_->push_back(runnable);
    }
    cond_var_.notify_one();
    return true;
}

/**
 * @brief Closes the queue to producers while retaining every accepted item.
 */
void RunnableBlockedQueue::Close() {
    {
        std::lock_guard lock(mutex_);
        closed_ = true;
    }
    cond_var_.notify_all();
}

/**
 * @brief Waits for the next batch and invokes its callbacks without blocking producers.
 * @return False when shutdown is complete and no producer batch remains.
 */
bool RunnableBlockedQueue::Drained() {
    bool finalBatch = false;
    {
        std::unique_lock lock(mutex_);
        cond_var_.wait(lock, [this] { return closed_ || !in_->empty(); });
        if (in_->empty()) {
            return false;
        }

        /*
         * A close arriving during execution may still follow another accepted
         * producer batch. Only stop if the queue was closed before this swap.
         */
        finalBatch = closed_;
        std::swap(in_, out_);
    }
    for (auto& item : *out_) {
        if (item) {
            item();
        }
    }
    out_->clear();
    return !finalBatch;
}

/**
 * @brief Enqueues a wakeup token without changing the acceptance policy.
 * @param all Whether to notify all waiting consumers.
 * @return False if the queue has already closed.
 */
bool RunnableBlockedQueue::Weak(bool all) {
    {
        std::lock_guard lock(mutex_);
        if (closed_) {
            return false;
        }
        in_->emplace_back();
    }
    if (all) {
        cond_var_.notify_all();
    } else {
        cond_var_.notify_one();
    }
    return true;
}

}
