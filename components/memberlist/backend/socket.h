/**
 * @file socket.h
 * @brief RAII ownership of one native network socket.
 */

#ifndef XOS_MEMBERLIST_BACKEND_SOCKET_H
#define XOS_MEMBERLIST_BACKEND_SOCKET_H

#include "socket-platform.h"

#include <utility>

namespace XOS::Memberlist::Detail {

/**
 * @brief Closes a socket on destruction or replacement.
 */
class Socket {
public:

    /**
     * @brief Creates an empty handle or takes ownership of an open socket.
     * @param handle Native handle to adopt.
     */
    explicit Socket(SocketHandle handle = kInvalidSocket) noexcept : handle_(handle) {
    }

    /**
     * @brief Transfers a native socket.
     * @param other Previous owner.
     */
    Socket(Socket&& other) noexcept : handle_(std::exchange(other.handle_, kInvalidSocket)) {
    }

    /**
     * @brief Releases the adopted socket.
     */
    ~Socket() {
        if (IsOpen()) {
            CloseSocket(handle_);
        }
    }

    /**
     * @brief Replaces the owned socket.
     * @param other Previous owner of the replacement socket.
     * @return This handle.
     */
    Socket& operator=(Socket&& other) noexcept {
        Socket moved(std::move(other));
        std::swap(moved.handle_, handle_);
        return *this;
    }

    /**
     * @brief Reports whether a socket is owned.
     * @return True if the native handle is valid.
     */
    [[nodiscard]] bool IsOpen() const noexcept {
        return handle_ != kInvalidSocket;
    }

    /**
     * @brief Borrows the native descriptor.
     * @return Platform socket handle or invalid sentinel.
     */
    [[nodiscard]] SocketHandle Get() const noexcept {
        return handle_;
    }

private:

    /**
     * @brief Owned native socket.
     */
    SocketHandle handle_;
};

}

#endif
