/**
 * @file endpoint.h
 * @brief Declares the C++20 direct QUIC peer endpoint.
 */

#ifndef XOS_NET_P2P_ENDPOINT_H
#define XOS_NET_P2P_ENDPOINT_H

#include "system-support.h"
#include "connection.h"
#include "endpoint-options.h"
#include "peer-address.h"
#include "stop-token.h"

#include <array>
#include <chrono>
#include <memory>
#include <optional>
#include <string_view>
#include <system_error>

namespace XOS::NetP2p {

namespace Detail {
class Listener;
}

/**
 * @brief Shares a UDP socket among incoming and outgoing peer connections.
 * @details Serialize I/O calls on an endpoint and its derived handles.
 * RequestStop can be called concurrently.
 * Use Poll in an event loop and perform application work between calls.
 * A moved-from endpoint may be destroyed or assigned.
 */
class Endpoint {
public:

    /**
     * @brief Represents the upstream-compatible Ed25519 seed format.
     */
    using SecretKey = std::array<std::uint8_t, 32>;

    /**
     * @brief Reports whether the build supplies a native UDP QUIC backend.
     * @return True when a native backend is compiled in. Bind checks runtime socket availability.
     */
    [[nodiscard]] static bool IsSupported() noexcept;

    /**
     * @brief Creates an endpoint and returns network or configuration errors as error codes.
     * @details This is the only creation API on exception-free toolchains.
     * @param error Cleared on success. Unsupported platforms report
     * std::errc::operation_not_supported.
     * @param options Local address and accepted protocols.
     * @return An owned endpoint, or an empty result on failure.
     */
    [[nodiscard]] static std::optional<Endpoint> Bind(
        std::error_code&       error,
        const EndpointOptions& options = {});

#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    /**
     * @brief Generates a new endpoint identity and binds a UDP socket.
     * @param options Local address and inbound protocol preferences.
     * @throws std::invalid_argument If the endpoint configuration is invalid.
     * @throws std::runtime_error If cryptographic initialization or binding fails.
     * @throws std::system_error With std::errc::operation_not_supported if QUIC is unavailable.
     */
    explicit Endpoint(const EndpointOptions& options = {});

    /**
     * @brief Restores a persistent Ed25519 identity and binds a UDP socket.
     * @param options Local address and inbound protocol preferences.
     * @param secretKey Borrowed Ed25519 seed. The caller manages its persistent storage.
     * @throws std::invalid_argument If the endpoint configuration is invalid.
     * @throws std::runtime_error If cryptographic initialization or binding fails.
     * @throws std::system_error With std::errc::operation_not_supported if QUIC is unavailable.
     */
    Endpoint(const EndpointOptions& options, const SecretKey& secretKey);
#endif

    /**
     * @brief Transfers ownership of the endpoint.
     * @param other Endpoint to move from.
     */
    Endpoint(Endpoint&& other) noexcept;

    /**
     * @brief Replaces the endpoint handle.
     * @param other Endpoint to move from.
     * @return This endpoint handle.
     */
    Endpoint& operator=(Endpoint&& other) noexcept;

    /**
     * @brief Releases the endpoint handle and its socket when no sessions retain it.
     */
    ~Endpoint();

    /**
     * @brief Returns the endpoint's public identity.
     * @return The raw Ed25519 public key.
     */
    [[nodiscard]] EndpointId Id() const noexcept;

    /**
     * @brief Returns the actual bound UDP port.
     * @return The local UDP port in host byte order.
     */
    [[nodiscard]] std::uint16_t LocalPort() const noexcept;

    /**
     * @brief Starts an outgoing QUIC handshake on the bound UDP socket.
     * @param peer Expected Ed25519 peer identity.
     * @param ip Numeric IP of the same family as the bound address.
     * @param port Nonzero destination UDP port.
     * @param protocol One ALPN value containing 1 to 255 bytes.
     * @return A pending connection. Call Handshake before opening streams.
     * @throws std::invalid_argument If the address or ALPN is invalid.
     * @throws std::runtime_error If connection setup fails immediately.
     */
    [[nodiscard]] Connection Connect(
        const EndpointId& peer,
        std::string_view  ip,
        std::uint16_t     port,
        std::string_view  protocol);

