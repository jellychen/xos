/**
 * @file signals.h
 * @brief Sparse pending signal queues owned by the foreground scheduler.
 */

#ifndef MINIOS_PROCESS_FOREGROUND_SIGNALS_H
#define MINIOS_PROCESS_FOREGROUND_SIGNALS_H

#include "user/include/signal-info.h"

namespace XOS::MiniOS::Detail {

struct ForegroundOccurrence;

/**
 * @brief Records the first ordinary signal or every queued real-time instance.
 * @details Only the primary CPU accesses these queues. The owner must call Clear before reuse.
 */
struct ForegroundSignals {
    /**
     * @brief Signals represented by at least one entry.
     */
    uint64_t pending_;

    /**
     * @brief Oldest occurrence of the lowest queued signal.
     */
    ForegroundOccurrence* first_;

    /**
     * @brief Number of outstanding real-time occurrences charged to this queue.
     */
    unsigned realtime_;

    /**
     * @brief Appends a validated occurrence without disturbing earlier values on failure.
     * @param number One-based signal number.
     * @param source Sender process ID.
     * @param code Cause selected by the sending operation.
     * @param value Opaque native sigval bits.
     * @return Zero on success or a negative error if queue space is exhausted.
     */
    [[nodiscard]] int Post(unsigned number, unsigned source, int code, uintptr_t value) noexcept;

    /**
     * @brief Removes the first occurrence of the selected pending signal.
     * @param number Signal already known to be present.
     * @param info Zero-initialized metadata destination.
     */
    void Take(unsigned number, siginfo_t& info) noexcept;

    /**
     * @brief Releases all pending instances when a thread or process goes away.
     */
    void Clear() noexcept;

    /**
     * @brief Cancels outstanding stop requests when a continuation is issued.
     */
    void DiscardStops() noexcept;

    /**
     * @brief Removes all pending occurrences after the disposition becomes ignored.
     * @param number Valid native signal number.
     */
    void Discard(unsigned number) noexcept;
};

}  // namespace XOS::MiniOS::Detail

#endif
