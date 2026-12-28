/**
 * @file diagnostic-log.h
 * @brief Retain tape output until an explicit read.
 */

#ifndef PARALLIX_CORE_DIAGNOSTIC_LOG_H
#define PARALLIX_CORE_DIAGNOSTIC_LOG_H

#include "device-array.h"
#include "ir/diagnostic.h"

#include <optional>

namespace XOS::Parallix::Detail {

/**
 * @brief Hold one submission's log and immutable formatting metadata beyond kernel lifetime.
 */
struct DiagnosticLog {
    /**
     * @brief Owned copy of the formats for all participating stages.
     */
    std::vector<Diagnostic> sites_;

    /**
     * @brief GPU storage, kept in the same context as the recorded arrays.
     */
    std::optional<DeviceArray> device_;

    /**
     * @brief Native allocation borrowed from device_, null on the three host paths.
     */
    const DeviceMemory* memory_ = nullptr;

    /**
     * @brief Typed CPU storage for atomic_ref, empty for GPU execution.
     */
    std::vector<std::uint32_t> words_;
};

}  // namespace XOS::Parallix::Detail

#endif
