/**
 * @file session.cc
 * @brief Maintains connection deadline registration and local teardown state.
 */

#include "backend-config.h"

#if defined(XOS_NET_P2P_HAS_QUIC)

#include "session.h"

#include <openssl/err.h>

namespace XOS::NetP2p::Detail {

/**
 * @brief Removes the borrowed timer entry before the session's storage is released.
 */
Session::~Session() {
    ClearHandshakeDeadline();
}

/**
 * @brief Registers an outstanding handshake deadline with the owning event loop.
 * @param timeout Nonnegative limit in milliseconds.
 * @param start Monotonic start of the handshake attempt.
 */
void Session::SetHandshakeDeadline(
    std::chrono::milliseconds             timeout,
    std::chrono::steady_clock::time_point start) {
    // A connection that finished synchronously has no outstanding handshake.
    if (peer_) {
        return;
    }
    ClearHandshakeDeadline();
    const auto latest   = std::chrono::steady_clock::time_point::max();
    const auto room     = std::chrono::duration_cast<std::chrono::milliseconds>(latest - start);
    const auto deadline = timeout >= room ? latest : start + timeout;
    handshake_deadline_ = listener_->handshake_deadlines_.emplace(deadline, this);
}

/**
 * @brief Erases the session's timer if it is still registered.
 */
void Session::ClearHandshakeDeadline() noexcept {
    if (handshake_deadline_) {
        listener_->handshake_deadlines_.erase(*handshake_deadline_);
        handshake_deadline_.reset();
    }
}

/**
 * @brief Checks the clock for timers attached to an unfinished connection.
 */
void Session::ExpireHandshakeIfDue() noexcept {
    if (handshake_deadline_) {
        ExpireHandshake(std::chrono::steady_clock::now());
    }
}

/**
 * @brief Stops a handshake whose deadline has elapsed.
 * @param now Monotonic time used to compare the deadline.
 */
void Session::ExpireHandshake(std::chrono::steady_clock::time_point now) noexcept {
    if (handshake_deadline_ && (*handshake_deadline_)->first <= now) {
        handshake_expired_ = true;
        Abort(0);
    }
}

/**
 * @brief Invalidates local I/O, unregisters timers and tries to notify the peer.
 * @param code Valid QUIC application error code.
 */
void Session::Abort(std::uint64_t code) noexcept {
    if (aborted_) {
        return;
    }
    aborted_ = true;
    ClearHandshakeDeadline();

    // The session and SSL object remain alive while stream handles refer to them.
    const SSL_SHUTDOWN_EX_ARGS args{code, nullptr};
    constexpr auto             kFlags =
        SSL_SHUTDOWN_FLAG_RAPID | SSL_SHUTDOWN_FLAG_NO_STREAM_FLUSH | SSL_SHUTDOWN_FLAG_NO_BLOCK;
    ERR_clear_error();
    static_cast<void>(SSL_shutdown_ex(handle_.get(), kFlags, &args, sizeof(args)));
    ERR_clear_error();
}

}  // namespace XOS::NetP2p::Detail

#endif
