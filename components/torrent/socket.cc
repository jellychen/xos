/**
 * @file socket.cc
 * @brief Adapts TCP and UDP sockets to POSIX and Winsock.
 */

#include "socket.h"

#include <algorithm>
#include <cerrno>
#include <memory>
#include <stdexcept>
#include <system_error>
#include <utility>

#ifdef _WIN32
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace XOS::Torrent::Detail {

namespace {

#ifdef _WIN32
using Handle            = SOCKET;
using Size              = int;
using Event             = WSAPOLLFD;
constexpr auto kInvalid = INVALID_SOCKET;
#else
using Handle            = int;
using Size              = socklen_t;
using Event             = pollfd;
constexpr auto kInvalid = -1;
#endif

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

/**
 * @brief Caps wait per network idle operation.
 */
constexpr auto kIoTimeout = 15s;

/**
 * @brief Returns the last platform socket error.
 */
int LastError() {
#ifdef _WIN32
    return WSAGetLastError();
#else
    return errno;
#endif
}

/**
 * @brief Recognizes a socket operation that can be retried after readiness.
 */
bool IsPending(int error) {
#ifdef _WIN32
    return error == WSAEWOULDBLOCK || error == WSAEINPROGRESS || error == WSAEINTR;
#else
    return error == EAGAIN || error == EWOULDBLOCK || error == EINPROGRESS || error == EINTR;
#endif
}

/**
 * @brief Reports the current native socket error with an operation name.
 */
[[noreturn]] void Fail(const char* operation, int error = LastError()) {
    throw std::system_error(error, std::system_category(), operation);
}

/**
 * @brief Closes an open native socket.
 */
void Close(Handle handle) noexcept {
    if (handle != kInvalid) {
#ifdef _WIN32
        closesocket(handle);
#else
        close(handle);
#endif
    }
}

/**
 * @brief Initializes Winsock once when required by the platform.
 */
void Initialize() {
#ifdef _WIN32
    static const int necessary = [] {
        WSADATA data{};
        return WSAStartup(MAKEWORD(2, 2), &data);
    }();
    if (necessary != 0) {
        Fail("Initialize Winsock", necessary);
    }
#endif
}

/**
 * @brief Configures interruptible sockets and low-latency writes on TCP connections.
 * @param socket Open native socket.
 * @param tcp Whether this is a TCP connection rather than a listener or datagram socket.
 */
void Configure(Handle socket, bool tcp = false) {
#ifdef _WIN32
    unsigned long enabled = 1;
    if (ioctlsocket(socket, FIONBIO, &enabled) != 0) {
        Fail("Set socket nonblocking");
    }
#else
    const auto flags = fcntl(socket, F_GETFL, 0);
    if (flags < 0 || fcntl(socket, F_SETFL, flags | O_NONBLOCK) != 0) {
        Fail("Set socket nonblocking");
    }
    fcntl(socket, F_SETFD, FD_CLOEXEC);
#ifdef SO_NOSIGPIPE
    const int enabled = 1;
    setsockopt(socket, SOL_SOCKET, SO_NOSIGPIPE, &enabled, sizeof(enabled));
#endif
#endif
    if (tcp) {
        // Requests are already batched by the wire layer. Flush short control and refill messages.
        const int enabled = 1;
        setsockopt(
            socket,
            IPPROTO_TCP,
            TCP_NODELAY,
            reinterpret_cast<const char*>(&enabled),
            sizeof(enabled));
    }
}

/**
 * @brief Polls one socket in short intervals so cancel does not depend on peer traffic.
 * @param socket Native descriptor.
 * @param events Read or write readiness.
 * @param stop Cancellation flag.
 * @param deadline Absolute time limit.
 * @return True on an event, false on timeout.
 */
bool Wait(Handle socket, short events, StopSignal stop, Clock::time_point deadline) {
    while (!stop.IsSet()) {
        const auto remaining =
            std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now());
        if (remaining <= 0ms) {
            return false;
        }
        Event      event{socket, events, 0};
        const auto interval = static_cast<int>(std::min(remaining, 100ms).count());
#ifdef _WIN32
        const auto ready = WSAPoll(&event, 1, interval);
#else
        const auto ready = poll(&event, 1, interval);
#endif
        if (ready > 0) {
            return true;
        }
        if (ready < 0 && !IsPending(LastError())) {
            Fail("Poll socket");
        }
    }
    throw std::system_error(std::make_error_code(std::errc::operation_canceled));
}

/**
 * @brief Resolves a peer or listener endpoint using the platform network stack.
 * @param endpoint Address and port.
 * @param type TCP or UDP socket type.
 * @param flags Native address resolution flags.
 * @return List of candidate endpoints.
 */
auto Resolve(const Peer& endpoint, int type, int flags) {
    Initialize();
    if (endpoint.address_.find('\0') != std::string::npos) {
        throw std::invalid_argument("Invalid socket address");
    }
    const auto port = std::to_string(endpoint.port_);
    addrinfo   options{};
    options.ai_family   = AF_UNSPEC;
    options.ai_socktype = type;
    options.ai_flags    = flags;
    addrinfo*  result   = nullptr;
    const auto error    = getaddrinfo(
        endpoint.address_.empty() ? nullptr : endpoint.address_.c_str(),
        port.c_str(),
        &options,
        &result);
    if (error != 0) {
        throw std::runtime_error("Cannot resolve endpoint " + endpoint.address_);
    }
    return std::unique_ptr<addrinfo, decltype(&freeaddrinfo)>(result, freeaddrinfo);
}

}

