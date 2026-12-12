/**
 * @file datagram.cc
 * @brief Cross-platform UDP socket setup and bounded receive.
 */

#include "datagram.h"
#include "error.h"
#include "common/functional/scope-exit.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <array>
#include <cstring>
#include <system_error>

namespace Net::Detail {
namespace {

/**
 * @brief Buffer capacity sufficient for a complete ordinary UDP datagram.
 */
constexpr std::size_t kMaxDatagramSize = 65536;

#ifdef _WIN32
using Socket                  = SOCKET;
using Length                  = int;
constexpr Socket kInvalid     = INVALID_SOCKET;
constexpr int    kInterrupted = WSAEINTR;
#else
using Socket                  = int;
using Length                  = socklen_t;
constexpr Socket kInvalid     = -1;
constexpr int    kInterrupted = EINTR;
#endif

/**
 * @brief Recognize a nonblocking socket that needs another readiness notification.
 * @param code Native error saved immediately after the socket call.
 * @return True if retrying after readiness may make progress.
 */
bool WouldBlock(int code) noexcept {
#ifdef _WIN32
    return code == WSAEWOULDBLOCK;
#else
    return code == EAGAIN || code == EWOULDBLOCK;
#endif
}

/**
 * @brief Ensure writes and reads cannot block beyond the enclosing operation.
 * @param handle Open native UDP socket.
 * @return Zero on success, or a platform error status.
 */
int SetNonblocking(Socket handle) {
#ifdef _WIN32
    unsigned long enabled = 1;
    return ioctlsocket(handle, FIONBIO, &enabled);
#else
#ifndef SOCK_CLOEXEC
    if (fcntl(handle, F_SETFD, FD_CLOEXEC) != 0) {
        return -1;
    }
#endif
    return fcntl(handle, F_SETFL, O_NONBLOCK);
#endif
}

/**
 * @brief Read the last platform socket failure code.
 * @return Winsock or errno value.
 */
int LastError() {
#ifdef _WIN32
    return WSAGetLastError();
#else
    return errno;
#endif
}

/**
 * @brief Report a native socket failure with an operation name and system diagnostic.
 * @param operation Failed socket operation.
 * @param code Platform error captured before any other socket or system call.
 * @throws Error Containing the operation, platform error code and diagnostic.
 */
[[noreturn]] void SocketError(const char* operation, int code = LastError()) {
    const std::error_code error(code, std::system_category());
    throw Error(
        ErrorKind::TRANSPORT,
        std::string(operation) + " failed (" + std::to_string(code) + "): " + error.message(),
        error);
}

/**
 * @brief Close a native socket.
 * @param handle Platform socket handle.
 */
void CloseSocket(Socket handle) noexcept {
#ifdef _WIN32
    closesocket(handle);
#else
    close(handle);
#endif
}

/**
 * @brief Initialize Winsock through an owning lifetime guard on Windows.
 */
void InitializeSockets() {
#ifdef _WIN32
    static const auto cleanup = [] {
        WSADATA info{};
        if (const auto status = WSAStartup(MAKEWORD(2, 2), &info); status != 0) {
            SocketError("WSAStartup", status);
        }
        return XOS::Common::ScopeExit([]() noexcept { WSACleanup(); });
    }();
    static_cast<void>(cleanup);
#endif
}

}  // namespace

/**
 * @brief Contains the native socket, destination and broadcast policy.
 */
struct Datagram::Impl {
    /**
     * @brief Socket closed at scope exit.
     */
    Socket handle_ = kInvalid;

    /**
     * @brief Numeric address and its native length.
     */
    sockaddr_storage address_{};
    Length           length_ = 0;

    /**
     * @brief True if a request is sent to a group and replies come from individual peers.
     */
    bool group_ = false;

