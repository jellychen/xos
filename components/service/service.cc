/**
 * @file service.cc
 * @brief Implements the public single-threaded service API.
 */

#include "service.h"
#include "event-loop-impl.h"

namespace XOS::Service {

/**
 * @brief Create an event loop and configure its connection limits.
 * @param maxConnections Maximum retained TCP sessions.
 * @param idleTimeout Maximum idle duration before closing a session.
 */
EventLoop::EventLoop(std::size_t maxConnections, std::chrono::milliseconds idleTimeout)
    : impl_(std::make_unique<Impl>(maxConnections, idleTimeout)) {
}

/**
 * @brief Release the backend and all open sessions without running user code.
 */
EventLoop::~EventLoop() = default;

/**
 * @brief Start HTTP and optionally accept WebSocket upgrades on the same socket.
 * @param endpoint Local numeric IP and port.
 * @param handler HTTP callback.
 * @param websocket Optional WebSocket callback.
 * @param filter Optional WebSocket upgrade check.
 * @return Bound listener or start error.
 */
ListenResult EventLoop::ListenHttp(
    const Endpoint&         endpoint,
    const HttpHandler&      handler,
    const WebSocketHandler& websocket,
    const WebSocketFilter&  filter) {
    if (!handler || (filter && !websocket)) {
        return {0, 0, std::make_error_code(std::errc::invalid_argument)};
    }
    return impl_->Listen(endpoint, {handler, websocket, filter, {}, {}, 0});
}

/**
 * @brief Start a standalone WebSocket listener.
 * @param endpoint Local numeric IP and port.
 * @param handler WebSocket callback.
 * @param filter Optional WebSocket upgrade check.
 * @return Bound listener or start error.
 */
ListenResult EventLoop::ListenWebSocket(
    const Endpoint&         endpoint,
    const WebSocketHandler& handler,
    const WebSocketFilter&  filter) {
    if (!handler) {
        return {0, 0, std::make_error_code(std::errc::invalid_argument)};
    }
    return impl_->Listen(endpoint, {{}, handler, filter, {}, {}, 0});
}

/**
 * @brief Load credentials and start HTTPS and optional WSS.
 * @param endpoint Local numeric IP and port.
 * @param tls Certificate chain and private key.
 * @param handler HTTP callback.
 * @param websocket Optional WSS callback.
 * @param filter Optional upgrade check.
 * @return Bound listener or a setup error.
 */
ListenResult EventLoop::ListenHttps(
    const Endpoint&         endpoint,
    const TlsOptions&       tls,
    const HttpHandler&      handler,
    const WebSocketHandler& websocket,
    const WebSocketFilter&  filter) {
    if (!handler || (filter && !websocket)) {
        return {0, 0, std::make_error_code(std::errc::invalid_argument)};
    }
    return impl_->Listen(endpoint, {handler, websocket, filter, {}, {}, 0}, &tls);
}

/**
 * @brief Load credentials and start a dedicated WSS listener.
 * @param endpoint Local numeric IP and port.
 * @param tls Certificate chain and private key.
 * @param handler WebSocket callback.
 * @param filter Optional upgrade check.
 * @return Bound listener or a setup error.
 */
ListenResult EventLoop::ListenWss(
    const Endpoint&         endpoint,
    const TlsOptions&       tls,
    const WebSocketHandler& handler,
    const WebSocketFilter&  filter) {
    if (!handler) {
        return {0, 0, std::make_error_code(std::errc::invalid_argument)};
    }
    return impl_->Listen(endpoint, {{}, handler, filter, {}, {}, 0}, &tls);
}

/**
 * @brief Start a combined DNS UDP and TCP listener.
 * @param endpoint Local numeric IP and port.
 * @param handler DNS callback.
 * @return Bound listener or start error.
 */
ListenResult EventLoop::ListenDns(const Endpoint& endpoint, const DnsHandler& handler) {
    if (!handler) {
        return {0, 0, std::make_error_code(std::errc::invalid_argument)};
    }
    return impl_->Listen(endpoint, {{}, {}, {}, handler, {}, 0});
}

/**
 * @brief Close a registered listener and all its sessions.
 * @param listener Listener identity.
 * @return True if the listener was removed.
 */
bool EventLoop::Close(std::uintptr_t listener) noexcept {
    return impl_->Close(listener);
}

/**
 * @brief Queue a message for an upgraded connection.
 * @param connection WebSocket session identity.
 * @param payload Text or binary message bytes.
 * @param binary Whether to send a binary frame.
 * @return Empty on success or the queue or validation error.
 */
std::error_code
EventLoop::SendWebSocket(std::uintptr_t connection, std::string_view payload, bool binary) {
    return impl_->Send(connection, payload, binary);
}

/**
 * @brief Advance a bounded batch of service work.
 * @param timeout Initial wait duration.
 * @return Empty on success or a loop error.
 */
std::error_code EventLoop::Poll(std::chrono::milliseconds timeout) {
    return impl_->Poll(timeout);
}

/**
 * @brief Run the event loop until Stop or a listener or queue failure.
 * @return Empty on normal stop or a loop error.
 */
std::error_code EventLoop::Run() {
    return impl_->Run();
}

/**
 * @brief Request that the active Run returns.
 */
void EventLoop::Stop() noexcept {
    impl_->stop_.store(true, std::memory_order_relaxed);
}

/**
 * @brief Query availability of the native transport.
 * @return True if a backend was initialized.
 */
bool EventLoop::IsSupported() const noexcept {
    return impl_->backend_ != nullptr;
}

}  // namespace XOS::Service
