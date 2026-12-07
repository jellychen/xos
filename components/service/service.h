/**
 * @file service.h
 * @brief Provides a single-threaded event loop for HTTP, WebSocket and DNS servers.
 */

#ifndef XOS_SERVICE_SERVICE_H
#define XOS_SERVICE_SERVICE_H

#include "dns-question.h"
#include "dns-reply.h"
#include "endpoint.h"
#include "http-request.h"
#include "http-response.h"
#include "listen-result.h"
#include "tls-options.h"
#include "websocket-event.h"

#include <chrono>
#include <functional>
#include <memory>
#include <cstddef>

namespace XOS::Service {

/**
 * @brief Dispatches application handlers and native socket operations on one caller-owned thread.
 * @details Construct, operate, and destroy the loop on the same thread. Handlers execute on
 *          that thread and should return promptly. Handlers may send WebSocket messages or stop
 *          Run. Add or close listeners outside callbacks. Exceptions from handlers propagate
 *          after the affected connection is closed or the UDP listener is rearmed. Stop may
 *          also be called from another thread while the loop is alive.
 */
class EventLoop final {
public:

    using HttpHandler =
        std::function<HttpResponse(const HttpRequest&)>;             ///< HTTP response factory.
    using DnsHandler = std::function<DnsReply(const DnsQuestion&)>;  ///< DNS response factory.
    using WebSocketHandler =
        std::function<void(std::uintptr_t, WebSocketEvent, std::string_view)>;  ///< Session
                                                                                ///< callback.
    using WebSocketFilter = std::function<bool(const HttpRequest&)>;  ///< Optional upgrade check.

    /**
     * @brief Create the service loop without launching a thread.
     * @param maxConnections Maximum concurrent TCP sessions across all listeners.
     * @param idleTimeout Maximum idle duration of a TCP session. Zero disables expiration.
     * @throws std::bad_alloc If loop or backend storage cannot be allocated.
     */
    explicit EventLoop(
        std::size_t               maxConnections = 1024,
        std::chrono::milliseconds idleTimeout    = std::chrono::seconds(60));

    /**
     * @brief Release listeners and sessions without invoking handlers.
     */
    ~EventLoop();

    /**
     * @brief Start HTTP on the supplied address.
     * @param endpoint Numeric local IP and port.
     * @param handler Owned HTTP callback. Required.
     * @param websocket Optional handler for WebSocket upgrades on this port.
     * @param filter Optional upgrade check for path, origin or authorization.
     * @return Bound port and listener ID, or a start error.
     */
    [[nodiscard]] ListenResult ListenHttp(
        const Endpoint&         endpoint,
        const HttpHandler&      handler,
        const WebSocketHandler& websocket = {},
        const WebSocketFilter&  filter    = {});

    /**
     * @brief Start a WebSocket listener.
     * @param endpoint Numeric local IP and port.
     * @param handler Owned WebSocket callback. Payload views expire when the callback returns.
     * @param filter Optional upgrade check for path, origin or authorization.
     * @return Bound port and listener ID, or a start error.
     */
    [[nodiscard]] ListenResult ListenWebSocket(
        const Endpoint&         endpoint,
        const WebSocketHandler& handler,
        const WebSocketFilter&  filter = {});

    /**
     * @brief Start HTTPS, optionally with WSS upgrades on the same port.
     * @param endpoint Numeric local IP and port.
     * @param tls Local PEM certificate chain and private key.
     * @param handler HTTP callback.
     * @param websocket Optional encrypted WebSocket callback.
     * @param filter Optional WebSocket upgrade check.
     * @return Bound listener or a credential, transport, or bind error.
     */
    [[nodiscard]] ListenResult ListenHttps(
        const Endpoint&         endpoint,
        const TlsOptions&       tls,
        const HttpHandler&      handler,
        const WebSocketHandler& websocket = {},
        const WebSocketFilter&  filter    = {});

    /**
     * @brief Start a standalone encrypted WebSocket listener.
     * @param endpoint Numeric local IP and port.
     * @param tls Local PEM certificate chain and private key.
     * @param handler WebSocket callback.
     * @param filter Optional WebSocket upgrade check.
     * @return Bound listener or a credential, transport, or bind error.
     */
    [[nodiscard]] ListenResult ListenWss(
        const Endpoint&         endpoint,
        const TlsOptions&       tls,
        const WebSocketHandler& handler,
        const WebSocketFilter&  filter = {});

    /**
     * @brief Start DNS over both UDP and TCP on the same address and port.
     * @param endpoint Numeric local IP and port.
     * @param handler Owned callback for standard single-question DNS queries.
     * @return Bound port and listener ID, or a start error.
     */
    [[nodiscard]] ListenResult ListenDns(const Endpoint& endpoint, const DnsHandler& handler);

    /**
     * @brief Close a listener and its sessions. Explicit closure does not invoke callbacks.
     * @param listener Listener identity from a successful start.
     * @return True if the listener was removed. Call outside handlers.
     */
    bool Close(std::uintptr_t listener) noexcept;

    /**
     * @brief Queue an unfragmented text or binary WebSocket message.
     * @param connection Connection ID supplied to the WebSocket handler.
     * @param payload Borrowed bytes, copied into the send queue. Maximum 1 MiB.
     * @param binary Send binary bytes. Text requires well-formed UTF-8.
     * @return Error for a closed connection, invalid payload, or a full send queue.
     */
    [[nodiscard]] std::error_code
    SendWebSocket(std::uintptr_t connection, std::string_view payload, bool binary = false);

    /**
     * @brief Dispatch ready operations, waiting only for the first one.
     * @param timeout Maximum initial wait. Zero polls without waiting.
     * @return Empty on success or an event queue error.
     */
    [[nodiscard]] std::error_code Poll(
        std::chrono::milliseconds timeout = std::chrono::milliseconds::zero());

    /**
     * @brief Drive I/O until Stop, removal of the last listener, or an I/O loop error.
     * @return Empty on normal stop, or an event loop error.
     */
    [[nodiscard]] std::error_code Run();

    /**
     * @brief Ask an active Run to return after the current handler. May be called from another
     * thread.
     */
    void Stop() noexcept;

    /**
     * @brief Check whether this target has an initialized native socket backend.
     * @return True if listeners can be opened on this loop.
     */
    [[nodiscard]] bool IsSupported() const noexcept;

private:

    class Impl;
    std::unique_ptr<Impl> impl_;  ///< Owns transport and protocol state.
};

}  // namespace XOS::Service

#endif  // XOS_SERVICE_SERVICE_H