    /**
     * @brief Release a socket opened during construction or normal use.
     */
    ~Impl() {
        if (handle_ != kInvalid) {
            CloseSocket(handle_);
        }
    }
};

/**
 * @brief Open and optionally bind a numeric UDP socket.
 * @param address Numeric IPv4 or IPv6 destination.
 * @param port Remote port.
 * @param localPort Local port, or zero for an automatically assigned port.
 * @param broadcast Enable IPv4 broadcast and wildcard reception.
 * @param multicast Optional link-local multicast route borrowed during construction.
 */
Datagram::Datagram(
    std::string_view         address,
    std::uint16_t            port,
    std::uint16_t            localPort,
    bool                     broadcast,
    const DatagramMulticast* multicast)
    : impl_(std::make_unique<Impl>()) {
    if (port == 0 || address.empty() || address.find('\0') != std::string_view::npos ||
        (broadcast && multicast != nullptr)) {
        throw std::invalid_argument("Invalid UDP endpoint");
    }
    InitializeSockets();
    const std::string host(address);
    sockaddr_in       v4{};
    sockaddr_in6      v6{};
    if (inet_pton(AF_INET, host.c_str(), &v4.sin_addr) == 1) {
        v4.sin_family  = AF_INET;
        v4.sin_port    = htons(port);
        impl_->length_ = sizeof(v4);
        std::memcpy(&impl_->address_, &v4, sizeof(v4));
    } else if (!broadcast && inet_pton(AF_INET6, host.c_str(), &v6.sin6_addr) == 1) {
        v6.sin6_family = AF_INET6;
        v6.sin6_port   = htons(port);
        if (multicast != nullptr) {
            v6.sin6_scope_id = multicast->ipv6_interface_;
        }
        impl_->length_ = sizeof(v6);
        std::memcpy(&impl_->address_, &v6, sizeof(v6));
    } else {
        throw std::invalid_argument("UDP destination must be a numeric IP address");
    }
    const auto family = impl_->address_.ss_family;
#ifdef _WIN32
    impl_->handle_ = WSASocketW(
        family,
        SOCK_DGRAM,
        IPPROTO_UDP,
        nullptr,
        0,
        WSA_FLAG_OVERLAPPED | WSA_FLAG_NO_HANDLE_INHERIT);
#elif defined(SOCK_CLOEXEC)
    impl_->handle_ = socket(family, SOCK_DGRAM | SOCK_CLOEXEC, IPPROTO_UDP);
#else
    impl_->handle_ = socket(family, SOCK_DGRAM, IPPROTO_UDP);
#endif
    if (impl_->handle_ == kInvalid) {
        SocketError("UDP socket");
    }
    impl_->group_ = broadcast || multicast != nullptr;
    if (broadcast) {
        const int enable = 1;
        if (setsockopt(
                impl_->handle_,
                SOL_SOCKET,
                SO_BROADCAST,
                reinterpret_cast<const char*>(&enable),
                sizeof(enable)) != 0) {
            SocketError("UDP broadcast setup");
        }
    }
    if (multicast != nullptr) {
        // A hop limit of one confines discovery to the selected local link.
        const int hops = 1;
        if (family == AF_INET) {
#ifdef _WIN32
            const DWORD ttl = 1;
#else
            const unsigned char ttl = 1;
#endif
            const std::string interfaceAddress(multicast->ipv4_interface_);
            in_addr           selected{};
            if ((ntohl(v4.sin_addr.s_addr) & 0xf0000000U) != 0xe0000000U ||
                multicast->ipv6_interface_ != 0 ||
                interfaceAddress.find('\0') != std::string::npos ||
                (!interfaceAddress.empty() &&
                 inet_pton(AF_INET, interfaceAddress.c_str(), &selected) != 1)) {
                throw std::invalid_argument("Invalid IPv4 multicast route");
            }
            if (setsockopt(
                    impl_->handle_,
                    IPPROTO_IP,
                    IP_MULTICAST_IF,
                    reinterpret_cast<const char*>(&selected),
                    sizeof(selected)) != 0 ||
                setsockopt(
                    impl_->handle_,
                    IPPROTO_IP,
                    IP_MULTICAST_TTL,
                    reinterpret_cast<const char*>(&ttl),
                    sizeof(ttl)) != 0) {
                SocketError("UDP IPv4 multicast setup");
            }
        } else {
            const auto index = multicast->ipv6_interface_;
            if (v6.sin6_addr.s6_addr[0] != 0xff || index == 0 ||
                !multicast->ipv4_interface_.empty()) {
                throw std::invalid_argument("Invalid IPv6 multicast route");
            }
            if (setsockopt(
                    impl_->handle_,
                    IPPROTO_IPV6,
                    IPV6_MULTICAST_IF,
                    reinterpret_cast<const char*>(&index),
                    sizeof(index)) != 0 ||
                setsockopt(
                    impl_->handle_,
                    IPPROTO_IPV6,
                    IPV6_MULTICAST_HOPS,
                    reinterpret_cast<const char*>(&hops),
                    sizeof(hops)) != 0) {
                SocketError("UDP IPv6 multicast setup");
            }
        }
    }
    if (localPort != 0 || broadcast) {
        int status;
        if (family == AF_INET6) {
            sockaddr_in6 local{};
            local.sin6_family = AF_INET6;
            local.sin6_port   = htons(localPort);
            status = bind(impl_->handle_, reinterpret_cast<const sockaddr*>(&local), sizeof(local));
        } else {
            sockaddr_in local{};
            local.sin_family = AF_INET;
            local.sin_port   = htons(localPort);
            status = bind(impl_->handle_, reinterpret_cast<const sockaddr*>(&local), sizeof(local));
        }
        if (status != 0) {
            SocketError("UDP bind");
        }
    }
    if (!impl_->group_ &&
        connect(
            impl_->handle_, reinterpret_cast<const sockaddr*>(&impl_->address_), impl_->length_) !=
            0) {
        SocketError("UDP connect");
    }
    if (SetNonblocking(impl_->handle_) != 0) {
        SocketError("UDP nonblocking setup");
    }
}

/**
 * @brief Release the owned UDP socket.
 */
Datagram::~Datagram() = default;

/**
 * @brief Attempt to send one complete datagram to the configured destination.
 * @param bytes Wire payload.
 * @return True if sent, or false if the socket would block.
 */
bool Datagram::TrySend(std::string_view bytes) {
    if (bytes.empty() || bytes.size() > 65507) {
        throw std::invalid_argument("Invalid UDP payload size");
    }
    const auto count = static_cast<int>(bytes.size());
    const auto sent  = impl_->group_ ? sendto(
                                          impl_->handle_,
                                          bytes.data(),
                                          count,
                                          0,
                                          reinterpret_cast<const sockaddr*>(&impl_->address_),
                                          impl_->length_)
                                     : send(impl_->handle_, bytes.data(), count, 0);
    if (sent == count) {
        return true;
    }
    if (sent >= 0) {
        throw Error(ErrorKind::TRANSPORT, "UDP socket did not send the whole datagram");
    }
    const auto code = LastError();
    if (code == kInterrupted || WouldBlock(code)) {
        return false;
    }
    SocketError("UDP send", code);
}

/**
 * @brief Attempt to read a whole datagram without blocking.
 * @return Packet bytes or an empty optional when more readiness is needed.
 */
std::optional<std::string> Datagram::TryReceive() {
    std::array<char, kMaxDatagramSize> buffer;
    if (const auto bytes = TryReceive(buffer)) {
        return std::string(*bytes);
    }
    return std::nullopt;
}

/**
 * @brief Read into caller storage and discard an entire datagram if it does not fit.
 * @param buffer Nonempty reusable storage of at most kMaxDatagramSize bytes.
 * @return Borrowed bytes, an empty view after discarding, or no result if the socket would block.
 */
std::optional<std::string_view> Datagram::TryReceive(std::span<char> buffer) {
    if (buffer.empty() || buffer.size() > kMaxDatagramSize) {
        throw std::invalid_argument("Invalid UDP receive buffer size");
    }
#ifdef _WIN32
    const auto received = recv(impl_->handle_, buffer.data(), static_cast<int>(buffer.size()), 0);
#else
    iovec  payload{buffer.data(), buffer.size()};
    msghdr message{};
    message.msg_iov     = &payload;
    message.msg_iovlen  = 1;
    const auto received = recvmsg(impl_->handle_, &message, 0);
    if (received >= 0 && (message.msg_flags & MSG_TRUNC) != 0) {
        return std::string_view{};
    }
#endif
    if (received >= 0) {
        return std::string_view(buffer.data(), static_cast<std::size_t>(received));
    }
    const auto code = LastError();
#ifdef _WIN32
    if (code == WSAEMSGSIZE) {
        return std::string_view{};
    }
#endif
    if (code == kInterrupted || WouldBlock(code)) {
        return std::nullopt;
    }
    SocketError("UDP receive", code);
}

/**
 * @brief Borrow the native socket descriptor while this socket is alive.
 * @return Socket used to wait for readiness.
 */
curl_socket_t Datagram::Handle() const noexcept {
    return impl_->handle_;
}

}  // namespace Net::Detail
