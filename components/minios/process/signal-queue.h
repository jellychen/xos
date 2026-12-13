/**
 * @file signal-queue.h
 * @brief Standard and real-time pending signal storage.
 */

#ifndef MINIOS_PROCESS_SIGNAL_QUEUE_H
#define MINIOS_PROCESS_SIGNAL_QUEUE_H

#include "abi/signal.h"
#include "process/signal-info.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Pending signals and the first origin associated with each pending bit.
 */
struct SignalQueue {
    /**
     * @brief Bitset of pending signal numbers.
     */
    uint64_t pending_;

    /**
     * @brief Metadata retained until delivery.
     */
    SignalInfo info_[Abi::kFirstRealtimeSignal - 1];

    /**
     * @brief Queued occurrences in insertion order, retaining their independent values.
     */
    SignalInfo realtime_[Abi::kRealtimeQueueDepth];

    /**
     * @brief Number of occupied real-time entries.
     */
    unsigned realtime_count_;
};

}  // namespace XOS::MiniOS::Detail

#endif
