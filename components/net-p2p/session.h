/**
 * @file session.h
 * @brief Retains the QUIC parent objects while a connection or its streams exist.
 */

#ifndef XOS_NET_P2P_SESSION_H
#define XOS_NET_P2P_SESSION_H

#include "endpoint-id.h"
#include "listener.h"
#include "quic.h"

#include <chrono>
#include <optional>
#include <utility>

namespace XOS::NetP2p::Detail {

/**
 * @brief Holds one QUIC connection and the state of its peer authentication.
 */
class Session {
public:

    /**
     * @brief Retains the listener and takes ownership of a connection handle.
     * @param listener Parent of this connection.
     * @param handle New QUIC connection.
     * @param expected Pinned peer identity for an outbound connection.
     */
    Session(
        const std::shared_ptr<Listener>& listener,
        QuicHandle&&                     handle,
        const std::optional<EndpointId>& expected = {}) noexcept
        : listener_(listener), handle_(std::move(handle)), expected_(expected) {
    }

    /**
     * @brief Removes the deadline before releasing the SSL connection.
     */
    ~Session();

    /**
     * @brief Registers the deadline for a handshake that is still pending.
     * @param timeout Relative timeout in milliseconds.
     * @param start Monotonic start of the outgoing connection attempt.
     */
    void SetHandshakeDeadline(
        std::chrono::milliseconds             timeout,
        std::chrono::steady_clock::time_point start);

    /**
     * @brief Unregisters the deadline after a terminal handshake result.
     */
    void ClearHandshakeDeadline() noexcept;

    /**
     * @brief Checks the monotonic clock only while a deadline is registered.
     */
    void ExpireHandshakeIfDue() noexcept;

    /**
     * @brief Stops a handshake whose deadline has elapsed.
     * @param now Monotonic time used to check the deadline.
     */
    void ExpireHandshake(std::chrono::steady_clock::time_point now) noexcept;

    /**
     * @brief Invalidates local I/O and attempts an immediate QUIC close.
     * @param code Valid QUIC application error code.
     */
    void Abort(std::uint64_t code) noexcept;

    /**
     * @brief Keeps the parent UDP listener alive through connection destruction.
     */
    std::shared_ptr<Listener> listener_;

    /**
     * @brief Owns the connection SSL object.
     */
    QuicHandle handle_;

    /**
     * @brief Stores the expected endpoint identity for outbound connections.
     */
    std::optional<EndpointId> expected_;

    /**
     * @brief Stores the identity verified by the handshake.
     */
    std::optional<EndpointId> peer_;

    /**
     * @brief Distinguishes a handshake timeout from a user-initiated abort.
     */
    bool handshake_expired_ = false;

    /**
     * @brief Records an explicit local abort and disables subsequent stream I/O.
     */
    bool aborted_ = false;

private:

    /**
     * @brief Identifies this session's entry in the listener's timer queue.
     */
    std::optional<HandshakeDeadlines::iterator> handshake_deadline_;
};

/**
 * @brief Rejects I/O on a stopped endpoint or aborted session.
 * @param session Connection and endpoint state to check.
 * @throws std::system_error If connection I/O has been canceled.
 */
void CheckSession(const Session& session);

}  // namespace XOS::NetP2p::Detail

#endif
