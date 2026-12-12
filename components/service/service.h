/**
 * @file service.h
 * @brief Provides a single-threaded event loop for native network servers.
 */

#ifndef XOS_SERVICE_SERVICE_H
#define XOS_SERVICE_SERVICE_H

#include "system-support.h"

#include <array>
#include <chrono>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace XOS::Service {

/**
 * @brief Requests an IPv4 or IPv6 listener, on loopback by default.
 */
struct Endpoint {
    /**
     * @brief Local port. Zero chooses a free port.
     */
    std::uint16_t port_ = 0;
    /**
     * @brief Borrowed numeric IP or localhost, read only during binding.
     * @details localhost binds IPv4 loopback without name resolution. IPv6 brackets are optional.
     */
    std::string_view address_ = "127.0.0.1";
};

/**
 * @brief Reports the result of starting a server.
 */
struct ListenResult {
    /**
     * @brief Listener identity, valid until closed.
     */
    std::uintptr_t id_ = 0;
    /**
     * @brief Bound port, including the resolved ephemeral port.
     */
    std::uint16_t port_ = 0;
    /**
     * @brief Bind or backend error on failure.
     */
    std::error_code error_;

    /**
     * @brief Opaque identity of the event loop that created the listener.
     */
    std::uintptr_t loop_id_ = 0;

    /**
     * @brief Check whether the listener started.
     * @return True on success.
     */
    explicit operator bool() const noexcept {
        return id_ != 0 && !error_;
    }
};

/**
 * @brief Reports the outcome of opening a group of listeners on the same event loop.
 */
struct ListenBatchResult {
    /**
     * @brief New listeners, in startup order. Empty after a rollback.
     */
    std::vector<ListenResult> listeners_;
    /**
     * @brief Zero-based index of the failed startup callback, if one failed.
     */
    std::optional<std::size_t> failed_index_{};
    /**
     * @brief Startup error from the failed callback, if any.
     */
    std::error_code error_{};

    /**
     * @brief Check whether the requested group was started.
     * @return True on success.
     */
    explicit operator bool() const noexcept {
        return !error_;
    }
};

/**
 * @brief An owned HTTP request with normalized header names.
 */
struct HttpRequest {
    /**
     * @brief Request method, such as GET or POST.
     */
    std::string method_;
    /**
     * @brief Request target, including any query string.
     */
    std::string target_;
    /**
     * @brief HTTP/1.0 or HTTP/1.1.
     */
    std::string version_;
    /**
     * @brief Lowercase names in wire order.
     */
    std::vector<std::pair<std::string, std::string>> headers_;
    /**
     * @brief Decoded request bytes, which can contain NUL.
     */
    std::string body_;

    /**
     * @brief Borrow the first value of a header.
     * @param name Lowercase ASCII header name.
     * @return Value valid for the lifetime of the request, or an empty view.
     */
    [[nodiscard]] std::string_view GetHeader(std::string_view name) const noexcept;
};

/**
 * @brief An owned response. Default initialization produces an empty 200 response.
 */
struct HttpResponse {
    /**
     * @brief Outgoing bytes, omitted on HEAD and bodyless status codes.
     */
    std::string body_;
    /**
     * @brief Final HTTP status code between 200 and 599.
     */
    unsigned status_ = 200;
    /**
     * @brief Extra response fields.
     */
    std::vector<std::pair<std::string, std::string>> headers_;

    /**
     * @brief Allow another HTTP/1.1 request or a WebSocket upgrade on this connection.
     * @details A client request for Connection: close still closes the stream.
     */
    bool keep_alive_ = false;

    /**
     * @brief Construct a UTF-8 plain-text response.
     * @param text Borrowed response text, copied into the response.
     * @param status HTTP status code, defaulting to 200.
     * @return Owned response with a plain-text content type.
     */
    [[nodiscard]] static HttpResponse Text(std::string_view text, unsigned status = 200);
};

/**
 * @brief Identifies a WebSocket callback and the meaning of its payload.
 */
enum class WebSocketEvent {
    /**
     * @brief The payload is the original HTTP request target.
     */
    OPEN,
    /**
     * @brief The payload is one complete valid UTF-8 message.
     */
    TEXT,
    /**
     * @brief The payload is one complete binary message.
     */
    BINARY,
    /**
     * @brief The connection has ended. The payload is empty.
     */
    CLOSE,
};

/**
 * @brief A DNS question in presentation form with an absolute, lowercase name.
 */
struct DnsQuestion {
    /**
     * @brief Absolute name with a trailing dot and decimal escapes as needed.
     */
    std::string name_;
    /**
     * @brief Wire query type, such as 1 for A or 28 for AAAA.
     */
    std::uint16_t type_;
    /**
     * @brief Wire query class, normally 1 for IN.
     */
    std::uint16_t class_;
};

