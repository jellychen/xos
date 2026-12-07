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

    SOCKET        fd_       = INVALID_SOCKET;  ///< Owned bound or connected socket.
    SOCKET        accepted_ = INVALID_SOCKET;  ///< Candidate from a pending AcceptEx.
    int           family_   = AF_UNSPEC;       ///< Address family for creating accept sockets.
    LPFN_ACCEPTEX accept_   = nullptr;         ///< Provider-specific AcceptEx for listeners.
    bool          datagram_ = false;           ///< A UDP socket with a current reply destination.
    bool          reading_  = false;           ///< A read or accept packet is outstanding.
    bool          writing_  = false;           ///< A write packet is outstanding.
    OVERLAPPED    read_{};                     ///< Stable request for receive and accept.
    OVERLAPPED    write_{};                    ///< Stable request for send.
    std::array<char, 2 * (sizeof(sockaddr_storage) + 16)> addresses_;  ///< AcceptEx output.
    sockaddr_storage peer_{};         ///< UDP sender, preserved through reply.
    int              peer_size_ = 0;  ///< Native length of the UDP sender address.
    DWORD            flags_     = 0;  ///< Winsock in/out receive flags.
    std::string      input_;          ///< Stable storage for outstanding reads.
    std::string      output_;         ///< Stable storage for outstanding writes.
    std::size_t      sent_ = 0;       ///< Bytes already sent from output_.
};

}  // namespace XOS::Service::Detail

#endif  // XOS_SERVICE_BACKEND_WINDOWS_SOCKET_STATE_H
