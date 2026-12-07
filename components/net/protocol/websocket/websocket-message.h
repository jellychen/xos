/**
 * @file websocket-message.h
 * @brief A complete WebSocket message or a peer's close notification.
 */

#ifndef NXR_NET_PROTOCOL_WEBSOCKET_WEBSOCKET_MESSAGE_H
#define NXR_NET_PROTOCOL_WEBSOCKET_WEBSOCKET_MESSAGE_H

#include "websocket-message-type.h"

#include <cstdint>
#include <optional>
#include <string>

namespace Net {

/**
 * @brief Owns the bytes and optional close status delivered for a WebSocket event.
 */
struct WebSocketMessage {
    /**
     * @brief Message or close event category.
     */
    WebSocketMessageType type_ = WebSocketMessageType::TEXT;

    /**
     * @brief Message bytes or the close reason.
     */
    std::string data_;

    /**
     * @brief The code carried by a close frame.
     */
    std::optional<std::uint16_t> close_code_;
};

}  // namespace Net

#endif  // NXR_NET_PROTOCOL_WEBSOCKET_WEBSOCKET_MESSAGE_H
