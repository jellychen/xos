/**
 * @file websocket-options.h
 * @brief Time and message limits for a WebSocket connection.
 */

#ifndef NXR_NET_PROTOCOL_WEBSOCKET_WEBSOCKET_OPTIONS_H
#define NXR_NET_PROTOCOL_WEBSOCKET_WEBSOCKET_OPTIONS_H

#include "../http/headers.h"

#include <chrono>
#include <cstddef>
#include <filesystem>

namespace Net {

/**
 * @brief Connection settings and resource limits for a WebSocket client.
 */
struct WebSocketOptions {
    /**
     * @brief Configured header fields.
     */
    Headers headers_;

    /**
     * @brief DNS, TCP and TLS connection timeout in milliseconds.
     */
    std::chrono::milliseconds connect_timeout_{10000};

    /**
     * @brief Total WebSocket upgrade timeout in milliseconds.
     */
    std::chrono::milliseconds handshake_timeout_{15000};

    /**
     * @brief Deadline in milliseconds for sending a frame.
     */
    std::chrono::milliseconds send_timeout_{10000};

    /**
     * @brief Idle receive or blocking read timeout in milliseconds.
     */
    std::chrono::milliseconds receive_timeout_{30000};

    /**
     * @brief Deadline in milliseconds for a matching Pong.
     */
    std::chrono::milliseconds ping_timeout_{5000};

    /**
     * @brief Deadline in milliseconds for the close handshake.
     */
    std::chrono::milliseconds close_timeout_{3000};

    /**
     * @brief Maximum WebSocket message size in bytes.
     */
    std::size_t max_message_size_ = 8 * 1024 * 1024;

    /**
     * @brief Optional PEM CA bundle for WSS.
     */
    std::filesystem::path ca_file_;

    /**
     * @brief Queued async operations.
     */
    std::size_t max_pending_operations_ = 64;

    /**
     * @brief Payload bytes waiting to send.
     */
    std::size_t max_pending_bytes_ = 32 * 1024 * 1024;

    /**
     * @brief Maximum assembly time in milliseconds after the first message data arrives.
     */
    std::chrono::milliseconds message_timeout_{30000};

    /** @brief Retain messages that arrive before Receive or ReceiveAsync on an event connection. */
    bool buffer_received_messages_ = false;
};

}  // namespace Net

#endif  // NXR_NET_PROTOCOL_WEBSOCKET_WEBSOCKET_OPTIONS_H
