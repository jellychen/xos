/**
 * @file signal-info.h
 * @brief Saved metadata for one coalesced signal.
 */

#ifndef MINIOS_PROCESS_SIGNAL_INFO_H
#define MINIOS_PROCESS_SIGNAL_INFO_H

#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Source data copied into siginfo_t when the signal is delivered.
 */
struct SignalInfo {
    /**
     * @brief One-based signal number.
     */
    unsigned number_;

    /**
     * @brief SI_* or signal-specific cause.
     */
    int code_;

    /**
     * @brief Sender PID for user and child notifications.
     */
    unsigned source_;

    /**
     * @brief Child status for SIGCHLD notifications.
     */
    unsigned status_;

    /**
     * @brief Faulting user address for a synchronous exception.
     */
    uintptr_t fault_;

    /**
     * @brief User-supplied sigval for SI_QUEUE.
     */
    uint64_t value_ = 0;
};

}  // namespace XOS::MiniOS::Detail

#endif