/**
 * @brief An answer with the queried owner name and class.
 */
struct DnsAnswer {
    /**
     * @brief Wire record type, such as 1 for A.
     */
    std::uint16_t type_;
    /**
     * @brief Time to live in seconds.
     */
    std::uint32_t ttl_;
    /**
     * @brief Wire RDATA. Names in RDATA must be uncompressed.
     */
    std::string data_;
};

/**
 * @brief An owned DNS response with optional answer records.
 */
struct DnsReply {
    /**
     * @brief Records belonging to the queried name.
     */
    std::vector<DnsAnswer> answers_;
    /**
     * @brief DNS RCODE between 0 and 15. Use 3 for NXDOMAIN.
     */
    std::uint8_t code_ = 0;
    /**
     * @brief Sets AA when the handler serves authoritative data.
     */
    bool authoritative_ = true;

    /**
     * @brief Append an A record.
     * @param address Four IPv4 address octets in presentation order.
     * @param ttl Time to live in seconds.
     */
    void AddA(const std::array<std::uint8_t, 4>& address, std::uint32_t ttl = 60);

    /**
     * @brief Append an AAAA record.
     * @param address Sixteen IPv6 address octets in network order.
     * @param ttl Time to live in seconds.
     */
    void AddAaaa(const std::array<std::uint8_t, 16>& address, std::uint32_t ttl = 60);
};

/**
 * @brief Specifies server credentials for TLS or SSH.
 */
struct TlsOptions {
    /**
     * @brief Read a local PKCS#12 bundle (or SSH PEM key) synchronously during listener setup.
     */
    std::filesystem::path identity_{};
    /**
     * @brief Borrowed bundle password, read only when starting the listener.
     */
    std::string_view password_{};

    /**
     * @brief Optional SHA-1 thumbprint of an identity already in the Windows Current User MY store.
     */
    std::string_view windows_thumbprint_{};

    /**
     * @brief Borrowed PKCS#12 or SSH PEM bytes, consumed during listener setup without opening a file.
     * @details Leave identity_ and windows_thumbprint_ empty when supplying these bytes.
     */
    std::string_view identity_bytes_{};
};

/**
 * @brief Keeps the transport envelope separate from the message contents.
 */
struct MailMessage {
    /**
     * @brief Envelope sender, empty for a delivery notification.
     */
    std::string sender_;

    /**
     * @brief Envelope recipients accepted for this delivery.
     */
    std::vector<std::string> recipients_;

    /**
     * @brief Complete RFC 5322 message bytes with CRLF and SMTP dot-stuffing removed.
     */
    std::string data_;
};

/**
 * @brief One message in an application's mailbox snapshot.
 */
struct MailboxEntry {
    /**
     * @brief Stable nonzero message UID. Snapshots must sort by strictly increasing UID.
     */
    std::uint32_t uid_;

    /**
     * @brief Complete RFC 5322 message, including CRLF line endings.
     */
    std::string data_;
};

/**
 * @brief An SSH command response returned by the application on the event loop thread.
 */
struct SshResult {
    /**
     * @brief Standard output bytes.
     */
    std::string output_;

    /**
     * @brief Process-style exit status reported to the SSH client.
     */
    std::uint32_t status_ = 0;
};

/**
 * @brief Identifies an individual listener, including TLS variants.
 */
enum class Protocol {
    HTTP,       ///< HTTP over TCP.
    HTTPS,      ///< HTTP over TLS.
    WEBSOCKET,  ///< WebSocket over TCP.
    WSS,        ///< WebSocket over TLS.
    DNS,        ///< DNS over UDP and TCP.
    NTP,        ///< NTP over UDP.
    MQTT,       ///< MQTT over TCP.
    SMTP,       ///< SMTP over TCP.
    SMTPS,      ///< SMTP over TLS.
    IMAP,       ///< IMAP over TCP.
    IMAPS,      ///< IMAP over TLS.
    POP3,       ///< POP3 over TCP.
    POP3S,      ///< POP3 over TLS.
    SSH,        ///< SSH command service.
    SFTP,       ///< SFTP over SSH.
};

/**
 * @brief Check one protocol without opening a socket or creating an event loop.
 * @param protocol Requested listener, including any transport security requirement.
 * @return True when the build and system provide this protocol.
 */
[[nodiscard]] bool SupportsProtocol(Protocol protocol) noexcept;

/**
 * @brief Dispatches application handlers and native socket operations on one caller-owned thread.
 * @details Construct, operate, and destroy the loop on the same thread. Handlers execute on
 *          that thread and should return promptly. Handlers may send WebSocket messages or stop
 *          Run. Add or close listeners outside callbacks. Failed callbacks are reported through
 *          the optional error handler. Stop may also be called from another thread while the
 *          loop is alive.
 */
class EventLoop final {
public:

