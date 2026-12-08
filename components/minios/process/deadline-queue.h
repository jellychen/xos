/**
 * @file deadline-queue.h
 * @brief Ordered scheduler deadlines for timed waits.
 */

#ifndef MINIOS_PROCESS_DEADLINE_QUEUE_H
#define MINIOS_PROCESS_DEADLINE_QUEUE_H

namespace XOS::MiniOS::Detail {

struct Thread;

/**
 * @brief Installs boot-owned storage with one entry for every available thread slot.
 * @param storage Stable pointer array as large as the scheduler's thread table.
 */
void InitializeDeadlines(Thread** storage) noexcept;

/**
 * @brief Updates a thread's deadline membership after its scheduler state changes.
 * @param thread Changed thread. A queued deadline stays fixed until the thread leaves its wait.
 */
void UpdateWaitDeadline(Thread& thread) noexcept;

/**
 * @brief Finds the first timed waiter to expire.
 * @return Earliest waiter or null while the queue is empty.
 */
[[nodiscard]] Thread* NextTimedWaiter() noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
