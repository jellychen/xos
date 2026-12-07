/**
 * @file connection.cc
 * @brief Implements authentication, stream creation, and connection shutdown.
 */

#include "backend-config.h"

#if defined(XOS_NET_P2P_HAS_QUIC)

#include "connection.h"

#include "listener.h"
#include "session.h"
#include "stream-state.h"

#include <stdexcept>
#include <utility>

#include <openssl/err.h>
#include <openssl/sslerr.h>

namespace XOS::NetP2p::Detail {

/**
 * @brief Checks for endpoint or session cancellation before I/O.
 * @param session Session whose state is checked.
 * @throws std::system_error If the session cannot perform further I/O.
 */
void CheckSession(const Session& session) {
    if (session.handshake_expired_) {
        throw std::system_error(std::make_error_code(std::errc::timed_out));
    }
    CheckStopped(*session.listener_);
    if (session.aborted_) {
        throw std::system_error(std::make_error_code(std::errc::operation_canceled));
    }
}

}  // namespace XOS::NetP2p::Detail

namespace XOS::NetP2p {
namespace {

/**
 * @brief Checks that application I/O is allowed on the session.
 * @param session Connection and its verified identity.
 * @throws std::logic_error If authentication has not completed.
 */
void RequireAuthenticated(const Detail::Session& session) {
    if (!session.peer_) {
        throw std::logic_error("Complete the QUIC handshake before opening streams");
    }
}

}  // namespace

/**
 * @brief Retains the session for this connection handle.
 * @param state Owned reference to the session.
 */
Connection::Connection(std::shared_ptr<Detail::Session>&& state) noexcept
    : state_(std::move(state)) {
}

/**
 * @brief Transfers the session reference.
 * @param other Connection to move from.
 */
Connection::Connection(Connection&& other) noexcept = default;

/**
 * @brief Replaces this connection's session reference.
 * @param other Connection to move from.
 * @return This connection.
 */
Connection& Connection::operator=(Connection&& other) noexcept = default;

/**
 * @brief Drops the session reference.
 */
Connection::~Connection() = default;

/**
 * @brief Advances the handshake and records the authenticated peer identity.
 * @return Ready on authenticated handshake completion, or pending.
 * @throws std::runtime_error If QUIC TLS fails or the negotiated identity is invalid.
 */
Progress Connection::Handshake() {
    state_->ExpireHandshakeIfDue();
    Detail::CheckSession(*state_);
    if (state_->peer_) {
        return Progress::READY;
    }
    auto* handle = state_->handle_.get();
    ERR_clear_error();
    const int result = SSL_do_handshake(handle);
    if (result != 1) {
        try {
            return Detail::CheckQuicIo(handle, result, "Authenticate QUIC peer");
        } catch (...) {
            state_->ClearHandshakeDeadline();
            throw;
        }
    }

    state_->ClearHandshakeDeadline();
    // Require both RFC 7250 credentials and a negotiated application protocol.
    const auto           peer     = Detail::ReadId(SSL_get0_peer_rpk(handle));
    const unsigned char* protocol = nullptr;
    unsigned int         length   = 0;
    SSL_get0_alpn_selected(handle, &protocol, &length);
    if (!peer || length == 0 || SSL_get_verify_result(handle) != X509_V_OK ||
        (state_->expected_ && *peer != *state_->expected_)) {
        throw std::runtime_error("QUIC peer identity or application protocol did not authenticate");
    }
    state_->peer_ = peer;
    return Progress::READY;
}

/**
 * @brief Gets the remote key authenticated by the handshake.
 * @return The remote key or an empty result.
 */
std::optional<EndpointId> Connection::PeerId() const noexcept {
    return state_->peer_;
}

/**
 * @brief Gets the negotiated ALPN bytes from the TLS connection.
 * @return A borrowed ALPN view or an empty view before authentication.
 */
std::string_view Connection::Protocol() const noexcept {
    if (!state_->peer_) {
        return {};
    }
    const unsigned char* protocol = nullptr;
    unsigned int         length   = 0;
    SSL_get0_alpn_selected(state_->handle_.get(), &protocol, &length);
    return {reinterpret_cast<const char*>(protocol), length};
}

/**
 * @brief Allocates a locally initiated stream subject to the peer's stream limit.
 * @param unidirectional True for a send-only stream.
 * @return A stream, or an empty result while the peer's stream limit is reached.
 * @throws std::logic_error If authentication has not completed.
 * @throws std::runtime_error If stream creation fails.
 */
std::optional<Stream> Connection::OpenStream(bool unidirectional) {
    Detail::CheckSession(*state_);
    RequireAuthenticated(*state_);
    ERR_clear_error();
    const auto flags = SSL_STREAM_FLAG_NO_BLOCK | (unidirectional ? SSL_STREAM_FLAG_UNI : 0);
    Detail::QuicHandle stream(SSL_new_stream(state_->handle_.get(), flags));
    if (!stream) {
        const auto error = ERR_peek_last_error();
        if (ERR_GET_LIB(error) == ERR_LIB_SSL &&
            ERR_GET_REASON(error) == SSL_R_STREAM_COUNT_LIMITED) {
            ERR_clear_error();
            return std::nullopt;
        }
        Detail::ThrowQuicError("Open QUIC stream");
    }
    return Stream(std::make_unique<Detail::StreamState>(state_, std::move(stream)));
}

/**
 * @brief Retrieves a peer-initiated stream from the connection.
 * @return A stream, or an empty result if no stream is available.
 * @throws std::logic_error If authentication has not completed.
 * @throws std::runtime_error If acceptance fails or the connection is closed.
 */
std::optional<Stream> Connection::AcceptStream() {
    Detail::CheckSession(*state_);
    RequireAuthenticated(*state_);
    ERR_clear_error();
    auto*              handle = state_->handle_.get();
    Detail::QuicHandle stream(SSL_accept_stream(handle, SSL_ACCEPT_STREAM_NO_BLOCK));
    if (!stream) {
        SSL_CONN_CLOSE_INFO close{};
        if (ERR_peek_error() != 0 || SSL_get_conn_close_info(handle, &close, sizeof(close)) == 1) {
            Detail::ThrowQuicError("Accept QUIC stream");
        }
        return std::nullopt;
    }
    return Stream(std::make_unique<Detail::StreamState>(state_, std::move(stream)));
}

/**
 * @brief Initiates or progresses a graceful connection shutdown.
 * @param code Application error code in the QUIC varint range.
 * @return Ready on completion, or pending while the connection is flushing.
 * @throws std::invalid_argument If code is too large.
 * @throws std::runtime_error If the shutdown fails.
 */
Progress Connection::Close(std::uint64_t code) {
    Detail::CheckSession(*state_);
    Detail::CheckErrorCode(code);
    const SSL_SHUTDOWN_EX_ARGS args{code, nullptr};
    auto*                      handle = state_->handle_.get();
    ERR_clear_error();
    const int result = SSL_shutdown_ex(handle, SSL_SHUTDOWN_FLAG_NO_BLOCK, &args, sizeof(args));
    if (result == 1) {
        return Progress::READY;
    }
    if (result == 0) {
        return Progress::PENDING;
    }
    return Detail::CheckQuicIo(handle, result, "Close QUIC connection");
}

/**
 * @brief Waits for the peer to permit a new local stream.
 * @param unidirectional True for a send-only stream.
 * @param timeout Maximum wait in milliseconds.
 * @param stop Optional operation token.
 * @return A stream, or an empty result on timeout.
 * @throws std::invalid_argument If timeout is negative.
 * @throws std::logic_error If authentication is incomplete.
 * @throws std::runtime_error If opening a stream fails.
 * @throws std::system_error On cancellation or socket errors.
 */
std::optional<Stream> Connection::OpenStreamFor(
    bool                      unidirectional,
    std::chrono::milliseconds timeout,
    std::stop_token           stop) {
    std::optional<Stream> stream;
    Detail::RetryUntil(*state_->listener_, timeout, stop, [&] {
        stream = OpenStream(unidirectional);
        return stream.has_value();
    });
    return stream;
}

/**
 * @brief Waits for a peer-initiated stream.
 * @param timeout Maximum wait in milliseconds.
 * @param stop Optional operation token.
 * @return A stream, or an empty result on timeout.
 * @throws std::invalid_argument If timeout is negative.
 * @throws std::logic_error If authentication is incomplete.
 * @throws std::runtime_error If accepting a stream fails.
 * @throws std::system_error On cancellation or socket errors.
 */
std::optional<Stream> Connection::AcceptStreamFor(
    std::chrono::milliseconds timeout,
    std::stop_token           stop) {
    std::optional<Stream> stream;
    Detail::RetryUntil(*state_->listener_, timeout, stop, [&] {
        stream = AcceptStream();
        return stream.has_value();
    });
    return stream;
}

/**
 * @brief Waits for graceful QUIC closure while driving transport events.
 * @param code Application error code in the QUIC varint range.
 * @param timeout Maximum wait in milliseconds.
 * @param stop Optional operation token.
 * @return Ready upon completion, or pending on timeout.
 * @throws std::invalid_argument If the timeout or code is invalid.
 * @throws std::runtime_error If shutdown fails.
 * @throws std::system_error On cancellation or socket errors.
 */
Progress
Connection::CloseFor(std::uint64_t code, std::chrono::milliseconds timeout, std::stop_token stop) {
    const bool closed = Detail::RetryUntil(
        *state_->listener_, timeout, stop, [&] { return Close(code) == Progress::READY; });
    return closed ? Progress::READY : Progress::PENDING;
}

/**
 * @brief Invalidates local I/O and attempts an immediate QUIC close.
 * @param code Application error code in the QUIC varint range.
 * @throws std::invalid_argument If the code cannot be encoded.
 */
void Connection::Abort(std::uint64_t code) {
    Detail::CheckErrorCode(code);
    state_->Abort(code);
}

}  // namespace XOS::NetP2p

#endif