    using HttpHandler =
        /**
         * @brief HTTP response factory.
         */
        std::function<HttpResponse(const HttpRequest&)>;
    /**
     * @brief DNS response factory.
     */
    using DnsHandler = std::function<DnsReply(const DnsQuestion&)>;
    using WebSocketHandler =
        /**
         * @brief Session
         */
        std::function<void(std::uintptr_t, WebSocketEvent, std::string_view)>;
    /**
     * @brief callback.
     */

    /**
     * @brief Optional upgrade check.
     */
    using WebSocketFilter = std::function<bool(const HttpRequest&)>;

    /**
     * @brief Accept or reject a complete SMTP delivery.
     */
    using MailHandler = std::function<bool(const MailMessage&)>;

    /**
     * @brief Check one SMTP envelope recipient before accepting its message data.
     */
    using RecipientFilter = std::function<bool(std::string_view)>;

    /**
     * @brief Authenticate a mailbox login and return the immutable INBOX snapshot.
     * @details Return null to reject the login. Credentials are borrowed during the callback.
     */
    using MailboxHandler = std::function<
        std::shared_ptr<const std::vector<MailboxEntry>>(std::string_view, std::string_view)>;

    /**
     * @brief Authenticate an MQTT CONNECT username and password. Empty credentials are possible.
     */
    using MqttAuthenticator = std::function<bool(std::string_view, std::string_view)>;

    /**
     * @brief Authenticate a user and password received through a verified SSH transport.
     */
    using SshAuthenticator = std::function<bool(std::string_view, std::string_view)>;

    /**
     * @brief Execute an application command for the authenticated user.
     */
    using SshCommand = std::function<SshResult(std::string_view, std::string_view)>;

    /**
     * @brief Maps absolute virtual paths to immutable file bytes for read-only SFTP.
     */
    using SftpFiles = std::unordered_map<std::string, std::string>;

    /**
     * @brief Reports a runtime error for a listener or connection on the loop thread.
     */
    using ErrorHandler = std::function<void(std::uintptr_t, std::error_code)>;

    /**
     * @brief Starts exactly one new listener on this loop and returns its result.
     */
    using ListenerStarter = std::function<ListenResult()>;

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
     * @brief Open several listeners or roll back the listeners opened by this call.
     * @param starters Callbacks invoked in order. Each calls one Listen method on this loop.
     * @return Opened listeners, or the first startup error and its index.
     * @details A starter must return its own successful Listen result. Close, Run, Poll and nested
     * ListenAll calls are rejected during setup. Exceptions propagate after rollback.
     */
    [[nodiscard]] ListenBatchResult ListenAll(std::initializer_list<ListenerStarter> starters);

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
     * @param tls Local PKCS#12 server identity.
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
     * @param tls Local PKCS#12 server identity.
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
     * @brief Listen for SMTP deliveries. Accepted messages are handed to the application.
     * @param endpoint Numeric local IP and port.
     * @param handler Local delivery callback.
     * @param filter Optional envelope recipient check.
     * @return Bound listener or a start error.
     */
    [[nodiscard]] ListenResult ListenSmtp(
        const Endpoint&        endpoint,
        const MailHandler&     handler,
        const RecipientFilter& filter = {});

    /**
     * @brief Listen for SMTP deliveries over implicit TLS.
     * @param endpoint Numeric local IP and port.
     * @param tls Server credentials.
     * @param handler Local delivery callback.
     * @param filter Optional envelope recipient check.
     * @return Bound listener or a credential or start error.
     */
    [[nodiscard]] ListenResult ListenSmtps(
        const Endpoint&        endpoint,
        const TlsOptions&      tls,
        const MailHandler&     handler,
        const RecipientFilter& filter = {});

    /**
     * @brief Answer basic NTPv3 and NTPv4 UDP requests using the host clock.
     * @param endpoint Numeric local IP and UDP port.
     * @return Bound listener or a start error.
     */
    [[nodiscard]] ListenResult ListenNtp(const Endpoint& endpoint);

    /**
     * @brief Listen for MQTT 3.1.1 clean-session publish and subscribe clients.
     * @param endpoint Numeric local IP and port.
     * @param auth Optional username/password authentication callback.
     * @return Bound listener or a start error.
     */
    [[nodiscard]] ListenResult ListenMqtt(
        const Endpoint&          endpoint,
        const MqttAuthenticator& auth = {});

    /**
     * @brief Publish a read-only POP3 INBOX through an application authentication callback.
     * @param endpoint Numeric local IP and port.
     * @param handler Mailbox login response.
     * @return Bound listener or a start error.
     */
    [[nodiscard]] ListenResult ListenPop3(const Endpoint& endpoint, const MailboxHandler& handler);

