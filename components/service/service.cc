/**
 * @file service.cc
 * @brief Implements the public single-threaded service API.
 */

#include "service.h"
#include "detail/event-loop-impl.h"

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
    if (!XOS_SERVICE_HTTP || (websocket && !XOS_SERVICE_WEBSOCKET)) {
        return {0, 0, std::make_error_code(std::errc::operation_not_supported)};
    }
    if (!handler || (filter && !websocket)) {
        return {0, 0, std::make_error_code(std::errc::invalid_argument)};
    }
    Detail::Listener listener{};
    listener.http_      = handler;
    listener.websocket_ = websocket;
    listener.filter_    = filter;
    return impl_->Listen(endpoint, std::move(listener));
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
    if (!XOS_SERVICE_WEBSOCKET) {
        return {0, 0, std::make_error_code(std::errc::operation_not_supported)};
    }
    if (!handler) {
        return {0, 0, std::make_error_code(std::errc::invalid_argument)};
    }
    Detail::Listener listener{};
    listener.websocket_ = handler;
    listener.filter_    = filter;
    return impl_->Listen(endpoint, std::move(listener));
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
    if (!XOS_SERVICE_HTTP || (websocket && !XOS_SERVICE_WEBSOCKET)) {
        return {0, 0, std::make_error_code(std::errc::operation_not_supported)};
    }
    if (!handler || (filter && !websocket)) {
        return {0, 0, std::make_error_code(std::errc::invalid_argument)};
    }
    Detail::Listener listener{};
    listener.http_      = handler;
    listener.websocket_ = websocket;
    listener.filter_    = filter;
    return impl_->Listen(endpoint, std::move(listener), &tls);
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
    if (!XOS_SERVICE_WEBSOCKET) {
        return {0, 0, std::make_error_code(std::errc::operation_not_supported)};
    }
    if (!handler) {
        return {0, 0, std::make_error_code(std::errc::invalid_argument)};
    }
    Detail::Listener listener{};
    listener.websocket_ = handler;
    listener.filter_    = filter;
    return impl_->Listen(endpoint, std::move(listener), &tls);
}

/**
 * @brief Start a combined DNS UDP and TCP listener.
 * @param endpoint Local numeric IP and port.
 * @param handler DNS callback.
 * @return Bound listener or start error.
 */
ListenResult EventLoop::ListenDns(const Endpoint& endpoint, const DnsHandler& handler) {
    if (!XOS_SERVICE_DNS) {
        return {0, 0, std::make_error_code(std::errc::operation_not_supported)};
    }
    if (!handler) {
        return {0, 0, std::make_error_code(std::errc::invalid_argument)};
    }
    Detail::Listener listener{};
    listener.dns_ = handler;
    return impl_->Listen(endpoint, std::move(listener));
}

/**
 * @brief Register an SMTP delivery listener.
 * @param endpoint Local bind address and port.
 * @param handler Completed message handler.
 * @param filter Optional envelope recipient policy.
 * @return Bound listener or a start error.
 */
ListenResult EventLoop::ListenSmtp(
    const Endpoint&        endpoint,
    const MailHandler&     handler,
    const RecipientFilter& filter) {
#if XOS_SERVICE_SMTP
    if (!handler) {
        return {0, 0, std::make_error_code(std::errc::invalid_argument)};
    }
    Detail::Listener listener{};
    listener.mail_       = handler;
    listener.recipients_ = filter;
    return impl_->Listen(endpoint, std::move(listener));
#else
    static_cast<void>(endpoint);
    static_cast<void>(handler);
    static_cast<void>(filter);
    return {0, 0, std::make_error_code(std::errc::operation_not_supported)};
#endif
}

/**
 * @brief Register an implicit TLS SMTP listener.
 * @param endpoint Local bind address and port.
 * @param tls Server credentials.
 * @param handler Completed message handler.
 * @param filter Optional envelope recipient policy.
 * @return Bound listener or a start error.
 */
ListenResult EventLoop::ListenSmtps(
    const Endpoint&        endpoint,
    const TlsOptions&      tls,
    const MailHandler&     handler,
    const RecipientFilter& filter) {
#if XOS_SERVICE_SMTP
    if (!handler) {
        return {0, 0, std::make_error_code(std::errc::invalid_argument)};
    }
    Detail::Listener listener{};
    listener.mail_       = handler;
    listener.recipients_ = filter;
    return impl_->Listen(endpoint, std::move(listener), &tls);
#else
    static_cast<void>(endpoint);
    static_cast<void>(tls);
    static_cast<void>(handler);
    static_cast<void>(filter);
    return {0, 0, std::make_error_code(std::errc::operation_not_supported)};
#endif
}

