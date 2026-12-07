/**
 * @file websocket.h
 * @brief Declares WebSocket handshake and frame processing.
 */

#ifndef XOS_SERVICE_WEBSOCKET_H
#define XOS_SERVICE_WEBSOCKET_H

#include "../../service.h"

namespace XOS::Service::Detail {

/**
 * @brief Holds the fragments of one WebSocket message across frame boundaries.
 */
struct WebSocketState {
    /**
     * @brief Original text or binary opcode, or zero without fragments.
     */
    unsigned opcode_ = 0;
    /**
     * @brief Accumulated message bytes.
     */
    std::string message_;
};

/**
 * @brief Test whether an HTTP request is attempting an upgrade.
 * @param request Borrowed HTTP request.
 * @return True for an upgrade indicated by the request headers.
 */
[[nodiscard]] bool IsUpgrade(const HttpRequest& request);

/**
 * @brief Validate a version 13 handshake and produce the server upgrade response.
 * @param request Borrowed HTTP request.
 * @param response Receives the switching protocols response on success.
 * @return 101 on success, or the appropriate HTTP error code.
 */
[[nodiscard]] unsigned UpgradeWebSocket(const HttpRequest& request, std::string& response);

/**
 * @brief Parse one masked client frame, accumulating fragmented data messages.
 * @param state Persistent message reassembly.
 * @param input Borrowed unread stream bytes.
 * @param offset Byte offset advanced past a fully consumed frame.
 * @param payload Output complete message or control frame payload.
 * @return -1 for more input, opcode on completion, zero for no message, or a close code.
 */
[[nodiscard]] int ReadWebSocketFrame(
    WebSocketState&  state,
    std::string_view input,
    std::size_t&     offset,
    std::string&     payload);

/**
 * @brief Encode one complete server-to-client frame.
 * @param opcode Data or control opcode in the low four bits.
 * @param payload Borrowed application bytes.
 * @return Owned frame with an unmasked server header.
 */
[[nodiscard]] std::string WriteWebSocketFrame(unsigned opcode, std::string_view payload);

/**
 * @brief Maximum message bytes.
 */
inline constexpr std::size_t kWebSocketMessageLimit = 1024 * 1024;

}  // namespace XOS::Service::Detail

#endif  // XOS_SERVICE_WEBSOCKET_H
