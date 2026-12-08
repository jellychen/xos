/**
 * @file wait-queue.cc
 * @brief Enrollment, cancellation and wakeups for resource-local waits.
 */

#include "process/wait-queue.h"

#include "process/ready-queue.h"
#include "process/thread.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Appends a parked thread while CPU 0 still owns the resource state.
 * @param thread Caller whose operation would block.
 * @param queue Resource that will notify the caller.
 * @param state Blocking scheduler state.
 * @param key Optional wakeup filter stored with the wait.
 */
void ParkOnQueue(Thread& thread, WaitQueue& queue, ThreadState state, uint64_t key) noexcept {
    SetThreadState(thread, state);
    thread.wait_queue_    = &queue;
    thread.wait_key_      = key;
    thread.wait_previous_ = queue.last_;
    if (queue.last_ != nullptr) {
        queue.last_->wait_next_ = &thread;
    } else {
        queue.first_ = &thread;
    }
    queue.last_ = &thread;
}

/**
 * @brief Unlinks a context before resuming it or releasing the underlying resource.
 * @param thread Context leaving the queue, possibly already unlinked.
 */
void RemoveQueuedWait(Thread& thread) noexcept {
    WaitQueue* queue = thread.wait_queue_;
    if (queue == nullptr) {
        return;
    }
    if (thread.wait_previous_ != nullptr) {
        thread.wait_previous_->wait_next_ = thread.wait_next_;
    } else {
        queue->first_ = thread.wait_next_;
    }
    if (thread.wait_next_ != nullptr) {
        thread.wait_next_->wait_previous_ = thread.wait_previous_;
    } else {
        queue->last_ = thread.wait_previous_;
    }
    thread.wait_queue_    = nullptr;
    thread.wait_previous_ = nullptr;
    thread.wait_next_     = nullptr;
}

/**
 * @brief Detaches each waiter through the scheduler's runnable transition.
 * @param queue Resource whose waiters may now proceed.
 */
void WakeWaiters(WaitQueue& queue) noexcept {
    while (queue.first_ != nullptr) {
        SetThreadState(*queue.first_, ThreadState::RUNNABLE);
    }
}

}  // namespace XOS::MiniOS::Detail