/**
 * @brief Register an NTP UDP listener.
 * @param endpoint Local bind address and UDP port.
 * @return Bound listener or a start error.
 */
ListenResult EventLoop::ListenNtp(const Endpoint& endpoint) {
#if XOS_SERVICE_NTP
    Detail::Listener listener{};
    listener.ntp_ = std::chrono::system_clock::now();
    return impl_->Listen(endpoint, std::move(listener));
#else
    static_cast<void>(endpoint);
    return {0, 0, std::make_error_code(std::errc::operation_not_supported)};
#endif
}

/**
 * @brief Register an MQTT clean-session broker.
 * @param endpoint Local bind address and port.
 * @param auth Optional application authentication.
 * @return Bound listener or a start error.
 */
ListenResult EventLoop::ListenMqtt(const Endpoint& endpoint, const MqttAuthenticator& auth) {
    if constexpr (!XOS_SERVICE_MQTT) {
        return {0, 0, std::make_error_code(std::errc::operation_not_supported)};
    }
    Detail::Listener listener{};
    listener.mqtt_      = true;
    listener.mqtt_auth_ = auth;
    return impl_->Listen(endpoint, std::move(listener));
}

/**
 * @brief Register a read-only Pop3 mailbox listener.
 * @param endpoint Local bind address and port.
 * @param handler Application mailbox authentication.
 * @return Bound listener or a start error.
 */
ListenResult EventLoop::ListenPop3(const Endpoint& endpoint, const MailboxHandler& handler) {
    if constexpr (!XOS_SERVICE_POP3) {
        return {0, 0, std::make_error_code(std::errc::operation_not_supported)};
    }
    if (!handler) {
        return {0, 0, std::make_error_code(std::errc::invalid_argument)};
    }
    Detail::Listener listener{};
    listener.mailbox_ = handler;
    return impl_->Listen(endpoint, std::move(listener));
}

/**
 * @brief Register a read-only Pop3s mailbox listener.
 * @param endpoint Local bind address and port.
 * @param tls Native server identity.
 * @param handler Application mailbox authentication.
 * @return Bound listener or a start error.
 */
ListenResult EventLoop::ListenPop3s(
    const Endpoint&       endpoint,
    const TlsOptions&     tls,
    const MailboxHandler& handler) {
    if constexpr (!XOS_SERVICE_POP3) {
        return {0, 0, std::make_error_code(std::errc::operation_not_supported)};
    }
    if (!handler) {
        return {0, 0, std::make_error_code(std::errc::invalid_argument)};
    }
    Detail::Listener listener{};
    listener.mailbox_ = handler;
    return impl_->Listen(endpoint, std::move(listener), &tls);
}

/**
 * @brief Register a read-only Imap mailbox listener.
 * @param endpoint Local bind address and port.
 * @param handler Application mailbox authentication.
 * @return Bound listener or a start error.
 */
ListenResult EventLoop::ListenImap(const Endpoint& endpoint, const MailboxHandler& handler) {
    if constexpr (!XOS_SERVICE_IMAP) {
        return {0, 0, std::make_error_code(std::errc::operation_not_supported)};
    }
    if (!handler) {
        return {0, 0, std::make_error_code(std::errc::invalid_argument)};
    }
    Detail::Listener listener{};
    listener.mailbox_ = handler;
    listener.imap_    = true;
    return impl_->Listen(endpoint, std::move(listener));
}

/**
 * @brief Register a read-only Imaps mailbox listener.
 * @param endpoint Local bind address and port.
 * @param tls Native server identity.
 * @param handler Application mailbox authentication.
 * @return Bound listener or a start error.
 */
ListenResult EventLoop::ListenImaps(
    const Endpoint&       endpoint,
    const TlsOptions&     tls,
    const MailboxHandler& handler) {
    if constexpr (!XOS_SERVICE_IMAP) {
        return {0, 0, std::make_error_code(std::errc::operation_not_supported)};
    }
    if (!handler) {
        return {0, 0, std::make_error_code(std::errc::invalid_argument)};
    }
    Detail::Listener listener{};
    listener.mailbox_ = handler;
    listener.imap_    = true;
    return impl_->Listen(endpoint, std::move(listener), &tls);
}

/**
 * @brief Start an SSH listener for application-managed exec requests.
 * @param endpoint Local bind address.
 * @param identity Persistent ECDSA P-256 host identity.
 * @param auth Caller-provided authentication callback.
 * @param command Caller-provided exec callback.
 * @return Bound listener or a setup error.
 */
