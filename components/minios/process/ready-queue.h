/**
 * @file ready-queue.h
 * @brief Boot CPU's priority-indexed queues of runnable user contexts.
 */

#ifndef MINIOS_PROCESS_READY_QUEUE_H
#define MINIOS_PROCESS_READY_QUEUE_H

#include "abi/scheduler.h"
#include "process/thread.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Configures the largest advantage a sleeping ordinary thread can receive.
 * @param wakeCredit Maximum wakeup credit in counter ticks.
 */
void InitializeFairScheduling(uint64_t wakeCredit) noexcept;

/**
 * @brief Accounts a finished slice and restores the ordinary queue's runtime ordering.
 * @param thread Thread that ran on the boot or a secondary CPU.
 * @param elapsed Counter ticks charged to the context.
 */
void ChargeRuntime(Thread& thread, uint64_t elapsed) noexcept;

/**
 * @brief Advances the ordinary scheduling clock using the least served active context.
 * @param workerFloor Smallest saved virtual runtime among leases, or UINT64_MAX when absent.
 */
void AdvanceFairClock(uint64_t workerFloor) noexcept;

/**
 * @brief Relinquishes the current position to another runnable peer when possible.
 * @param thread Thread calling sched_yield.
 */
void YieldReadyThread(Thread& thread) noexcept;

/**
 * @brief Updates ready and deadline queue membership after changing a thread's state.
 * @param thread Thread being scheduled or parked.
 * @param state New scheduler state.
 */
void SetThreadState(Thread& thread, ThreadState state) noexcept;

/**
 * @brief Updates queue membership after changing CPU ownership or process stop status.
 * @param thread Thread whose eligibility may have changed.
 */
void RefreshReadyThread(Thread& thread) noexcept;

/**
 * @brief Changes priority, placing an eligible thread at the tail of its new queue.
 * @param thread Thread receiving a new priority.
 * @param priority Zero for ordinary scheduling or an eligible round-robin priority.
 */
void SetThreadPriority(Thread& thread, unsigned priority) noexcept;

/**
 * @brief Moves a queued thread behind its equally ranked peers.
 * @param thread Thread whose slice ended or which yielded.
 */
void RotateReadyThread(Thread& thread) noexcept;

/**
 * @brief Looks up the oldest thread at the highest occupied priority.
 * @return First ready thread, or null when all queues are empty.
 */
[[nodiscard]] Thread* FirstReadyThread() noexcept;

/**
 * @brief Visits threads by priority, then virtual runtime for ordinary threads.
 * @param thread A thread still in the ready queues.
 * @return Next candidate, or null at the end.
 */
[[nodiscard]] Thread* NextReadyThread(const Thread& thread) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
