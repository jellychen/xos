/**
 * @file backend/socket.cc
 * @brief Implements numeric address parsing, socket ownership and asynchronous TCP probes.
 */

#include "socket.h"

#include "io-task.h"
#include "io-wait.h"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <memory>

#if defined(_WIN32)
#include <mswsock.h>
#include <windows.h>
#endif

#if !defined(_WIN32)
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <unistd.h>
#endif

namespace XOS::LinkProbe::Detail {
namespace {

#if defined(_WIN32)
constexpr int kRefused = WSAECONNREFUSED;
#else
constexpr int kRefused = ECONNREFUSED;
#endif

#if !defined(_WIN32)
/**
 * @brief Identify a nonblocking connection that still awaits a socket result.
 * @param error Native error returned by connect.
 * @return True for an outstanding handshake.
 */
bool IsConnectPending(int error) noexcept {
    return error == EINPROGRESS || error == EINTR;
}
#endif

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
    case ERROR_ACCESS_DENIED:
    case WSAEACCES:                  status = Status::PERMISSION_DENIED; break;
    case WSAEAFNOSUPPORT:
    case WSAEPROTONOSUPPORT:
    case WSAESOCKTNOSUPPORT:
    case WSAENOPROTOOPT:
    case ERROR_CALL_NOT_IMPLEMENTED:
    case ERROR_NOT_SUPPORTED:
    case WSAEOPNOTSUPP:              status = Status::UNSUPPORTED; break;
    case WSAEHOSTUNREACH:
    case WSAEHOSTDOWN:
    case WSAENETUNREACH:             status = Status::UNREACHABLE; break;
    case WSAETIMEDOUT:               status = Status::TIMEOUT; break;
#else
    case EACCES:
    case EPERM:  status = Status::PERMISSION_DENIED; break;
    case EAFNOSUPPORT:
    case EPROTONOSUPPORT:
    case ENOPROTOOPT:
    case ENOSYS:
#if defined(ESOCKTNOSUPPORT) && ESOCKTNOSUPPORT != EOPNOTSUPP
    case ESOCKTNOSUPPORT:
#endif
#if defined(ENOTSUP) && ENOTSUP != EOPNOTSUPP
    case ENOTSUP:
#endif
    case EOPNOTSUPP:   status = Status::UNSUPPORTED; break;
    case EHOSTUNREACH:
    case EHOSTDOWN:
    case ENETUNREACH:  status = Status::UNREACHABLE; break;
    case ETIMEDOUT:    status = Status::TIMEOUT; break;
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
    // Keep descriptors private even on systems that lack an atomic close-on-exec socket flag.
    const int flags = fcntl(socket, F_GETFL);
    if (flags < 0 || fcntl(socket, F_SETFL, flags | O_NONBLOCK) != 0 ||
        fcntl(socket, F_SETFD, FD_CLOEXEC) != 0) {
        return errno;
    }
    return 0;
#endif
}

/**
 * @brief Validate and copy one native unicast address.
 * @param source Borrowed native resolver result.
 * @param size Number of available native address bytes.
 * @param address Receives a complete usable endpoint.
 * @return True if the address can be probed.
 */
bool CopyResolvedAddress(const sockaddr* source, std::size_t size, Address& address) noexcept {
    if (!source || size < sizeof(sockaddr) || size > sizeof(address.storage_)) {
        return false;
    }
    std::memcpy(&address.storage_, source, size);
    address.size_ = static_cast<AddressSize>(size);
    return address.IsIp() && IsUnicast(address.Data());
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

    // Only scoped numeric literals need the OS interface-name parser, with DNS disabled.
    if (!std::strchr(host, ':') || !std::strchr(host, '%')) {
        return EAI_NONAME;
    }
    addrinfo hints{};
    hints.ai_family   = options.family_ == AddressFamily::IPV4   ? AF_INET
                        : options.family_ == AddressFamily::IPV6 ? AF_INET6
                                                                 : AF_UNSPEC;
    hints.ai_socktype = options.mode_ == Mode::TCP_CONNECT ? SOCK_STREAM : SOCK_DGRAM;
    hints.ai_flags    = AI_NUMERICSERV | AI_NUMERICHOST;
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
        if (CopyResolvedAddress(entry->ai_addr, entry->ai_addrlen, address)) {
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
 * @param deadline Absolute deadline for the attempt.
 * @param stop Cancellation token.
 * @param wait Readiness interest owned by the caller.
 * @return Outcome and measured latency when a response was observed.
 */
IoTask<Sample> ConnectTcp(
    const Address&         address,
    Clock::time_point      deadline,
    XOS::Common::StopToken stop,
    IoWait&                wait) {
#if defined(_WIN32)
    // This event also permits safe retirement if the completion port itself reports failure.
    const std::unique_ptr<void, decltype(&CloseHandle)> event(
        CreateEventW(nullptr, TRUE, FALSE, nullptr), CloseHandle);
    if (!event) {
        co_return SocketError(static_cast<int>(GetLastError()));
    }
    DWORD flags = WSA_FLAG_OVERLAPPED;
#if defined(WSA_FLAG_NO_HANDLE_INHERIT)
    flags |= WSA_FLAG_NO_HANDLE_INHERIT;
#endif
    const Socket socket(
        WSASocketW(address.GetFamily(), SOCK_STREAM, IPPROTO_TCP, nullptr, 0, flags));
#elif defined(SOCK_CLOEXEC)
    const Socket socket(::socket(address.GetFamily(), SOCK_STREAM | SOCK_CLOEXEC, IPPROTO_TCP));
#else
    const Socket socket(::socket(address.GetFamily(), SOCK_STREAM, IPPROTO_TCP));
#endif
    if (socket.Get() == kInvalidSocket) {
        co_return SocketError(GetSocketError());
    }

#if defined(_WIN32)
    const auto native = reinterpret_cast<HANDLE>(socket.Get());
    if (!CreateIoCompletionPort(native, wait.port_, 0, 0)) {
        co_return SocketError(static_cast<int>(GetLastError()));
    }

    // ConnectEx requires a local bind even when the operating system chooses the endpoint.
    sockaddr_in  local4{};
    sockaddr_in6 local6{};
    local4.sin_family  = AF_INET;
    local6.sin6_family = AF_INET6;
    const bool  ipv6   = address.GetFamily() == AF_INET6;
    const auto* local  = ipv6 ? reinterpret_cast<const sockaddr*>(&local6)
                              : reinterpret_cast<const sockaddr*>(&local4);
    if (bind(socket.Get(), local, ipv6 ? sizeof(local6) : sizeof(local4)) != 0) {
        co_return SocketError(GetSocketError());
    }

    GUID           extension = WSAID_CONNECTEX;
    LPFN_CONNECTEX connectEx = nullptr;
    DWORD          bytes     = 0;
    if (WSAIoctl(
            socket.Get(),
            SIO_GET_EXTENSION_FUNCTION_POINTER,
            &extension,
            sizeof(extension),
            &connectEx,
            sizeof(connectEx),
            &bytes,
            nullptr,
            nullptr) != 0) {
        co_return SocketError(GetSocketError());
    }
    if (!connectEx) {
        co_return Sample{.status_ = Status::UNSUPPORTED};
    }
    OVERLAPPED overlapped{};
    overlapped.hEvent = event.get();
#else
    if (const int error = SetNonblocking(socket.Get()); error != 0) {
        co_return SocketError(error);
    }
#endif

    if (stop.stop_requested()) {
        co_return Sample{.status_ = Status::CANCELLED};
    }
    const auto start = Clock::now();
    if (start >= deadline) {
        co_return Sample{.status_ = Status::TIMEOUT};
    }

    int error = 0;
#if defined(_WIN32)
    const bool started =
        connectEx(socket.Get(), address.Data(), address.size_, nullptr, 0, nullptr, &overlapped) !=
        0;
    error = started ? 0 : GetSocketError();
    if (started || error == WSA_IO_PENDING) {
        // Inline success still queues completion. Retain the OVERLAPPED until it is collected.
        const auto ready = co_await wait.Ready(event.get(), true, deadline, native, &overlapped);
#else
    if (connect(socket.Get(), address.Data(), address.size_) != 0) {
        error = GetSocketError();
    }
    if (IsConnectPending(error)) {
        const auto ready = co_await wait.Ready(socket.Get(), true, deadline);
#endif
        switch (ready) {
        case WaitStatus::TIMEOUT:     co_return Sample{.status_ = Status::TIMEOUT};
        case WaitStatus::CANCELLED:   co_return Sample{.status_ = Status::CANCELLED};
        case WaitStatus::POLL_FAILED: co_return SocketError(wait.error_);
        case WaitStatus::READY:       break;
        }
#if defined(_WIN32)
        DWORD resultFlags = 0;
        error = WSAGetOverlappedResult(socket.Get(), &overlapped, &bytes, FALSE, &resultFlags)
                    ? 0
                    : GetSocketError();
#else
        // Writability marks both success and failure. Only SO_ERROR distinguishes them.
        AddressSize length = sizeof(error);
        if (getsockopt(
                socket.Get(), SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &length) !=
            0) {
            co_return SocketError(GetSocketError());
        }
#endif
    }

#if defined(_WIN32)
    const bool refused = error == kRefused || error == ERROR_CONNECTION_REFUSED;
#else
    const bool refused = error == kRefused;
#endif
    if (error != 0 && !refused) {
        co_return SocketError(error);
    }
    const auto finished = Clock::now();
    if (stop.stop_requested()) {
        co_return Sample{.status_ = Status::CANCELLED};
    }
    if (finished >= deadline) {
        co_return Sample{.status_ = Status::TIMEOUT};
    }
    const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(finished - start);
    co_return Sample{
        .status_       = error == 0 ? Status::REACHED : Status::REFUSED,
        .rtt_          = elapsed,
        .native_error_ = error,
    };
}

}  // namespace XOS::LinkProbe::Detail
