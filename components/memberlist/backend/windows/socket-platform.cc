/**
 * @file socket-platform.cc
 * @brief WinSock startup and nonblocking socket operations.
 */

#include "../socket-platform.h"
#include "socket-runtime.h"
#include "../../transport.h"

namespace XOS::Memberlist::Detail {

/**
 * @brief Initializes WinSock for the program once.
 * @return WinSock startup error, or zero on success.
 */
std::error_code StartSockets() {
    static const SocketRuntime runtime;
    return runtime.Error();
}

/**
 * @brief Releases a WinSock handle.
 * @param handle Open WinSock socket.
 */
void CloseSocket(SocketHandle handle) noexcept {
    closesocket(handle);
}

/**
 * @brief Enables WinSock nonblocking I/O.
 * @param handle Open WinSock socket.
 * @return True if the mode was set.
 */
bool MakeNonBlocking(SocketHandle handle) {
    // Accepted sockets also pass through here. Do not keep listeners or streams
    // alive in a child process that inherits the parent's handles.
    if (!SetHandleInformation(reinterpret_cast<HANDLE>(handle), HANDLE_FLAG_INHERIT, 0)) {
        WSASetLastError(static_cast<int>(GetLastError()));
        return false;
    }
    u_long mode = 1;
    return ioctlsocket(handle, FIONBIO, &mode) == 0;
}

/**
 * @brief Looks up the last WinSock error in the current thread.
 * @return Last socket error code.
 */
std::error_code SocketError() {
    return {WSAGetLastError(), std::system_category()};
}

/**
 * @brief Checks whether WinSock expects the caller to poll again.
 * @param error A WinSock error code.
 * @return True for pending, interrupted, or would-block errors.
 */
bool IsPending(const std::error_code& error) {
    const auto value = error.value();
    return value == WSAEINTR || value == WSAEWOULDBLOCK || value == WSAEINPROGRESS ||
           value == WSAEALREADY;
}

/**
 * @brief Chooses an address associated with the host.
 * @param size Required address family size.
 * @return Local IP with loopback as fallback.
 */
Address FindLocalAddress(std::uint8_t size) {
    char host[256]{};
    if (gethostname(host, sizeof(host) - 1) == 0) {
        std::error_code error;
        for (const auto& address : Resolve(host, 0, error)) {
            if (address.size_ == size) {
                return address;
            }
        }
    }
    return Address::Parse(size == 4 ? "127.0.0.1" : "::1", 0);
}

}
