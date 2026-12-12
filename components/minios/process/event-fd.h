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

/** @brief Returns the private queue of a timer or event counter, or null. */
WaitQueue* CounterWaitQueue(OpenDescription& file) noexcept;

/** @brief Dispatches eventfd and timerfd creation and timer control requests. */
int ControlEventFd(Process& process, Abi::Syscall call, const uint64_t* args) noexcept;
/** @brief Performs an atomic 64-bit counter transfer or parks until possible. */
int TransferEventFd(
    Process&         process,
    OpenDescription& file,
    uintptr_t        address,
    size_t           size,
    bool             read,
    const IoVector*  vectors = nullptr,
    unsigned         entries = 0) noexcept;
/** @brief Returns the currently readable and writable bits. */
uint16_t EventFdEvents(OpenDescription& file) noexcept;
/** @brief Delivers expired timers and returns the next hardware deadline, or zero. */
uint64_t UpdateEventTimers() noexcept;

}  // namespace XOS::MiniOS::Detail
#endif
