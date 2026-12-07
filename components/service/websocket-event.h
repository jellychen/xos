/**
 * @file websocket-event.h
 * @brief Defines events delivered for an upgraded WebSocket connection.
 */

#ifndef XOS_SERVICE_WEBSOCKET_EVENT_H
#define XOS_SERVICE_WEBSOCKET_EVENT_H

namespace XOS::Service {

/**
 * @brief Identifies a WebSocket callback and the meaning of its payload.
 */
enum class WebSocketEvent {
    OPEN,    ///< The payload is the original HTTP request target.
    TEXT,    ///< The payload is one complete valid UTF-8 message.
    BINARY,  ///< The payload is one complete binary message.
    CLOSE,   ///< The connection has ended. The payload is empty.
};

}  // namespace XOS::Service

#endif  // XOS_SERVICE_WEBSOCKET_EVENT_H
