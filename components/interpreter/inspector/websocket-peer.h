/**
 * @file websocket-peer.h
 * @brief Buffers HTTP and WebSocket traffic for one network-thread connection.
 */

#ifndef COMPONENTS_INTERPRETER_INSPECTOR_WEBSOCKET_PEER_H
#define COMPONENTS_INTERPRETER_INSPECTOR_WEBSOCKET_PEER_H

#include "websocket-endpoint.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace XOS::Interpreter::Detail {

/**
 * @brief Maximum bytes in one UTF-8 message or one direction of the command queue.
 */
inline constexpr std::size_t kWebSocketBytes = 8 * 1024 * 1024;

/**
 * @brief Tracks a peer from the first HTTP byte through its last unwritten response.
 * Only the socket thread accesses this state.
 */
struct WebSocketPeer final {
    /**
     * @brief Nonblocking socket and connection generation. Zero denotes an HTTP peer.
     */
    WebSocketEndpoint socket_;
    std::uint64_t     id_ = 0;

    /**
     * @brief Unread HTTP or frame bytes, unsent wire data and the close-after-write
     * flag.
     */
    std::string input_;
    std::string output_;
    bool        closing_ = false;

    /**
     * @brief Acceptance time and most recent progress toward draining the output buffer.
     */
    std::chrono::steady_clock::time_point opened_   = std::chrono::steady_clock::now();
    std::chrono::steady_clock::time_point progress_ = opened_;

    /**
     * @brief Append one bounded read and retire bytes already processed.
     * @return False if the connection closed or the read failed.
     * @throws std::bad_alloc If the input buffer cannot grow.
     */
    [[nodiscard]] bool Read();

    /**
     * @brief Advance one nonblocking write while preserving any unsent suffix.
     * @return False on write failure or after the final close response has drained.
     */
    [[nodiscard]] bool Write() noexcept;

    /**
     * @brief Prepare a single response for a non-upgraded HTTP request.
     * @param status HTTP status code and reason phrase.
     * @param body JSON copied into the wire buffer, empty for errors.
     * @throws std::bad_alloc If composing the reply fails.
     */
    void Reply(std::string_view status, std::string_view body = {});

    /**
     * @brief Start writing an unfragmented DevTools response.
     * @param text Complete UTF-8 message borrowed until return.
     * @throws std::bad_alloc If the frame buffer cannot grow.
     */
    void SendText(std::string_view text);

    /**
     * @brief Decode available frames and process interleaved control frames.
     * @return One owned UTF-8 message, or no value on incomplete input or a closing
     * peer.
     * @throws std::bad_alloc If buffering fragments or a control response fails.
     */
    [[nodiscard]] std::optional<std::string> NextMessage();

    /**
     * @brief Report a protocol failure and stop accepting commands.
     * @param code Two-byte WebSocket status code.
     * @throws std::bad_alloc If the close frame cannot be buffered.
     */
    void Close(unsigned code);

private:

    /**
     * @brief First unparsed byte, next byte to send, accumulated text and continuation
     * state.
     */
    std::size_t consumed_ = 0;
    std::size_t written_  = 0;
    std::string message_;
    bool        fragmented_ = false;

    /**
     * @brief Append one final, unmasked server frame using the shortest length field.
     * @param opcode Text, close or pong opcode.
     * @param payload Bytes copied into the write buffer.
     * @throws std::bad_alloc If the write buffer cannot grow.
     */
    void AppendFrame(unsigned opcode, std::string_view payload);

    /**
     * @brief Process a close, ping or unsolicited pong independently of fragment state.
     * @param opcode Validated control frame opcode.
     * @param payload Unmasked control payload at most 125 bytes long.
     * @throws std::bad_alloc If an acknowledgement cannot be buffered.
     */
    void HandleControl(unsigned opcode, std::string_view payload);
};

}  // namespace XOS::Interpreter::Detail

#endif  // COMPONENTS_INTERPRETER_INSPECTOR_WEBSOCKET_PEER_H
