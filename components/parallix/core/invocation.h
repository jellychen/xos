/**
 * @file invocation.h
 * @brief Submit one or more ordered kernels as a synchronous batch.
 */

#ifndef PARALLIX_CORE_INVOCATION_H
#define PARALLIX_CORE_INVOCATION_H

#include "dispatch.h"

namespace XOS::Parallix::Detail {

struct DiagnosticLog;

/**
 * @brief Borrow one validated set of bindings for the duration of a submission.
 */
struct Invocation {
    /**
     * @brief Frozen instructions.
     */
    const Kernel& kernel_;

    /**
     * @brief Local argument order.
     */
    const Dispatch& dispatch_;

    /**
     * @brief Graph resources whose final host contents are unspecified.
     */
    std::span<const std::string> scratch_{};

    /**
     * @brief Internal storage fully initialized on the device before its first read.
     */
    std::span<const std::string> discard_{};

    /**
     * @brief Optional tape-owned log. Its allocation outlives submission and device execution.
     */
    DiagnosticLog* log_ = nullptr;

    /**
     * @brief Native hierarchy replacing the empty host span at the scene slot.
     * Null for ordinary launches and CPU trees backed by typed host words.
     */
    const DeviceMemory* scene_ = nullptr;
};

}  // namespace XOS::Parallix::Detail

#endif