/**
 * @brief Takes ownership of a native socket.
 */
Socket::Socket(std::uintptr_t handle) noexcept : handle_(handle) {
}

/**
 * @brief Closes the socket if still owned.
 */
Socket::~Socket() {
    Close(static_cast<Handle>(handle_));
}

/**
 * @brief Moves the native descriptor out of the donor.
 */
Socket::Socket(Socket&& other) noexcept : handle_(std::exchange(other.handle_, kInvalid)) {
}

/**
 * @brief Swaps ownership so the donor releases the old socket.
 */
Socket& Socket::operator=(Socket&& other) noexcept {
    std::swap(handle_, other.handle_);
    return *this;
}

/**
 * @brief Resolves and binds the requested numeric listener address.
 */
Socket Socket::Listen(const Peer& endpoint) {
    if (endpoint.address_.empty()) {
        try {
            return Listen({"::", endpoint.port_});
        } catch (const std::exception&) {
            return Listen({"0.0.0.0", endpoint.port_});
        }
    }
    const auto addresses = Resolve(endpoint, SOCK_STREAM, AI_NUMERICHOST);
    for (auto* address = addresses.get(); address != nullptr; address = address->ai_next) {
        const auto socketHandle =
            socket(address->ai_family, address->ai_socktype, address->ai_protocol);
        if (socketHandle == kInvalid) {
            continue;
        }
        Socket socket(static_cast<std::uintptr_t>(socketHandle));
        Configure(socketHandle);
        if (address->ai_family == AF_INET6 && endpoint.address_ == "::") {
            const int dualStack = 0;
            setsockopt(
                socketHandle,
                IPPROTO_IPV6,
                IPV6_V6ONLY,
                reinterpret_cast<const char*>(&dualStack),
                sizeof(dualStack));
        }
        if (bind(socketHandle, address->ai_addr, static_cast<Size>(address->ai_addrlen)) == 0 &&
            listen(socketHandle, SOMAXCONN) == 0) {
            return socket;
        }
    }
    Fail("Listen for torrent peers");
}

/**
 * @brief Tries the resolved addresses using a shared connection deadline.
 */
Socket Socket::Connect(const Peer& endpoint, StopSignal stop, bool datagram, bool numeric) {
    const auto deadline = Clock::now() + 3s;
    const auto addresses =
        Resolve(endpoint, datagram ? SOCK_DGRAM : SOCK_STREAM, numeric ? AI_NUMERICHOST : 0);
    for (auto* address = addresses.get();
         address != nullptr && Clock::now() < deadline && !stop.IsSet();
         address = address->ai_next) {
        const auto socketHandle =
            socket(address->ai_family, address->ai_socktype, address->ai_protocol);
        if (socketHandle == kInvalid) {
            continue;
        }
        Socket socket(static_cast<std::uintptr_t>(socketHandle));
        Configure(socketHandle, !datagram);
        if (connect(socketHandle, address->ai_addr, static_cast<Size>(address->ai_addrlen)) == 0) {
            return socket;
        }
        if (IsPending(LastError()) && Wait(socketHandle, POLLOUT, stop, deadline)) {
            int  error = 0;
            Size size  = sizeof(error);
            if (getsockopt(
                    socketHandle, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &size) ==
                    0 &&
                error == 0) {
                return socket;
            }
        }
    }
    throw std::runtime_error("Cannot connect to " + endpoint.address_);
}

