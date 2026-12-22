/**
 * @file websocket-endpoint.h
 * @brief Owns nonblocking TCP sockets used by the local DevTools server.
 */

#ifndef COMPONENTS_INTERPRETER_INSPECTOR_WEBSOCKET_ENDPOINT_H
#define COMPONENTS_INTERPRETER_INSPECTOR_WEBSOCKET_ENDPOINT_H

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace XOS::Interpreter::Detail {

class WebSocketEndpoint;

/**
 * @brief One poll entry. Read and write interest are replaced with actual readiness
 * on return.
 */
struct WebSocketEvent {
    /**
     * @brief Socket borrowed for one wait. Every submitted entry must point to an open
     * endpoint.
     */
    const WebSocketEndpoint* endpoint_;

    /**
     * @brief Requested or available operations, followed by a terminal socket error
     * flag.
     */
    bool readable_;
    bool writable_;
    bool failed_ = false;
};

/**
 * @brief One listener and up to eight simultaneous discovery or debugging
 * connections.
 */
inline constexpr std::size_t kWebSocketEvents = 9;

/**
 * @brief Owns one descriptor. Accepted peers must be destroyed before the listener
 * that acquired Winsock.
 */
class WebSocketEndpoint final {
public:

    /**
     * @brief Create an empty endpoint for one listen or accept operation.
     */
    WebSocketEndpoint() noexcept = default;

    /**
     * @brief Keep socket ownership exclusive.
     * @param other Endpoint that cannot be copied.
     */
    WebSocketEndpoint(const WebSocketEndpoint& other) = delete;

    /**
     * @brief Prevent replacement of an owned descriptor.
     * @param other Endpoint that cannot be assigned.
     * @return Unavailable assignment result.
     */
    WebSocketEndpoint& operator=(const WebSocketEndpoint& other) = delete;

    /**
     * @brief Close the descriptor and release Winsock if this endpoint started it.
     */
    ~WebSocketEndpoint();

    /**
     * @brief Start listening on IPv4 loopback once.
     * @param port Requested port, or zero to let the OS select a free port.
     * @return Actual port in host byte order.
     * @throws std::runtime_error If initialization, binding or listening fails.
     */
    [[nodiscard]] std::uint16_t Listen(std::uint16_t port);

    /**
     * @brief Accept a nonblocking peer and disable delayed TCP writes.
     * @param peer Fresh endpoint that owns the descriptor even if configuration fails.
     * @return True when the peer is ready. Destroy it on failure.
     */
    [[nodiscard]] bool Accept(WebSocketEndpoint& peer) const noexcept;

    /**
     * @brief Receive a bounded portion of a stream.
     * @param buffer Writable scratch storage smaller than INT_MAX bytes.
     * @return Bytes received, zero to retry, or minus one on EOF or failure.
     */
    [[nodiscard]] int Read(std::span<char> buffer) const noexcept;

    /**
     * @brief Write part of a nonempty response without blocking.
     * @param bytes Unsent bytes borrowed for this call, smaller than INT_MAX.
     * @return Bytes sent, zero to retry, or minus one on failure.
     */
    [[nodiscard]] int Write(std::string_view bytes) const noexcept;

    /**
     * @brief Wait for a bounded set of listener and peer events.
     * @param events Borrowed nonempty event list, at most kWebSocketEvents entries.
     * @param timeoutMs Maximum wait in milliseconds.
     * @return Number of ready sockets, zero on timeout or interruption, minus one on
     * failure.
     */
    [[nodiscard]] static int Poll(std::span<WebSocketEvent> events, int timeoutMs) noexcept;

private:

#if defined(_WIN32)

    /**
     * @brief Native SOCKET bits and ownership of the process Winsock reference.
     */
    std::uintptr_t handle_  = static_cast<std::uintptr_t>(-1);
    bool           started_ = false;
#else

    /**
     * @brief POSIX descriptor, or minus one before creation.
     */
    int handle_ = -1;
#endif
};

}  // namespace XOS::Interpreter::Detail

#endif  // COMPONENTS_INTERPRETER_INSPECTOR_WEBSOCKET_ENDPOINT_H
