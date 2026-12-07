/**
 * @file socket-state.h
 * @brief Holds Windows sockets and stable overlapped storage until their packets are drained.
 */

#ifndef XOS_SERVICE_BACKEND_WINDOWS_SOCKET_STATE_H
#define XOS_SERVICE_BACKEND_WINDOWS_SOCKET_STATE_H

#include <winsock2.h>
#include <mswsock.h>

#include <array>
#include <cstddef>
#include <string>

namespace XOS::Service::Detail {

/**
 * @brief Owns one Winsock socket and its up to two pending overlapped operations.
 */
struct SocketState {
    /**
     * @brief Release native sockets after their outstanding operations have retired.
     */
    ~SocketState() {
        if (fd_ != INVALID_SOCKET) {
            closesocket(fd_);
        }
        if (accepted_ != INVALID_SOCKET) {
            closesocket(accepted_);
        }
    }

    /**
     * @brief Owned bound or connected socket.
     */
    SOCKET fd_ = INVALID_SOCKET;
    /**
     * @brief Candidate from a pending AcceptEx.
     */
    SOCKET accepted_ = INVALID_SOCKET;
    /**
     * @brief Address family for creating accept sockets.
     */
    int family_ = AF_UNSPEC;
    /**
     * @brief Provider-specific AcceptEx for listeners.
     */
    LPFN_ACCEPTEX accept_ = nullptr;
    /**
     * @brief A UDP socket with a current reply destination.
     */
    bool datagram_ = false;
    /**
     * @brief A read or accept packet is outstanding.
     */
    bool reading_ = false;
    /**
     * @brief A write packet is outstanding.
     */
    bool writing_ = false;
    /**
     * @brief Stable request for receive and accept.
     */
    OVERLAPPED read_{};
    /**
     * @brief Stable request for send.
     */
    OVERLAPPED write_{};
    /**
     * @brief AcceptEx output.
     */
    std::array<char, 2 * (sizeof(sockaddr_storage) + 16)> addresses_;
    /**
     * @brief UDP sender, preserved through reply.
     */
    sockaddr_storage peer_{};
    /**
     * @brief Native length of the UDP sender address.
     */
    int peer_size_ = 0;
    /**
     * @brief Winsock in/out receive flags.
     */
    DWORD flags_ = 0;
    /**
     * @brief Stable storage for outstanding reads.
     */
    std::string input_;
    /**
     * @brief Stable storage for outstanding writes.
     */
    std::string output_;
    /**
     * @brief Bytes already sent from output_.
     */
    std::size_t sent_ = 0;
};

}  // namespace XOS::Service::Detail

#endif  // XOS_SERVICE_BACKEND_WINDOWS_SOCKET_STATE_H
