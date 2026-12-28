/**
 * @file array-traffic.h
 * @brief Report logical transfers for explicit device arrays.
 */

#ifndef PARALLIX_CORE_ARRAY_TRAFFIC_H
#define PARALLIX_CORE_ARRAY_TRAFFIC_H

#include <cstdint>

namespace XOS::Parallix {

/**
 * @brief Cumulative logical array traffic on one computer, excluding kernel arguments.
 */
struct ArrayTraffic {
    /**
     * @brief Input bytes copied by Upload and Write, excluding zero initialization.
     */
    std::uint64_t uploaded_bytes_ = 0;

    /**
     * @brief Result bytes copied to callers by Get or Read.
     */
    std::uint64_t downloaded_bytes_ = 0;

    /**
     * @brief Native GPU submissions containing resident storage.
     */
    std::uint64_t submissions_ = 0;

    /**
     * @brief Unique persistent buffers bound directly, counted per GPU submission.
     */
    std::uint64_t device_bindings_ = 0;
};

}  // namespace XOS::Parallix

#endif
