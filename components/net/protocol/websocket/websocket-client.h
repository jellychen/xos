/**
 * @file websocket-client.h
 * @brief Client for ws:// and wss:// connections.
 */

#ifndef NXR_NET_PROTOCOL_WEBSOCKET_WEBSOCKET_CLIENT_H
#define NXR_NET_PROTOCOL_WEBSOCKET_WEBSOCKET_CLIENT_H

#include "../../core/stop-token.h"
#include "../../core/error.h"
#include "websocket-events.h"
#include "websocket-message.h"
#include "websocket-options.h"

#include <future>
#include <memory>
#include <mutex>
#include <string_view>
#include <vector>

namespace Net {
namespace Detail {
class WebSocketEventLoop;
class WebSocketSession;
}

/**
 * @brief A WebSocket client with an event interface and bounded synchronous operations.
 *
 * Send and receive can run on different application threads. Disconnect may cancel an
 * upgrade on another thread. Keep the client alive until its member calls return.
 */
class WebSocketClient final {
public:

    /**
     * @brief Create a WebSocket client with the supplied operation limits.
     * @param options Operation or session settings.
     */
    explicit WebSocketClient(WebSocketOptions options = {});

    /**
     * @brief Cancel the sessions and wait for active callbacks owned by this client.
     */
    ~WebSocketClient();

    /**
     * @brief Disallows duplicating ownership of the WebSocket connection and its event loop.
     */
    WebSocketClient(const WebSocketClient&) = delete;

    /**
     * @brief Disallows replacing the WebSocket connection and its event loop by copy.
     */
    WebSocketClient& operator=(const WebSocketClient&) = delete;

    /**
     * @brief Connect to an absolute ws:// or wss:// URL and complete the upgrade.
     * @param url Absolute ws:// or wss:// endpoint.
     * @throws Error If the transport fails or Disconnect cancels the handshake.
     * @throws std::logic_error If another connection is open or connecting.
     */
    void Connect(std::string_view url);

    /**
     * @brief Check whether the session currently accepts WebSocket traffic.
     * @return True while the connection is open for application traffic.
     */
    [[nodiscard]] bool IsOpen() const;

    /**
     * @brief Start a connection on a background worker and subscribe to its events.
     * @param url Absolute ws:// or wss:// URL.
     * @param events Optional connection, message, error and close callbacks.
     * @return A future completed when the handshake succeeds or fails.
     */
    [[nodiscard]] std::future<void> ConnectAsync(std::string_view url, WebSocketEvents events = {});

    /**
     * @brief Queue a complete UTF-8 text message.
     * @param text UTF-8 text to copy into the outgoing operation.
     * @return Future for sending the complete text frame.
     */
    [[nodiscard]] std::future<void> SendTextAsync(std::string_view text);

    /**
     * @brief Queue a complete binary message.
     * @param bytes Binary bytes, including embedded NUL bytes.
     * @return Future for sending the complete binary frame.
     */
    [[nodiscard]] std::future<void> SendBinaryAsync(std::string_view bytes);

    /**
     * @brief Queue a ping and await the matching pong.
     * @param payload Frame payload bytes; asynchronous calls copy them before returning.
     * @return Future resolved by a matching pong or an operation failure.
     */
    [[nodiscard]] std::future<void> PingAsync(std::string_view payload = {});

    /**
     * @brief Initiate the asynchronous closing handshake.
     * @param code WebSocket wire close status.
     * @param reason Optional UTF-8 close reason.
     * @return Future resolved by peer confirmation or an operation failure.
     */
    [[nodiscard]] std::future<void> CloseAsync(
        std::uint16_t    code   = 1000,
        std::string_view reason = {});

    /**
     * @brief Send a UTF-8 text message.
     * @param text UTF-8 text to copy into the outgoing operation.
     */
    void SendText(std::string_view text);

    /**
     * @brief Send an exact sequence of bytes, including any embedded NUL bytes.
     * @param bytes Binary bytes, including embedded NUL bytes.
     */
    void SendBinary(std::string_view bytes);

    /**
     * @brief Read a complete message using the default receive timeout.
     * @return Owning message containing bytes or a peer close notification.
     */
    [[nodiscard]] WebSocketMessage Receive();

    /**
     * @brief Read a message with a per-call deadline. A timeout leaves the connection open.
     * @param timeout Operation time budget in milliseconds.
     * @return Owning message containing bytes or a peer close notification.
     */
    [[nodiscard]] WebSocketMessage Receive(std::chrono::milliseconds timeout);

    /** @brief Read a message from a connection opened by ConnectAsync without on_message_. */
    [[nodiscard]] std::future<WebSocketMessage> ReceiveAsync();

    /** @brief Wait asynchronously for a message with a per-call deadline. */
    [[nodiscard]] std::future<WebSocketMessage> ReceiveAsync(std::chrono::milliseconds timeout);

    /**
     * @brief Send a ping and wait for the matching pong.
     * @param payload Optional control payload of at most 125 bytes.
     */
    void Ping(std::string_view payload = {});

    /**
     * @brief Send a close frame and wait for the peer's reply within the close deadline.
     * @param code WebSocket close status.
     * @param reason Optional UTF-8 close reason of at most 123 bytes.
     */
    void Close(std::uint16_t code = 1000, std::string_view reason = {});

    /**
     * @brief Drop the connection or cancel a pending handshake, waking any operations.
     */
    void Disconnect();

private:

    /**
     * @brief Retain the synchronous session for an operation.
     * @return Shared lifetime handle for the synchronous transport.
     * @throws Error If disconnected, or std::logic_error if the client is in event mode.
     */
    [[nodiscard]] std::shared_ptr<Detail::WebSocketSession> GetSession() const;

    /**
     * @brief Retain the current asynchronous connection for submission.
     * @return Shared lifetime handle for the asynchronous connection.
     * @throws std::logic_error If the client has no asynchronous connection.
     */
    [[nodiscard]] std::shared_ptr<Detail::WebSocketEventLoop> GetEventLoop() const;

    /**
     * @brief Prune finished connections and retain only callbacks still in progress.
     * @throws Error If previous callbacks have reached the reconnect backlog limit.
     */
    void RetireEventLoop();

    /**
     * @brief Owned configuration for the session, connection or request.
     */
    WebSocketOptions options_;

    /**
     * @brief Serializes access to application-facing queues and state.
     */
    mutable std::mutex mutex_;

    /**
     * @brief Identifies the active blocking upgrade and wakes it on cancellation.
     */
    Net::StopSource connect_stop_{Net::NoStopState};

    /**
     * @brief Owned transport for the current connection.
     */
    std::shared_ptr<Detail::WebSocketSession> session_;

    /**
     * @brief Current asynchronous connection and its callback state.
     */
    std::shared_ptr<Detail::WebSocketEventLoop> event_loop_;

    /**
     * @brief Older asynchronous connections with callbacks still draining.
     */
    std::vector<std::shared_ptr<Detail::WebSocketEventLoop>> retired_;
};

}  // namespace Net

#endif  // NXR_NET_PROTOCOL_WEBSOCKET_WEBSOCKET_CLIENT_H
