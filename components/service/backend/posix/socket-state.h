/**
 * @file socket-state.h
 * @brief Holds the native state of a POSIX service socket.
 */

#ifndef XOS_SERVICE_BACKEND_POSIX_SOCKET_STATE_H
#define XOS_SERVICE_BACKEND_POSIX_SOCKET_STATE_H

#include <cstddef>
#include <string>

#include <sys/socket.h>
#include <unistd.h>

namespace XOS::Service::Detail {

/**
 * @brief Owns one nonblocking descriptor and its pending operations.
 */
struct SocketState {
    /**
     * @brief Close the descriptor, which also removes native readiness filters.
     */
    ~SocketState() {
        if (fd_ >= 0) {
            close(fd_);
        }
    }

    int              fd_       = -1;     ///< Owned socket descriptor.
    bool             listener_ = false;  ///< A TCP socket waiting for connections.
    bool             datagram_ = false;  ///< A UDP socket with a current reply destination.
    unsigned         interest_ = 0;      ///< Armed read and write directions.
    sockaddr_storage peer_{};            ///< Last sender of a received UDP datagram.
    socklen_t        peer_size_ = 0;     ///< Bytes used in peer_.
    std::string      output_;            ///< Owned send buffer.
    std::size_t      sent_ = 0;          ///< Bytes already sent from output_.
};

}  // namespace XOS::Service::Detail

#endif  // XOS_SERVICE_BACKEND_POSIX_SOCKET_STATE_H
