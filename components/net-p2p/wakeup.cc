/**
 * @file wakeup.cc
 * @brief Implements pollable cancellation without periodic idle wakeups.
 */

#include "backend-config.h"

#if defined(XOS_NET_P2P_HAS_QUIC)

#include "wakeup.h"

#include <array>
#include <cerrno>
#include <system_error>

#if defined(XOS_NET_P2P_WINSOCK)
#include <winsock2.h>
#include <ws2tcpip.h>

#include "listener.h"
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace XOS::NetP2p::Detail {
namespace {

#if defined(XOS_NET_P2P_WINSOCK)

/**
 * @brief Converts the descriptor supplied by OpenSSL to a Winsock handle.
 * @param descriptor Socket represented by OpenSSL's integer type.
 * @return The corresponding Winsock handle.
 */
SOCKET NativeSocket(int descriptor) noexcept {
    return static_cast<SOCKET>(static_cast<unsigned int>(descriptor));
}

#else

/**
 * @brief Sets a wakeup pipe descriptor to nonblocking and close-on-exec.
 * @param descriptor Descriptor to configure.
 * @return True if both options were applied.
 */
bool ConfigurePipe(int descriptor) noexcept {
    return fcntl(descriptor, F_SETFL, O_NONBLOCK) != -1 &&
           fcntl(descriptor, F_SETFD, FD_CLOEXEC) != -1;
}

#endif

}  // namespace

/**
 * @brief Creates a wakeup channel that the platform's socket poll can monitor.
 * @param family Address family to use on Windows.
 * @throws std::system_error If POSIX pipe setup fails.
 * @throws std::runtime_error If Windows loopback UDP setup fails.
 */
Wakeup::Wakeup([[maybe_unused]] int family) {
#if defined(XOS_NET_P2P_WINSOCK)
    // WSAPoll can only wait on sockets. Use a datagram socket connected to itself.
    auto address = MakeAddress(family == AF_INET ? "127.0.0.1" : "::1", 0);
    reader_      = BIO_socket(family, SOCK_DGRAM, IPPROTO_UDP, 0);
    if (reader_ == -1) {
        ThrowQuicError("Create QUIC wakeup socket");
    }
    BIO_sock_info_u info{};
    info.addr = address.get();
    if (BIO_bind(reader_, address.get(), 0) != 1 ||
        BIO_sock_info(reader_, BIO_SOCK_INFO_ADDRESS, &info) != 1 ||
        BIO_connect(reader_, address.get(), 0) != 1 || BIO_socket_nbio(reader_, 1) != 1) {
        BIO_closesocket(reader_);
        ThrowQuicError("Configure QUIC wakeup socket");
    }
    writer_ = reader_;
#else
    // A pipe keeps cancellation independent of address families and network permissions.
    std::array<int, 2> descriptors{};
    if (pipe(descriptors.data()) != 0) {
        throw std::system_error(errno, std::generic_category(), "Create QUIC wakeup pipe");
    }
    if (!ConfigurePipe(descriptors[0]) || !ConfigurePipe(descriptors[1])) {
        const int error = errno;
        close(descriptors[0]);
        close(descriptors[1]);
        throw std::system_error(error, std::generic_category(), "Configure QUIC wakeup pipe");
    }
    reader_ = descriptors[0];
    writer_ = descriptors[1];
#endif
}

/**
 * @brief Closes the pollable wakeup channel.
 */
Wakeup::~Wakeup() {
#if defined(XOS_NET_P2P_WINSOCK)
    BIO_closesocket(reader_);
#else
    close(writer_);
    close(reader_);
#endif
}

/**
 * @brief Supplies the descriptor that becomes readable on a stop request.
 * @return The platform descriptor.
 */
int Wakeup::Descriptor() const noexcept {
    return reader_;
}

/**
 * @brief Writes one notification without blocking or throwing.
 */
void Wakeup::Signal() const noexcept {
    // A full channel is already readable. Interrupted syscalls are the only retries.
    constexpr char kNotification = 1;
#if defined(XOS_NET_P2P_WINSOCK)
    while (send(NativeSocket(writer_), &kNotification, 1, 0) == SOCKET_ERROR &&
           WSAGetLastError() == WSAEINTR) {
    }
#else
    while (write(writer_, &kNotification, 1) < 0 && errno == EINTR) {
    }
#endif
}

/**
 * @brief Clears pending notification bytes before installing the next stop callbacks.
 */
void Wakeup::Drain() const noexcept {
    // At most two callbacks can signal a given wait.
    std::array<char, 8> buffer{};
    for (;;) {
#if defined(XOS_NET_P2P_WINSOCK)
        const auto result =
            recv(NativeSocket(reader_), buffer.data(), static_cast<int>(buffer.size()), 0);
        const bool interrupted = result == SOCKET_ERROR && WSAGetLastError() == WSAEINTR;
#else
        const auto result      = read(reader_, buffer.data(), buffer.size());
        const bool interrupted = result < 0 && errno == EINTR;
#endif
        if (result <= 0 && !interrupted) {
            break;
        }
    }
}

}  // namespace XOS::NetP2p::Detail

#endif
