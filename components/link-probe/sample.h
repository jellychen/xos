/**
 * @file sample.h
 * @brief Describes an individual network response or diagnostic failure.
 */

#ifndef XOS_LINK_PROBE_SAMPLE_H
#define XOS_LINK_PROBE_SAMPLE_H

#include <chrono>
#include <optional>
#include <string>

namespace XOS::LinkProbe {

/**
 * @brief Classifies an individual probe or the overall diagnostic.
 */
enum class Status {
    /**
     * @brief The destination replied to Echo or accepted a TCP connection.
     */
    REACHED,
    /**
     * @brief An intermediate router reported that the hop limit expired in transit.
     */
    HOP_LIMIT,
    /**
     * @brief The trace exhausted its hop range.
     */
    MAX_HOPS,
    /**
     * @brief No matching response arrived within a probe's deadline.
     */
    TIMEOUT,
    /**
     * @brief A node or the local network stack reported that the destination is unreachable.
     */
    UNREACHABLE,
    /**
     * @brief The TCP connection was refused.
     */
    REFUSED,
    /**
     * @brief The caller requested cancellation.
     */
    CANCELLED,
    /**
     * @brief The destination or options failed validation.
     */
    INVALID_ARGUMENT,
    /**
     * @brief The resolver did not supply a usable unicast address.
     */
    RESOLUTION_FAILED,
    /**
     * @brief The current platform or IP family lacks the required facility.
     */
    UNSUPPORTED,
    /**
     * @brief The local process lacks permission to perform the operation.
     */
    PERMISSION_DENIED,
    /**
     * @brief A local system operation failed.
     */
    SYSTEM_ERROR,
    /**
     * @brief The asynchronous queue is full. The diagnostic did not start.
     */
    BUSY,
};

/**
 * @brief Records a single completed probe in transmission order.
 */
struct Sample {
    /**
     * @brief Outcome for this probe.
     */
    Status status_ = Status::TIMEOUT;
    /**
     * @brief Numeric responder address, empty when no responder was identified.
     */
    std::string address_;
    /**
     * @brief Time to a matching network response, absent for a timeout or a local error.
     */
    std::optional<std::chrono::microseconds> rtt_;
    /**
     * @brief Platform error or response code. Zero when unavailable.
     */
    int native_error_ = 0;
};

}  // namespace XOS::LinkProbe

#endif  // XOS_LINK_PROBE_SAMPLE_H
