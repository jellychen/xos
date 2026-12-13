/**
 * @file event-fd.h
 * @brief Shared event counters, timer descriptors and scheduler integration.
 */

#ifndef MINIOS_PROCESS_EVENT_FD_H
#define MINIOS_PROCESS_EVENT_FD_H

#include "abi/syscall.h"
#include "process/io-vector.h"

#include <stddef.h>
#include "process/descriptor.h"

namespace XOS::MiniOS::Detail {

struct WaitQueue;

/**
 * @brief Signals a retained event counter after publishing an I/O completion.
 * @param file Event description retained by its registering ring.
 */
void SignalEventFd(OpenDescription& file) noexcept;

/**
 * @brief Returns the private queue of a timer or event counter, or null.
 */
WaitQueue* CounterWaitQueue(OpenDescription& file) noexcept;

/**
 * @brief Dispatches eventfd and timerfd creation and timer control requests.
 */
int ControlEventFd(Process& process, Abi::Syscall call, const uint64_t* args) noexcept;

/**
 * @brief Performs an atomic 64-bit counter transfer or parks until possible.
 */
int TransferEventFd(
    Process&         process,
    OpenDescription& file,
    uintptr_t        address,
    size_t           size,
    bool             read,
    const IoVectors* vectors = nullptr,
    unsigned         entries = 0) noexcept;

/**
 * @brief Returns the currently readable and writable bits.
 */
uint16_t EventFdEvents(OpenDescription& file) noexcept;

/**
 * @brief Publishes expired timer counters to waiting readers.
 */
void UpdateEventTimers() noexcept;

/**
 * @brief Returns the next expiration after deferred reads have rearmed periodic timers.
 */
[[nodiscard]] uint64_t NextEventDeadline() noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
