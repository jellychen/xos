/**
 * @file client-options.h
 * @brief Configures connection attempts, authentication and receive limits.
 */

#ifndef XOS_COMET_CLIENT_OPTIONS_H
#define XOS_COMET_CLIENT_OPTIONS_H

#include "../endpoint.h"
#include "../transport-protocol.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace XOS::Comet {

/**
 * @brief Client configuration copied at construction.
 */
struct ClientOptions {
    /**
     * @brief Remote endpoint with a nonzero port.
     */
    Endpoint endpoint_;
    /**
     * @brief Optional candidate pool. When nonempty it replaces endpoint_. Up to 32 entries.
     */
    std::vector<Endpoint> candidates_;
    /**
     * @brief Transport used by the listener.
     */
    TransportProtocol transport_ = TransportProtocol::TCP;
    /**
     * @brief Required session identifier and verification string.
     */
    std::string session_id_;
    std::string verification_;
    /**
     * @brief Maximum wire body and decompressed payload size, in bytes.
     */
    std::size_t max_packet_bytes_ = 1024 * 1024;
    /**
     * @brief Shared time for DNS and address attempts during one transport establishment phase.
     */
    std::chrono::milliseconds connect_timeout_{5000};
    /**
     * @brief Time allowed for the authentication response after transport establishment.
     */
    std::chrono::milliseconds auth_timeout_{5000};
    /**
     * @brief Maximum interval without a valid server ping after authentication.
     */
    std::chrono::milliseconds heartbeat_timeout_{45000};
    /**
     * @brief Deadline for a HELLO diagnostic or candidate measurement.
     */
    std::chrono::milliseconds hello_timeout_{3000};
    /**
     * @brief Number of fresh connections allowed after a failure. Zero disables retries.
     */
    std::uint32_t reconnect_attempts_ = 5;
    /**
     * @brief Delay between closing one connection and starting the next.
     */
    std::chrono::milliseconds reconnect_delay_{1000};
    /**
     * @brief Upper bound on graceful transport drain after Stop, zero to close immediately.
     */
    std::chrono::milliseconds shutdown_timeout_{1000};
};

}  // namespace XOS::Comet

#endif