/**
 * @brief Accepts a ready socket and configures it for interruptible I/O.
 */
Socket Socket::Accept(StopSignal stop) const {
    const auto handle = static_cast<Handle>(handle_);
    if (Wait(handle, POLLIN, stop, Clock::now() + 100ms)) {
        const auto connected = accept(handle, nullptr, nullptr);
        if (connected != kInvalid) {
            Socket result(static_cast<std::uintptr_t>(connected));
            Configure(connected, true);
            return result;
        }
        if (!IsPending(LastError())) {
            Fail("Accept torrent peer");
        }
    }
    return {};
}

/**
 * @brief Reads the IPv4 or IPv6 local port.
 */
std::uint16_t Socket::Port() const {
    sockaddr_storage address{};
    Size             size = sizeof(address);
    if (getsockname(static_cast<Handle>(handle_), reinterpret_cast<sockaddr*>(&address), &size) !=
        0) {
        Fail("Read torrent listen port");
    }
    if (address.ss_family == AF_INET6) {
        return ntohs(reinterpret_cast<const sockaddr_in6*>(&address)->sin6_port);
    }
    return ntohs(reinterpret_cast<const sockaddr_in*>(&address)->sin_port);
}

/**
 * @brief Reports whether the socket contains a live descriptor.
 */
bool Socket::IsOpen() const noexcept {
    return static_cast<Handle>(handle_) != kInvalid;
}

/**
 * @brief Checks the selected address family, including DNS-selected UDP endpoints.
 */
bool Socket::IsIPv6() const {
    sockaddr_storage address{};
    Size             size = sizeof(address);
    if (getsockname(static_cast<Handle>(handle_), reinterpret_cast<sockaddr*>(&address), &size) !=
        0) {
        Fail("Read torrent socket family");
    }
    return address.ss_family == AF_INET6;
}

/**
 * @brief Sends all bytes, retrying short writes until the deadline.
 */
void Socket::Write(std::span<const char> bytes, StopSignal stop) const {
    const auto handle   = static_cast<Handle>(handle_);
    const auto deadline = Clock::now() + kIoTimeout +
                          std::chrono::seconds(std::min<std::size_t>(bytes.size() / 512, 45));
    auto idleDeadline = Clock::now() + kIoTimeout;
#ifdef MSG_NOSIGNAL
    constexpr int kSendFlags = MSG_NOSIGNAL;
#else
    constexpr int kSendFlags = 0;
#endif
    while (!bytes.empty() && !stop.IsSet() && Clock::now() < deadline) {
        const auto count = send(handle, bytes.data(), static_cast<int>(bytes.size()), kSendFlags);
        if (count > 0) {
            bytes        = bytes.subspan(static_cast<std::size_t>(count));
            idleDeadline = Clock::now() + kIoTimeout;
        } else if (count == 0 || !IsPending(LastError())) {
            Fail("Write torrent socket");
        } else if (!Wait(handle, POLLOUT, stop, std::min(idleDeadline, deadline))) {
            break;
        }
    }
    if (!bytes.empty()) {
        throw std::runtime_error("Torrent socket write timed out");
    }
}

/**
 * @brief Reads a complete frame without extending its deadline after short reads.
 */
void Socket::Read(std::span<char> bytes, StopSignal stop) const {
    const auto deadline = Clock::now() + kIoTimeout;
    while (!bytes.empty()) {
        const auto duration = std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now());
        const auto count    = ReadSome(bytes, stop, duration);
        if (count == 0) {
            throw std::runtime_error("Peer closed the torrent connection");
        }
        bytes = bytes.subspan(count);
    }
}

/**
 * @brief Waits for and reads the next available bytes.
 */
std::size_t
Socket::ReadSome(std::span<char> bytes, StopSignal stop, std::chrono::milliseconds timeout) const {
    const auto handle   = static_cast<Handle>(handle_);
    const auto deadline = Clock::now() + timeout;
    while (!stop.IsSet() && Clock::now() < deadline) {
        const auto count = recv(handle, bytes.data(), static_cast<int>(bytes.size()), 0);
        if (count >= 0) {
            return static_cast<std::size_t>(count);
        }
        if (!IsPending(LastError())) {
            Fail("Read torrent socket");
        }
        if (!Wait(handle, POLLIN, stop, deadline)) {
            break;
        }
    }
    throw std::runtime_error("Torrent socket read timed out");
}

}