    /**
     * @brief Publish a read-only POP3 INBOX over implicit TLS.
     * @param endpoint Numeric local IP and port.
     * @param tls Server identity.
     * @param handler Mailbox login response.
     * @return Bound listener or a start error.
     */
    [[nodiscard]] ListenResult
    ListenPop3s(const Endpoint& endpoint, const TlsOptions& tls, const MailboxHandler& handler);

    /**
     * @brief Publish a read-only IMAP INBOX through an application authentication callback.
     * @param endpoint Numeric local IP and port.
     * @param handler Mailbox login response.
     * @return Bound listener or a start error.
     */
    [[nodiscard]] ListenResult ListenImap(const Endpoint& endpoint, const MailboxHandler& handler);

    /**
     * @brief Publish a read-only IMAP INBOX over implicit TLS.
     * @param endpoint Numeric local IP and port.
     * @param tls Server identity.
     * @param handler Mailbox login response.
     * @return Bound listener or a start error.
     */
    [[nodiscard]] ListenResult
    ListenImaps(const Endpoint& endpoint, const TlsOptions& tls, const MailboxHandler& handler);

    /**
     * @brief Accept authenticated SSH exec requests on platforms with a native provider.
     * @param endpoint Numeric local IP and port.
     * @param identity PKCS#12 bundle or unencrypted SEC1 P-256 PEM host key.
     * @param auth Required login callback.
     * @param command Required application command callback.
     * @return Bound listener or a configuration or bind error.
     */
    [[nodiscard]] ListenResult ListenSsh(
        const Endpoint&         endpoint,
        const TlsOptions&       identity,
        const SshAuthenticator& auth,
        const SshCommand&       command);

    /**
     * @brief Expose a read-only virtual file snapshot using the SFTP v3 subsystem.
     * @param endpoint Numeric local IP and port.
     * @param identity PKCS#12 bundle or unencrypted SEC1 P-256 PEM host key.
     * @param auth Required login callback.
     * @param files Application files, copied when the listener starts.
     * @return Bound listener or a configuration or bind error.
     */
    [[nodiscard]] ListenResult ListenSftp(
        const Endpoint&         endpoint,
        const TlsOptions&       identity,
        const SshAuthenticator& auth,
        const SftpFiles&        files);

    /**
     * @brief Close a listener and its sessions. Explicit closure does not invoke callbacks.
     * @param listener Listener identity from a successful start.
     * @return True if the listener was removed. Call outside handlers.
     */
    bool Close(std::uintptr_t listener) noexcept;

    /**
     * @brief Close a listener using the result returned by its Listen call.
     * @param listener Result from starting a listener on this loop.
     * @return True if this loop owns the listener and removed it.
     */
    bool Close(const ListenResult& listener) noexcept;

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
     * @brief Install an optional observer for recovered runtime errors.
     * @param handler Error callback, or an empty callback to remove it.
     * @return Empty on success or device_or_resource_busy when called inside a handler.
     */
    [[nodiscard]] std::error_code SetErrorHandler(const ErrorHandler& handler);

    /**
     * @brief Wake a waiting Poll and ask Run to return after the current handler.
     * @details May be called from another thread while the event loop is alive.
     */
    void Stop() noexcept;

    /**
     * @brief Check whether this target has an initialized native socket backend.
     * @return True if listeners can be opened on this loop.
     */
    [[nodiscard]] bool IsSupported() const noexcept;

    /**
     * @brief Check availability without binding a port or loading credentials.
     * @param protocol Requested listener.
     * @return True if its protocol and required native backends are available.
     */
    [[nodiscard]] bool Supports(Protocol protocol) const noexcept;

private:

    class Impl;
    /**
     * @brief Owns transport and protocol state.
     */
    std::unique_ptr<Impl> impl_;
};

/**
 * @brief Start any one protocol and run it on the calling thread until the loop stops.
 * @tparam Starter Callable that invokes one Listen method.
 * @param start Receives the foreground event loop and returns its new listener.
 * @return The startup error or the final event-loop result.
 */
template <class Starter>
    requires std::invocable<Starter&, EventLoop&> &&
             std::same_as<std::invoke_result_t<Starter&, EventLoop&>, ListenResult>
[[nodiscard]] std::error_code Serve(Starter&& start) {
    EventLoop loop;
    const auto batch = loop.ListenAll({[&] { return std::invoke(start, loop); }});
    return batch ? loop.Run() : batch.error_;
}

/**
 * @brief Start one HTTP listener and run it in the caller's foreground thread.
 * @param endpoint Requested local address and port.
 * @param handler HTTP request callback.
 * @return The listener startup error or the final event-loop result.
 */
[[nodiscard]] inline std::error_code ServeHttp(
    const Endpoint&               endpoint,
    const EventLoop::HttpHandler& handler) {
    return Serve([&](EventLoop& loop) { return loop.ListenHttp(endpoint, handler); });
}

}  // namespace XOS::Service

#endif  // XOS_SERVICE_SERVICE_H
