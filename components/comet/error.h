/**
 * @file error.h
 * @brief Supplies portable errors for Comet connection and frame failures.
 */

#ifndef XOS_COMET_ERROR_H
#define XOS_COMET_ERROR_H

#include <system_error>

namespace XOS::Comet {

/**
 * @brief Errors independent of the underlying socket implementation.
 */
enum class Error {
    /**
     * @brief An endpoint rejected a malformed or unexpected command.
     */
    PROTOCOL = 1,
    /**
     * @brief The server rejected the session credentials.
     */
    AUTH_REJECTED,
    /**
     * @brief The authentication request or reply missed its deadline.
     */
    AUTH_TIMEOUT,
    /**
     * @brief A client did not receive a ping or a server did not receive its pong.
     */
    HEARTBEAT_TIMEOUT,
    /**
     * @brief The client failed to establish the transport by its deadline.
     */
    CONNECT_TIMEOUT,
    /**
     * @brief A newer authenticated connection took ownership of the session.
     */
    SESSION_REPLACED,
    /**
     * @brief The peer closed the transport.
     */
    PEER_CLOSED,
    /**
     * @brief The peer used a port that does not own its session ID.
     */
    WRONG_SHARD,
};

/**
 * @brief Convert a protocol failure into a comparable error code.
 * @param error Portable error value.
 * @return Error in the Comet category.
 */
[[nodiscard]] std::error_code MakeError(Error error) noexcept;

}  // namespace XOS::Comet

#endif
