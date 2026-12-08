/**
 * @file thread.h
 * @brief Linux AArch64 thread creation and private address-space futex operations.
 */

#ifndef MINIOS_COMPAT_AARCH64_THREAD_H
#define MINIOS_COMPAT_AARCH64_THREAD_H

#include "process/thread.h"

namespace XOS::MiniOS::Detail {

constexpr int kParkOnFutex = -4097;

/**
 * @brief Installs a clone sharing its parent's process resources and caller-supplied stack.
 * @param parent Running thread whose SVC frame is current.
 * @param child Unused scheduler slot.
 * @param tid Unique allocated task ID.
 * @param args Linux arm64 clone registers.
 * @return New thread ID or a negative ABI error.
 */
[[nodiscard]] int
CloneCompatThread(const Thread& parent, Thread& child, unsigned tid, const uint64_t* args) noexcept;

/**
 * @brief Runs a private-address-space futex wait, wake or requeue operation.
 * @param thread Calling thread.
 * @param threads Scheduler thread slots.
 * @param count Number of slots.
 * @param args Linux futex arguments.
 * @return Result or kParkOnFutex if the caller has been parked.
 */
[[nodiscard]] int
WaitOnFutex(Thread& thread, Thread* threads, unsigned count, const uint64_t* args) noexcept;

/**
 * @brief Wakes one joiner when Linux exit clears a thread ID in user memory.
 * @param thread Exiting Linux thread.
 * @param threads Scheduler slots with potential joiners.
 * @param count Number of slots.
 */
void ClearChildThreadId(Thread& thread, Thread* threads, unsigned count) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
