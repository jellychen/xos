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

    /**
     * @brief Owned socket descriptor.
     */
    int fd_ = -1;
    /**
     * @brief A TCP socket waiting for connections.
     */
    bool listener_ = false;
    /**
     * @brief A UDP socket with a current reply destination.
     */
    bool datagram_ = false;
    /**
     * @brief Armed read and write directions.
     */
    unsigned interest_ = 0;
    /**
     * @brief Last sender of a received UDP datagram.
     */
    sockaddr_storage peer_{};
    /**
     * @brief Bytes used in peer_.
     */
    socklen_t peer_size_ = 0;
    /**
     * @brief Owned send buffer.
     */
    std::string output_;
    /**
     * @brief Bytes already sent from output_.
     */
    std::size_t sent_ = 0;
};

}  // namespace XOS::Service::Detail

#endif  // XOS_SERVICE_BACKEND_POSIX_SOCKET_STATE_H
