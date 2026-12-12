/**
 * @file io-wakeup.cc
 * @brief Implements cross-thread wakeup without periodic polling for cancellation.
 */

#include "io-wakeup.h"
#include "network-error.h"

#include <array>
#include <cerrno>

#ifndef XOS_LANHELLO_WINSOCK
#include <fcntl.h>
#include <unistd.h>
#endif

namespace XOS::LanHello::Detail {

/**
 * @brief Open a nonblocking notification channel with handles excluded from child processes.
 * @throws std::system_error If no such channel can be created.
 */
IoWakeup::IoWakeup() {
#ifdef XOS_LANHELLO_WINSOCK
    EnsureWinsock();
    for (const int family : {AF_INET, AF_INET6}) {
        sockaddr_storage endpoint{};
        int              size;
        if (family == AF_INET) {
            auto& address           = reinterpret_cast<sockaddr_in&>(endpoint);
            address.sin_family      = AF_INET;
            address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            size                    = sizeof(address);
        } else {
            auto& address                 = reinterpret_cast<sockaddr_in6&>(endpoint);
            address.sin6_family           = AF_INET6;
            address.sin6_addr.s6_addr[15] = 1;
            size                          = sizeof(address);
        }
        const auto handle =
            WSASocketW(family, SOCK_DGRAM, IPPROTO_UDP, nullptr, 0, WSA_FLAG_NO_HANDLE_INHERIT);
        if (handle == kInvalidSocket) {
            continue;
        }
        auto*  address     = reinterpret_cast<sockaddr*>(&endpoint);
        u_long nonblocking = 1;
        if (bind(handle, address, size) == 0 && getsockname(handle, address, &size) == 0 &&
            connect(handle, address, size) == 0 &&
            ioctlsocket(handle, FIONBIO, &nonblocking) == 0) {
            reader_ = writer_ = handle;
            return;
        }
        const int error = WSAGetLastError();
        closesocket(handle);
        WSASetLastError(error);
    }
    throw std::system_error(NetworkError(WSAGetLastError()), "LanHello: open wake socket");
#else
    int handles[2];
    if (pipe(handles) != 0) {
        throw std::system_error(NetworkError(errno), "LanHello: open wake pipe");
    }
    for (const int handle : handles) {
        if (fcntl(handle, F_SETFL, O_NONBLOCK) < 0 || fcntl(handle, F_SETFD, FD_CLOEXEC) < 0) {
            const int error = errno;
            close(handles[0]);
            close(handles[1]);
            throw std::system_error(NetworkError(error), "LanHello: configure wake pipe");
        }
    }
    reader_ = handles[0];
    writer_ = handles[1];
#endif
}

/**
 * @brief Release the native notification channel.
 */
IoWakeup::~IoWakeup() {
#ifdef XOS_LANHELLO_WINSOCK
    closesocket(reader_);
#else
    close(writer_);
    close(reader_);
#endif
}

/**
 * @brief Expose the end that becomes readable on notification.
 * @return Borrowed native descriptor.
 */
SocketHandle IoWakeup::Handle() const noexcept {
    return reader_;
}

/**
 * @brief Signal the reactor without waiting for it to consume the notification.
 */
void IoWakeup::Signal() const noexcept {
    constexpr char kByte = 0;
#ifdef XOS_LANHELLO_WINSOCK
    while (send(writer_, &kByte, 1, 0) < 0 && WSAGetLastError() == WSAEINTR) {
    }
#else
    while (write(writer_, &kByte, 1) < 0 && errno == EINTR) {
    }
#endif
}

/**
 * @brief Clear enough notifications for one event-loop iteration.
 */
void IoWakeup::Drain() const noexcept {
    std::array<char, 256> bytes;
    // Keep the drain bounded if other threads continue to post while the loop wakes.
    for (unsigned pass = 0; pass < 16; ++pass) {
#ifdef XOS_LANHELLO_WINSOCK
        const auto count = recv(reader_, bytes.data(), static_cast<int>(bytes.size()), 0);
        if (count < 0 && WSAGetLastError() != WSAEINTR) {
#else
        const auto count = read(reader_, bytes.data(), bytes.size());
        if (count < 0 && errno != EINTR) {
#endif
            return;
        }
    }
}

}  // namespace XOS::LanHello::Detail
