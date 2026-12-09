/**
 * @file server-options.h
 * @brief Configures the listener, resource limits and connection deadlines.
 */

#ifndef XOS_COMET_SERVER_OPTIONS_H
#define XOS_COMET_SERVER_OPTIONS_H

#include "../endpoint.h"
#include "../transport-protocol.h"

#include <chrono>
#include <cstddef>

namespace XOS::Comet {

/**
 * @brief Server configuration copied at construction.
 */
struct ServerOptions {
    /**
     * @brief Local bind endpoint. Port zero requests an ephemeral port.
     */
    Endpoint endpoint_;
    /**
     * @brief Whether this instance listens using TCP or KCP over UDP.
     */
    TransportProtocol transport_ = TransportProtocol::TCP;
    /**
     * @brief Maximum wire body and application payload size, in bytes.
     */
    std::size_t max_packet_bytes_ = 1024 * 1024;
    /**
     * @brief Maximum simultaneous authenticated and unauthenticated connections together.
     */
    std::size_t max_connections_ = 4096;
    /**
     * @brief Optional expected capacity for pre-sizing hash buckets before listening.
     */
    std::size_t reserve_connections_ = 0;
    /**
     * @brief Maximum pending transport bytes per peer, including control frames.
     */
    std::size_t max_peer_queue_bytes_ = 4 * 1024 * 1024;
    /**
     * @brief Combined native send and retransmission budget, divided across listener shards.
     */
    std::size_t max_transport_queue_bytes_ = 128 * 1024 * 1024;
    /**
     * @brief Maximum queued push requests and their logical bytes across producer threads.
     */
    std::size_t max_push_requests_    = 4096;
    std::size_t max_push_queue_bytes_ = 16 * 1024 * 1024;
    /**
     * @brief Maximum number of concurrently valid passphrases.
     */
    std::size_t max_passphrases_ = 1024;
    /**
     * @brief Default passphrase validity from insertion or replacement.
     */
    std::chrono::milliseconds passphrase_ttl_{std::chrono::minutes(5)};
    /**
     * @brief Maximum time from accept until valid credentials arrive.
     */
    std::chrono::milliseconds auth_timeout_{5000};
    /**
     * @brief Maximum time a verified candidate may wait for selection.
     */
    std::chrono::milliseconds candidate_timeout_{20000};
    /**
     * @brief Delay before each ping, measured from authentication or the previous pong.
     */
    std::chrono::milliseconds ping_interval_{15000};
    /**
     * @brief Time to receive the matching pong after a ping is submitted.
     */
    std::chrono::milliseconds pong_timeout_{10000};
    /**
     * @brief Upper bound on graceful transport drain after Stop, zero to close immediately.
     */
    std::chrono::milliseconds shutdown_timeout_{1000};
};

}  // namespace XOS::Comet

#endif
