/**
 * @file websocket-events.h
 * @brief Callbacks for an asynchronous WebSocket connection.
 */

#ifndef NXR_NET_PROTOCOL_WEBSOCKET_WEBSOCKET_EVENTS_H
#define NXR_NET_PROTOCOL_WEBSOCKET_WEBSOCKET_EVENTS_H

#include "../../core/error.h"
#include "websocket-message.h"

#include <functional>

namespace Net {

/**
 * @brief Optional events delivered in order on the single shared Net callback thread.
 *
 * Callback arguments can be used for the duration of the call. Callbacks may submit asynchronous
 * operations, and the I/O worker can complete them while application callbacks are active.
 */
struct WebSocketEvents {
    /**
     * @brief Invoked after the WebSocket upgrade succeeds.
     */
    std::function<void()> on_open_;

    /**
     * @brief Invoked for a complete message or unsolicited Pong.
     */
    std::function<void(const WebSocketMessage&)> on_message_;

    /**
     * @brief Invoked for a transport, deadline or application failure.
     */
    std::function<void(const Error&)> on_error_;

    /**
     * @brief Invoked when the connection reaches its terminal state.
     */
    std::function<void(const WebSocketMessage&)> on_close_;
};

}  // namespace Net

#endif  // NXR_NET_PROTOCOL_WEBSOCKET_WEBSOCKET_EVENTS_H
