/**
 * @file kqueue.h
 * @brief Native kernel event subscriptions and shared multiplexer topology.
 */

#ifndef MINIOS_PROCESS_KQUEUE_H
#define MINIOS_PROCESS_KQUEUE_H

#include "process/descriptor.h"

namespace XOS::MiniOS::Detail {

struct Thread;
struct WaitQueue;

/**
 * @brief Opens a descriptor-backed event queue.
 */
[[nodiscard]] int CreateKqueue(Process& process) noexcept;

/**
 * @brief Applies a batch once and retrieves ready records across scheduler retries.
 */
[[nodiscard]] int WaitKqueue(Thread& thread, const uint64_t* args, bool retry) noexcept;

/**
 * @brief Returns the private queue of sleeping kevent callers.
 */
WaitQueue& KqueueWaitQueue(OpenDescription& file) noexcept;

/**
 * @brief Returns cached readiness to any descriptor multiplexer.
 */
uint16_t KqueueEvents(OpenDescription& file, bool& armConsole) noexcept;

/**
 * @brief Checks for loops and excessive depth across both queue types.
 */
bool CanNest(OpenDescription& parent, OpenDescription& child) noexcept;

/**
 * @brief Publishes direct producer changes through reverse subscription links.
 */
void NotifyKqueue(OpenDescription& file, uint16_t posted) noexcept;

/**
 * @brief Removes weak subscriptions on close, including individual aliases.
 */
void ForgetKqueueSource(OpenDescription& file, Process* owner = nullptr, unsigned fd = 0) noexcept;

/**
 * @brief Coalesces changes across independent descriptors for the same inode.
 */
#if defined(MINIOS_CONFIGURED) && !MINIOS_MODULE_kqueue
inline void NotifyVnode(unsigned, uint32_t) noexcept {
}
#else
void NotifyVnode(unsigned inode, uint32_t changes) noexcept;
#endif

/**
 * @brief Reports inodes that need mapped-write detection even without a data disk.
 */
#if defined(MINIOS_CONFIGURED) && !MINIOS_MODULE_kqueue
[[nodiscard]] constexpr uint64_t ObservedVnodes() noexcept {
    return 0;
}
#else
[[nodiscard]] uint64_t ObservedVnodes() noexcept;
#endif

/**
 * @brief Samples peripheral sources and returns the next active timer deadline.
 */
uint64_t RefreshKqueues() noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
