/**
 * @file types.h
 * @brief Describes service protocols, endpoints and bounded delivery policies.
 */

#ifndef XOS_SME_TYPES_H
#define XOS_SME_TYPES_H

#include "result.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <system_error>

namespace XOS::Sme {

/**
 * @brief Native process sharing capabilities of this build.
 */
enum class SystemSupport : std::uint32_t {
    /**
     * @brief Shared mappings and interprocess leases are available.
     */
    SUPPORTED,

    /**
     * @brief No native interprocess transport is provided for this ABI.
     */
    UNSUPPORTED,
};

/**
 * @brief Relative wait budget measured against the monotonic clock. Zero means try once.
 */
using Timeout = std::chrono::nanoseconds;

/**
 * @brief Maximum number of simultaneous endpoint leases per service.
 */
inline constexpr std::uint32_t kMaxPorts = 32;

/**
 * @brief Maximum number of physical payload slots per service.
 */
inline constexpr std::uint32_t kMaxSlots = 256;

/**
 * @brief Independent messaging namespaces for a logical service name.
 */
enum class Pattern : std::uint32_t {
    /**
     * @brief Broadcast samples to all matching subscribers.
     */
    PUBLISH_SUBSCRIBE,

    /**
     * @brief Broadcast requests to servers and route replies to the originating client.
     */
    REQUEST_RESPONSE,

    /**
     * @brief Broadcast numeric event identifiers to listeners.
     */
    EVENT,

    /**
     * @brief Retain the newest immutable value for each numeric key.
     */
    BLACKBOARD,
};

/**
 * @brief Select the capabilities of a port at open time.
 */
enum class Role : std::uint32_t {
    /**
     * @brief Publish immutable buffers.
     */
    PUBLISHER,

    /**
     * @brief Consume queued publications.
     */
    SUBSCRIBER,

    /**
     * @brief Submit requests and collect correlated replies.
     */
    CLIENT,

    /**
     * @brief Consume requests and send one or more replies to each.
     */
    SERVER,

    /**
     * @brief Emit numeric events.
     */
    NOTIFIER,

    /**
     * @brief Consume queued events.
     */
    LISTENER,

    /**
     * @brief Replace entries in a single-writer blackboard.
     */
    WRITER,

    /**
     * @brief Read retained blackboard entries by key.
     */
    READER,
};

/**
 * @brief Control admission to an existing or a new service.
 */
enum class OpenMode : std::uint32_t {
    /**
     * @brief Join a compatible service or initialize a new one.
     */
    OPEN_OR_CREATE,

    /**
     * @brief Require a live service.
     */
    OPEN,

    /**
     * @brief Require a fresh service.
     */
    CREATE,
};

/**
 * @brief Select the policy for full recipient queues.
 */
enum class Overflow : std::uint32_t {
    /**
     * @brief Keep the loan and reject the whole publication when any recipient is full.
     */
    REJECT,

    /**
     * @brief Retire each full recipient's oldest pending reference, preserving borrowed samples.
     */
    DROP_OLDEST,

    /**
     * @brief Deliver only to recipients with free queue space.
     */
    SKIP,
};

/**
 * @brief Query the compiled native shared memory backend.
 * @return Support for interprocess mappings on this target.
 */
[[nodiscard]] SystemSupport IsCurrentSystemSupported() noexcept;

/**
 * @brief Select the service namespace for a validated port role.
 * @param role Endpoint capability.
 * @return Matching service pattern.
 */
[[nodiscard]] Pattern GetPattern(Role role) noexcept;

}  // namespace XOS::Sme

#endif  // XOS_SME_TYPES_H
