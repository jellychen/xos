/**
 * @file backend/socket.cc
 * @brief Implements address resolution, readiness waits and TCP connection probes.
 */

#include "socket.h"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <limits>
#include <memory>

#if !defined(_WIN32)
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <unistd.h>
#endif

namespace XOS::LinkProbe::Detail {
namespace {

#if defined(_WIN32)
constexpr int kRefused     = WSAECONNREFUSED;
constexpr int kInterrupted = WSAEINTR;
#else
constexpr int kRefused     = ECONNREFUSED;
constexpr int kInterrupted = EINTR;
#endif

/**
 * @brief Check whether a nonblocking connect still has an outstanding handshake.
 * @param error Native connect error.
 * @return True when completion must be collected later.
 */
bool IsConnectPending(int error) noexcept {
#if defined(_WIN32)
    return error == WSAEWOULDBLOCK || error == WSAEINPROGRESS;
#else
    return error == EINPROGRESS || error == EINTR;
#endif
}

/**
 * @brief Filter out unspecified and broadcast or multicast destinations.
 * @param address Candidate from the system resolver.
 * @return True when the address has ordinary unicast semantics.
 */
bool IsUnicast(const sockaddr* address) noexcept {
    if (address->sa_family == AF_INET) {
        const auto ip = ntohl(reinterpret_cast<const sockaddr_in*>(address)->sin_addr.s_addr);
        return ip != INADDR_ANY && ip != INADDR_BROADCAST && (ip >> 28) != 0xe;
    }
    if (address->sa_family == AF_INET6) {
        const auto& ip = reinterpret_cast<const sockaddr_in6*>(address)->sin6_addr;
        return !IN6_IS_ADDR_UNSPECIFIED(&ip) && !IN6_IS_ADDR_MULTICAST(&ip) &&
               !IN6_IS_ADDR_V4MAPPED(&ip);
    }
    return false;
}

/**
 * @brief Copy a parsed numeric address into the platform socket ABI.
 * @param endpoint Native IPv4 or IPv6 endpoint.
 * @param address Receives the endpoint and its length.
 */
template <typename Endpoint>
void StoreNumericAddress(Endpoint& endpoint, Address& address) noexcept {
    // Darwin and BSD include the endpoint length inside the address as well.
    if constexpr (requires { endpoint.sin_len; }) {
        endpoint.sin_len = sizeof(endpoint);
    }
    if constexpr (requires { endpoint.sin6_len; }) {
        endpoint.sin6_len = sizeof(endpoint);
    }
    std::memcpy(&address.storage_, &endpoint, sizeof(endpoint));
    address.size_ = sizeof(endpoint);
}

/**
 * @brief Resolve an ordinary numeric literal without allocating resolver records.
 * @param host NUL-terminated hostname or address literal.
 * @param options Requested IP family and optional TCP port.
 * @param address Receives the native endpoint on success.
 * @return Zero on success, a resolver error for a rejected literal, or empty for normal lookup.
 */
std::optional<int> ResolveNumeric(const char* host, const Options& options, Address& address) {
    const auto port = htons(options.mode_ == Mode::TCP_CONNECT ? options.port_ : 0);
    if (std::strchr(host, ':') == nullptr) {
        sockaddr_in endpoint{};
        if (inet_pton(AF_INET, host, &endpoint.sin_addr) != 1) {
            return {};
        }
        endpoint.sin_family = AF_INET;
        endpoint.sin_port   = port;
        StoreNumericAddress(endpoint, address);
    } else {
        sockaddr_in6 endpoint{};
        // Scoped literals use the system resolver to convert the zone to an interface index.
        if (inet_pton(AF_INET6, host, &endpoint.sin6_addr) != 1) {
            return {};
        }
        endpoint.sin6_family = AF_INET6;
        endpoint.sin6_port   = port;
        StoreNumericAddress(endpoint, address);
    }

    const auto family = address.GetFamily();
    if ((options.family_ == AddressFamily::IPV4 && family != AF_INET) ||
        (options.family_ == AddressFamily::IPV6 && family != AF_INET6) ||
        !IsUnicast(address.Data())) {
        return EAI_NONAME;
    }
    return 0;
}

#if defined(_WIN32)
/**
 * @brief Balances process-wide Winsock initialization and cleanup.
 */
class Winsock {
public:

