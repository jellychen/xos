/**
 * @file socket-runtime.h
 * @brief Scoped WinSock process initialization.
 */

#ifndef XOS_MEMBERLIST_BACKEND_WINDOWS_SOCKET_RUNTIME_H
#define XOS_MEMBERLIST_BACKEND_WINDOWS_SOCKET_RUNTIME_H

#include "socket-platform.h"

namespace XOS::Memberlist::Detail {

/**
 * @brief Balances a successful WinSock startup with cleanup.
 */
class SocketRuntime {
public:

    /**
     * @brief Requests WinSock 2.2 and records its startup status.
     */
    SocketRuntime() {
        WSADATA data{};
        status_ = WSAStartup(MAKEWORD(2, 2), &data);
    }

    /**
     * @brief Cleans up only a successful startup.
     */
    ~SocketRuntime() {
        if (status_ == 0) {
            WSACleanup();
        }
    }

    /**
     * @brief Retrieves the socket subsystem startup status.
     * @return Zero on success or a WinSock error code.
     */
    std::error_code Error() const {
        return {status_, std::system_category()};
    }

private:

    /**
     * @brief Native WSAStartup status.
     */
    int status_ = 0;
};

}

#endif
