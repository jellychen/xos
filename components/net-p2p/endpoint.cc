/**
 * @file endpoint.cc
 * @brief Implements the peer endpoint's bind, connect, and event processing operations.
 */

#include "backend-config.h"

#if defined(XOS_NET_P2P_HAS_QUIC)

#include "endpoint.h"

#include "listener.h"
#include "session.h"

#include <stdexcept>
#include <utility>

#include <openssl/err.h>

namespace XOS::NetP2p {

/**
 * @brief Generates an Ed25519 identity and binds the UDP socket.
 * @param options Address and protocol settings.
 * @throws std::invalid_argument If the endpoint configuration is invalid.
 * @throws std::runtime_error If initialization fails.
 */
Endpoint::Endpoint(const EndpointOptions& options) {
    ERR_clear_error();
    Detail::KeyHandle key(EVP_PKEY_Q_keygen(nullptr, nullptr, "ED25519"));
    if (!key) {
        Detail::ThrowQuicError("Generate Ed25519 identity");
    }
    state_ = std::make_shared<Detail::Listener>(options, std::move(key));
}

/**
 * @brief Imports an Ed25519 identity and binds the UDP socket.
 * @param options Address and protocol settings.
 * @param secretKey Read-only Ed25519 seed.
 * @throws std::invalid_argument If the endpoint configuration is invalid.
 * @throws std::runtime_error If initialization fails.
 */
Endpoint::Endpoint(const EndpointOptions& options, const SecretKey& secretKey) {
    ERR_clear_error();
    Detail::KeyHandle key(EVP_PKEY_new_raw_private_key_ex(
        nullptr, "ED25519", nullptr, secretKey.data(), secretKey.size()));
    if (!key) {
        Detail::ThrowQuicError("Import Ed25519 identity");
    }
    state_ = std::make_shared<Detail::Listener>(options, std::move(key));
}

/**
 * @brief Transfers the endpoint state.
 * @param other Endpoint to move from.
 */
Endpoint::Endpoint(Endpoint&& other) noexcept = default;

/**
 * @brief Releases the current state and takes another endpoint's state.
 * @param other Endpoint to move from.
 * @return This endpoint.
 */
Endpoint& Endpoint::operator=(Endpoint&& other) noexcept = default;

/**
 * @brief Releases this handle's reference to the listener.
 */
Endpoint::~Endpoint() = default;

/**
 * @brief Gets the public key from the local identity.
 * @return The endpoint ID.
 */
EndpointId Endpoint::Id() const noexcept {
    return state_->id_;
}

/**
 * @brief Gets the port assigned to the socket.
 * @return The local UDP port in host byte order.
 */
std::uint16_t Endpoint::LocalPort() const noexcept {
    return state_->port_;
}

/**
 * @brief Creates and starts a connection with a pinned remote identity.
 * @param peer Expected Ed25519 public key.
 * @param ip Numeric address of the remote endpoint.
 * @param port Nonzero destination UDP port.
 * @param protocol Application protocol for this connection.
 * @return The connection to progress using Handshake.
 * @throws std::invalid_argument If the destination or ALPN is invalid.
 * @throws std::runtime_error If the connection cannot start.
 */
Connection Endpoint::Connect(
    const EndpointId& peer,
    std::string_view  ip,
    std::uint16_t     port,
    std::string_view  protocol) {
    Detail::CheckStopped(*state_);
    ERR_clear_error();
    const auto address = Detail::MakeAddress(ip, port);
    if (port == 0 || BIO_ADDR_family(address.get()) != state_->family_) {
        throw std::invalid_argument(
            "Peer address must match the endpoint IP family and use a nonzero port");
    }

    // Advertise only the requested protocol and pin the identity without sending SNI.
    std::vector<unsigned char> protocols;
    Detail::AppendProtocol(protocol, protocols);
    Detail::KeyHandle  expected(EVP_PKEY_new_raw_public_key_ex(
        nullptr, "ED25519", nullptr, peer.bytes_.data(), peer.bytes_.size()));
    Detail::QuicHandle handle(SSL_new_from_listener(state_->handle_.get(), 0));
    if (!expected || !handle || SSL_set1_initial_peer_addr(handle.get(), address.get()) != 1 ||
        SSL_set_alpn_protos(
            handle.get(), protocols.data(), static_cast<unsigned int>(protocols.size())) != 0 ||
        SSL_set_default_stream_mode(handle.get(), SSL_DEFAULT_STREAM_MODE_NONE) != 1 ||
        SSL_set_blocking_mode(handle.get(), 0) != 1) {
        Detail::ThrowQuicError("Configure outgoing QUIC connection");
    }
    // OpenSSL stores expected raw keys as DANE trust records. Clear the synthetic
    // SNI added by DANE, since the public key itself is the peer reference.
    if (SSL_dane_enable(handle.get(), "iroh.invalid") != 1 ||
        SSL_set_tlsext_host_name(handle.get(), nullptr) != 1 ||
        SSL_add_expected_rpk(handle.get(), expected.get()) != 1) {
        Detail::ThrowQuicError("Pin outgoing QUIC peer key");
    }
    Connection connection(std::make_shared<Detail::Session>(state_, std::move(handle), peer));
    static_cast<void>(connection.Handshake());
    return connection;
}

/**
 * @brief Sets a deadline for the address-based nonblocking handshake.
 * @param peer UDP destination and expected public key.
 * @param protocol Requested ALPN.
 * @param timeout Maximum handshake duration in milliseconds.
 * @return A connection to progress through Handshake.
 * @throws std::invalid_argument If the address, protocol or timeout is invalid.
 * @throws std::system_error If canceled.
 * @throws std::runtime_error If setup or authentication fails.
 */
Connection Endpoint::Connect(
    const PeerAddress&        peer,
    std::string_view          protocol,
    std::chrono::milliseconds timeout) {
    if (timeout < std::chrono::milliseconds::zero()) {
        throw std::invalid_argument("QUIC handshake timeout cannot be negative");
    }
    const auto start      = std::chrono::steady_clock::now();
    auto       connection = Connect(peer.id_, peer.ip_, peer.port_, protocol);
    connection.state_->SetHandshakeDeadline(timeout, start);
    return connection;
}

/**
 * @brief Retrieves a queued incoming QUIC connection.
 * @return A connection to authenticate, or an empty result.
 * @throws std::runtime_error If the listener reports a fatal error.
 */
std::optional<Connection> Endpoint::Accept() {
    Detail::CheckStopped(*state_);
    if (state_->protocols_.empty()) {
        return std::nullopt;
    }
    ERR_clear_error();
    auto*              listener = state_->handle_.get();
    Detail::QuicHandle handle(SSL_accept_connection(listener, SSL_ACCEPT_CONNECTION_NO_BLOCK));
    if (!handle) {
        if (ERR_peek_error() != 0) {
            Detail::ThrowQuicError("Accept QUIC connection");
        }
        return std::nullopt;
    }
    // Disable the compatibility default stream before exposing the connection.
    if (SSL_set_default_stream_mode(handle.get(), SSL_DEFAULT_STREAM_MODE_NONE) != 1 ||
        SSL_set_blocking_mode(handle.get(), 0) != 1) {
        Detail::ThrowQuicError("Configure incoming QUIC connection");
    }
    return Connection(std::make_shared<Detail::Session>(state_, std::move(handle)));
}

/**
 * @brief Drives QUIC events through the shared listener.
 * @param maxWait Maximum sleep time for socket activity.
 * @throws std::invalid_argument If maxWait is negative.
 * @throws std::runtime_error If socket or event processing fails.
 */
void Endpoint::Poll(std::chrono::milliseconds maxWait) {
    Detail::PollListener(*state_, maxWait);
}

/**
 * @brief Starts a connection and waits for verified TLS.
 * @param peer Pinned Ed25519 identity.
 * @param ip Numeric destination IP of the endpoint's address family.
 * @param port Nonzero destination UDP port.
 * @param protocol Requested ALPN.
 * @param timeout Maximum wait in milliseconds.
 * @param stop Optional operation token.
 * @return Verified connection, or an empty result on timeout.
 * @throws std::invalid_argument If an address, protocol or timeout is invalid.
 * @throws std::runtime_error If setup or authentication fails.
 * @throws std::system_error On cancellation or socket errors.
 */
std::optional<Connection> Endpoint::ConnectFor(
    const EndpointId&         peer,
    std::string_view          ip,
    std::uint16_t             port,
    std::string_view          protocol,
    std::chrono::milliseconds timeout,
    std::stop_token           stop) {
    std::optional<Connection> connection;
    if (Detail::RetryUntil(*state_, timeout, stop, [&] {
            if (!connection) {
                connection = Connect(peer, ip, port, protocol);
            }
            return connection->Handshake() == Progress::READY;
        })) {
        return connection;
    }
    return std::nullopt;
}

/**
 * @brief Dequeues and authenticates a peer within a bounded wait.
 * @param timeout Maximum wait in milliseconds.
 * @param stop Optional operation token.
 * @return Verified connection, or an empty result on timeout.
 * @throws std::invalid_argument If timeout is negative.
 * @throws std::runtime_error If acceptance or authentication fails.
 * @throws std::system_error On cancellation or socket errors.
 */
std::optional<Connection> Endpoint::AcceptFor(
    std::chrono::milliseconds timeout,
    std::stop_token           stop) {
    std::optional<Connection> connection;
    if (Detail::RetryUntil(*state_, timeout, stop, [&] {
            if (!connection) {
                connection = Accept();
            }
            return connection && connection->Handshake() == Progress::READY;
        })) {
        return connection;
    }
    return std::nullopt;
}

/**
 * @brief Signals pending and future I/O on the endpoint to stop.
 */
void Endpoint::RequestStop() const noexcept {
    state_->stop_.request_stop();
}

}  // namespace XOS::NetP2p

#endif