    /**
     * @brief Starts a nonblocking handshake with an explicit deadline.
     * @param peer Numeric UDP address and expected identity.
     * @param protocol One ALPN value containing 1 to 255 bytes.
     * @param timeout Maximum duration before Handshake reports std::errc::timed_out.
     * @return A pending connection to progress with Poll and Handshake.
     * @throws std::invalid_argument If the address, protocol or timeout is invalid.
     * @throws std::system_error If canceled or the handshake deadline expires.
     * @throws std::runtime_error If QUIC setup or authentication fails.
     */
    [[nodiscard]] Connection Connect(
        const PeerAddress&        peer,
        std::string_view          protocol,
        std::chrono::milliseconds timeout = std::chrono::seconds(5));

    /**
     * @brief Connects and authenticates a remote peer using a single address.
     * @param peer Numeric UDP address and expected identity.
     * @param protocol One ALPN value containing 1 to 255 bytes.
     * @param timeout Maximum wait in milliseconds.
     * @param stop Optional operation cancellation token.
     * @return An authenticated connection, or an empty result on timeout.
     * @throws std::invalid_argument If the address, protocol or timeout is invalid.
     * @throws std::system_error If canceled or a socket operation fails.
     * @throws std::runtime_error If QUIC setup or authentication fails.
     */
    [[nodiscard]] std::optional<Connection> ConnectFor(
        const PeerAddress&        peer,
        std::string_view          protocol,
        std::chrono::milliseconds timeout = std::chrono::seconds(5),
        StopToken                 stop    = {});

    /**
     * @brief Dequeues an incoming QUIC connection.
     * @return A connection to authenticate with Handshake, or an empty result.
     * @throws std::runtime_error If the listener cannot accept connections.
     */
    [[nodiscard]] std::optional<Connection> Accept();

    /**
     * @brief Connects and authenticates the peer within a bounded wait.
     * @param peer Expected Ed25519 peer identity.
     * @param ip Numeric peer IP matching the bound address family.
     * @param port Nonzero destination UDP port.
     * @param protocol One ALPN value containing 1 to 255 bytes.
     * @param timeout Maximum wait in milliseconds.
     * @param stop Optional cancellation token that another thread can signal.
     * @return An authenticated connection, or an empty result on timeout.
     * @throws std::invalid_argument If the address, ALPN or timeout is invalid.
     * @throws std::runtime_error If QUIC setup or authentication fails.
     * @throws std::system_error On cancellation or socket errors.
     */
    [[nodiscard]] std::optional<Connection> ConnectFor(
        const EndpointId&         peer,
        std::string_view          ip,
        std::uint16_t             port,
        std::string_view          protocol,
        std::chrono::milliseconds timeout,
        StopToken                 stop = {});

    /**
     * @brief Waits for and authenticates one incoming connection.
     * @param timeout Maximum combined accept and handshake wait in milliseconds.
     * @param stop Optional cancellation token that another thread can signal.
     * @return An authenticated connection, or an empty result on timeout.
     * @throws std::invalid_argument If timeout is negative.
     * @throws std::runtime_error If QUIC acceptance or authentication fails.
     * @throws std::system_error On cancellation or socket errors.
     */
    [[nodiscard]] std::optional<Connection> AcceptFor(
        std::chrono::milliseconds timeout = std::chrono::seconds(5),
        StopToken                 stop    = {});

    /**
     * @brief Requests permanent cancellation for this endpoint and its sessions.
     * @details May be called from another thread while this handle is alive and
     * is neither moved nor reassigned. Release handles on their event-loop thread
     * to reclaim their resources. Use Connection::Abort to send a best-effort close.
     */
    void RequestStop() const noexcept;

    /**
     * @brief Drives UDP I/O and transport timers with a bounded wait.
     * @param maxWait Maximum time spent waiting for socket activity, in milliseconds.
     * @throws std::invalid_argument If maxWait is negative.
     * @throws std::system_error If the endpoint is stopped or the socket wait fails.
     * @throws std::runtime_error On transport failure.
     */
    void Poll(std::chrono::milliseconds maxWait = std::chrono::milliseconds::zero());

private:

    /**
     * @brief Holds the socket, QUIC listener, and Ed25519 identity.
     */
    std::shared_ptr<Detail::Listener> state_;
};

}  // namespace XOS::NetP2p

#endif
