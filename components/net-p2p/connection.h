/**
 * @file connection.h
 * @brief Declares the authenticated QUIC connection interface.
 */

#ifndef XOS_NET_P2P_CONNECTION_H
#define XOS_NET_P2P_CONNECTION_H

#include "endpoint-id.h"
#include "progress.h"
#include "stop-token.h"
#include "stream.h"

#include <chrono>
#include <memory>
#include <optional>
#include <string_view>

namespace XOS::NetP2p {

namespace Detail {
class Session;
}

/**
 * @brief Owns one incoming or outgoing QUIC connection.
 * @details Use on the owning endpoint's event-loop thread. A moved-from
 * connection may be destroyed or assigned. Drive endpoint events while
 * connections or streams are active.
 */
class Connection {
public:

    /**
     * @brief Transfers ownership of a connection.
     * @param other Connection to move from.
     */
    Connection(Connection&& other) noexcept;

    /**
     * @brief Replaces this connection handle.
     * @param other Connection to move from.
     * @return This connection handle.
     */
    Connection& operator=(Connection&& other) noexcept;

    /**
     * @brief Releases the connection handle. Existing streams retain transport ownership.
     */
    ~Connection();

    /**
     * @brief Progresses the handshake and authenticates the remote endpoint.
     * @return Ready when the peer is authenticated, or pending.
     * @throws std::runtime_error If the handshake terminates or fails verification.
     * @throws std::system_error If canceled or the configured handshake deadline expires.
     */
    [[nodiscard]] Progress Handshake();

    /**
     * @brief Gets the remote Ed25519 key after a successful handshake.
     * @return The authenticated peer key, or an empty result before authentication.
     */
    [[nodiscard]] std::optional<EndpointId> PeerId() const noexcept;

    /**
     * @brief Gets the negotiated application protocol.
     * @return ALPN bytes borrowed until the connection is destroyed, or an empty
     * view before authentication.
     */
    [[nodiscard]] std::string_view Protocol() const noexcept;

    /**
     * @brief Opens a QUIC stream.
     * @param unidirectional True for a send-only stream.
     * @return A stream, or an empty result if the negotiated stream limit is reached.
     * @throws std::logic_error If the connection has not been authenticated.
     * @throws std::runtime_error If the connection cannot open a stream.
     */
    [[nodiscard]] std::optional<Stream> OpenStream(bool unidirectional = false);

    /**
     * @brief Dequeues an incoming QUIC stream.
     * @return A stream, or an empty result if no stream is queued.
     * @throws std::logic_error If the connection has not been authenticated.
     * @throws std::runtime_error If the connection has closed or acceptance fails.
     */
    [[nodiscard]] std::optional<Stream> AcceptStream();

    /**
     * @brief Initiates application closure after flushing queued stream data.
     * @param code Application error code in the 62-bit QUIC varint range.
     * @return Ready when shutdown completes, or pending while it is flushing.
     * @throws std::invalid_argument If the code is outside the QUIC range.
     * @throws std::runtime_error If OpenSSL reports a shutdown failure.
     */
    [[nodiscard]] Progress Close(std::uint64_t code = 0);

    /**
     * @brief Waits for a locally initiated stream slot.
     * @param unidirectional True for a send-only stream.
     * @param timeout Maximum wait in milliseconds.
     * @param stop Optional cancellation token.
     * @return A stream, or an empty result on timeout.
     * @throws std::invalid_argument If timeout is negative.
     * @throws std::logic_error If authentication has not completed.
     * @throws std::runtime_error If QUIC stream creation fails.
     * @throws std::system_error On cancellation or socket errors.
     */
    [[nodiscard]] std::optional<Stream> OpenStreamFor(
        bool                      unidirectional = false,
        std::chrono::milliseconds timeout        = std::chrono::seconds(5),
        StopToken                 stop           = {});

    /**
     * @brief Waits for an incoming QUIC stream.
     * @param timeout Maximum wait in milliseconds.
     * @param stop Optional cancellation token.
     * @return A stream, or an empty result on timeout.
     * @throws std::invalid_argument If timeout is negative.
     * @throws std::logic_error If authentication has not completed.
     * @throws std::runtime_error If acceptance fails or the connection closes.
     * @throws std::system_error On cancellation or socket errors.
     */
    [[nodiscard]] std::optional<Stream> AcceptStreamFor(
        std::chrono::milliseconds timeout = std::chrono::seconds(5),
        StopToken                 stop    = {});

    /**
     * @brief Starts graceful closure and waits for the transport to flush.
     * @param code Application error code in the 62-bit QUIC varint range.
     * @param timeout Maximum wait in milliseconds.
     * @param stop Optional cancellation token.
     * @return Ready when closure completes, or pending on timeout.
     * @throws std::invalid_argument If the timeout or error code is invalid.
     * @throws std::runtime_error If shutdown fails.
     * @throws std::system_error On cancellation or socket errors.
     */
    [[nodiscard]] Progress CloseFor(
        std::uint64_t             code    = 0,
        std::chrono::milliseconds timeout = std::chrono::seconds(5),
        StopToken                 stop    = {});

    /**
     * @brief Terminates the local connection and invalidates its stream operations.
     * @param code Application error code in the 62-bit QUIC varint range.
     * @details Attempts to notify the peer immediately. Call on the event-loop
     * thread. Delivering the close frame or any pending writes is best effort.
     * @throws std::invalid_argument If the code is outside the QUIC range.
     */
    void Abort(std::uint64_t code = 0);

private:

    friend class Endpoint;

    /**
     * @brief Wraps an incoming or outgoing QUIC connection.
     * @param state Shared session retained by its streams.
     */
    explicit Connection(std::shared_ptr<Detail::Session>&& state) noexcept;

    /**
     * @brief Owns the session shared with streams derived from it.
     */
    std::shared_ptr<Detail::Session> state_;
};

}  // namespace XOS::NetP2p

#endif
