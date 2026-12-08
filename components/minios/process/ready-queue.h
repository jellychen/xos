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
 * @brief Visits ready threads in priority order and FIFO order within each priority.
 * @param thread A thread still in the ready queues.
 * @return Next candidate, or null at the end.
 */
[[nodiscard]] Thread* NextReadyThread(const Thread& thread) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
