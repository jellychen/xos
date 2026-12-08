/**
 * @file thread.h
 * @brief Linux AArch64 thread creation and exit.
 */

#ifndef MINIOS_COMPAT_AARCH64_THREAD_H
#define MINIOS_COMPAT_AARCH64_THREAD_H

#include "process/thread.h"

namespace XOS::MiniOS::Detail {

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
 * @brief Wakes one joiner when Linux exit clears a thread ID in user memory.
 * @param thread Exiting Linux thread.
 * @param threads Scheduler slots with potential joiners.
 * @param count Number of slots.
 */
void ClearChildThreadId(Thread& thread, Thread* threads, unsigned count) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
