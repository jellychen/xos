/**
 * @file thread.h
 * @brief Temporary access to a foreground caller during a terminal operation.
 */

#ifndef MINIOS_PROCESS_FOREGROUND_THREAD_H
#define MINIOS_PROCESS_FOREGROUND_THREAD_H

#include "process/foreground/caller.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Snapshot borrowed under the scheduler gate and never retained while parked.
 */
struct Thread {
    /**
     * @brief Descriptor owner and installed user mapping.
     */
    Process* process_;

    /**
     * @brief Signals blocked by the calling thread.
     */
    uint64_t signal_mask_;

    /**
     * @brief Absolute monotonic expiration for this noncanonical read, or zero.
     */
    uint64_t deadline_;
};

/**
 * @brief Tests the current process disposition before suspending a background group.
 * @param process Borrowed current process.
 * @param number Job control signal number.
 * @return True when the signal is explicitly ignored.
 */
[[nodiscard]] bool IgnoresSignal(const Process& process, unsigned number) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
