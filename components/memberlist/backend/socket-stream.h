/**
 * @file socket-stream.h
 * @brief Per-connection state of the native TCP transport.
 */

#ifndef XOS_MEMBERLIST_BACKEND_SOCKET_STREAM_H
#define XOS_MEMBERLIST_BACKEND_SOCKET_STREAM_H

#include "socket.h"
#include "../backend-types.h"

namespace XOS::Memberlist::Detail {

/**
 * @brief Owns nonblocking TCP I/O state until a request completes.
 */
struct SocketStream {
    /**
     * @brief Open TCP socket and its remote endpoint.
     */
    Socket  socket_;
    Address remote_;

    /**
     * @brief Pending write bytes and transmitted prefix length.
     */
    Bytes       outgoing_;
    std::size_t sent_ = 0;

    /**
     * @brief Deadline for the stream, including any partially sent frame.
     */
    Clock::time_point deadline_;

    /**
     * @brief Whether the outgoing socket has a pending connect.
     */
    bool connecting_ = false;

    /**
     * @brief Whether a reply write ends the inbound connection.
     */
    bool close_after_write_ = false;
};

}

#endif
