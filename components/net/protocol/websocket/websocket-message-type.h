/**
 * @file websocket-message-type.h
 * @brief Messages returned by a WebSocket receive operation.
 */

#ifndef NXR_NET_PROTOCOL_WEBSOCKET_WEBSOCKET_MESSAGE_TYPE_H
#define NXR_NET_PROTOCOL_WEBSOCKET_WEBSOCKET_MESSAGE_TYPE_H

namespace Net {

/**
 * @brief The application data or control event represented by a WebSocket message.
 */
enum class WebSocketMessageType {
    /**
     * @brief A complete UTF-8 text message.
     */
    TEXT,

    /**
     * @brief A complete binary message.
     */
    BINARY,

    /**
     * @brief An unsolicited Pong or an unclaimed Pong reply.
     */
    PONG,

    /**
     * @brief The connection ended.
     */
    CLOSE,

    /**
     * @name Source compatibility with earlier enum spellings
     */
    /// @{
    Text   = TEXT,
    Binary = BINARY,
    Pong   = PONG,
    Close  = CLOSE,

    /// @}
};

}  // namespace Net

#endif  // NXR_NET_PROTOCOL_WEBSOCKET_WEBSOCKET_MESSAGE_TYPE_H
