/**
 * @file io-wait.h
 * @brief Intrusive wait queues for descriptor readiness.
 */

#ifndef MINIOS_PROCESS_IO_WAIT_H
#define MINIOS_PROCESS_IO_WAIT_H

#include "process/wait-queue.h"

namespace XOS::MiniOS::Detail {

struct Process;
struct Thread;

/**
 * @brief Returns the shared queue for descriptor operations without a private queue.
 * @return Queue that device readiness notifications wake.
 */
[[nodiscard]] WaitQueue& DeviceIoWaitQueue() noexcept;

/**
 * @brief Returns the queue for graphical input combined with optional pipe or PTY output.
 * @return Stable queue signaled directly by keyboard and tablet interrupts.
 */
[[nodiscard]] WaitQueue& DisplayIoWaitQueue() noexcept;

/**
 * @brief Returns the queue for poll and select calls watching multiple resources.
 * @return Queue that all descriptor readiness changes can wake.
 */
[[nodiscard]] WaitQueue& MultiplexedIoWaitQueue() noexcept;

/**
 * @brief Parks an I/O caller after its readiness check fails.
 * @param thread Caller, with its restart context already saved.
 * @param queue Stable queue that owns the wait until it is unlinked.
 * @param fd Descriptor number for a direct wait, or UINT64_MAX for other waits.
 */
void ParkIo(Thread& thread, WaitQueue& queue, uint64_t fd = UINT64_MAX) noexcept;

/**
 * @brief Makes matching callers retry their original I/O operation.
 * @param queue Queue receiving the readiness or descriptor change.
 * @param process Optional owner to limit wakeups to one descriptor table.
 * @param fd Optional slot to match for a direct wait.
 */
void WakeIoWaiters(
    WaitQueue&     queue,
    const Process* process = nullptr,
    uint64_t       fd      = UINT64_MAX) noexcept;

/**
 * @brief Makes active generic I/O and multiplexer callers retry.
 * @param process Optional owner to limit wakeups to one descriptor table.
 */
void WakeIo(const Process* process = nullptr) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