ListenResult EventLoop::ListenSsh(
    const Endpoint&         endpoint,
    const TlsOptions&       identity,
    const SshAuthenticator& auth,
    const SshCommand&       command) {
#if XOS_SERVICE_NATIVE_SSH && XOS_SERVICE_SSH
    if (!auth || !command) {
        return {0, 0, std::make_error_code(std::errc::invalid_argument)};
    }
    std::error_code  error;
    Detail::Listener listener{};
    listener.ssh_ = Detail::MakeSsh(identity, auth, command, nullptr, error);
    if (!listener.ssh_ || error) {
        return {0, 0, error ? error : std::make_error_code(std::errc::protocol_error)};
    }
    return impl_->Listen(endpoint, std::move(listener));
#else
    static_cast<void>(endpoint);
    static_cast<void>(identity);
    static_cast<void>(auth);
    static_cast<void>(command);
    return {0, 0, std::make_error_code(std::errc::operation_not_supported)};
#endif
}

/**
 * @brief Start an SSH listener serving the SFTP subsystem.
 * @param endpoint Local bind address.
 * @param identity Persistent ECDSA P-256 host identity.
 * @param auth Caller-provided authentication callback.
 * @param files Virtual read-only filesystem snapshot.
 * @return Bound listener or a setup error.
 */
ListenResult EventLoop::ListenSftp(
    const Endpoint&         endpoint,
    const TlsOptions&       identity,
    const SshAuthenticator& auth,
    const SftpFiles&        files) {
#if XOS_SERVICE_NATIVE_SSH && XOS_SERVICE_SFTP
    if (!auth) {
        return {0, 0, std::make_error_code(std::errc::invalid_argument)};
    }
    std::error_code  error;
    Detail::Listener listener{};
    listener.ssh_ = Detail::MakeSsh(identity, auth, {}, &files, error);
    if (!listener.ssh_ || error) {
        return {0, 0, error ? error : std::make_error_code(std::errc::protocol_error)};
    }
    return impl_->Listen(endpoint, std::move(listener));
#else
    static_cast<void>(endpoint);
    static_cast<void>(identity);
    static_cast<void>(auth);
    static_cast<void>(files);
    return {0, 0, std::make_error_code(std::errc::operation_not_supported)};
#endif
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
 * @brief Set the application's runtime error observer.
 * @param handler Optional callback.
 * @return Empty on success or device_or_resource_busy during dispatch.
 */
std::error_code EventLoop::SetErrorHandler(const ErrorHandler& handler) {
    return impl_->SetErrorHandler(handler);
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

/**
 * @brief Query protocol availability without opening a listening socket.
 * @param protocol Requested protocol, including any security requirement.
 * @return True when compiled in and backed by the native facilities in this process.
 */
bool EventLoop::Supports(Protocol protocol) const noexcept {
    if (!IsSupported()) {
        return false;
    }

    bool nativeSecurity = true;
#if defined(__APPLE__)
    if (__builtin_available(macOS 15, iOS 18, tvOS 18, watchOS 11, visionOS 2, *)) {
        nativeSecurity = true;
    } else {
        nativeSecurity = false;
    }
#endif
    const bool tls = nativeSecurity && XOS_SERVICE_NATIVE_TLS;
    const bool ssh = nativeSecurity && XOS_SERVICE_NATIVE_SSH;

    switch (protocol) {
    case Protocol::HTTP:      return XOS_SERVICE_HTTP;
    case Protocol::HTTPS:     return XOS_SERVICE_HTTP && tls;
    case Protocol::WEBSOCKET: return XOS_SERVICE_WEBSOCKET;
    case Protocol::WSS:       return XOS_SERVICE_WEBSOCKET && tls;
    case Protocol::DNS:       return XOS_SERVICE_DNS;
    case Protocol::NTP:       return XOS_SERVICE_NTP;
    case Protocol::MQTT:      return XOS_SERVICE_MQTT;
    case Protocol::SMTP:      return XOS_SERVICE_SMTP;
    case Protocol::SMTPS:     return XOS_SERVICE_SMTP && tls;
    case Protocol::IMAP:      return XOS_SERVICE_IMAP;
    case Protocol::IMAPS:     return XOS_SERVICE_IMAP && tls;
    case Protocol::POP3:      return XOS_SERVICE_POP3;
    case Protocol::POP3S:     return XOS_SERVICE_POP3 && tls;
    case Protocol::SSH:       return XOS_SERVICE_SSH && ssh;
    case Protocol::SFTP:      return XOS_SERVICE_SFTP && ssh;
    }
    return false;
}

}  // namespace XOS::Service