    /**
     * @brief Request Winsock 2.2.
     */
    Winsock() noexcept {
        WSADATA data{};
        error_ = WSAStartup(MAKEWORD(2, 2), &data);
    }

    /**
     * @brief Release the Winsock startup reference when one was acquired.
     */
    ~Winsock() {
        if (error_ == 0) {
            WSACleanup();
        }
    }

    /**
     * @brief Startup result, zero on success.
     */
    int error_ = 0;
};
#endif

}  // namespace

/**
 * @brief Take ownership of a native descriptor.
 * @param handle Native descriptor or invalid sentinel.
 */
Socket::Socket(SocketHandle handle) noexcept : handle_(handle) {
}

/**
 * @brief Close the owned descriptor using the platform's socket API.
 */
Socket::~Socket() {
    if (handle_ != kInvalidSocket) {
#if defined(_WIN32)
        closesocket(handle_);
#else
        close(handle_);
#endif
    }
}

/**
 * @brief Borrow the owned descriptor.
 * @return Native descriptor or invalid sentinel.
 */
SocketHandle Socket::Get() const noexcept {
    return handle_;
}

/**
 * @brief Acquire process-wide socket services when the platform requires it.
 * @return Winsock startup error, or zero on success and on POSIX.
 */
int StartNetwork() noexcept {
#if defined(_WIN32)
    static const Winsock winsock;
    return winsock.error_;
#else
    return 0;
#endif
}

/**
 * @brief Read the calling thread's native socket error.
 * @return WSAGetLastError on Windows or errno on POSIX.
 */
int GetSocketError() noexcept {
#if defined(_WIN32)
    return WSAGetLastError();
#else
    return errno;
#endif
}

/**
 * @brief Classify portable socket failures while preserving the native code.
 * @param code Platform socket error.
 * @return Sample without a measured response.
 */
Sample SocketError(int code) {
    // Keep local setup errors distinct from timeouts and unreachable destinations.
    Status status = Status::SYSTEM_ERROR;
    switch (code) {
#if defined(_WIN32)
    case WSAEACCES:          status = Status::PERMISSION_DENIED; break;
    case WSAEAFNOSUPPORT:
    case WSAEPROTONOSUPPORT:
    case WSAESOCKTNOSUPPORT:
    case WSAEOPNOTSUPP:      status = Status::UNSUPPORTED; break;
    case WSAEHOSTUNREACH:
    case WSAEHOSTDOWN:
    case WSAENETUNREACH:     status = Status::UNREACHABLE; break;
    case WSAETIMEDOUT:       status = Status::TIMEOUT; break;
#else
    case EACCES:
    case EPERM:           status = Status::PERMISSION_DENIED; break;
    case EAFNOSUPPORT:
    case EPROTONOSUPPORT:
    case EOPNOTSUPP:      status = Status::UNSUPPORTED; break;
    case EHOSTUNREACH:
    case EHOSTDOWN:
    case ENETUNREACH:     status = Status::UNREACHABLE; break;
    case ETIMEDOUT:       status = Status::TIMEOUT; break;
#endif
    default: break;
    }
    return {.status_ = status, .native_error_ = code};
}

/**
 * @brief Set a socket nonblocking while preserving its existing status flags.
 * @param socket Borrowed native descriptor.
 * @return Zero on success or the platform error code.
 */
int SetNonblocking(SocketHandle socket) noexcept {
#if defined(_WIN32)
    u_long enabled = 1;
    return ioctlsocket(socket, FIONBIO, &enabled) == 0 ? 0 : GetSocketError();
#else
    const int flags = fcntl(socket, F_GETFL);
    return flags >= 0 && fcntl(socket, F_SETFL, flags | O_NONBLOCK) == 0 ? 0 : errno;
#endif
}

/**
 * @brief Wait for socket readiness without extending the monotonic deadline on interruption.
 * @param socket Borrowed native descriptor.
 * @param write Select writable readiness for an outstanding connect.
 * @param deadline Deadline for this probe.
 * @param stop Cancellation token.
 * @param error Receives the platform error on failure.
 * @return Readiness, timeout, cancellation or failure.
 */
WaitStatus WaitSocket(
    SocketHandle           socket,
    bool                   write,
    Clock::time_point      deadline,
    XOS::Common::StopToken stop,
    int&                   error) noexcept {
    using namespace std::chrono;
    while (!stop.stop_requested()) {
        // Slice cancelable waits without adding a wake-up descriptor per probe.
        auto remaining = ceil<milliseconds>(deadline - Clock::now());
        if (remaining <= milliseconds::zero()) {
            return WaitStatus::TIMEOUT;
        }
        if (stop.stop_possible()) {
            remaining = std::min(remaining, milliseconds(25));
        }
        const auto ms = static_cast<int>(
            std::min(remaining, milliseconds(std::numeric_limits<int>::max())).count());

#if defined(_WIN32)
        // Winsock marks refused nonblocking connections in the exception set.
        fd_set ready{};
        fd_set failed{};
        FD_SET(socket, &ready);
        FD_SET(socket, &failed);
        timeval   interval{ms / 1000, (ms % 1000) * 1000};
        const int result =
            select(0, write ? nullptr : &ready, write ? &ready : nullptr, &failed, &interval);
#else
        pollfd    descriptor{socket, static_cast<short>(write ? POLLOUT : POLLIN), 0};
        const int result = poll(&descriptor, 1, ms);
        if (result > 0 && (descriptor.revents & POLLNVAL) != 0) {
            error = EBADF;
            return WaitStatus::POLL_FAILED;
        }
#endif
        if (result > 0) {
            if (stop.stop_requested()) {
                return WaitStatus::CANCELLED;
            }
            // The OS may wake this thread after rounding the poll interval up to milliseconds.
            return Clock::now() < deadline ? WaitStatus::READY : WaitStatus::TIMEOUT;
        }
        if (result < 0) {
            error = GetSocketError();
            if (error != kInterrupted) {
                return WaitStatus::POLL_FAILED;
            }
        }
    }
    return WaitStatus::CANCELLED;
}

/**
 * @brief Select a usable IPv4 or IPv6 address using the system resolver's order.
 * @param host NUL-terminated hostname or address.
 * @param options Requested IP family and optional TCP port.
 * @param address Receives a copy of the selected native address.
 * @return Zero on success or the resolver's error code.
 */
int Resolve(const char* host, const Options& options, Address& address) {
    if (const auto numeric = ResolveNumeric(host, options, address)) {
        return *numeric;
    }

    // Let the system resolve names and scoped IPv6 literals.
    addrinfo hints{};
    hints.ai_family   = options.family_ == AddressFamily::IPV4   ? AF_INET
                        : options.family_ == AddressFamily::IPV6 ? AF_INET6
                                                                 : AF_UNSPEC;
    hints.ai_socktype = options.mode_ == Mode::TCP_CONNECT ? SOCK_STREAM : SOCK_DGRAM;
    hints.ai_flags    = AI_NUMERICSERV | (options.numeric_only_ ? AI_NUMERICHOST : 0);
    const auto service =
        options.mode_ == Mode::TCP_CONNECT ? std::to_string(options.port_) : std::string{};
    addrinfo* entries = nullptr;
    const int error   = getaddrinfo(
        host, options.mode_ == Mode::TCP_CONNECT ? service.c_str() : nullptr, &hints, &entries);
    if (error != 0) {
        return error;
    }
    const std::unique_ptr<addrinfo, decltype(&freeaddrinfo)> result(entries, freeaddrinfo);

    for (auto* entry = result.get(); entry != nullptr; entry = entry->ai_next) {
        if (entry->ai_addr == nullptr || entry->ai_addrlen < sizeof(sockaddr) ||
            entry->ai_addrlen > sizeof(address.storage_)) {
            continue;
        }
        std::memcpy(&address.storage_, entry->ai_addr, entry->ai_addrlen);
        address.size_ = static_cast<AddressSize>(entry->ai_addrlen);
        if (address.IsIp() && IsUnicast(address.Data())) {
            return 0;
        }
    }
    return EAI_NONAME;
}

/**
 * @brief Render an address without making a resolver query.
 * @param address Native address including a scope where applicable.
 * @return Numeric address, or empty when formatting fails.
 */
std::string FormatAddress(const Address& address) {
    if (!address.IsIp()) {
        return {};
    }
    char numeric[INET6_ADDRSTRLEN];
    if (address.GetFamily() == AF_INET) {
        const auto* endpoint = reinterpret_cast<const sockaddr_in*>(address.Data());
        return inet_ntop(AF_INET, &endpoint->sin_addr, numeric, sizeof(numeric)) ? numeric : "";
    }
    if (address.GetFamily() == AF_INET6) {
        const auto* endpoint = reinterpret_cast<const sockaddr_in6*>(address.Data());
        if (endpoint->sin6_scope_id == 0) {
            return inet_ntop(AF_INET6, &endpoint->sin6_addr, numeric, sizeof(numeric)) ? numeric
                                                                                       : "";
        }
    }

    // Keep the operating system's zone formatting for scoped addresses.
    char text[NI_MAXHOST]{};
    if (getnameinfo(
            address.Data(), address.size_, text, sizeof(text), nullptr, 0, NI_NUMERICHOST) != 0) {
        return {};
    }
    return text;
}

/**
 * @brief Attempt and time a TCP handshake on a dedicated nonblocking socket.
 * @param address Resolved target with its service port.
 * @param timeout Per-attempt deadline in milliseconds.
 * @param stop Cancellation token.
 * @return Outcome and measured latency when a response was observed.
 */
Sample
ConnectTcp(const Address& address, std::chrono::milliseconds timeout, XOS::Common::StopToken stop) {
    // A fresh descriptor keeps connection attempts independent.
    const Socket socket(::socket(address.GetFamily(), SOCK_STREAM, IPPROTO_TCP));
    if (socket.Get() == kInvalidSocket) {
        return SocketError(GetSocketError());
    }
    if (const int error = SetNonblocking(socket.Get()); error != 0) {
        return SocketError(error);
    }

    if (stop.stop_requested()) {
        return {.status_ = Status::CANCELLED};
    }
    const auto start    = Clock::now();
    const auto deadline = start + timeout;
    int        error    = 0;
    if (connect(socket.Get(), address.Data(), address.size_) != 0) {
        error = GetSocketError();
    }
    if (IsConnectPending(error)) {
        const auto ready = WaitSocket(socket.Get(), true, deadline, stop, error);
        switch (ready) {
        case WaitStatus::TIMEOUT:     return {.status_ = Status::TIMEOUT};
        case WaitStatus::CANCELLED:   return {.status_ = Status::CANCELLED};
        case WaitStatus::POLL_FAILED: return SocketError(error);
        case WaitStatus::READY:       break;
        }
        // Writability marks both success and failure. Only SO_ERROR distinguishes them.
        AddressSize length = sizeof(error);
        if (getsockopt(
                socket.Get(), SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &length) !=
            0) {
            return SocketError(GetSocketError());
        }
    }
    if (error != 0 && error != kRefused) {
        return SocketError(error);
    }
    const auto finished = Clock::now();
    if (finished >= deadline) {
        return {.status_ = Status::TIMEOUT};
    }
    const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(finished - start);
    return {
        .status_       = error == 0 ? Status::REACHED : Status::REFUSED,
        .rtt_          = elapsed,
        .native_error_ = error,
    };
}

}  // namespace XOS::LinkProbe::Detail
