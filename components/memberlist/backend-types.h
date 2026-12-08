/**
 * @file backend-types.h
 * @brief Transport identifiers and I/O progress shared by adapters and protocol code.
 */

#ifndef XOS_MEMBERLIST_BACKEND_TYPES_H
#define XOS_MEMBERLIST_BACKEND_TYPES_H

#include <chrono>
#include <cstdint>
#include <vector>

namespace XOS::Memberlist {

/**
 * @brief Clock used for protocol deadlines.
 */
using Clock = std::chrono::steady_clock;

/**
 * @brief Owned binary message or application payload.
 */
using Bytes = std::vector<std::uint8_t>;

/**
 * @brief Unique live stream identifier within one transport. Zero is invalid.
 */
using StreamId = std::uint64_t;

/**
 * @brief Event reported by one nonblocking transport poll.
 */
enum class PacketKind {
    DATAGRAM,  ///< Complete UDP message.
    DATA,      ///< More bytes of a stream, possibly an empty end of stream.
    WRITTEN,   ///< A queued stream write has completed.
    CLOSED,    ///< A stream reached EOF or encountered an I/O error.
};

}

#endif
