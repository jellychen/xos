/**
 * @file wait-queue.h
 * @brief Intrusive waits for resources with a boot-CPU-owned wakeup path.
 */

#ifndef MINIOS_PROCESS_WAIT_QUEUE_H
#define MINIOS_PROCESS_WAIT_QUEUE_H

#include <stdint.h>

namespace XOS::MiniOS::Detail {

struct Thread;
enum class ThreadState;

/**
 * @brief FIFO of parked thread contexts owned by one resource.
 */
struct WaitQueue {
    /**
     * @brief Longest and newest waits, both null when empty.
     */
    Thread* first_;

    /**
     * @brief Tail of the queue for constant-time waiter insertion.
     */
    Thread* last_;
};

/**
 * @brief Enrolls a thread with a saved restart context.
 * @param thread Caller whose operation would block.
 * @param queue Stable queue on the resource that must notify the caller.
 * @param state Blocking scheduler state.
 * @param key Optional resource-specific selector for a filtered wakeup.
 */
void ParkOnQueue(
    Thread&     thread,
    WaitQueue&  queue,
    ThreadState state,
    uint64_t    key = UINT64_MAX) noexcept;

/**
 * @brief Stops tracking a parked operation before resuming or recycling its thread.
 * @param thread Context leaving the queue, possibly already unlinked.
 */
void RemoveQueuedWait(Thread& thread) noexcept;

/**
 * @brief Makes every waiter on one resource runnable.
 * @param queue Resource waiters in registration order.
 */
void WakeWaiters(WaitQueue& queue) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
